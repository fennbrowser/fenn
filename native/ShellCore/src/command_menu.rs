/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

//! Decoding of Firefox's toolbar menu publications (Developer, Profile,
//! Overflow, Back/Forward, History and Tab Groups) into validated, typed
//! models.
//!
//! Every value here is untrusted-shaped input: the whole menu is validated
//! before anything is returned, and a refusal rejects the publication that
//! carried it. The rules are the ones the WinUI presenter applied with
//! `Windows.Data.Json` before 2026-11-20, kept exactly: missing optional
//! members take their defaults, present members of the wrong type refuse,
//! and nothing past `session`/`revision` is read while the menu is closed.
//!
//! Tab Groups' nested description (a create command, groups each with up to
//! four context commands, an optional "more" command) is flattened into one
//! row list in that order, each row tagged with its [`ShellCommandMenuRole`].
//!
//! Opening identity, revision ordering and action admission stay in
//! [`crate::surface_menu`]; this module only says what the menu contains.

use serde_json::{Map, Value};
use std::collections::BTreeSet;

/// The menus decoded here. The numeric values cross the C boundary.
#[repr(u32)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ShellCommandMenuKind {
    Developer = 1,
    Profile = 2,
    Overflow = 3,
    BackForward = 4,
    History = 5,
    TabGroups = 6,
}

/// What a row is. Every menu but Tab Groups uses only `Item`. The numeric
/// values cross the C boundary.
#[repr(u32)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub enum ShellCommandMenuRole {
    #[default]
    Item = 0,
    /// Tab Groups: the create command, always first.
    Create = 1,
    /// Tab Groups: one group; its context commands follow it.
    Group = 2,
    /// Tab Groups: a context command of the preceding group.
    Context = 3,
    /// Tab Groups: the optional "more" command, always last.
    More = 4,
}

impl ShellCommandMenuKind {
    pub fn from_u32(value: u32) -> Option<Self> {
        match value {
            1 => Some(Self::Developer),
            2 => Some(Self::Profile),
            3 => Some(Self::Overflow),
            4 => Some(Self::BackForward),
            5 => Some(Self::History),
            6 => Some(Self::TabGroups),
            _ => None,
        }
    }
    fn max_items(self) -> usize {
        match self {
            Self::Profile => 32,
            Self::BackForward => 15,
            Self::TabGroups => 40,
            Self::Developer | Self::Overflow | Self::History => 64,
        }
    }
    fn max_item_label(self) -> usize {
        match self {
            Self::BackForward => 2048,
            Self::History => 4096,
            _ => MAX_LABEL,
        }
    }
    /// History rows are entries, not named commands: no key, no checkmark,
    /// and an empty label is allowed.
    fn named_rows(self) -> bool {
        self != Self::History
    }
    /// Profile rows are plain or checked; History has no checkmarks.
    fn requires_checkable(self) -> bool {
        matches!(self, Self::Developer | Self::Overflow | Self::BackForward)
    }
}

/// UTF-16 code units, the bound unit Firefox's sessions and the presenter use.
pub const MAX_DESCRIPTION: usize = 65536;
pub const MAX_LABEL: usize = 512;
pub const MAX_KEY: usize = 64;
pub const MAX_TOOLTIP: usize = 512;
/// Back/Forward page icons, the address bar's icon budget.
pub const MAX_IMAGE_DIMENSION: u32 = 32;
pub const MAX_IMAGE_PIXELS: usize = 8192;
const MAX_CONTEXT: usize = 4;
const MAX_TAB_GROUP_COMMANDS: usize = 256;
/// Number.MAX_SAFE_INTEGER: identities are exact JavaScript integers.
const MAX_SAFE_INTEGER: f64 = 9007199254740991.0;

/// Decoded 32-bit pixels, in the byte order Firefox published them.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct CommandMenuImage {
    pub width: u32,
    pub height: u32,
    pub pixels: Vec<u8>,
}

#[derive(Clone, Debug, Default, PartialEq)]
pub struct CommandMenuItem {
    pub role: ShellCommandMenuRole,
    pub separator: bool,
    pub id: u32,
    pub key: Vec<u16>,
    pub label: Vec<u16>,
    pub enabled: bool,
    pub checked: bool,
    pub checkable: bool,
    /// Back/Forward only.
    pub tooltip: Vec<u16>,
    /// Back/Forward only.
    pub image: Option<CommandMenuImage>,
    /// History only: the entry opens a page, so middle-click is meaningful.
    pub navigable: bool,
}

#[derive(Clone, Debug, Default, PartialEq)]
pub struct CommandMenu {
    pub enabled: bool,
    /// Overflow only: keep the address field's state while the menu is open.
    pub preserve_address: bool,
    /// The opening Firefox reports as closed, if any.
    pub closed: Option<u32>,
    /// Present only while Firefox describes an opening.
    pub session: Option<u32>,
    pub revision: u32,
    /// Empty for History, which has no accessible menu label of its own.
    pub label: Vec<u16>,
    /// Tab Groups only: the empty-state heading and text.
    pub empty_title: Vec<u16>,
    pub empty_description: Vec<u16>,
    pub items: Vec<CommandMenuItem>,
    /// Enabled, non-separator item IDs: the actions this opening admits.
    pub actions: Vec<u32>,
}

fn utf16(text: &str) -> Vec<u16> {
    text.encode_utf16().collect()
}

/// An optional member: absent is `None`, present with another type refuses.
fn optional<'a, T>(
    object: &'a Map<String, Value>,
    key: &str,
    read: impl Fn(&'a Value) -> Option<T>,
) -> Result<Option<T>, ()> {
    match object.get(key) {
        None => Ok(None),
        Some(value) => read(value).map(Some).ok_or(()),
    }
}

fn boolean(object: &Map<String, Value>, key: &str) -> Result<bool, ()> {
    object.get(key).and_then(Value::as_bool).ok_or(())
}

fn boolean_or(object: &Map<String, Value>, key: &str, default: bool) -> Result<bool, ()> {
    Ok(optional(object, key, Value::as_bool)?.unwrap_or(default))
}

fn string<'a>(object: &'a Map<String, Value>, key: &str) -> Result<&'a str, ()> {
    object.get(key).and_then(Value::as_str).ok_or(())
}

/// A required string member of at most `max` UTF-16 units.
fn bounded(object: &Map<String, Value>, key: &str, max: usize) -> Result<Vec<u16>, ()> {
    let text = utf16(string(object, key)?);
    if text.len() > max {
        return Err(());
    }
    Ok(text)
}

/// A non-negative exact integer within JavaScript's safe range that also fits
/// a `u32`. Zero is valid for `closed`; the other identities refuse it.
fn identity(value: &Value) -> Option<u32> {
    let n = value.as_f64()?;
    if !n.is_finite()
        || n < 0.0
        || n > MAX_SAFE_INTEGER
        || n.floor() != n
        || n > f64::from(u32::MAX)
    {
        return None;
    }
    Some(n as u32)
}

/// Session, revision and item identities: as [`identity`], and never zero.
fn required_identity(object: &Map<String, Value>, key: &str) -> Result<u32, ()> {
    object
        .get(key)
        .and_then(identity)
        .filter(|&n| n != 0)
        .ok_or(())
}

fn valid_key(key: &[u16]) -> bool {
    !key.is_empty()
        && key.len() <= MAX_KEY
        && key
            .iter()
            .all(|&c| matches!(c, 0x61..=0x7a | 0x30..=0x39 | 0x2d))
}

/// An optional `image`: absent or null is none. Otherwise exact integer
/// dimensions of 1 to 32 and `width * height * 8` lowercase hex digits,
/// counted against the menu's running pixel budget.
fn image(item: &Map<String, Value>, total: &mut usize) -> Result<Option<CommandMenuImage>, ()> {
    let data = match item.get("image") {
        None | Some(Value::Null) => return Ok(None),
        Some(value) => value.as_object().ok_or(())?,
    };
    let dimension = |key| -> Result<u32, ()> {
        let n = data.get(key).and_then(Value::as_f64).ok_or(())?;
        if !(1.0..=f64::from(MAX_IMAGE_DIMENSION)).contains(&n) || n.floor() != n {
            return Err(());
        }
        Ok(n as u32)
    };
    let (width, height) = (dimension("width")?, dimension("height")?);
    let hex = string(data, "pixels")?.as_bytes();
    let count = width as usize * height as usize;
    *total += count;
    if *total > MAX_IMAGE_PIXELS || hex.len() != count * 8 {
        return Err(());
    }
    let nibble = |c: u8| match c {
        b'0'..=b'9' => Some(c - b'0'),
        b'a'..=b'f' => Some(c - b'a' + 10),
        _ => None,
    };
    let pixels = hex
        .chunks_exact(2)
        .map(|pair| Some(nibble(pair[0])? * 16 + nibble(pair[1])?))
        .collect::<Option<Vec<u8>>>()
        .ok_or(())?;
    Ok(Some(CommandMenuImage {
        width,
        height,
        pixels,
    }))
}

/// The identity, key and label every Tab Groups command carries, with keys and
/// IDs unique across the whole menu.
fn tab_group_command(
    entry: &Value,
    role: ShellCommandMenuRole,
    ids: &mut BTreeSet<u32>,
    keys: &mut BTreeSet<Vec<u16>>,
) -> Result<CommandMenuItem, ()> {
    let entry = entry.as_object().ok_or(())?;
    let id = required_identity(entry, "id")?;
    let key = utf16(string(entry, "key")?);
    let label = bounded(entry, "label", MAX_LABEL)?;
    if !ids.insert(id) || !valid_key(&key) || !keys.insert(key.clone()) || label.is_empty() {
        return Err(());
    }
    Ok(CommandMenuItem {
        role,
        id,
        key,
        label,
        enabled: boolean(entry, "enabled")?,
        ..CommandMenuItem::default()
    })
}

fn decode_tab_groups(object: &Map<String, Value>, menu: &mut CommandMenu) -> Result<(), ()> {
    use ShellCommandMenuRole::*;
    menu.empty_title = bounded(object, "emptyTitle", MAX_LABEL)?;
    menu.empty_description = bounded(object, "emptyDescription", MAX_LABEL)?;
    let (mut ids, mut keys) = (BTreeSet::new(), BTreeSet::new());
    let create = object
        .get("create")
        .filter(|value| value.is_object())
        .ok_or(())?;
    menu.items
        .push(tab_group_command(create, Create, &mut ids, &mut keys)?);
    let groups = object.get("items").and_then(Value::as_array).ok_or(())?;
    if groups.len() > ShellCommandMenuKind::TabGroups.max_items() {
        return Err(());
    }
    for group in groups {
        menu.items
            .push(tab_group_command(group, Group, &mut ids, &mut keys)?);
        let context = group.get("context").and_then(Value::as_array).ok_or(())?;
        if context.len() > MAX_CONTEXT {
            return Err(());
        }
        for command in context {
            menu.items
                .push(tab_group_command(command, Context, &mut ids, &mut keys)?);
        }
    }
    if let Some(more) = object.get("more") {
        menu.items
            .push(tab_group_command(more, More, &mut ids, &mut keys)?);
    }
    if ids.len() > MAX_TAB_GROUP_COMMANDS {
        return Err(());
    }
    Ok(())
}

fn decode_list(
    kind: ShellCommandMenuKind,
    object: &Map<String, Value>,
    menu: &mut CommandMenu,
) -> Result<(), ()> {
    let entries = object.get("items").and_then(Value::as_array).ok_or(())?;
    if entries.len() > kind.max_items() {
        return Err(());
    }
    let (mut ids, mut keys, mut pixels) = (BTreeSet::new(), BTreeSet::new(), 0usize);
    for entry in entries {
        let item = entry.as_object().ok_or(())?;
        if boolean_or(item, "separator", false)? {
            menu.items.push(CommandMenuItem {
                separator: true,
                ..CommandMenuItem::default()
            });
            continue;
        }
        let id = required_identity(item, "id")?;
        if !ids.insert(id) {
            return Err(());
        }
        let label = bounded(item, "label", kind.max_item_label())?;
        let mut row = CommandMenuItem {
            id,
            enabled: boolean(item, "enabled")?,
            ..CommandMenuItem::default()
        };
        if kind.named_rows() {
            row.key = utf16(string(item, "key")?);
            if !valid_key(&row.key) || !keys.insert(row.key.clone()) || label.is_empty() {
                return Err(());
            }
            row.checked = boolean(item, "checked")?;
        } else {
            row.navigable = boolean_or(item, "navigable", false)?;
        }
        if kind.requires_checkable() {
            row.checkable = boolean(item, "checkable")?;
        }
        if kind == ShellCommandMenuKind::BackForward {
            row.tooltip = bounded(item, "tooltip", MAX_TOOLTIP)?;
            row.image = image(item, &mut pixels)?;
        }
        row.label = label;
        menu.items.push(row);
    }
    Ok(())
}

/// Decode one menu description: the JSON object Firefox publishes under
/// `navigation.<menu>`, as UTF-16 text. A missing menu is `{}`.
pub fn decode(kind: ShellCommandMenuKind, text: &[u16]) -> Result<CommandMenu, ()> {
    if text.len() > MAX_DESCRIPTION {
        return Err(());
    }
    // Unpaired surrogates become U+FFFD rather than refusing the publication.
    let value: Value = serde_json::from_str(&String::from_utf16_lossy(text)).map_err(|_| ())?;
    let object = value.as_object().ok_or(())?;
    let mut menu = CommandMenu {
        enabled: boolean_or(object, "enabled", false)?,
        closed: optional(object, "closed", identity)?,
        ..CommandMenu::default()
    };
    if kind == ShellCommandMenuKind::Overflow {
        menu.preserve_address = boolean_or(object, "preserveAddress", false)?;
    }
    if !object.contains_key("session") {
        return Ok(menu);
    }
    menu.session = Some(required_identity(object, "session")?);
    menu.revision = required_identity(object, "revision")?;
    if kind != ShellCommandMenuKind::History {
        menu.label = bounded(object, "label", MAX_LABEL)?;
    }
    if kind == ShellCommandMenuKind::TabGroups {
        decode_tab_groups(object, &mut menu)?;
    } else {
        decode_list(kind, object, &mut menu)?;
    }
    menu.actions = menu
        .items
        .iter()
        .filter(|item| !item.separator && item.enabled)
        .map(|item| item.id)
        .collect();
    Ok(menu)
}

#[cfg(test)]
mod tests {
    use super::*;
    use ShellCommandMenuKind::*;

    fn decode_str(kind: ShellCommandMenuKind, text: &str) -> Result<CommandMenu, ()> {
        decode(kind, &utf16(text))
    }

    const OPEN: &str = r#"{"enabled":true,"session":4,"revision":2,"label":"Developer","items":[
        {"id":1,"key":"inspect","label":"Inspect","enabled":true,"checked":false,"checkable":false},
        {"separator":true},
        {"id":2,"key":"console","label":"Console","enabled":false,"checked":true,"checkable":true}]}"#;

    #[test]
    fn decodes_an_open_menu_with_its_admitted_actions() {
        let menu = decode_str(Developer, OPEN).unwrap();
        assert!(menu.enabled);
        assert_eq!((menu.session, menu.revision), (Some(4), 2));
        assert_eq!(menu.label, utf16("Developer"));
        assert_eq!(menu.items.len(), 3);
        assert!(menu.items[1].separator);
        assert_eq!(menu.items[2].key, utf16("console"));
        assert!(menu.items[2].checked && menu.items[2].checkable && !menu.items[2].enabled);
        assert_eq!(menu.actions, vec![1]);
    }

    #[test]
    fn closed_and_missing_menus_use_defaults_and_ignore_items() {
        assert_eq!(decode_str(Developer, "{}").unwrap(), CommandMenu::default());
        let menu =
            decode_str(Profile, r#"{"enabled":true,"closed":7,"items":"not read"}"#).unwrap();
        assert!(menu.enabled && menu.session.is_none());
        assert_eq!(menu.closed, Some(7));
        assert_eq!(
            decode_str(Profile, r#"{"closed":0}"#).unwrap().closed,
            Some(0)
        );
    }

    #[test]
    fn present_members_of_the_wrong_type_refuse() {
        for text in [
            r#"[]"#,
            r#"{"enabled":1}"#,
            r#"{"closed":"7"}"#,
            r#"{"closed":-1}"#,
            r#"{"closed":1.5}"#,
            r#"{"closed":4294967296}"#,
            r#"{"session":1,"revision":1,"label":"x","items":[1]}"#,
            r#"{"session":1,"revision":1,"label":"x","items":[{"separator":"yes"}]}"#,
            r#"{"session":1,"revision":1,"label":"x"}"#,
            r#"{"session":1,"label":"x","items":[]}"#,
            r#"{"session":null,"revision":1,"label":"x","items":[]}"#,
            r#"{"session":0,"revision":1,"label":"x","items":[]}"#,
            r#"{"session":1,"revision":0,"label":"x","items":[]}"#,
            "not json",
        ] {
            assert!(decode_str(Developer, text).is_err(), "{text}");
        }
    }

    #[test]
    fn only_overflow_reads_preserve_address() {
        let text = r#"{"enabled":true,"preserveAddress":true}"#;
        assert!(decode_str(Overflow, text).unwrap().preserve_address);
        assert!(!decode_str(Developer, text).unwrap().preserve_address);
        assert!(decode_str(Overflow, r#"{"preserveAddress":"yes"}"#).is_err());
        // Ignored, so not validated, on the others.
        assert!(decode_str(Profile, r#"{"preserveAddress":"yes"}"#).is_ok());
    }

    fn with_item(item: &str) -> String {
        format!(r#"{{"session":1,"revision":1,"label":"m","items":[{item}]}}"#)
    }

    #[test]
    fn items_are_validated_completely() {
        let good =
            r#"{"id":1,"key":"a-1","label":"A","enabled":true,"checked":false,"checkable":false}"#;
        assert!(decode_str(Developer, &with_item(good)).is_ok());
        for bad in [
            r#"{"key":"a","label":"A","enabled":true,"checked":false,"checkable":false}"#,
            r#"{"id":0,"key":"a","label":"A","enabled":true,"checked":false,"checkable":false}"#,
            r#"{"id":1,"key":"","label":"A","enabled":true,"checked":false,"checkable":false}"#,
            r#"{"id":1,"key":"Upper","label":"A","enabled":true,"checked":false,"checkable":false}"#,
            r#"{"id":1,"key":"a_b","label":"A","enabled":true,"checked":false,"checkable":false}"#,
            r#"{"id":1,"key":"a","label":"","enabled":true,"checked":false,"checkable":false}"#,
            r#"{"id":1,"key":"a","label":"A","checked":false,"checkable":false}"#,
            r#"{"id":1,"key":"a","label":"A","enabled":true,"checkable":false}"#,
            r#"{"id":1,"key":"a","label":"A","enabled":true,"checked":false}"#,
        ] {
            assert!(decode_str(Developer, &with_item(bad)).is_err(), "{bad}");
        }
        // Profile rows need no checkability.
        let profile = r#"{"id":1,"key":"a","label":"A","enabled":true,"checked":true}"#;
        assert!(decode_str(Profile, &with_item(profile)).is_ok());
        assert!(decode_str(Developer, &with_item(profile)).is_err());
    }

    #[test]
    fn duplicate_ids_or_keys_refuse() {
        let a =
            r#"{"id":1,"key":"a","label":"A","enabled":true,"checked":false,"checkable":false}"#;
        let same_id =
            r#"{"id":1,"key":"b","label":"B","enabled":true,"checked":false,"checkable":false}"#;
        let same_key =
            r#"{"id":2,"key":"a","label":"B","enabled":true,"checked":false,"checkable":false}"#;
        assert!(decode_str(Developer, &with_item(&format!("{a},{same_id}"))).is_err());
        assert!(decode_str(Developer, &with_item(&format!("{a},{same_key}"))).is_err());
    }

    #[test]
    fn bounds_are_enforced_in_utf16_units() {
        let label = "é".repeat(MAX_LABEL);
        let ok = format!(r#"{{"session":1,"revision":1,"label":"{label}","items":[]}}"#);
        assert!(decode_str(Developer, &ok).is_ok());
        let over = format!(r#"{{"session":1,"revision":1,"label":"{label}x","items":[]}}"#);
        assert!(decode_str(Developer, &over).is_err());
        // An astral character is two units.
        let astral = format!(
            r#"{{"session":1,"revision":1,"label":"{}","items":[]}}"#,
            "😀".repeat(257)
        );
        assert!(decode_str(Developer, &astral).is_err());
        let separators = vec![r#"{"separator":true}"#; 33].join(",");
        assert!(decode_str(Profile, &with_item(&separators)).is_err());
        assert!(decode_str(Developer, &with_item(&separators)).is_ok());
        assert!(decode(Developer, &vec![0x20; MAX_DESCRIPTION + 1]).is_err());
    }

    #[test]
    fn unpaired_surrogates_do_not_refuse_the_menu() {
        let mut text = utf16(r#"{"session":1,"revision":1,"label":"#);
        text.push(0x22);
        text.push(0xd800);
        text.extend(utf16(r#"","items":[]}"#));
        let menu = decode(Developer, &text).unwrap();
        assert_eq!(menu.label, vec![0xfffd]);
    }

    fn back_forward_item(extra: &str) -> String {
        format!(
            r#"{{"id":1,"key":"page-1","label":"Page","tooltip":"https://example.com/","enabled":true,"checked":false,"checkable":false{extra}}}"#
        )
    }

    #[test]
    fn back_forward_rows_carry_tooltips_and_decoded_icons() {
        let pixels = "00ff00ff".repeat(4);
        let item = back_forward_item(&format!(
            r#","image":{{"width":2,"height":2,"pixels":"{pixels}"}}"#
        ));
        let menu = decode_str(BackForward, &with_item(&item)).unwrap();
        let row = &menu.items[0];
        assert_eq!(row.tooltip, utf16("https://example.com/"));
        let image = row.image.as_ref().unwrap();
        assert_eq!((image.width, image.height), (2, 2));
        assert_eq!(image.pixels, [0x00, 0xff, 0x00, 0xff].repeat(4));
        let none = decode_str(
            BackForward,
            &with_item(&back_forward_item(r#","image":null"#)),
        )
        .unwrap();
        assert!(none.items[0].image.is_none());
        // A long page title is allowed here, unlike the command menus.
        let long = format!(
            r#"{{"id":1,"key":"page-1","label":"{}","tooltip":"","enabled":true,"checked":false,"checkable":false}}"#,
            "t".repeat(2048)
        );
        assert!(decode_str(BackForward, &with_item(&long)).is_ok());
    }

    #[test]
    fn back_forward_refuses_bad_tooltips_and_images() {
        for extra in [
            r#","image":{"width":0,"height":1,"pixels":""}"#,
            r#","image":{"width":33,"height":1,"pixels":""}"#,
            r#","image":{"width":1.5,"height":1,"pixels":"00000000"}"#,
            r#","image":{"width":1,"height":1,"pixels":"0000000"}"#,
            r#","image":{"width":1,"height":1,"pixels":"0000000G"}"#,
            r#","image":{"width":1,"height":1,"pixels":"0000000A"}"#,
            r#","image":{"width":1,"height":1}"#,
            r#","image":"icon.png""#,
        ] {
            assert!(
                decode_str(BackForward, &with_item(&back_forward_item(extra))).is_err(),
                "{extra}"
            );
        }
        let no_tooltip = r#"{"id":1,"key":"page-1","label":"Page","enabled":true,"checked":false,"checkable":false}"#;
        assert!(decode_str(BackForward, &with_item(no_tooltip)).is_err());
        let long_tooltip = back_forward_item("").replace("https://example.com/", &"u".repeat(513));
        assert!(decode_str(BackForward, &with_item(&long_tooltip)).is_err());
    }

    #[test]
    fn back_forward_icons_share_one_pixel_budget() {
        // 32x32 = 1,024 pixels each: eight fit the 8,192 budget, nine do not.
        let pixels = "00000000".repeat(1024);
        let item = |id: u32| {
            format!(
                r#"{{"id":{id},"key":"page-{id}","label":"Page","tooltip":"","enabled":true,"checked":false,"checkable":false,"image":{{"width":32,"height":32,"pixels":"{pixels}"}}}}"#
            )
        };
        let rows = |count: u32| (1..=count).map(item).collect::<Vec<_>>().join(",");
        // The description bound would refuse nine images first, so check the
        // budget through the image reader directly.
        let mut total = 0;
        for id in 1..=8 {
            let value: Value = serde_json::from_str(&item(id)).unwrap();
            assert!(image(value.as_object().unwrap(), &mut total)
                .unwrap()
                .is_some());
        }
        let value: Value = serde_json::from_str(&item(9)).unwrap();
        assert!(image(value.as_object().unwrap(), &mut total).is_err());
        assert!(rows(2).len() < MAX_DESCRIPTION);
        assert!(decode_str(BackForward, &with_item(&rows(2))).is_ok());
    }

    #[test]
    fn history_rows_have_no_keys_and_may_be_unlabelled() {
        let menu = decode_str(
            History,
            r#"{"enabled":true,"session":2,"revision":5,"items":[
                {"id":3,"label":"","enabled":true,"navigable":true},
                {"separator":true},
                {"id":4,"label":"Recently closed","enabled":false}]}"#,
        )
        .unwrap();
        assert!(menu.label.is_empty());
        assert_eq!(menu.items.len(), 3);
        assert!(menu.items[0].navigable && menu.items[0].key.is_empty());
        assert!(!menu.items[2].navigable);
        assert_eq!(menu.actions, vec![3]);
        let long = format!(
            r#"{{"id":1,"label":"{}","enabled":true}}"#,
            "h".repeat(4096)
        );
        assert!(decode_str(History, &with_item(&long)).is_ok());
        for bad in [
            format!(
                r#"{{"id":1,"label":"{}","enabled":true}}"#,
                "h".repeat(4097)
            ),
            r#"{"id":1,"enabled":true}"#.to_string(),
            r#"{"id":1,"label":"x"}"#.to_string(),
            r#"{"id":1,"label":"x","enabled":true,"navigable":1}"#.to_string(),
            r#"{"id":0,"label":"x","enabled":true}"#.to_string(),
        ] {
            assert!(decode_str(History, &with_item(&bad)).is_err(), "{bad}");
        }
    }

    fn tab_groups(groups: &str, more: &str) -> String {
        format!(
            r#"{{"enabled":true,"session":1,"revision":1,"label":"Tab groups","emptyTitle":"","emptyDescription":"",
            "create":{{"id":1,"key":"create","label":"Create group","enabled":true}},"items":[{groups}]{more}}}"#
        )
    }

    fn group(id: u32, context: &str) -> String {
        format!(
            r#"{{"id":{id},"key":"group-{id}","label":"Group {id}","enabled":true,"context":[{context}]}}"#
        )
    }

    #[test]
    fn tab_groups_flatten_in_presentation_order() {
        let context = r#"{"id":11,"key":"open-11","label":"Open","enabled":true},{"id":12,"key":"delete-11","label":"Delete","enabled":false}"#;
        let text = tab_groups(
            &[group(10, context), group(20, "")].join(","),
            r#","more":{"id":99,"key":"more","label":"More","enabled":true}"#,
        );
        let menu = decode_str(TabGroups, &text).unwrap();
        use ShellCommandMenuRole::*;
        let shape: Vec<_> = menu.items.iter().map(|item| (item.role, item.id)).collect();
        assert_eq!(
            shape,
            vec![
                (Create, 1),
                (Group, 10),
                (Context, 11),
                (Context, 12),
                (Group, 20),
                (More, 99)
            ]
        );
        assert_eq!(menu.actions, vec![1, 10, 11, 20, 99]);
        assert_eq!(menu.label, utf16("Tab groups"));
        let empty = decode_str(TabGroups, &tab_groups("", "")).unwrap();
        assert_eq!(empty.items.len(), 1);
    }

    #[test]
    fn tab_groups_refuse_malformed_structure() {
        let good_group = group(10, "");
        for text in [
            // Missing create, empty-state strings, or a group's context list.
            tab_groups(&good_group, "").replace(
                r#""create":{"id":1,"key":"create","label":"Create group","enabled":true},"#,
                "",
            ),
            tab_groups(&good_group, "").replace(r#""emptyTitle":"","#, ""),
            tab_groups(
                r#"{"id":10,"key":"group-10","label":"Group","enabled":true}"#,
                "",
            ),
            // More present but not a command.
            tab_groups(&good_group, r#","more":null"#),
            // Keys and IDs are unique across create, groups and context.
            tab_groups(&group(1, ""), ""),
            tab_groups(
                &group(
                    10,
                    r#"{"id":11,"key":"create","label":"Open","enabled":true}"#,
                ),
                "",
            ),
            // Five context commands.
            tab_groups(
                &group(
                    10,
                    &(11..=15)
                        .map(|id| {
                            format!(r#"{{"id":{id},"key":"c-{id}","label":"C","enabled":true}}"#)
                        })
                        .collect::<Vec<_>>()
                        .join(","),
                ),
                "",
            ),
            // 41 groups.
            tab_groups(
                &(10..51)
                    .map(|id| group(id, ""))
                    .collect::<Vec<_>>()
                    .join(","),
                "",
            ),
        ] {
            assert!(decode_str(TabGroups, &text).is_err(), "{text}");
        }
    }
}
