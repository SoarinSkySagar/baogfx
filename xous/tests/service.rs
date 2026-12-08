//! Host tests of the display service: the real service logic, the real C core and the
//! real C glue (`backend_xous.c`), against the mock hardware layer. They check what the
//! panel would be sent, byte for byte. They do not exercise Xous messaging or the board.

use baogfx_xous::baogfx::{Config, Panel, Rotation};
use baogfx_xous::mock::{self, Event};
use baogfx_xous::protocol::{op, pack_size, unpack_size, NOT_SUPPORTED};
use baogfx_xous::service::{Reply, Service};
use std::sync::{Mutex, MutexGuard};

// There is one display and one mock log: run the tests one at a time.
static LOCK: Mutex<()> = Mutex::new(());

fn serial() -> MutexGuard<'static, ()> {
    LOCK.lock().unwrap_or_else(|e| e.into_inner())
}

fn landscape() -> Config {
    Config::new(Panel::ST7789_240X280).rotation(Rotation::Deg90).spi_hz(25_000_000)
}

/// The argument bytes that followed the last single-byte command `cmd`.
fn args_of(cmd: u8) -> Option<Vec<u8>> {
    let events = mock::events();
    for i in (0..events.len().saturating_sub(1)).rev() {
        if let (Event::Spi { data: false, bytes: c }, Event::Spi { data: true, bytes: a }) =
            (&events[i], &events[i + 1])
        {
            if c.as_slice() == [cmd] {
                return Some(a.clone());
            }
        }
    }
    None
}

fn data_bytes_total() -> usize {
    mock::events()
        .iter()
        .map(|e| match e {
            Event::Spi { data: true, bytes } => bytes.len(),
            _ => 0,
        })
        .sum()
}

#[test]
fn creating_the_service_sets_up_the_display() {
    let _g = serial();
    mock::reset();
    let svc = Service::new(landscape()).expect("display");
    let info = svc.info();
    assert_eq!((info.width, info.height, info.rotation), (280, 240, 1));
    let events = mock::events();
    assert!(events.contains(&Event::SpiInit { hz: 25_000_000 }), "SPI master started at 25 MHz");
    assert!(events.contains(&Event::PinOut { port: 1, pin: 2 }), "DC (PC2) is an output");
    assert!(events.contains(&Event::PinWrite { port: 0, pin: 5, level: true }), "backlight on");
    assert_eq!(args_of(0x36), Some(vec![0x60]), "landscape orientation (MADCTL 0x60)");
}

#[test]
fn a_clients_frame_reaches_the_panel_pixel_for_pixel() {
    let _g = serial();
    mock::reset();
    let mut svc = Service::new(landscape()).expect("display");
    let (w, h) = (280usize, 240usize);
    let mut frame = vec![0u16; w * h];
    frame[0] = 0x1234;
    frame[10 + 5 * w] = 0x07E0;
    frame[w * h - 1] = 0xABCD;

    mock::reset();
    assert!(svc.present(&frame));

    assert_eq!(args_of(0x2A), Some(vec![0x00, 20, 0x01, 0x2B]), "columns 20..299");
    assert_eq!(args_of(0x2B), Some(vec![0x00, 0x00, 0x00, 239]), "rows 0..239");
    let sent = mock::last_frame_bytes();
    assert_eq!(sent.len(), w * h * 2, "a full frame");
    assert_eq!(&sent[0..2], &[0x12, 0x34], "first pixel, high byte first");
    let off = (10 + 5 * w) * 2;
    assert_eq!(&sent[off..off + 2], &[0x07, 0xE0], "a pixel in the middle");
    assert_eq!(&sent[sent.len() - 2..], &[0xAB, 0xCD], "last pixel");
    assert_eq!(&sent[2..4], &[0x00, 0x00], "untouched pixels stay black");
}

#[test]
fn a_frame_of_the_wrong_size_is_refused_and_counted() {
    let _g = serial();
    mock::reset();
    let mut svc = Service::new(landscape()).expect("display");
    mock::reset();
    assert!(!svc.present(&vec![0xFFFFu16; 100]));
    assert_eq!(svc.stats().refused_frames, 1);
    assert_eq!(data_bytes_total(), 0, "nothing was sent to the panel");
    assert!(!svc.present(&[]), "an empty frame is refused too");
    assert_eq!(svc.stats().refused_frames, 2);
}

#[test]
fn rotating_changes_the_size_and_the_next_frame_uses_it() {
    let _g = serial();
    mock::reset();
    let mut svc = Service::new(landscape()).expect("display");
    let reply = svc.handle_scalar(op::SET_ROTATION, [0, 0, 0, 0]);
    assert_eq!(reply, Reply::Two(1, pack_size(240, 280)));
    assert_eq!(svc.info().rotation, 0);
    assert_eq!(unpack_size(pack_size(240, 280)), (240, 280));

    mock::reset();
    assert!(svc.present(&vec![0x0000u16; 240 * 280]));
    assert_eq!(mock::last_frame_bytes().len(), 240 * 280 * 2);
    assert_eq!(args_of(0x2A), Some(vec![0x00, 0x00, 0x00, 239]), "portrait columns 0..239");
    assert_eq!(args_of(0x2B), Some(vec![0x00, 20, 0x01, 0x2B]), "portrait rows 20..299");
    assert!(!svc.present(&vec![0u16; 280 * 240 - 1]), "a frame of the old size no longer fits");
}

#[test]
fn a_bad_rotation_is_refused_and_changes_nothing() {
    let _g = serial();
    mock::reset();
    let mut svc = Service::new(landscape()).expect("display");
    let reply = svc.handle_scalar(op::SET_ROTATION, [9, 0, 0, 0]);
    assert_eq!(reply, Reply::Two(0, pack_size(280, 240)));
    assert_eq!(svc.info().rotation, 1);
}

#[test]
fn settings_reach_the_hardware_layer() {
    let _g = serial();
    mock::reset();
    let mut svc = Service::new(landscape()).expect("display");
    mock::reset();
    assert_eq!(svc.handle_scalar(op::SET_BACKLIGHT, [0, 0, 0, 0]), Reply::None);
    assert!(mock::events().contains(&Event::PinWrite { port: 0, pin: 5, level: false }), "backlight off");
    svc.handle_scalar(op::SET_INVERT, [0, 0, 0, 0]);
    assert!(mock::events().contains(&Event::Spi { data: false, bytes: vec![0x20] }), "INVOFF");
    svc.handle_scalar(op::SLEEP, [1, 0, 0, 0]);
    assert!(mock::events().contains(&Event::Spi { data: false, bytes: vec![0x10] }), "SLPIN");
    assert_eq!(svc.handle_scalar(op::SET_CONTRAST, [10, 0, 0, 0]), Reply::One(NOT_SUPPORTED), "TFTs have no contrast");
}

#[test]
fn stats_count_frames_and_show_driver_errors() {
    let _g = serial();
    mock::reset();
    let mut svc = Service::new(landscape()).expect("display");
    let frame = vec![0u16; 280 * 240];
    for _ in 0..3 {
        assert!(svc.present(&frame));
    }
    let s = svc.stats();
    assert!(s.frames >= 3, "presents are counted ({})", s.frames);
    assert_eq!(s.error_bits, 0);
    mock::fail_spi(true);
    svc.present(&frame);
    assert_ne!(svc.stats().error_bits & 2, 0, "a failed SPI write shows in the error bits");
    match svc.handle_scalar(op::STATS, [0; 4]) {
        Reply::Five(v) => assert_eq!(v[3], svc.stats().error_bits as usize),
        other => panic!("STATS answered {other:?}"),
    }
}

#[test]
fn shutdown_stops_the_service_and_unknown_messages_are_ignored() {
    let _g = serial();
    mock::reset();
    let mut svc = Service::new(landscape()).expect("display");
    assert_eq!(svc.handle_scalar(9999, [0; 4]), Reply::None);
    assert!(!svc.stopped());
    assert_eq!(svc.handle_scalar(op::SHUTDOWN, [0; 4]), Reply::One(0));
    assert!(svc.stopped());
}

#[test]
fn only_one_service_can_own_the_display() {
    let _g = serial();
    mock::reset();
    let svc = Service::new(landscape()).expect("display");
    let second = Service::new(landscape());
    assert!(second.is_err(), "a second display is refused: there is one SPI master");
    drop(svc);
    assert!(Service::new(landscape()).is_ok(), "and works again once the first is dropped");
}

#[test]
fn a_mono_oled_works_through_the_same_service() {
    let _g = serial();
    mock::reset();
    let mut svc = Service::new(Config::new(Panel::SSD1306_128X64)).expect("display");
    let info = svc.info();
    assert_eq!((info.width, info.height), (128, 64));
    let mut frame = vec![0u16; 128 * 64];
    frame[0] = 0xFFFF; // one lit pixel at the top left
    mock::reset();
    assert!(svc.present(&frame));
    assert_eq!(data_bytes_total(), 1024, "an SSD1306 frame is 1024 bytes");
    let events = mock::events();
    let page0 = events
        .iter()
        .find_map(|e| match e {
            Event::Spi { data: true, bytes } if bytes.len() == 1024 => Some(bytes.clone()),
            _ => None,
        })
        .expect("the frame");
    assert_eq!(page0[0], 0x01, "the lit pixel is bit 0 of column 0");
}
