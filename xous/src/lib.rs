//! baogfx on Xous: a display service for the Baochip-1x, and its client.
//!
//! Under Xous a program can't touch the display hardware directly, so one process
//! owns the panel and the others ask it to draw. This crate is both halves.
//!
//! * **Service** ([`server::run`]): owns the baogfx display, built from a normal
//!   [`baogfx::Config`], and answers requests. Needs the `server` feature, which
//!   brings in the Xous hardware layer.
//! * **Client** ([`client::Client`]): connects by name, gets a [`client::Frame`] to draw
//!   on with the ordinary baogfx canvas API, and presents it. The frame is lent to the
//!   service, which copies it to the panel.
//!
//! The service is a layer on top of baogfx, not a different driver: the canvas,
//! display and controller code are the same C core as on the bare-metal board. Only
//! the hardware access is replaced (`src/backend_xous.c` and [`backend`]).
//!
//! **Status:** compiles for the Xous target; the service logic is tested on a PC
//! against a mock bus. It has not been run on a board.

pub mod client;
pub mod protocol;
pub mod service;

// the server loop is Xous-only code; on Xous it needs the hardware layer behind the `server` feature
#[cfg(any(feature = "server", not(target_os = "xous")))]
pub mod server;

#[cfg(all(target_os = "xous", feature = "server"))]
mod backend;

/// A recording stand-in for the hardware layer, used by the tests on a PC.
#[cfg(not(target_os = "xous"))]
pub mod mock;

pub use baogfx;
