/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

//! Framework-independent shell logic for the native Firefox/WinUI shell.
//!
//! This crate owns the parts of the shell that are neither WinUI objects nor
//! browser semantics: bounded request queues, drain scheduling, request and
//! endpoint identity, explicit operation outcomes, and an incremental tab
//! presentation model with producer-side dirty tracking.
//!
//! Deliberate non-goals, so this stays reviewable and testable:
//!
//! * No live controls, no borrowed Firefox objects, no browser policy. The
//!   model holds ordinary owned data and opaque identities only.
//! * No threads, no async runtime, no locks. Every core instance is owned by
//!   one thread (the browser's owning STA, which is also Gecko's main thread);
//!   [`ShellCore::owner`] enforces that at the FFI boundary.
//! * No allocation-sharing assumptions. Every buffer this crate hands out has
//!   a matching release function in this crate.
//!
//! Strings cross the boundary as UTF-16 (`u16`) because both sides already
//! speak UTF-16 (`winrt::hstring`, `nsAString`), so nothing is transcoded.

// Rust uses the workspace dependencies. cbindgen reads the source-only modules
// below in the original header order. The cfg_attr disables them in Rust
// without passing a conditional declaration to cbindgen.
pub use presentation_core::{menu, motion, publication, settle};
pub use shell_transport::{frame, link, pipe, reconnect};

pub mod address;
pub mod address_interaction;
pub mod address_publication;
pub mod address_sections;
pub mod all_tabs;
pub mod chrome_layout;
pub mod color;
pub mod command_menu;
pub mod divergence;
pub mod foreign_drag;
#[cfg_attr(all(), cfg(any()))]
#[path = "../shell-transport/src/frame.rs"]
pub mod frame;
pub mod group_drag;
pub mod group_drop;
pub mod group_glow;
pub mod group_hover;
pub mod group_motion;
pub mod group_surface;
pub mod intent;
pub mod layout_work;
#[cfg_attr(all(), cfg(any()))]
#[path = "../shell-transport/src/link.rs"]
pub mod link;
pub mod link_ffi;
#[cfg_attr(all(), cfg(any()))]
#[path = "../presentation-core/src/menu.rs"]
pub mod menu;
pub mod model;
#[cfg_attr(all(), cfg(any()))]
#[path = "../presentation-core/src/motion.rs"]
pub mod motion;
pub mod page_input;
pub mod pending;
#[cfg_attr(all(), cfg(any()))]
#[path = "../shell-transport/src/pipe.rs"]
pub mod pipe;
pub mod pipe_ffi;
pub mod preview_publication;
#[cfg_attr(all(), cfg(any()))]
#[path = "../presentation-core/src/publication.rs"]
pub mod publication;
pub mod queue;
#[cfg_attr(all(), cfg(any()))]
#[path = "../shell-transport/src/reconnect.rs"]
pub mod reconnect;
pub mod recorder;
pub mod recovery;
pub mod recovery_identity;
pub mod recovery_windows;
#[cfg_attr(all(), cfg(any()))]
#[path = "../presentation-core/src/settle.rs"]
pub mod settle;
pub mod startup;
pub mod startup_handoff;
pub mod startup_rows;
pub mod strip;
pub mod surface_menu;
pub mod tab_drag;
pub mod toolbar;
pub mod toolbar_publication;
pub mod window_host;

#[cfg(not(test))]
pub mod ffi;
#[cfg(test)]
pub mod ffi;

/// Version of the C boundary in `bridge/v2/shell_core.h`. Bumped whenever the
/// layout or meaning of anything in [`ffi`] changes; the native host refuses to
/// use a core whose version it was not compiled against.
pub const SHELL_CORE_ABI_VERSION: u32 = 107;
