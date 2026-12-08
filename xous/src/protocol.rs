//! The messages between the display service and its clients.
//!
//! A client draws into its own frame (an ordinary canvas in memory it owns) and
//! lends that memory to the service, which copies it into the display's
//! framebuffer and sends it to the panel. Everything else is a small scalar
//! message. Nothing here depends on Xous or on hardware, so it is tested on a PC.

/// The name the service registers under. Clients connect to it by name.
pub const SERVER_NAME: &str = "_baogfx display service_";

/// Message ids.
pub mod op {
    /// Blocking scalar. Reply: [`pack_size`] of the display, then the rotation (0..3).
    pub const INFO: usize = 0;
    /// Lend of memory: `width * height` RGB565 pixels (`u16`, row after row, no padding),
    /// for the size `INFO` reported. Returns when the frame has been handed to the panel.
    pub const PRESENT: usize = 1;
    /// Blocking scalar. arg1: rotation 0..3. Reply: 1 or 0 for done or refused, then
    /// the new [`pack_size`]. The picture is cleared; frames made for the old size no longer fit.
    pub const SET_ROTATION: usize = 2;
    /// Scalar. arg1: 1 on, 0 off.
    pub const SET_BACKLIGHT: usize = 3;
    /// Scalar. arg1: 1 invert colours, 0 normal.
    pub const SET_INVERT: usize = 4;
    /// Blocking scalar. arg1: 0..255. Reply: the level set, or [`NOT_SUPPORTED`] (mono OLEDs only).
    pub const SET_CONTRAST: usize = 5;
    /// Scalar. arg1: frames per second, 0 for no limit.
    pub const SET_FPS_LIMIT: usize = 6;
    /// Scalar. arg1: 1 put the panel to sleep, 0 wake it.
    pub const SLEEP: usize = 7;
    /// Blocking scalar. Reply (five values): frames shown, frames per second over the last
    /// second, frames refused (wrong size), driver error bits, milliseconds the last frame took.
    pub const STATS: usize = 8;
    /// Blocking scalar. Stops the service and turns the panel off. Reply: 0.
    pub const SHUTDOWN: usize = 9;
}

/// Returned by `SET_CONTRAST` when the panel has no contrast control.
pub const NOT_SUPPORTED: usize = usize::MAX;

/// Width and height packed into one message word (each fits 16 bits).
pub const fn pack_size(width: u32, height: u32) -> usize {
    ((width as usize) << 16) | (height as usize & 0xFFFF)
}

/// The inverse of [`pack_size`].
pub const fn unpack_size(v: usize) -> (u32, u32) {
    ((v >> 16) as u32, (v & 0xFFFF) as u32)
}

/// What the service reports about its display.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Info {
    pub width: u32,
    pub height: u32,
    /// 0, 1, 2 or 3 quarter turns clockwise.
    pub rotation: u32,
}

impl Info {
    /// Bytes of one frame: `width * height` RGB565 pixels.
    pub const fn frame_bytes(&self) -> usize {
        self.width as usize * self.height as usize * 2
    }
}

/// Counters from the service.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Stats {
    pub frames: u32,
    pub fps: u32,
    pub refused_frames: u32,
    /// Driver error bits: 1 command transfer stuck, 2 data transfer failed, 4 frame never
    /// finished, 8 I2C device did not answer.
    pub error_bits: u32,
    pub last_send_ms: u32,
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn size_packing_round_trips() {
        for &(w, h) in &[(240, 280), (280, 240), (1, 1), (65535, 65535), (320, 480), (0, 0)] {
            assert_eq!(unpack_size(pack_size(w, h)), (w, h));
        }
    }

    #[test]
    fn frame_bytes_is_two_bytes_per_pixel() {
        let i = Info { width: 280, height: 240, rotation: 1 };
        assert_eq!(i.frame_bytes(), 134_400);
    }

    #[test]
    fn op_ids_are_distinct() {
        let ids = [
            op::INFO, op::PRESENT, op::SET_ROTATION, op::SET_BACKLIGHT, op::SET_INVERT,
            op::SET_CONTRAST, op::SET_FPS_LIMIT, op::SLEEP, op::STATS, op::SHUTDOWN,
        ];
        for (i, a) in ids.iter().enumerate() {
            for b in &ids[i + 1..] {
                assert_ne!(a, b);
            }
        }
    }
}
