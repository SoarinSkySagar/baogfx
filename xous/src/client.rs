//! The client: connect to the display service, draw on a [`Frame`], present it.

use crate::protocol::{op, unpack_size, Info, Stats, NOT_SUPPORTED, SERVER_NAME};
use baogfx::CanvasBuffer;
use xous::{MemoryFlags, MemoryRange, MemorySize, Message, CID};
use xous_names::XousNames;

#[derive(Debug)]
pub enum Error {
    /// The service could not be reached.
    Connect(String),
    /// A message failed.
    Ipc(String),
    /// The frame does not fit the display (it was made before a rotation, say).
    WrongSize { frame: (u32, u32), display: (u32, u32) },
    /// No memory for a frame.
    Memory(String),
}

impl std::fmt::Display for Error {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        match self {
            Error::Connect(e) => write!(f, "cannot connect to the display service: {e}"),
            Error::Ipc(e) => write!(f, "display service message failed: {e}"),
            Error::WrongSize { frame, display } => {
                write!(f, "frame is {}x{} but the display is {}x{}", frame.0, frame.1, display.0, display.1)
            }
            Error::Memory(e) => write!(f, "no memory for a frame: {e}"),
        }
    }
}

impl std::error::Error for Error {}

/// A connection to the display service.
pub struct Client {
    conn: CID,
    info: Info,
}

impl Client {
    /// Connect, waiting for the service to start if it hasn't yet.
    pub fn connect() -> Result<Self, Error> {
        let xns = XousNames::new().map_err(|e| Error::Connect(format!("{e:?}")))?;
        let conn = xns
            .request_connection_blocking(SERVER_NAME)
            .map_err(|e| Error::Connect(format!("{e:?}")))?;
        let mut client = Self { conn, info: Info { width: 0, height: 0, rotation: 0 } };
        client.refresh()?;
        Ok(client)
    }

    /// The display's size and rotation, as of the last call to [`Client::refresh`].
    pub fn info(&self) -> Info {
        self.info
    }

    /// Ask the service for the display's current size and rotation.
    pub fn refresh(&mut self) -> Result<Info, Error> {
        match self.call(op::INFO, 0)? {
            xous::Result::Scalar2(size, rotation) => {
                let (width, height) = unpack_size(size);
                self.info = Info { width, height, rotation: rotation as u32 };
                Ok(self.info)
            }
            other => Err(Error::Ipc(format!("unexpected answer {other:?}"))),
        }
    }

    /// A new blank frame the size of the display. Draw on it, then [`Client::present`] it.
    pub fn new_frame(&self) -> Result<Frame, Error> {
        Frame::new(self.info.width, self.info.height)
    }

    /// Send a frame to the panel. Returns when the service has taken it, so the frame can be drawn on again.
    pub fn present(&self, frame: &Frame) -> Result<(), Error> {
        let display = (self.info.width, self.info.height);
        if (frame.width, frame.height) != display {
            return Err(Error::WrongSize { frame: (frame.width, frame.height), display });
        }
        let valid = MemorySize::new(frame.byte_len());
        xous::send_message(self.conn, Message::new_lend(op::PRESENT, frame.range, None, valid))
            .map(|_| ())
            .map_err(|e| Error::Ipc(format!("{e:?}")))
    }

    /// Turn the display by `rotation` quarter turns (0..3). Clears the picture and changes the
    /// size: frames made before the change no longer fit. Returns whether the panel accepted it.
    pub fn set_rotation(&mut self, rotation: u32) -> Result<bool, Error> {
        match self.call(op::SET_ROTATION, rotation as usize)? {
            xous::Result::Scalar2(done, _size) => {
                self.refresh()?;
                Ok(done != 0)
            }
            other => Err(Error::Ipc(format!("unexpected answer {other:?}"))),
        }
    }

    pub fn set_backlight(&self, on: bool) -> Result<(), Error> {
        self.tell(op::SET_BACKLIGHT, on as usize)
    }

    pub fn set_invert(&self, on: bool) -> Result<(), Error> {
        self.tell(op::SET_INVERT, on as usize)
    }

    /// Mono OLEDs only (0..255). Returns the level set, or `None` if the panel has no contrast control.
    pub fn set_contrast(&self, level: u8) -> Result<Option<u8>, Error> {
        match self.call(op::SET_CONTRAST, level as usize)? {
            xous::Result::Scalar1(v) if v == NOT_SUPPORTED => Ok(None),
            xous::Result::Scalar1(v) => Ok(Some(v as u8)),
            other => Err(Error::Ipc(format!("unexpected answer {other:?}"))),
        }
    }

    /// Cap presents per second; 0 removes the cap.
    pub fn set_fps_limit(&self, fps: u32) -> Result<(), Error> {
        self.tell(op::SET_FPS_LIMIT, fps as usize)
    }

    /// Put the panel to sleep or wake it.
    pub fn sleep(&self, asleep: bool) -> Result<(), Error> {
        self.tell(op::SLEEP, asleep as usize)
    }

    pub fn stats(&self) -> Result<Stats, Error> {
        match self.call(op::STATS, 0)? {
            xous::Result::Scalar5(frames, fps, refused, error_bits, last_send_ms) => Ok(Stats {
                frames: frames as u32,
                fps: fps as u32,
                refused_frames: refused as u32,
                error_bits: error_bits as u32,
                last_send_ms: last_send_ms as u32,
            }),
            other => Err(Error::Ipc(format!("unexpected answer {other:?}"))),
        }
    }

    /// Stop the service: the panel is turned off.
    pub fn shutdown(&self) -> Result<(), Error> {
        self.call(op::SHUTDOWN, 0).map(|_| ())
    }

    fn call(&self, id: usize, arg: usize) -> Result<xous::Result, Error> {
        xous::send_message(self.conn, Message::new_blocking_scalar(id, arg, 0, 0, 0))
            .map_err(|e| Error::Ipc(format!("{e:?}")))
    }

    fn tell(&self, id: usize, arg: usize) -> Result<(), Error> {
        xous::send_message(self.conn, Message::new_scalar(id, arg, 0, 0, 0))
            .map(|_| ())
            .map_err(|e| Error::Ipc(format!("{e:?}")))
    }
}

/// A frame to draw on: `width * height` RGB565 pixels in memory that can be lent to the service.
pub struct Frame {
    range: MemoryRange,
    width: u32,
    height: u32,
}

impl Frame {
    fn new(width: u32, height: u32) -> Result<Self, Error> {
        let bytes = width as usize * height as usize * 2;
        if bytes == 0 {
            return Err(Error::Memory("the display has no size".into()));
        }
        // lent memory must be whole pages
        let len = (bytes + 4095) & !4095;
        let range = xous::syscall::map_memory(None, None, len, MemoryFlags::R | MemoryFlags::W)
            .map_err(|e| Error::Memory(format!("{e:?}")))?;
        Ok(Self { range, width, height })
    }

    pub fn width(&self) -> u32 {
        self.width
    }

    pub fn height(&self) -> u32 {
        self.height
    }

    fn byte_len(&self) -> usize {
        self.width as usize * self.height as usize * 2
    }

    /// The pixels, row after row.
    pub fn pixels_mut(&mut self) -> &mut [u16] {
        let n = self.width as usize * self.height as usize;
        // safety: the range holds at least `n` u16 and is ours until the frame is dropped
        unsafe { &mut self.range.as_slice_mut::<u16>()[..n] }
    }

    /// A baogfx canvas over this frame: `frame.canvas().canvas().fill_circle(...)` and the rest of the drawing API.
    pub fn canvas(&mut self) -> CanvasBuffer<'_> {
        let (w, h) = (self.width as i32, self.height as i32);
        CanvasBuffer::new(self.pixels_mut(), w, h).expect("frame size and pixel count agree")
    }
}

impl Drop for Frame {
    fn drop(&mut self) {
        let _ = xous::syscall::unmap_memory(self.range);
    }
}
