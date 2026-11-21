/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

//! Decoding of Firefox's command-menu publications (the Developer, Profile and
//! Overflow toolbar menus) into validated, typed models.
//!
//! Every value here is untrusted-shaped input: the whole menu is validated
//! before anything is returned, and a refusal rejects the publication that
//! carried it. The rules are the ones the WinUI presenter applied with
//! `Windows.Data.Json` before 2026-11-20, kept exactly: missing optional
//! members take their defaults, present members of the wrong type refuse,
//! and nothing past `session`/`revision` is read while the menu is closed.
//!
//! Opening identity, revision ordering and action admission stay in
//! [`crate::surface_menu`]; this module only says what the menu contains.

use serde_json::{Map, Value};
use std::collections::BTreeSet;

/// The menus that share this shape. The numeric values cross the C boundary.
#[repr(u32)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ShellCommandMenuKind {
    Developer = 1,
    Profile = 2,
    Overflow = 3,
}

impl ShellCommandMenuKind {
    pub fn from_u32(value: u32) -> Option<Self> {
        match value {
            1 => Some(Self::Developer),
            2 => Some(Self::Profile),
            3 => Some(Self::Overflow),
            _ => None,
        }
    }
    fn max_items(self) -> usize {
        match self {
            Self::Profile => 32,
            Self::Developer | Self::Overflow => 64,
        }
    }
    /// Profile rows are plain or checked; the others declare checkability.
    fn requires_checkable(self) -> bool {
        self != Self::Profile
    }
}

/// UTF-16 code units, the bound unit Firefox's sessions and the presenter use.
pub const MAX_DESCRIPTION: usize = 65536;
pub const MAX_LABEL: usize = 512;
pub const MAX_KEY: usize = 64;
/// Number.MAX_SAFE_INTEGER: identities are exact JavaScript integers.
const MAX_SAFE_INTEGER: f64 = 9007199254740991.0;

#[derive(Clone, Debug, Default, PartialEq)]
pub struct CommandMenuItem {
    pub separator: bool,
    pub id: u32,
    pub key: Vec<u16>,
    pub label: Vec<u16>,
    pub enabled: bool,
    pub checked: bool,
    pub checkable: bool,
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
    pub label: Vec<u16>,
    pub items: Vec<CommandMenuItem>,
    /// Enabled, non-separator item IDs in order: the actions this opening admits.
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
    menu.label = utf16(string(object, "label")?);
    if menu.label.len() > MAX_LABEL {
        return Err(());
    }
    let entries = object.get("items").and_then(Value::as_array).ok_or(())?;
    if entries.len() > kind.max_items() {
        return Err(());
    }
    let mut ids = BTreeSet::new();
    let mut keys = BTreeSet::new();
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
        let key = utf16(string(item, "key")?);
        let label = utf16(string(item, "label")?);
        if !ids.insert(id) || !valid_key(&key) || !keys.insert(key.clone()) {
            return Err(());
        }
        if label.is_empty() || label.len() > MAX_LABEL {
            return Err(());
        }
        let enabled = boolean(item, "enabled")?;
        let checked = boolean(item, "checked")?;
        let checkable = if kind.requires_checkable() {
            boolean(item, "checkable")?
        } else {
            false
        };
        if enabled {
            menu.actions.push(id);
        }
        menu.items.push(CommandMenuItem {
            separator: false,
            id,
            key,
            label,
            enabled,
            checked,
            checkable,
        });
    }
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
}
