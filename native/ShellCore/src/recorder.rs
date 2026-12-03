/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

//! Always-on event recorder: the last [`CAPACITY`] native shell events, kept in
//! memory and written out only for a bug capture, a crash or a hang.
//!
//! This is the crate's one process-global and its one module that any thread
//! may call, because the moments it exists for (a hung UI thread, an unhandled
//! exception) are exactly when the owning thread cannot be asked. It stays
//! within the crate's no-locks rule: every slot field is an atomic, a writer
//! claims a slot with one `fetch_add`, and a reader keeps a slot only when its
//! sequence stamp is unchanged across the read. A reader racing a writer may
//! drop that one event; it never blocks or sees a torn one.
//!
//! Events are fixed labels plus two numbers. Nothing here may carry page text,
//! URLs or titles: private windows share the recorder, and a capture is meant
//! to be read and attached without review.

use crate::ffi::ShellStatus;
use std::fmt::Write as _;
use std::panic::{catch_unwind, AssertUnwindSafe};
use std::sync::atomic::{fence, AtomicU32, AtomicU64, Ordering};
use std::time::{SystemTime, UNIX_EPOCH};

pub const CAPACITY: usize = 4096;
/// Bytes of label kept per event; longer labels are truncated.
pub const LABEL_BYTES: usize = 24;

struct Slot {
    /// Zero while empty or being written, otherwise the event's sequence + 1.
    stamp: AtomicU64,
    ms: AtomicU64,
    thread: AtomicU32,
    a: AtomicU64,
    b: AtomicU64,
    label: [AtomicU64; LABEL_BYTES / 8],
}

#[allow(clippy::declare_interior_mutable_const)]
const EMPTY: Slot = Slot {
    stamp: AtomicU64::new(0),
    ms: AtomicU64::new(0),
    thread: AtomicU32::new(0),
    a: AtomicU64::new(0),
    b: AtomicU64::new(0),
    label: [AtomicU64::new(0), AtomicU64::new(0), AtomicU64::new(0)],
};

struct Ring {
    next: AtomicU64,
    slots: [Slot; CAPACITY],
}

static RING: Ring = Ring {
    next: AtomicU64::new(0),
    slots: [EMPTY; CAPACITY],
};

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Event {
    pub sequence: u64,
    pub ms: u64,
    pub thread: u32,
    pub label: String,
    pub a: u64,
    pub b: u64,
}

fn now_ms() -> u64 {
    SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map(|d| d.as_millis() as u64)
        .unwrap_or(0)
}

fn label_byte(byte: u8) -> u8 {
    if byte.is_ascii_alphanumeric() || matches!(byte, b'-' | b'_' | b'.' | b':' | b'/') {
        byte
    } else {
        b'?'
    }
}

/// Records one event. Never blocks, never allocates.
pub fn note(label: &[u8], thread: u32, a: u64, b: u64) {
    let sequence = RING.next.fetch_add(1, Ordering::Relaxed);
    let slot = &RING.slots[(sequence % CAPACITY as u64) as usize];
    slot.stamp.store(0, Ordering::Relaxed);
    fence(Ordering::Release);
    let mut packed = [0u8; LABEL_BYTES];
    for (target, &byte) in packed.iter_mut().zip(label.iter()) {
        *target = label_byte(byte);
    }
    for (word, chunk) in slot.label.iter().zip(packed.chunks_exact(8)) {
        word.store(
            u64::from_le_bytes(chunk.try_into().unwrap_or([0; 8])),
            Ordering::Relaxed,
        );
    }
    slot.ms.store(now_ms(), Ordering::Relaxed);
    slot.thread.store(thread, Ordering::Relaxed);
    slot.a.store(a, Ordering::Relaxed);
    slot.b.store(b, Ordering::Relaxed);
    slot.stamp.store(sequence + 1, Ordering::Release);
}

/// Total events ever recorded, including those since overwritten.
pub fn recorded() -> u64 {
    RING.next.load(Ordering::Relaxed)
}

/// The retained events, oldest first.
pub fn snapshot() -> Vec<Event> {
    let mut events = Vec::with_capacity(CAPACITY);
    for slot in RING.slots.iter() {
        let before = slot.stamp.load(Ordering::Acquire);
        if before == 0 {
            continue;
        }
        let mut packed = [0u8; LABEL_BYTES];
        for (chunk, word) in packed.chunks_exact_mut(8).zip(slot.label.iter()) {
            chunk.copy_from_slice(&word.load(Ordering::Relaxed).to_le_bytes());
        }
        let event = Event {
            sequence: before - 1,
            ms: slot.ms.load(Ordering::Relaxed),
            thread: slot.thread.load(Ordering::Relaxed),
            label: packed
                .iter()
                .take_while(|&&byte| byte != 0)
                .map(|&byte| byte as char)
                .collect(),
            a: slot.a.load(Ordering::Relaxed),
            b: slot.b.load(Ordering::Relaxed),
        };
        fence(Ordering::Acquire);
        if slot.stamp.load(Ordering::Relaxed) == before {
            events.push(event);
        }
    }
    events.sort_by_key(|event| event.sequence);
    events
}

/// The retained events as JSON lines, preceded by one header line.
pub fn render(reason: &str) -> String {
    let events = snapshot();
    let mut text = String::with_capacity(64 + events.len() * 96);
    let reason: String = reason.bytes().map(|b| label_byte(b) as char).collect();
    let _ = writeln!(
        text,
        "{{\"recorder\":1,\"reason\":\"{reason}\",\"ms\":{},\"recorded\":{},\"retained\":{},\"capacity\":{CAPACITY}}}",
        now_ms(),
        recorded(),
        events.len()
    );
    for event in events {
        let _ = writeln!(
            text,
            "{{\"seq\":{},\"ms\":{},\"thread\":{},\"event\":\"{}\",\"a\":{},\"b\":{}}}",
            event.sequence, event.ms, event.thread, event.label, event.a, event.b
        );
    }
    text
}

fn guard_status(body: impl FnOnce() -> ShellStatus) -> ShellStatus {
    catch_unwind(AssertUnwindSafe(body)).unwrap_or(ShellStatus::Panic)
}

/// Records one event from any thread. `label` is ASCII, at most
/// [`LABEL_BYTES`] of it is kept, and anything outside `[A-Za-z0-9-_.:/]`
/// becomes `?`. A null label records an empty one.
#[no_mangle]
pub unsafe extern "C" fn shell_recorder_note(
    label: *const u8,
    length: usize,
    thread: u32,
    a: u64,
    b: u64,
) {
    let label = if label.is_null() {
        &[][..]
    } else {
        std::slice::from_raw_parts(label, length.min(LABEL_BYTES))
    };
    note(label, thread, a, b);
}

/// Total events recorded in this process, including overwritten ones.
#[no_mangle]
pub extern "C" fn shell_recorder_recorded() -> u64 {
    recorded()
}

/// Writes the retained events as JSON lines to `path` (UTF-16, not
/// terminated), replacing any file there. `reason` is an ASCII label for the
/// header line. Allocates, so a crash handler calls it only after its dump.
#[no_mangle]
pub unsafe extern "C" fn shell_recorder_write(
    path: *const u16,
    path_length: usize,
    reason: *const u8,
    reason_length: usize,
) -> ShellStatus {
    guard_status(|| {
        if path.is_null() || path_length == 0 || path_length > 32767 || reason_length > 64 {
            return ShellStatus::InvalidArgument;
        }
        let wide = std::slice::from_raw_parts(path, path_length);
        if wide.contains(&0) {
            return ShellStatus::InvalidArgument;
        }
        let reason = if reason.is_null() {
            String::new()
        } else {
            String::from_utf8_lossy(std::slice::from_raw_parts(reason, reason_length)).into_owned()
        };
        #[cfg(windows)]
        let target = {
            use std::os::windows::ffi::OsStringExt;
            std::path::PathBuf::from(std::ffi::OsString::from_wide(wide))
        };
        #[cfg(not(windows))]
        let target = match String::from_utf16(wide) {
            Ok(text) => std::path::PathBuf::from(text),
            Err(_) => return ShellStatus::InvalidArgument,
        };
        match std::fs::write(target, render(&reason)) {
            Ok(()) => ShellStatus::Ok,
            Err(_) => ShellStatus::Closed,
        }
    })
}

#[cfg(test)]
pub(crate) fn reset_for_test() {
    for slot in RING.slots.iter() {
        slot.stamp.store(0, Ordering::Relaxed);
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::sync::Mutex;

    // The ring is process-global; tests that inspect it take turns.
    pub(crate) static SERIAL: Mutex<()> = Mutex::new(());

    fn ours(marker: u64) -> Vec<Event> {
        snapshot().into_iter().filter(|e| e.b == marker).collect()
    }

    #[test]
    fn keeps_order_labels_and_numbers() {
        let _guard = SERIAL.lock().unwrap();
        note(b"focus-in", 7, 1, 0xA1);
        note(b"chrome-press", 7, 2, 0xA1);
        let events = ours(0xA1);
        assert_eq!(events.len(), 2);
        assert_eq!(events[0].label, "focus-in");
        assert_eq!(events[1].label, "chrome-press");
        assert!(events[0].sequence < events[1].sequence);
        assert_eq!((events[1].thread, events[1].a), (7, 2));
    }

    #[test]
    fn sanitizes_and_truncates_labels() {
        let _guard = SERIAL.lock().unwrap();
        note(b"has space\"quote", 1, 0, 0xB2);
        note(b"abcdefghijklmnopqrstuvwxyz0123", 1, 0, 0xB2);
        let events = ours(0xB2);
        assert_eq!(events[0].label, "has?space?quote");
        assert_eq!(events[1].label.len(), LABEL_BYTES);
        assert_eq!(events[1].label, "abcdefghijklmnopqrstuvwx");
    }

    #[test]
    fn keeps_only_the_newest_capacity_events() {
        let _guard = SERIAL.lock().unwrap();
        reset_for_test();
        for i in 0..(CAPACITY as u64 + 10) {
            note(b"tick", 0, i, 0xC3);
        }
        let events = ours(0xC3);
        assert_eq!(events.len(), CAPACITY);
        assert_eq!(events[0].a, 10);
        assert_eq!(events.last().unwrap().a, CAPACITY as u64 + 9);
    }

    #[test]
    fn concurrent_writers_never_produce_torn_events() {
        let _guard = SERIAL.lock().unwrap();
        reset_for_test();
        let writers: Vec<_> = (0..4u64)
            .map(|t| {
                std::thread::spawn(move || {
                    for i in 0..5000u64 {
                        note(b"race", t as u32, i, 0xD000 + t);
                    }
                })
            })
            .collect();
        for _ in 0..20 {
            for event in snapshot() {
                if event.label == "race" {
                    assert_eq!(event.b, 0xD000 + event.thread as u64);
                }
            }
        }
        for writer in writers {
            writer.join().unwrap();
        }
        let events: Vec<_> = snapshot()
            .into_iter()
            .filter(|e| e.label == "race")
            .collect();
        assert_eq!(events.len(), CAPACITY);
    }

    #[test]
    fn renders_parseable_json_lines() {
        let _guard = SERIAL.lock().unwrap();
        note(b"render-check", 3, 4, 0xE4);
        let text = render("bug capture");
        let mut lines = text.lines();
        let header: serde_json::Value = serde_json::from_str(lines.next().unwrap()).unwrap();
        assert_eq!(header["reason"], "bug?capture");
        assert_eq!(header["capacity"], CAPACITY as u64);
        let found = lines
            .map(|line| serde_json::from_str::<serde_json::Value>(line).unwrap())
            .any(|value| value["event"] == "render-check" && value["b"] == 0xE4);
        assert!(found);
    }
    #[test]
    fn ffi_writes_the_ring_and_refuses_bad_paths() {
        let _guard = SERIAL.lock().unwrap();
        let label = b"ffi-note";
        unsafe { shell_recorder_note(label.as_ptr(), label.len(), 9, 1, 0xF5) };
        unsafe { shell_recorder_note(std::ptr::null(), 4, 9, 2, 0xF5) };
        let events = ours(0xF5);
        assert_eq!(events[0].label, "ffi-note");
        assert_eq!(events[1].label, "");
        let path = std::env::temp_dir().join(format!("fenn-recorder-{}.jsonl", std::process::id()));
        let wide: Vec<u16> = path.to_string_lossy().encode_utf16().collect();
        let reason = b"test";
        let status = unsafe {
            shell_recorder_write(wide.as_ptr(), wide.len(), reason.as_ptr(), reason.len())
        };
        assert_eq!(status, ShellStatus::Ok);
        let text = std::fs::read_to_string(&path).unwrap();
        std::fs::remove_file(&path).unwrap();
        assert!(text.starts_with("{\"recorder\":1,\"reason\":\"test\""));
        assert!(text.contains("\"event\":\"ffi-note\""));
        let embedded = [b'a' as u16, 0, b'b' as u16];
        assert_eq!(
            unsafe { shell_recorder_write(embedded.as_ptr(), 3, std::ptr::null(), 0) },
            ShellStatus::InvalidArgument
        );
        assert_eq!(
            unsafe { shell_recorder_write(std::ptr::null(), 0, std::ptr::null(), 0) },
            ShellStatus::InvalidArgument
        );
    }
}
