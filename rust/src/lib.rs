//! Rust bindings for **baogfx**, the display driver and graphics library for
//! the Baochip-1x (Dabao) board.
//!
//! The crate wraps the C library in `include/baogfx.h`; [`sys`] has the raw FFI
//! declarations and this module has safe-ish, more idiomatic wrappers. It is
//! `no_std` and allocation-free.
//!
//! ```no_run
//! use baogfx::{Color, Config, Display, Panel, Rotation, TextBg};
//!
//! let cfg = Config::new(Panel::ST7789_240X280)
//!     .rotation(Rotation::Deg90)
//!     .spi_hz(25_000_000)
//!     .fps_limit(30);
//!
//! let mut lcd = Display::create(&cfg).unwrap();
//! {
//!     let mut c = lcd.canvas();
//!     c.clear(Color::BLACK);
//!     c.fill_circle(140, 120, 30, Color::RED);
//!     c.text(100, 20, "hello", Color::WHITE, TextBg::Transparent, 2);
//! }
//! lcd.present(); // or present_async() and poll() while you compute
//! ```
//!
//! The display is a single hardware instance: [`Display::create`] fails while
//! another `Display` is alive, and dropping it turns the panel off. Drawing
//! through a [`Canvas`] borrows the display, so the borrow checker also stops
//! you from presenting (or creating a second canvas) while you draw.
//!
//! # Panics and text
//!
//! Strings passed to [`Canvas::text`], [`Canvas::text_width`] and
//! [`Display::console_print`] are truncated to 255 bytes because the C API
//! takes NUL-terminated `char *`. The font is ASCII; bytes outside it render
//! as `?`.

#![no_std]
#![deny(unsafe_op_in_unsafe_fn)]

pub mod sys;

use core::ffi::{CStr, c_char};
use core::fmt;
use core::marker::PhantomData;
use core::mem::MaybeUninit;

pub use sys::bg_pin_t as Pin;

/// `BG_NO_PIN`.
pub const NO_PIN: Pin = sys::BG_NO_PIN;

/// A pin on port B (`BG_PB(n)`).
#[inline]
pub const fn pin_b(pin: u8) -> Pin {
    sys::bg_pb(pin)
}

/// A pin on port C (`BG_PC(n)`).
#[inline]
pub const fn pin_c(pin: u8) -> Pin {
    sys::bg_pc(pin)
}

/// Clockwise rotation of the picture.
#[repr(i32)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Rotation {
    Deg0 = sys::BG_ROTATE_0,
    Deg90 = sys::BG_ROTATE_90,
    Deg180 = sys::BG_ROTATE_180,
    Deg270 = sys::BG_ROTATE_270,
}

impl Rotation {
    /// The C constant (`BG_ROTATE_*`).
    pub const fn raw(self) -> i32 {
        self as i32
    }

    /// The C constant as a `Rotation`, or `None` if it is out of range.
    pub const fn from_raw(raw: i32) -> Option<Self> {
        match raw {
            sys::BG_ROTATE_0 => Some(Self::Deg0),
            sys::BG_ROTATE_90 => Some(Self::Deg90),
            sys::BG_ROTATE_180 => Some(Self::Deg180),
            sys::BG_ROTATE_270 => Some(Self::Deg270),
            _ => None,
        }
    }
}

/// How the panel is connected (`BG_BUS_*`).
#[repr(i32)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Bus {
    Spi = sys::BG_BUS_SPI,
    I2c = sys::BG_BUS_I2C,
}

impl Bus {
    pub const fn raw(self) -> i32 {
        self as i32
    }
}

/// A preset panel module.
///
/// The presets are `const bg_panel_t` structures in the C library, so a
/// `Panel` is just a pointer to read-only data and is `Copy`.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Panel(*const sys::bg_panel_t);

// Safe: every `Panel` points at a `const bg_panel_t` in the library; nothing
// ever writes to it.
unsafe impl Send for Panel {}
unsafe impl Sync for Panel {}

impl Panel {
    /// Wrap a raw panel pointer (for example one returned by your own C code).
    ///
    /// # Safety
    ///
    /// `panel` must point at a valid `bg_panel_t` that lives for the whole
    /// program; the crate's own presets satisfy this.
    #[inline]
    pub const unsafe fn from_raw(panel: *const sys::bg_panel_t) -> Self {
        Self(panel)
    }

    #[inline]
    pub const fn as_ptr(self) -> *const sys::bg_panel_t {
        self.0
    }

    /// The panel's C name, e.g. `"ST7789 1.69in 240x280 IPS"`.
    pub fn name(self) -> &'static str {
        // The C presets point at string literals that live for the program.
        unsafe { CStr::from_ptr((*self.0).name) }
            .to_str()
            .unwrap_or("")
    }

    // Tested on the board: 1.69" IPS (rounded corners).
    pub const ST7789_240X280: Panel = Panel(&raw const sys::bg_panel_st7789_240x280);
    // Compiled and unit-tested only:
    pub const ST7789_240X240: Panel = Panel(&raw const sys::bg_panel_st7789_240x240);
    pub const ST7789_240X320: Panel = Panel(&raw const sys::bg_panel_st7789_240x320);
    pub const ST7789_135X240: Panel = Panel(&raw const sys::bg_panel_st7789_135x240);
    pub const ST7789_170X320: Panel = Panel(&raw const sys::bg_panel_st7789_170x320);
    pub const ST7789_172X320: Panel = Panel(&raw const sys::bg_panel_st7789_172x320);
    pub const ST7735_128X160: Panel = Panel(&raw const sys::bg_panel_st7735_128x160);
    pub const ST7735_128X160_GREEN: Panel = Panel(&raw const sys::bg_panel_st7735_128x160_green);
    pub const ST7735_80X160: Panel = Panel(&raw const sys::bg_panel_st7735_80x160);
    pub const ILI9341_240X320: Panel = Panel(&raw const sys::bg_panel_ili9341_240x320);
    pub const ILI9488_320X480: Panel = Panel(&raw const sys::bg_panel_ili9488_320x480);
    pub const SSD1306_128X64: Panel = Panel(&raw const sys::bg_panel_ssd1306_128x64);
    pub const SSD1306_128X32: Panel = Panel(&raw const sys::bg_panel_ssd1306_128x32);
    pub const SH1106_128X64: Panel = Panel(&raw const sys::bg_panel_sh1106_128x64);
    pub const SH1107_128X128: Panel = Panel(&raw const sys::bg_panel_sh1107_128x128);
}

/// An RGB565 colour. Apps always draw RGB565; the driver converts on the way
/// to 18-bit panels and mono OLEDs.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Color(pub u16);

impl Color {
    pub const BLACK: Color = Color(sys::BG_BLACK);
    pub const WHITE: Color = Color(0xFFFF);
    pub const RED: Color = Color(0xF800);
    pub const GREEN: Color = Color(0x07E0);
    pub const BLUE: Color = Color(0x001F);
    pub const YELLOW: Color = Color(0xFFE0);
    pub const CYAN: Color = Color(0x07FF);
    pub const MAGENTA: Color = Color(0xF81F);
    pub const GRAY: Color = Color(0x8410);

    /// Build an RGB565 colour from 8-bit components (the C `BG_RGB` macro).
    #[inline]
    pub const fn rgb(r: u8, g: u8, b: u8) -> Self {
        Color((((r & 0xF8) as u16) << 8) | (((g & 0xFC) as u16) << 3) | ((b as u16) >> 3))
    }

    #[inline]
    pub const fn raw(self) -> u16 {
        self.0
    }
}

impl From<u16> for Color {
    fn from(raw: u16) -> Self {
        Color(raw)
    }
}

impl From<Color> for u16 {
    fn from(c: Color) -> Self {
        c.0
    }
}

/// Text background: a colour, or leave the pixels alone (`BG_TRANSPARENT`).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum TextBg {
    Color(Color),
    Transparent,
}

impl TextBg {
    #[inline]
    const fn raw(self) -> u32 {
        match self {
            TextBg::Color(c) => c.0 as u32,
            TextBg::Transparent => sys::BG_TRANSPARENT,
        }
    }
}

impl From<Color> for TextBg {
    fn from(c: Color) -> Self {
        TextBg::Color(c)
    }
}

/// A `bg_config_t` with builder methods. Start with [`Config::new`], which
/// applies the panel's defaults, then change what you need.
#[derive(Clone, Copy, Debug)]
pub struct Config {
    raw: sys::bg_config_t,
}

impl Config {
    /// A config with every field at its default for `panel`.
    pub fn new(panel: Panel) -> Self {
        Self {
            raw: unsafe { sys::bg_config_defaults(panel.as_ptr()) },
        }
    }

    /// The raw C struct, for settings the builder does not cover.
    #[inline]
    pub const fn raw(&self) -> &sys::bg_config_t {
        &self.raw
    }

    /// The raw C struct as a mutable pointer.
    #[inline]
    pub fn raw_mut(&mut self) -> *mut sys::bg_config_t {
        &mut self.raw
    }

    #[inline]
    pub const fn rotation(mut self, rotation: Rotation) -> Self {
        self.raw.rotation = rotation.raw();
        self
    }

    #[inline]
    pub const fn mirror_x(mut self, on: bool) -> Self {
        self.raw.mirror_x = on as i32;
        self
    }

    #[inline]
    pub const fn mirror_y(mut self, on: bool) -> Self {
        self.raw.mirror_y = on as i32;
        self
    }

    /// Colour inversion, or leave the panel's own default.
    #[inline]
    pub const fn invert(mut self, on: bool) -> Self {
        self.raw.invert = on as i32;
        self
    }

    /// Red/blue order, or leave the panel's own default.
    #[inline]
    pub const fn bgr(mut self, on: bool) -> Self {
        self.raw.bgr = on as i32;
        self
    }

    /// Wiring: data/command, reset and backlight pins.
    #[inline]
    pub const fn pins(mut self, dc: Pin, reset: Pin, backlight: Pin) -> Self {
        self.raw.dc = dc;
        self.raw.reset = reset;
        self.raw.backlight = backlight;
        self
    }

    /// Tearing-effect input pin.
    #[inline]
    pub const fn te(mut self, te: Pin) -> Self {
        self.raw.te = te;
        self
    }

    /// SPI clock wanted. The chip makes 50 MHz / n, so it rounds down.
    #[inline]
    pub const fn spi_hz(mut self, hz: u32) -> Self {
        self.raw.spi_hz = hz;
        self
    }

    /// `true`: pixels by DMA. `false`: bit-banged GPIO (slow, always works).
    #[inline]
    pub const fn use_dma(mut self, on: bool) -> Self {
        self.raw.use_dma = on as i32;
        self
    }

    /// Use I2C (mono OLEDs only) with these pins, address and clock.
    #[inline]
    pub const fn i2c(mut self, sda: Pin, scl: Pin, addr: u8, hz: u32) -> Self {
        self.raw.bus = sys::BG_BUS_I2C;
        self.raw.sda = sda;
        self.raw.scl = scl;
        self.raw.i2c_addr = addr;
        self.raw.i2c_hz = hz;
        self
    }

    /// The panel's own scan rate, 39..119 Hz (snapped to its table).
    #[inline]
    pub const fn refresh_hz(mut self, hz: i32) -> Self {
        self.raw.refresh_hz = hz;
        self
    }

    /// Mono OLEDs: 0..255.
    #[inline]
    pub const fn contrast(mut self, level: i32) -> Self {
        self.raw.contrast = level;
        self
    }

    /// Cap presents per second; 0 = no cap.
    #[inline]
    pub const fn fps_limit(mut self, fps: i32) -> Self {
        self.raw.fps_limit = fps;
        self
    }

    /// Start each frame on the TE signal (needs [`Config::te`]).
    #[inline]
    pub const fn tear_sync(mut self, on: bool) -> Self {
        self.raw.tear_sync = on as i32;
        self
    }

    /// Backlight state after create.
    #[inline]
    pub const fn backlight_on(mut self, on: bool) -> Self {
        self.raw.backlight_on = on as i32;
        self
    }

    /// Turn the backlight off after this long without a present; 0 = never.
    #[inline]
    pub const fn dim_after_ms(mut self, ms: u32) -> Self {
        self.raw.dim_after_ms = ms;
        self
    }

    /// Use a RAM framebuffer instead of IFRAM. `pixels` must stay alive for as
    /// long as the `Display`, and hold at least `width * height` pixels.
    ///
    /// # Safety
    ///
    /// The C library keeps the pointer and writes through it on every present.
    /// Passing a dangling, aliased or too-small buffer is undefined behaviour.
    #[inline]
    pub unsafe fn framebuffer(mut self, pixels: *mut u16, len_pixels: usize) -> Self {
        self.raw.framebuffer = pixels;
        self.raw.framebuffer_bytes = (len_pixels.saturating_mul(2)) as u32;
        self
    }
}

/// What [`Display::create`] reports when the C library refuses a config.
#[derive(Clone, Copy)]
pub struct Error {
    buf: [u8; 160],
    len: usize,
}

impl Error {
    fn capture() -> Self {
        let mut buf = [0u8; 160];
        let mut len = 0;
        unsafe {
            let p = sys::bg_last_error();
            if !p.is_null() {
                let bytes = CStr::from_ptr(p).to_bytes();
                len = bytes.len().min(buf.len());
                buf[..len].copy_from_slice(&bytes[..len]);
            }
        }
        Self { buf, len }
    }

    /// The message from `bg_last_error()`, e.g. `"refresh_hz must be 39..119"`.
    pub fn as_str(&self) -> &str {
        core::str::from_utf8(&self.buf[..self.len]).unwrap_or("display error")
    }
}

impl fmt::Display for Error {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.write_str(self.as_str())
    }
}

impl fmt::Debug for Error {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        write!(f, "baogfx::Error({:?})", self.as_str())
    }
}

/// The last error message from the C library, even if no `Display` exists.
pub fn last_error() -> Error {
    Error::capture()
}

/// What you actually got, plus live statistics (a copy of `bg_info_t`).
#[derive(Clone, Copy, Debug)]
pub struct Info(sys::bg_info_t);

impl Info {
    /// Panel name.
    pub fn panel(&self) -> &'static str {
        unsafe { CStr::from_ptr(self.0.panel) }
            .to_str()
            .unwrap_or("")
    }

    #[inline]
    pub const fn width(&self) -> i32 {
        self.0.width
    }

    #[inline]
    pub const fn height(&self) -> i32 {
        self.0.height
    }

    #[inline]
    pub const fn rotation(&self) -> Option<Rotation> {
        Rotation::from_raw(self.0.rotation)
    }

    #[inline]
    pub const fn bus(&self) -> i32 {
        self.0.bus
    }

    /// Wire format: `BG_RGB565`, `BG_RGB666` or `BG_MONO`.
    #[inline]
    pub const fn format(&self) -> i32 {
        self.0.format
    }

    /// The real SPI clock in Hz (0 on I2C).
    #[inline]
    pub const fn spi_hz(&self) -> u32 {
        self.0.spi_hz
    }

    /// The real panel scan rate (0 if not controllable).
    #[inline]
    pub const fn refresh_hz(&self) -> i32 {
        self.0.refresh_hz
    }

    /// True if frames go straight from IFRAM by DMA.
    #[inline]
    pub const fn dma(&self) -> bool {
        self.0.dma != 0
    }

    #[inline]
    pub const fn bytes_per_frame(&self) -> u32 {
        self.0.bytes_per_frame
    }

    /// Presents so far.
    #[inline]
    pub const fn frames(&self) -> u32 {
        self.0.frames
    }

    /// Presents per second over the last second.
    #[inline]
    pub const fn fps(&self) -> i32 {
        self.0.fps
    }

    /// How long the last full frame took on the wire.
    #[inline]
    pub const fn last_send_ms(&self) -> u32 {
        self.0.last_send_ms
    }
}

/// A display instance. There is one at a time (one SPIM2, one IFRAM); dropping
/// it turns the backlight off, puts the panel to sleep and frees the instance.
pub struct Display {
    ptr: *mut sys::bg_display_t,
    // The C library is not thread safe and the hardware is one instance.
    _not_send: PhantomData<*mut ()>,
}

impl Display {
    /// Check the config, set up the hardware and the framebuffer.
    // The error message is copied inline so the crate stays allocation-free.
    #[allow(clippy::result_large_err)]
    pub fn create(cfg: &Config) -> Result<Self, Error> {
        let ptr = unsafe { sys::bg_display_create(cfg.raw()) };
        if ptr.is_null() {
            Err(Error::capture())
        } else {
            Ok(Self {
                ptr,
                _not_send: PhantomData,
            })
        }
    }

    /// The raw C pointer, for calling into `sys` directly.
    #[inline]
    pub fn as_ptr(&self) -> *mut sys::bg_display_t {
        self.ptr
    }

    /// What you actually got, after rounding and rotation.
    pub fn info(&self) -> Info {
        let mut raw = MaybeUninit::<sys::bg_info_t>::uninit();
        unsafe {
            sys::bg_display_info(self.ptr, raw.as_mut_ptr());
            Info(raw.assume_init())
        }
    }

    /// The display's framebuffer. The borrow stops you from presenting or
    /// creating another canvas while the `Canvas` is alive.
    pub fn canvas(&mut self) -> Canvas<'_> {
        Canvas {
            raw: unsafe { sys::bg_display_canvas(self.ptr) },
            _marker: PhantomData,
        }
    }

    /// Send the whole screen and wait for it to leave.
    pub fn present(&mut self) {
        unsafe { sys::bg_display_present(self.ptr) }
    }

    /// Send the whole screen and return at once; call [`Display::poll`] to keep
    /// a DMA send moving.
    pub fn present_async(&mut self) {
        unsafe { sys::bg_display_present_async(self.ptr) }
    }

    /// Send part of the screen, blocking.
    pub fn present_rect(&mut self, x: i32, y: i32, w: i32, h: i32) {
        unsafe { sys::bg_display_present_rect(self.ptr, x, y, w, h) }
    }

    /// Keep a background send moving; call often.
    pub fn poll(&mut self) {
        unsafe { sys::bg_display_poll(self.ptr) }
    }

    pub fn busy(&mut self) -> bool {
        unsafe { sys::bg_display_busy(self.ptr) != 0 }
    }

    /// Wait for the last send to finish (call before drawing again when using
    /// `present_async`).
    pub fn wait(&mut self) {
        unsafe { sys::bg_display_wait(self.ptr) }
    }

    /// Change the rotation. Clears the picture. `false` if refused.
    pub fn set_rotation(&mut self, rotation: Rotation) -> bool {
        unsafe { sys::bg_display_set_rotation(self.ptr, rotation.raw()) == 0 }
    }

    pub fn set_backlight(&mut self, on: bool) {
        unsafe { sys::bg_display_set_backlight(self.ptr, on as i32) }
    }

    pub fn set_invert(&mut self, on: bool) {
        unsafe { sys::bg_display_set_invert(self.ptr, on as i32) }
    }

    /// Set the panel scan rate; returns the real rate, 0 if not supported.
    pub fn set_refresh(&mut self, hz: i32) -> i32 {
        unsafe { sys::bg_display_set_refresh(self.ptr, hz) }
    }

    /// Mono OLEDs: 0..255; -1 if the panel has no contrast setting.
    pub fn set_contrast(&mut self, level: i32) -> i32 {
        unsafe { sys::bg_display_set_contrast(self.ptr, level) }
    }

    pub fn set_fps_limit(&mut self, fps: i32) {
        unsafe { sys::bg_display_set_fps_limit(self.ptr, fps) }
    }

    /// Panel off/on, keeping all settings.
    pub fn sleep(&mut self, asleep: bool) {
        unsafe { sys::bg_display_sleep(self.ptr, asleep as i32) }
    }

    /// Error bits: 1 command DMA stuck, 2 data DMA stuck, 4 frame never
    /// finished, 8 I2C device did not acknowledge.
    pub fn error(&self) -> i32 {
        unsafe { sys::bg_display_error(self.ptr) }
    }

    pub fn clear_error(&mut self) {
        unsafe { sys::bg_display_clear_error(self.ptr) }
    }

    // ---- console: text straight to the glass, no framebuffer present ----

    pub fn console_clear(&mut self, bg: Color) {
        unsafe { sys::bg_console_clear(self.ptr, bg.0) }
    }

    pub fn console_color(&mut self, fg: Color, bg: Color) {
        unsafe { sys::bg_console_color(self.ptr, fg.0, bg.0) }
    }

    pub fn console_goto(&mut self, col: i32, row: i32) {
        unsafe { sys::bg_console_goto(self.ptr, col, row) }
    }

    pub fn console_putc(&mut self, ch: u8) {
        unsafe { sys::bg_console_putc(self.ptr, ch as c_char) }
    }

    /// Write a string to the console. Bytes (not chars) are sent; the font is
    /// ASCII, and non-ASCII bytes show up as `?`.
    pub fn console_print(&mut self, s: &str) {
        for b in s.bytes() {
            unsafe { sys::bg_console_putc(self.ptr, b as c_char) }
        }
    }
}

impl Drop for Display {
    fn drop(&mut self) {
        unsafe { sys::bg_display_destroy(self.ptr) }
    }
}

/// A view of a canvas: the display's framebuffer, or a [`CanvasBuffer`].
pub struct Canvas<'a> {
    raw: *mut sys::bg_canvas_t,
    _marker: PhantomData<&'a mut sys::bg_canvas_t>,
}

impl Canvas<'_> {
    /// The raw C canvas pointer, for calling into `sys` directly.
    #[inline]
    pub fn as_ptr(&mut self) -> *mut sys::bg_canvas_t {
        self.raw
    }

    #[inline]
    pub fn width(&self) -> i32 {
        unsafe { (*self.raw).w }
    }

    #[inline]
    pub fn height(&self) -> i32 {
        unsafe { (*self.raw).h }
    }

    /// Pointer to row `y`, or `None` if `y` is out of range.
    pub fn row(&self, y: i32) -> Option<&[u16]> {
        let p = unsafe { sys::bg_canvas_row(self.raw, y) };
        if p.is_null() {
            None
        } else {
            Some(unsafe { core::slice::from_raw_parts(p, self.width().max(0) as usize) })
        }
    }

    pub fn clear(&mut self, color: Color) {
        unsafe { sys::bg_clear(self.raw, color.0) }
    }

    pub fn pixel(&mut self, x: i32, y: i32, color: Color) {
        unsafe { sys::bg_pixel(self.raw, x, y, color.0) }
    }

    pub fn hline(&mut self, x: i32, y: i32, w: i32, color: Color) {
        unsafe { sys::bg_hline(self.raw, x, y, w, color.0) }
    }

    pub fn vline(&mut self, x: i32, y: i32, h: i32, color: Color) {
        unsafe { sys::bg_vline(self.raw, x, y, h, color.0) }
    }

    pub fn rect(&mut self, x: i32, y: i32, w: i32, h: i32, color: Color) {
        unsafe { sys::bg_rect(self.raw, x, y, w, h, color.0) }
    }

    pub fn fill_rect(&mut self, x: i32, y: i32, w: i32, h: i32, color: Color) {
        unsafe { sys::bg_fill_rect(self.raw, x, y, w, h, color.0) }
    }

    pub fn line(&mut self, x0: i32, y0: i32, x1: i32, y1: i32, color: Color) {
        unsafe { sys::bg_line(self.raw, x0, y0, x1, y1, color.0) }
    }

    pub fn circle(&mut self, cx: i32, cy: i32, r: i32, color: Color) {
        unsafe { sys::bg_circle(self.raw, cx, cy, r, color.0) }
    }

    pub fn fill_circle(&mut self, cx: i32, cy: i32, r: i32, color: Color) {
        unsafe { sys::bg_fill_circle(self.raw, cx, cy, r, color.0) }
    }

    /// Draw text with the 6x10 font, each font pixel `scale` by `scale`.
    /// Returns the width drawn. Truncated to 255 bytes.
    pub fn text(
        &mut self,
        x: i32,
        y: i32,
        s: &str,
        fg: Color,
        bg: impl Into<TextBg>,
        scale: i32,
    ) -> i32 {
        let bg = bg.into().raw();
        with_cstr(s, |p| unsafe {
            sys::bg_text(self.raw, x, y, p, fg.0, bg, scale)
        })
    }

    /// Width [`Canvas::text`] would draw for `s`.
    pub fn text_width(s: &str, scale: i32) -> i32 {
        with_cstr(s, |p| unsafe { sys::bg_text_width(p, scale) })
    }

    /// Copy a `w` x `h` image (`stride` pixels per source row) to the canvas.
    pub fn blit(&mut self, x: i32, y: i32, w: i32, h: i32, src: &[u16], stride: i32) {
        unsafe { sys::bg_blit(self.raw, x, y, w, h, src.as_ptr(), stride) }
    }

    /// Copy an 8-bit indexed image through a 256-colour palette.
    #[allow(clippy::too_many_arguments)]
    pub fn blit_indexed(
        &mut self,
        x: i32,
        y: i32,
        w: i32,
        h: i32,
        src: &[u8],
        stride: i32,
        palette: &[u16; 256],
    ) {
        unsafe {
            sys::bg_blit_indexed(self.raw, x, y, w, h, src.as_ptr(), stride, palette.as_ptr())
        }
    }

    /// Stretch a `sw` x `sh` image onto a `dw` x `dh` area (nearest neighbour).
    #[allow(clippy::too_many_arguments)]
    pub fn blit_scaled(
        &mut self,
        x: i32,
        y: i32,
        dw: i32,
        dh: i32,
        src: &[u16],
        sw: i32,
        sh: i32,
        stride: i32,
    ) {
        unsafe { sys::bg_blit_scaled(self.raw, x, y, dw, dh, src.as_ptr(), sw, sh, stride) }
    }
}

/// A RAM canvas: your own `&mut [u16]` plus the C canvas metadata. Useful for
/// drawing off-screen, and for running the drawing code on a host.
pub struct CanvasBuffer<'a> {
    raw: sys::bg_canvas_t,
    _pixels: PhantomData<&'a mut [u16]>,
}

impl<'a> CanvasBuffer<'a> {
    /// Wrap `pixels` as a `width` x `height` canvas. `None` if the dimensions
    /// are not positive or the slice is too small.
    pub fn new(pixels: &'a mut [u16], width: i32, height: i32) -> Option<Self> {
        if width <= 0 || height <= 0 {
            return None;
        }
        let area = (width as usize).checked_mul(height as usize)?;
        if area > pixels.len() {
            return None;
        }
        let mut raw = MaybeUninit::<sys::bg_canvas_t>::uninit();
        unsafe {
            sys::bg_canvas_init(raw.as_mut_ptr(), pixels.as_mut_ptr(), width, height);
            Some(Self {
                raw: raw.assume_init(),
                _pixels: PhantomData,
            })
        }
    }

    /// Draw on the buffer. The borrow keeps the pixel slice reserved.
    pub fn canvas(&mut self) -> Canvas<'_> {
        Canvas {
            raw: &mut self.raw,
            _marker: PhantomData,
        }
    }

    /// The raw C canvas pointer, for calling into `sys` directly.
    #[inline]
    pub fn as_ptr(&mut self) -> *mut sys::bg_canvas_t {
        &mut self.raw
    }
}

/// Longest string we hand to a C `char *` API.
const CSTR_MAX: usize = 256;

/// Run `f` with `s` as a NUL-terminated string, truncating at a UTF-8 boundary
/// (the C APIs take `const char *`).
fn with_cstr<R>(s: &str, f: impl FnOnce(*const c_char) -> R) -> R {
    let mut buf = [0u8; CSTR_MAX];
    let mut n = s.len().min(CSTR_MAX - 1);
    while n > 0 && !s.is_char_boundary(n) {
        n -= 1;
    }
    buf[..n].copy_from_slice(&s.as_bytes()[..n]);
    f(buf.as_ptr() as *const c_char)
}
