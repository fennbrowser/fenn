/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

//! Divergence checks: does what the native tab strip shows still match what
//! Firefox last published?
//!
//! Firefox sends a compact digest of its published state; the host builds the
//! same digest from the controls it actually shows, and this module compares
//! the two. A digest holds revisions, counts, the active tab's opaque ID and
//! FNV-1a hashes of opaque IDs in order: never titles, URLs or page text.
//!
//! Fields are compared only at a settled revision: if either publication
//! revision differs, the other fields describe different publications and are
//! not compared. A mismatch, a lagging revision included, is reported only
//! when a later check sees the same mismatch against the same expected digest,
//! so a publication or layout still in flight is never reported. Each kind of
//! mismatch is reported once until a check matches again.

use crate::strip::ShellStripSlot;

const FNV_OFFSET: u32 = 0x811c_9dc5;
const FNV_PRIME: u32 = 0x0100_0193;

/// Shown tab count differs.
pub const SHELL_DIVERGENCE_TAB_COUNT: u32 = 1;
/// Same count, different tabs or order.
pub const SHELL_DIVERGENCE_TAB_ORDER: u32 = 2;
/// A different active tab is shown.
pub const SHELL_DIVERGENCE_SELECTED: u32 = 4;
/// Group header count differs.
pub const SHELL_DIVERGENCE_GROUP_COUNT: u32 = 8;
/// Same group count, different headers, membership or order.
pub const SHELL_DIVERGENCE_LAYOUT: u32 = 16;
/// The host has not applied Firefox's latest tab publication.
pub const SHELL_DIVERGENCE_TAB_REVISION: u32 = 32;
/// The host has not applied Firefox's latest strip publication.
pub const SHELL_DIVERGENCE_STRIP_REVISION: u32 = 64;

fn mix(mut hash: u32, value: u32) -> u32 {
    for byte in value.to_le_bytes() {
        hash ^= u32::from(byte);
        hash = hash.wrapping_mul(FNV_PRIME);
    }
    hash
}

/// FNV-1a 32 over each ID's little-endian bytes, in order.
pub fn hash_ids(ids: &[u32]) -> u32 {
    ids.iter().fold(FNV_OFFSET, |hash, &id| mix(hash, id))
}

/// FNV-1a 32 over each slot's group, then tab, in order.
pub fn hash_slots(slots: &[ShellStripSlot]) -> u32 {
    slots.iter().fold(FNV_OFFSET, |hash, slot| {
        mix(mix(hash, slot.group), slot.tab)
    })
}

/// What a strip shows, or what Firefox published for it.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
#[repr(C)]
pub struct ShellStripDigest {
    /// Tab publication (snapshot or delta) revision.
    pub tab_revision: u32,
    /// Strip publication revision.
    pub strip_revision: u32,
    pub tabs: u32,
    pub tab_hash: u32,
    /// Active tab, 0 for none.
    pub selected: u32,
    /// Group headers in the layout.
    pub groups: u32,
    pub layout_hash: u32,
    /// False when there is no group layout to compare: Firefox published none,
    /// or the host does not show groups inline.
    pub has_layout: bool,
    pub reserved: [u8; 3],
}

impl ShellStripDigest {
    pub fn new(
        tab_revision: u32,
        strip_revision: u32,
        tabs: &[u32],
        selected: u32,
        layout: Option<&[ShellStripSlot]>,
    ) -> Self {
        let (groups, layout_hash) = layout.map_or((0, 0), |slots| {
            (
                slots.iter().filter(|slot| slot.tab == 0).count() as u32,
                hash_slots(slots),
            )
        });
        Self {
            tab_revision,
            strip_revision,
            tabs: tabs.len() as u32,
            tab_hash: hash_ids(tabs),
            selected,
            groups,
            layout_hash,
            has_layout: layout.is_some(),
            reserved: [0; 3],
        }
    }
}

/// Which fields differ, as `SHELL_DIVERGENCE_*` bits. Revisions are compared
/// first; content of different publications is not compared.
pub fn compare(expected: &ShellStripDigest, shown: &ShellStripDigest) -> u32 {
    let mut mask = 0;
    if expected.tab_revision != shown.tab_revision {
        mask |= SHELL_DIVERGENCE_TAB_REVISION;
    }
    if expected.strip_revision != shown.strip_revision {
        mask |= SHELL_DIVERGENCE_STRIP_REVISION;
    }
    if mask != 0 {
        return mask;
    }
    if expected.tabs != shown.tabs {
        mask |= SHELL_DIVERGENCE_TAB_COUNT;
    } else if expected.tab_hash != shown.tab_hash {
        mask |= SHELL_DIVERGENCE_TAB_ORDER;
    }
    if expected.selected != shown.selected {
        mask |= SHELL_DIVERGENCE_SELECTED;
    }
    if expected.has_layout && shown.has_layout {
        if expected.groups != shown.groups {
            mask |= SHELL_DIVERGENCE_GROUP_COUNT;
        } else if expected.layout_hash != shown.layout_hash {
            mask |= SHELL_DIVERGENCE_LAYOUT;
        }
    }
    mask
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u32)]
pub enum ShellDivergenceOutcome {
    /// What is shown matches Firefox's publication.
    Match = 0,
    /// The host is mid-gesture or mid-transition; nothing was compared.
    Busy = 1,
    /// A first sighting. Reported only if the next check sees it again.
    Suspect = 2,
    /// Confirmed: report this mismatch.
    Report = 3,
    /// Confirmed, but this kind of mismatch was already reported.
    Reported = 4,
}

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
#[repr(C)]
pub struct ShellDivergenceCounts {
    pub checks: u32,
    pub matches: u32,
    pub busy: u32,
    pub suspects: u32,
    pub reports: u32,
    pub repeats: u32,
}

#[derive(Default)]
pub struct Divergence {
    suspect: Option<(ShellStripDigest, u32)>,
    /// Masks already reported since the last match.
    reported: u32,
    counts: ShellDivergenceCounts,
}

impl Divergence {
    /// Compare one check. `busy` means the host is in a state where what it
    /// shows legitimately lags (a drag, a close sequence, startup rows).
    pub fn check(
        &mut self,
        expected: &ShellStripDigest,
        shown: &ShellStripDigest,
        busy: bool,
    ) -> (ShellDivergenceOutcome, u32) {
        self.counts.checks = self.counts.checks.saturating_add(1);
        if busy {
            self.suspect = None;
            self.counts.busy = self.counts.busy.saturating_add(1);
            return (ShellDivergenceOutcome::Busy, 0);
        }
        let mask = compare(expected, shown);
        if mask == 0 {
            self.suspect = None;
            self.reported = 0;
            self.counts.matches = self.counts.matches.saturating_add(1);
            return (ShellDivergenceOutcome::Match, 0);
        }
        // Confirmed only against the same expected digest: if Firefox
        // published since, the first sighting may have been in flight.
        if self.suspect != Some((*expected, mask)) {
            self.suspect = Some((*expected, mask));
            self.counts.suspects = self.counts.suspects.saturating_add(1);
            return (ShellDivergenceOutcome::Suspect, mask);
        }
        self.suspect = None;
        if self.reported & mask == mask {
            self.counts.repeats = self.counts.repeats.saturating_add(1);
            return (ShellDivergenceOutcome::Reported, mask);
        }
        self.reported |= mask;
        self.counts.reports = self.counts.reports.saturating_add(1);
        (ShellDivergenceOutcome::Report, mask)
    }

    pub fn counts(&self) -> ShellDivergenceCounts {
        self.counts
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn slot(group: u32, tab: u32) -> ShellStripSlot {
        ShellStripSlot { group, tab }
    }

    fn vectors() -> serde_json::Value {
        serde_json::from_str(include_str!(
            "../../../tests/fixtures/divergence-digest-vectors.json"
        ))
        .unwrap()
    }

    fn u32s(value: &serde_json::Value) -> Vec<u32> {
        value
            .as_array()
            .unwrap()
            .iter()
            .map(|v| v.as_u64().unwrap() as u32)
            .collect()
    }

    #[test]
    fn hashes_match_the_shared_vectors() {
        let vectors = vectors();
        for case in vectors["ids"].as_array().unwrap() {
            assert_eq!(
                u64::from(hash_ids(&u32s(&case["ids"]))),
                case["hash"].as_u64().unwrap()
            );
        }
        for case in vectors["slots"].as_array().unwrap() {
            let slots: Vec<_> = case["slots"]
                .as_array()
                .unwrap()
                .iter()
                .map(|pair| {
                    let pair = u32s(pair);
                    slot(pair[0], pair[1])
                })
                .collect();
            assert_eq!(
                u64::from(hash_slots(&slots)),
                case["hash"].as_u64().unwrap()
            );
        }
    }

    #[test]
    fn order_and_identity_change_the_digest() {
        let a = ShellStripDigest::new(3, 4, &[1, 2, 3], 2, None);
        assert_eq!(compare(&a, &a), 0);
        let reordered = ShellStripDigest::new(3, 4, &[1, 3, 2], 2, None);
        assert_eq!(compare(&a, &reordered), SHELL_DIVERGENCE_TAB_ORDER);
        let replaced = ShellStripDigest::new(3, 4, &[1, 2, 9], 2, None);
        assert_eq!(compare(&a, &replaced), SHELL_DIVERGENCE_TAB_ORDER);
        let dropped = ShellStripDigest::new(3, 4, &[1, 2], 1, None);
        assert_eq!(
            compare(&a, &dropped),
            SHELL_DIVERGENCE_TAB_COUNT | SHELL_DIVERGENCE_SELECTED
        );
    }

    #[test]
    fn layouts_compare_only_when_both_sides_have_one() {
        let grouped = [slot(5, 0), slot(5, 1), slot(0, 2)];
        let expected = ShellStripDigest::new(1, 1, &[1, 2], 1, Some(&grouped));
        let flat = ShellStripDigest::new(1, 1, &[1, 2], 1, None);
        assert_eq!(compare(&expected, &flat), 0);
        assert_eq!(compare(&flat, &expected), 0);
        let moved = [slot(5, 0), slot(0, 1), slot(0, 2)];
        assert_eq!(
            compare(
                &expected,
                &ShellStripDigest::new(1, 1, &[1, 2], 1, Some(&moved))
            ),
            SHELL_DIVERGENCE_LAYOUT
        );
        let ungrouped = [slot(0, 1), slot(0, 2)];
        assert_eq!(
            compare(
                &expected,
                &ShellStripDigest::new(1, 1, &[1, 2], 1, Some(&ungrouped))
            ),
            SHELL_DIVERGENCE_GROUP_COUNT
        );
        assert_eq!(expected.groups, 1);
    }

    #[test]
    fn different_revisions_compare_nothing_else() {
        let expected = ShellStripDigest::new(7, 4, &[1, 2], 2, None);
        let lagging = ShellStripDigest::new(6, 4, &[1], 1, None);
        assert_eq!(compare(&expected, &lagging), SHELL_DIVERGENCE_TAB_REVISION);
        let strip = ShellStripDigest::new(7, 3, &[1], 1, None);
        assert_eq!(compare(&expected, &strip), SHELL_DIVERGENCE_STRIP_REVISION);
    }

    #[test]
    fn a_mismatch_is_reported_once_after_confirmation() {
        let mut d = Divergence::default();
        let expected = ShellStripDigest::new(2, 2, &[1, 2, 3], 3, None);
        let shown = ShellStripDigest::new(2, 2, &[1, 2], 2, None);
        let mask = SHELL_DIVERGENCE_TAB_COUNT | SHELL_DIVERGENCE_SELECTED;
        assert_eq!(
            d.check(&expected, &shown, false),
            (ShellDivergenceOutcome::Suspect, mask)
        );
        assert_eq!(
            d.check(&expected, &shown, false),
            (ShellDivergenceOutcome::Report, mask)
        );
        // The same kind again, even against a newer publication, is not
        // reported a second time until a check matches.
        let newer = ShellStripDigest::new(3, 3, &[1, 2, 3], 3, None);
        let shown_newer = ShellStripDigest::new(3, 3, &[1, 2], 2, None);
        assert_eq!(
            d.check(&newer, &shown_newer, false).0,
            ShellDivergenceOutcome::Suspect
        );
        assert_eq!(
            d.check(&newer, &shown_newer, false),
            (ShellDivergenceOutcome::Reported, mask)
        );
        assert_eq!(
            d.check(&newer, &newer, false),
            (ShellDivergenceOutcome::Match, 0)
        );
        assert_eq!(
            d.check(&newer, &shown_newer, false).0,
            ShellDivergenceOutcome::Suspect
        );
        assert_eq!(
            d.check(&newer, &shown_newer, false).0,
            ShellDivergenceOutcome::Report
        );
        let counts = d.counts();
        assert_eq!(
            (
                counts.checks,
                counts.matches,
                counts.suspects,
                counts.reports,
                counts.repeats
            ),
            (7, 1, 3, 2, 1)
        );
    }

    #[test]
    fn in_flight_publications_are_not_reported() {
        let mut d = Divergence::default();
        let shown = ShellStripDigest::new(4, 4, &[1, 2], 1, None);
        // Firefox published 5 and then 6; the host catches up between checks.
        let five = ShellStripDigest::new(5, 4, &[1, 2, 3], 3, None);
        assert_eq!(
            d.check(&five, &shown, false).0,
            ShellDivergenceOutcome::Suspect
        );
        let six = ShellStripDigest::new(6, 4, &[1, 2, 3], 3, None);
        assert_eq!(
            d.check(&six, &five, false).0,
            ShellDivergenceOutcome::Suspect
        );
        assert_eq!(
            d.check(
                &six,
                &ShellStripDigest::new(6, 4, &[1, 2, 3], 3, None),
                false
            )
            .0,
            ShellDivergenceOutcome::Match
        );
        assert_eq!(d.counts().reports, 0);
    }

    #[test]
    fn a_lagging_revision_is_reported_when_it_persists() {
        let mut d = Divergence::default();
        let expected = ShellStripDigest::new(9, 4, &[1, 2], 2, None);
        let shown = ShellStripDigest::new(8, 4, &[1, 2], 1, None);
        assert_eq!(
            d.check(&expected, &shown, false).0,
            ShellDivergenceOutcome::Suspect
        );
        assert_eq!(
            d.check(&expected, &shown, false),
            (
                ShellDivergenceOutcome::Report,
                SHELL_DIVERGENCE_TAB_REVISION
            )
        );
    }

    #[test]
    fn busy_checks_compare_nothing_and_reset_a_suspect() {
        let mut d = Divergence::default();
        let expected = ShellStripDigest::new(2, 2, &[1, 2], 2, None);
        let shown = ShellStripDigest::new(2, 2, &[2, 1], 2, None);
        assert_eq!(
            d.check(&expected, &shown, false).0,
            ShellDivergenceOutcome::Suspect
        );
        assert_eq!(
            d.check(&expected, &shown, true).0,
            ShellDivergenceOutcome::Busy
        );
        assert_eq!(
            d.check(&expected, &shown, false).0,
            ShellDivergenceOutcome::Suspect
        );
        assert_eq!(d.counts().busy, 1);
    }
}
