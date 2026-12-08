//! A fake of the hardware layer, for tests on a PC.
//!
//! The C glue (`src/backend_xous.c` in the repository root) calls the `bgx_*`
//! functions. On Xous the real ones are in `backend`; everywhere else these
//! stand in and record every call, so a test can check exactly what would have
//! reached the pins and the SPI master.

use std::os::raw::c_int;
use std::sync::atomic::{AtomicBool, AtomicU32, Ordering};
use std::sync::Mutex;

#[derive(Clone, Debug, PartialEq, Eq)]
pub enum Event {
    PinOut { port: i32, pin: i32 },
    PinIn { port: i32, pin: i32 },
    PinWrite { port: i32, pin: i32, level: bool },
    SpiInit { hz: u32 },
    /// `data` false: command bytes (the DC line low). True: data bytes.
    Spi { data: bool, bytes: Vec<u8> },
}

static LOG: Mutex<Vec<Event>> = Mutex::new(Vec::new());
static NOW: AtomicU32 = AtomicU32::new(0);
static FAIL_SPI: AtomicBool = AtomicBool::new(false);

fn log(e: Event) {
    LOG.lock().unwrap().push(e);
}

/// Forget everything recorded so far.
pub fn reset() {
    LOG.lock().unwrap().clear();
    FAIL_SPI.store(false, Ordering::SeqCst);
}

/// Everything recorded since the last [`reset`] or [`take`].
pub fn events() -> Vec<Event> {
    LOG.lock().unwrap().clone()
}

/// Everything recorded, clearing the record.
pub fn take() -> Vec<Event> {
    std::mem::take(&mut *LOG.lock().unwrap())
}

/// Make the next SPI writes report failure.
pub fn fail_spi(on: bool) {
    FAIL_SPI.store(on, Ordering::SeqCst);
}

/// Data bytes sent after the last RAM-write command (0x2C), concatenated:
/// what the panel was sent as pixels for the most recent frame.
pub fn last_frame_bytes() -> Vec<u8> {
    let events = events();
    let start = events
        .iter()
        .rposition(|e| matches!(e, Event::Spi { data: false, bytes } if bytes.as_slice() == [0x2C]))
        .map(|i| i + 1)
        .unwrap_or(events.len());
    events[start..]
        .iter()
        .filter_map(|e| match e {
            Event::Spi { data: true, bytes } => Some(bytes.as_slice()),
            _ => None,
        })
        .flatten()
        .copied()
        .collect()
}

#[no_mangle]
pub extern "C" fn bgx_now_ms() -> u32 {
    NOW.fetch_add(1, Ordering::SeqCst)
}

#[no_mangle]
pub extern "C" fn bgx_sleep_ms(_ms: u32) {}

#[no_mangle]
pub extern "C" fn bgx_pin_output(port: c_int, pin: c_int) {
    log(Event::PinOut { port, pin });
}

#[no_mangle]
pub extern "C" fn bgx_pin_input(port: c_int, pin: c_int) {
    log(Event::PinIn { port, pin });
}

#[no_mangle]
pub extern "C" fn bgx_pin_write(port: c_int, pin: c_int, level: c_int) {
    log(Event::PinWrite { port, pin, level: level != 0 });
}

#[no_mangle]
pub extern "C" fn bgx_pin_read(_port: c_int, _pin: c_int) -> c_int {
    0
}

#[no_mangle]
pub extern "C" fn bgx_spi_init(hz: u32) -> c_int {
    log(Event::SpiInit { hz });
    0
}

/// # Safety
/// `bytes` must point to `n` readable bytes, as the C glue guarantees.
#[no_mangle]
pub unsafe extern "C" fn bgx_spi_write(
    data: c_int,
    bytes: *const u8,
    n: c_int,
    _dc_port: c_int,
    _dc_pin: c_int,
) -> c_int {
    let slice = std::slice::from_raw_parts(bytes, n.max(0) as usize);
    log(Event::Spi { data: data != 0, bytes: slice.to_vec() });
    if FAIL_SPI.load(Ordering::SeqCst) { 1 } else { 0 }
}
