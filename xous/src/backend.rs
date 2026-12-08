//! The Xous hardware layer: what the C glue's `bgx_*` calls become on the Dabao.
//!
//! * pins go through the HAL service (`IoxHal`), not through registers;
//! * the SPI master is bao1x-hal's `Spim` on channel 2, with its clock un-gated
//!   through the HAL service, as the Baosec display driver does;
//! * panel commands use the full-duplex transfer and wait for its reply, which is how
//!   xous-core's SH1107 driver knows a command has really left the wire (the uDMA says
//!   "done" early) before it flips the DC line. Pixel data uses the transmit-only
//!   transfer and is left running while the next batch is converted.
//!
//! **Not yet run on a board.** It compiles against bao1x-hal for the Xous target.
//! The bare-metal driver found that sending commands through the SPI master blanked
//! the panel; this layer sends them the way xous-core's own display driver does, so
//! the first thing to check on hardware is that the screen comes up.
//!
//! baogfx is single threaded (the display is not `Send`), so every call here comes from
//! the one service thread and the state below is not locked.

use bao1x_api::{
    HalOpcode, IoSetup, IoxDir, IoxDriveStrength, IoxEnable, IoxFunction, IoxHal, IoxPort, IoxValue,
    PeriphId, SpimChannel, SERVER_NAME_BAO1X_HAL,
};
use bao1x_hal::udma::{Spim, SpimClkPha, SpimClkPol, SpimCs, SpimEndian};
use std::cell::UnsafeCell;
use std::os::raw::c_int;
use std::sync::OnceLock;
use std::time::{Duration, Instant};

/// Bytes the SPI master can take in one go (the transmit buffer in IFRAM). The C core is
/// built with `-DBG_STAGING_BYTES=16384`, so one converted batch fits exactly.
const TX_BYTES: usize = 16 * 1024;
/// Receive buffer: the full-duplex command path needs room for the dummy reply.
const RX_BYTES: usize = 256;

struct Backend {
    iox: IoxHal,
    spim: Option<Spim>,
    /// The last level written to the DC pin, so it is only written when it changes.
    dc_high: Option<bool>,
    /// A transmit-only transfer is still running.
    pending: bool,
}

struct State(UnsafeCell<Option<Backend>>);
// safety: only the service thread calls into this layer (see the module notes)
unsafe impl Sync for State {}
static STATE: State = State(UnsafeCell::new(None));

fn backend() -> &'static mut Backend {
    // safety: single thread, see above
    unsafe {
        (*STATE.0.get()).get_or_insert_with(|| Backend {
            iox: IoxHal::new(),
            spim: None,
            dc_high: None,
            pending: false,
        })
    }
}

fn port(p: c_int) -> IoxPort {
    if p == 0 { IoxPort::PB } else { IoxPort::PC }
}

fn value(level: bool) -> IoxValue {
    if level { IoxValue::High } else { IoxValue::Low }
}

// ---- time --------------------------------------------------------------------------------------
static START: OnceLock<Instant> = OnceLock::new();

#[no_mangle]
pub extern "C" fn bgx_now_ms() -> u32 {
    START.get_or_init(Instant::now).elapsed().as_millis() as u32
}

#[no_mangle]
pub extern "C" fn bgx_sleep_ms(ms: u32) {
    std::thread::sleep(Duration::from_millis(ms as u64));
}

// ---- pins --------------------------------------------------------------------------------------
#[no_mangle]
pub extern "C" fn bgx_pin_output(p: c_int, pin: c_int) {
    backend().iox.setup_pin(
        port(p),
        pin as u8,
        Some(IoxDir::Output),
        Some(IoxFunction::Gpio),
        None,
        None,
        Some(IoxEnable::Enable),
        Some(IoxDriveStrength::Drive2mA),
    );
}

#[no_mangle]
pub extern "C" fn bgx_pin_input(p: c_int, pin: c_int) {
    backend().iox.setup_pin(
        port(p),
        pin as u8,
        Some(IoxDir::Input),
        Some(IoxFunction::Gpio),
        Some(IoxEnable::Enable),
        Some(IoxEnable::Enable),
        None,
        None,
    );
}

#[no_mangle]
pub extern "C" fn bgx_pin_write(p: c_int, pin: c_int, level: c_int) {
    backend().iox.set_gpio_pin_value(port(p), pin as u8, value(level != 0));
}

#[no_mangle]
pub extern "C" fn bgx_pin_read(p: c_int, pin: c_int) -> c_int {
    (backend().iox.get_gpio_pin_value(port(p), pin as u8) == IoxValue::High) as c_int
}

// ---- the SPI master -------------------------------------------------------------------------------
/// Start the SPI master at `hz`. Returns 0 on success.
#[no_mangle]
pub extern "C" fn bgx_spi_init(hz: u32) -> c_int {
    let b = backend();
    // SCK (PC0), MOSI (PC1) and CS (PC3) belong to SPI master 2 (alternate function 2)
    for pin in [0u8, 1, 3] {
        b.iox.setup_pin(
            IoxPort::PC,
            pin,
            Some(IoxDir::Output),
            Some(IoxFunction::AF2),
            None,
            None,
            Some(IoxEnable::Enable),
            Some(IoxDriveStrength::Drive2mA),
        );
    }
    // un-gate the master's clock: the HAL service owns the clock gates
    let clock_on = || -> Option<()> {
        let xns = xous_names::XousNames::new().ok()?;
        let hal = xns.request_connection_blocking(SERVER_NAME_BAO1X_HAL).ok()?;
        xous::send_message(
            hal,
            xous::Message::new_blocking_scalar(
                HalOpcode::ConfigureUdmaClock as usize,
                PeriphId::from(SpimChannel::Channel2) as u32 as usize,
                1,
                0,
                0,
            ),
        )
        .ok()?;
        Some(())
    };
    if clock_on().is_none() {
        log::error!("baogfx: could not un-gate the SPI clock through the HAL service");
        return -1;
    }
    // safety: the clock is on, and the channel is ours (nothing else uses SPI2 on a Dabao)
    let spim = unsafe {
        Spim::new(
            SpimChannel::Channel2,
            hz,
            bao1x_api::PERCLK / 2,
            SpimClkPol::LeadingEdgeRise,
            SpimClkPha::CaptureOnLeading,
            SpimCs::Cs0,
            0,
            0,
            None,
            TX_BYTES,
            RX_BYTES,
            None,
            None,
        )
    };
    match spim {
        Some(mut s) => {
            s.set_endianness(SpimEndian::MsbFirst);
            b.spim = Some(s);
            0
        }
        None => {
            log::error!("baogfx: no IFRAM for the SPI buffers");
            -1
        }
    }
}

/// Send `n` bytes. `data` 0: command bytes (DC low), otherwise data. Returns 0 on success.
///
/// # Safety
/// `bytes` must point to `n` readable bytes, as the C glue guarantees.
#[no_mangle]
pub unsafe extern "C" fn bgx_spi_write(
    data: c_int,
    bytes: *const u8,
    n: c_int,
    dc_port: c_int,
    dc_pin: c_int,
) -> c_int {
    let b = backend();
    let Some(spim) = b.spim.as_mut() else { return -1 };
    // the previous data transfer must be fully out before DC changes or the buffer is reused
    if b.pending {
        spim.tx_data_await(false);
        b.pending = false;
    }
    let level = data != 0;
    if b.dc_high != Some(level) {
        b.iox.set_gpio_pin_value(port(dc_port), dc_pin as u8, value(level));
        b.dc_high = Some(level);
    }
    let slice = std::slice::from_raw_parts(bytes, n.max(0) as usize);
    if data == 0 {
        // full duplex, and wait for the reply: the command has then really left the wire
        if spim.txrx_data_async(slice, true, false).is_err() || spim.txrx_await(false).is_err() {
            return -1;
        }
    } else {
        spim.tx_data_async(slice, true, false);
        b.pending = true;
    }
    0
}
