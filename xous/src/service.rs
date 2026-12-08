//! The display service's state and request handling.
//!
//! This owns the one baogfx display and does what clients ask. It has no IPC and
//! no direct hardware access (those are in `server` and `backend`), so everything
//! here runs, and is tested, on a PC against the mock bus.

use crate::protocol::{op, pack_size, Info, Stats, NOT_SUPPORTED};
use baogfx::{Config, Display, Error, Rotation};

/// What to answer a blocking message with.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Reply {
    /// Nothing to say (a plain scalar). A blocking sender is still answered, with [`NOT_SUPPORTED`].
    None,
    One(usize),
    Two(usize, usize),
    Five([usize; 5]),
}

pub struct Service {
    // `display` is declared first so it is dropped before the framebuffer it draws into.
    display: Display,
    #[allow(dead_code)]
    framebuffer: Box<[u16]>,
    refused: u32,
    stopped: bool,
}

impl Service {
    /// Create the display from `cfg`. The Xous backend has no DMA fast path and keeps the
    /// framebuffer in RAM, so this supplies one sized for the panel and turns DMA off.
    pub fn new(cfg: Config) -> Result<Self, Error> {
        let mut cfg = cfg.use_dma(false);
        // safety: `panel` is a pointer to one of the library's static panel presets
        let (pw, ph) = unsafe {
            let p = &*cfg.raw().panel;
            (p.width as usize, p.height as usize)
        };
        let mut framebuffer = vec![0u16; pw * ph].into_boxed_slice();
        // safety: the box is never moved or resized, and outlives `display` (field order)
        unsafe {
            let raw = cfg.raw_mut();
            (*raw).framebuffer = framebuffer.as_mut_ptr();
            (*raw).framebuffer_bytes = (framebuffer.len() * 2) as u32;
        }
        let display = Display::create(&cfg)?;
        Ok(Self { display, framebuffer, refused: 0, stopped: false })
    }

    /// The display as it is now (the size changes with the rotation).
    pub fn info(&self) -> Info {
        let i = self.display.info();
        Info {
            width: i.width() as u32,
            height: i.height() as u32,
            rotation: i.rotation().map(|r| r.raw() as u32).unwrap_or(0),
        }
    }

    pub fn stats(&self) -> Stats {
        let i = self.display.info();
        Stats {
            frames: i.frames(),
            fps: i.fps().max(0) as u32,
            refused_frames: self.refused,
            error_bits: self.display.error().max(0) as u32,
            last_send_ms: i.last_send_ms(),
        }
    }

    /// Copy a client's frame into the display and send it to the panel. `frame` is
    /// `width * height` RGB565 pixels, row after row. A frame that is too small (made
    /// for another size) is refused and counted. Returns whether it was shown.
    pub fn present(&mut self, frame: &[u16]) -> bool {
        let i = self.info();
        let n = i.width as usize * i.height as usize;
        if n == 0 || frame.len() < n {
            self.refused += 1;
            return false;
        }
        self.display
            .canvas()
            .blit(0, 0, i.width as i32, i.height as i32, &frame[..n], i.width as i32);
        self.display.present();
        true
    }

    /// Whether a client asked the service to stop.
    pub fn stopped(&self) -> bool {
        self.stopped
    }

    /// Handle a scalar message. `op` is one of [`op`]; `args` are the message's four arguments.
    pub fn handle_scalar(&mut self, id: usize, args: [usize; 4]) -> Reply {
        match id {
            op::INFO => {
                let i = self.info();
                Reply::Two(pack_size(i.width, i.height), i.rotation as usize)
            }
            op::SET_ROTATION => {
                let done = Rotation::from_raw(args[0] as i32)
                    .map(|r| self.display.set_rotation(r))
                    .unwrap_or(false);
                let i = self.info();
                Reply::Two(done as usize, pack_size(i.width, i.height))
            }
            op::SET_BACKLIGHT => {
                self.display.set_backlight(args[0] != 0);
                Reply::None
            }
            op::SET_INVERT => {
                self.display.set_invert(args[0] != 0);
                Reply::None
            }
            op::SET_CONTRAST => {
                let level = self.display.set_contrast(args[0] as i32);
                Reply::One(if level < 0 { NOT_SUPPORTED } else { level as usize })
            }
            op::SET_FPS_LIMIT => {
                self.display.set_fps_limit(args[0] as i32);
                Reply::None
            }
            op::SLEEP => {
                self.display.sleep(args[0] != 0);
                Reply::None
            }
            op::STATS => {
                let s = self.stats();
                Reply::Five([
                    s.frames as usize,
                    s.fps as usize,
                    s.refused_frames as usize,
                    s.error_bits as usize,
                    s.last_send_ms as usize,
                ])
            }
            op::SHUTDOWN => {
                self.stopped = true;
                Reply::One(0)
            }
            _ => Reply::None,
        }
    }
}
