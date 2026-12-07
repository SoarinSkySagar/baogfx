//! Raw FFI bindings to the baogfx C API (`include/baogfx.h`).
//!
//! Every item mirrors the C declaration one-to-one; names, constants, struct
//! layouts and pointer types are kept as they are in C. Prefer the safe
//! wrappers at the crate root; reach for this module when you need something
//! the wrappers do not cover, or when passing baogfx objects to other C code.
//!
//! All pointers are raw and unchecked. The functions that take a
//! `*mut bg_display_t` expect one created by [`bg_display_create`], and the
//! whole library is single-instance (one SPIM2 and one IFRAM).

#![allow(non_camel_case_types, non_snake_case, non_upper_case_globals)]

use core::ffi::{c_char, c_int};

// =============================================================================
// Constants and small types (include/baogfx.h, "Pins" / "Panels")
// =============================================================================

pub const BG_PORT_B: u8 = 0;
pub const BG_PORT_C: u8 = 1;

/// A GPIO pin: port B or C, pin number 0..15.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct bg_pin_t {
    pub port: u8,
    pub pin: u8,
}

/// No pin (the C macro `BG_NO_PIN`).
pub const BG_NO_PIN: bg_pin_t = bg_pin_t {
    port: 0xFF,
    pin: 0xFF,
};

/// `BG_PB(n)`: a pin on port B.
#[inline]
pub const fn bg_pb(pin: u8) -> bg_pin_t {
    bg_pin_t {
        port: BG_PORT_B,
        pin,
    }
}

/// `BG_PC(n)`: a pin on port C.
#[inline]
pub const fn bg_pc(pin: u8) -> bg_pin_t {
    bg_pin_t {
        port: BG_PORT_C,
        pin,
    }
}

// What the panel takes on the wire.
pub const BG_RGB565: c_int = 0;
pub const BG_RGB444: c_int = 1;
pub const BG_RGB666: c_int = 2;
pub const BG_MONO: c_int = 3;

// How the panel is connected.
pub const BG_BUS_SPI: c_int = 1;
pub const BG_BUS_I2C: c_int = 2;

// Ready-made RGB565 colours (the C macros).
pub const BG_BLACK: u16 = 0x0000;
pub const BG_WHITE: u16 = 0xFFFF;
pub const BG_RED: u16 = 0xF800;
pub const BG_GREEN: u16 = 0x07E0;
pub const BG_BLUE: u16 = 0x001F;
pub const BG_YELLOW: u16 = 0xFFE0;
pub const BG_CYAN: u16 = 0x07FF;
pub const BG_MAGENTA: u16 = 0xF81F;
pub const BG_GRAY: u16 = 0x8410;
/// Text background: leave the pixels alone.
pub const BG_TRANSPARENT: u32 = 0xFFFF_FFFF;

// Rotation, clockwise.
pub const BG_ROTATE_0: c_int = 0;
pub const BG_ROTATE_90: c_int = 1;
pub const BG_ROTATE_180: c_int = 2;
pub const BG_ROTATE_270: c_int = 3;

/// "Use the panel's own default" for `invert`, `bgr` and `color_format`.
pub const BG_PANEL_DEFAULT: c_int = -1;

/// A controller driver. Opaque: only the C library sees its contents.
#[repr(C)]
pub struct bg_controller {
    _private: [u8; 0],
}

/// A physical display module: controller + geometry (C `bg_panel_t`).
#[repr(C)]
#[derive(Debug)]
pub struct bg_panel_t {
    pub name: *const c_char,
    pub controller: *const bg_controller,
    pub width: u16,
    pub height: u16,
    pub ram_width: u16,
    pub ram_height: u16,
    pub offset_x: u16,
    pub offset_y: u16,
    pub invert: u8,
    pub bgr: u8,
    pub format: u8,
    pub variant: u8,
}

// =============================================================================
// Configuration (C `bg_config_t`)
// =============================================================================

#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct bg_config_t {
    pub panel: *const bg_panel_t,

    // wiring
    pub dc: bg_pin_t,
    pub reset: bg_pin_t,
    pub backlight: bg_pin_t,
    pub te: bg_pin_t,

    // bus
    pub bus: c_int,
    pub spi_hz: u32,
    pub use_dma: c_int,
    pub sda: bg_pin_t,
    pub scl: bg_pin_t,
    pub i2c_addr: u8,
    pub i2c_hz: u32,

    // framebuffer
    pub framebuffer: *mut u16,
    pub framebuffer_bytes: u32,

    // picture
    pub rotation: c_int,
    pub mirror_x: c_int,
    pub mirror_y: c_int,
    pub invert: c_int,
    pub bgr: c_int,
    pub color_format: c_int,
    pub refresh_hz: c_int,
    pub contrast: c_int,

    // timing
    pub fps_limit: c_int,
    pub tear_sync: c_int,

    // power
    pub backlight_on: c_int,
    pub dim_after_ms: u32,
}

// =============================================================================
// Display instance
// =============================================================================

/// The display instance. Opaque: use the pointer returned by
/// [`bg_display_create`].
#[repr(C)]
pub struct bg_display {
    _private: [u8; 0],
}

pub type bg_display_t = bg_display;

/// What you actually got, plus live statistics (C `bg_info_t`).
#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct bg_info_t {
    pub panel: *const c_char,
    pub width: c_int,
    pub height: c_int,
    pub rotation: c_int,
    pub pixel_aspect_x: c_int,
    pub pixel_aspect_y: c_int,
    pub bus: c_int,
    pub format: c_int,
    pub spi_hz: u32,
    pub refresh_hz: c_int,
    pub dma: c_int,
    pub bytes_per_frame: u32,
    pub frames: u32,
    pub fps: c_int,
    pub last_send_ms: u32,
}

// =============================================================================
// Canvas
// =============================================================================

/// Pointer to row `y` of a canvas.
pub type bg_row_fn = unsafe extern "C" fn(c: *const bg_canvas_t, y: c_int) -> *mut u16;

/// What you draw on: the display's framebuffer or a RAM buffer (C `bg_canvas_t`).
#[repr(C)]
#[derive(Debug)]
pub struct bg_canvas_t {
    pub w: c_int,
    pub h: c_int,
    /// `None` only for a canvas that has not been initialised.
    pub row: Option<bg_row_fn>,
    /// RAM canvases: base pointer.
    pub pixels: *mut u16,
    /// RAM canvases: pixels per row.
    pub stride: c_int,
}

// =============================================================================
// The C API
// =============================================================================

unsafe extern "C" {
    // panel presets
    pub static bg_panel_st7789_240x280: bg_panel_t;
    pub static bg_panel_st7789_240x240: bg_panel_t;
    pub static bg_panel_st7789_240x320: bg_panel_t;
    pub static bg_panel_st7789_135x240: bg_panel_t;
    pub static bg_panel_st7789_170x320: bg_panel_t;
    pub static bg_panel_st7789_172x320: bg_panel_t;
    pub static bg_panel_st7735_128x160: bg_panel_t;
    pub static bg_panel_st7735_128x160_green: bg_panel_t;
    pub static bg_panel_st7735_80x160: bg_panel_t;
    pub static bg_panel_ili9341_240x320: bg_panel_t;
    pub static bg_panel_ili9488_320x480: bg_panel_t;
    pub static bg_panel_ssd1306_128x64: bg_panel_t;
    pub static bg_panel_ssd1306_128x32: bg_panel_t;
    pub static bg_panel_sh1106_128x64: bg_panel_t;
    pub static bg_panel_sh1107_128x128: bg_panel_t;

    // configuration and lifecycle
    pub fn bg_config_defaults(panel: *const bg_panel_t) -> bg_config_t;
    pub fn bg_display_create(cfg: *const bg_config_t) -> *mut bg_display_t;
    pub fn bg_display_destroy(d: *mut bg_display_t);
    pub fn bg_last_error() -> *const c_char;

    // information and presenting
    pub fn bg_display_info(d: *mut bg_display_t, out: *mut bg_info_t);
    pub fn bg_display_present(d: *mut bg_display_t);
    pub fn bg_display_present_async(d: *mut bg_display_t);
    pub fn bg_display_present_rect(d: *mut bg_display_t, x: c_int, y: c_int, w: c_int, h: c_int);
    pub fn bg_display_poll(d: *mut bg_display_t);
    pub fn bg_display_busy(d: *mut bg_display_t) -> c_int;
    pub fn bg_display_wait(d: *mut bg_display_t);

    // settings after creation
    pub fn bg_display_set_rotation(d: *mut bg_display_t, rotation: c_int) -> c_int;
    pub fn bg_display_set_backlight(d: *mut bg_display_t, on: c_int);
    pub fn bg_display_set_invert(d: *mut bg_display_t, on: c_int);
    pub fn bg_display_set_refresh(d: *mut bg_display_t, hz: c_int) -> c_int;
    pub fn bg_display_set_contrast(d: *mut bg_display_t, level: c_int) -> c_int;
    pub fn bg_display_set_fps_limit(d: *mut bg_display_t, fps: c_int);
    pub fn bg_display_sleep(d: *mut bg_display_t, asleep: c_int);
    pub fn bg_display_error(d: *mut bg_display_t) -> c_int;
    pub fn bg_display_clear_error(d: *mut bg_display_t);

    // canvases
    pub fn bg_display_canvas(d: *mut bg_display_t) -> *mut bg_canvas_t;
    pub fn bg_canvas_init(c: *mut bg_canvas_t, pixels: *mut u16, w: c_int, h: c_int);
    pub fn bg_canvas_row(c: *const bg_canvas_t, y: c_int) -> *mut u16;

    // drawing
    pub fn bg_clear(c: *mut bg_canvas_t, color: u16);
    pub fn bg_pixel(c: *mut bg_canvas_t, x: c_int, y: c_int, color: u16);
    pub fn bg_hline(c: *mut bg_canvas_t, x: c_int, y: c_int, w: c_int, color: u16);
    pub fn bg_vline(c: *mut bg_canvas_t, x: c_int, y: c_int, h: c_int, color: u16);
    pub fn bg_rect(c: *mut bg_canvas_t, x: c_int, y: c_int, w: c_int, h: c_int, color: u16);
    pub fn bg_fill_rect(c: *mut bg_canvas_t, x: c_int, y: c_int, w: c_int, h: c_int, color: u16);
    pub fn bg_line(c: *mut bg_canvas_t, x0: c_int, y0: c_int, x1: c_int, y1: c_int, color: u16);
    pub fn bg_circle(c: *mut bg_canvas_t, cx: c_int, cy: c_int, r: c_int, color: u16);
    pub fn bg_fill_circle(c: *mut bg_canvas_t, cx: c_int, cy: c_int, r: c_int, color: u16);

    // text
    pub fn bg_text(
        c: *mut bg_canvas_t,
        x: c_int,
        y: c_int,
        s: *const c_char,
        fg: u16,
        bg: u32,
        scale: c_int,
    ) -> c_int;
    pub fn bg_text_width(s: *const c_char, scale: c_int) -> c_int;

    // images
    pub fn bg_blit(
        c: *mut bg_canvas_t,
        x: c_int,
        y: c_int,
        w: c_int,
        h: c_int,
        src: *const u16,
        stride: c_int,
    );
    pub fn bg_blit_indexed(
        c: *mut bg_canvas_t,
        x: c_int,
        y: c_int,
        w: c_int,
        h: c_int,
        src: *const u8,
        stride: c_int,
        palette: *const u16,
    );
    pub fn bg_blit_scaled(
        c: *mut bg_canvas_t,
        x: c_int,
        y: c_int,
        dw: c_int,
        dh: c_int,
        src: *const u16,
        sw: c_int,
        sh: c_int,
        stride: c_int,
    );

    // console
    pub fn bg_console_clear(d: *mut bg_display_t, bg: u16);
    pub fn bg_console_color(d: *mut bg_display_t, fg: u16, bg: u16);
    pub fn bg_console_goto(d: *mut bg_display_t, col: c_int, row: c_int);
    pub fn bg_console_putc(d: *mut bg_display_t, ch: c_char);
    pub fn bg_console_print(d: *mut bg_display_t, s: *const c_char);
}
