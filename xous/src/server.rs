//! The service's message loop.

use crate::protocol::{op, NOT_SUPPORTED, SERVER_NAME};
use crate::service::{Reply, Service};
use baogfx::Config;
use xous::MessageEnvelope;
use xous_names::XousNames;

/// Why the service stopped.
#[derive(Debug)]
pub struct RunError(pub String);

impl std::fmt::Display for RunError {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        f.write_str(&self.0)
    }
}

/// Create the display from `cfg`, register the service under [`SERVER_NAME`] and answer
/// requests until a client sends `SHUTDOWN`. Run it on its own thread or in its own process.
///
/// The display must be created on the thread that uses it, which is why this takes the
/// configuration and builds the display itself.
pub fn run(cfg: Config) -> Result<(), RunError> {
    let xns = XousNames::new().map_err(|e| RunError(format!("name server: {e:?}")))?;
    let sid = xns
        .register_name(SERVER_NAME, None)
        .map_err(|e| RunError(format!("registering {SERVER_NAME}: {e:?}")))?;
    let mut service = Service::new(cfg).map_err(|e| RunError(format!("display: {e}")))?;
    log::info!("baogfx service up, {:?}", service.info());

    while !service.stopped() {
        let mut msg = xous::receive_message(sid).map_err(|e| RunError(format!("receive: {e:?}")))?;
        dispatch(&mut service, &mut msg);
    }
    log::info!("baogfx service stopping");
    Ok(())
}

/// One message in, and the answer if one is owed.
fn dispatch(service: &mut Service, msg: &mut MessageEnvelope) {
    let id = msg.body.id();
    if id == op::PRESENT {
        if let Some(mem) = msg.body.memory_message() {
            // the sender's frame, lent to us until this message is dropped
            let bytes = mem.valid.map(|v| v.get()).unwrap_or(mem.buf.len()).min(mem.buf.len());
            // safety: the range is mapped for reading while the lend is open, and `bytes` is within it
            let pixels: &[u16] = unsafe { &mem.buf.as_slice::<u16>()[..bytes / 2] };
            service.present(pixels);
        }
        return;
    }
    let args = match msg.body.scalar_message() {
        Some(s) => [s.arg1, s.arg2, s.arg3, s.arg4],
        None => return,
    };
    let reply = service.handle_scalar(id, args);
    if !msg.body.is_blocking() {
        return;
    }
    // a blocking sender waits for an answer, so one is always sent
    let sent = match reply {
        Reply::None => xous::return_scalar(msg.sender, NOT_SUPPORTED),
        Reply::One(a) => xous::return_scalar(msg.sender, a),
        Reply::Two(a, b) => xous::return_scalar2(msg.sender, a, b),
        Reply::Five([a, b, c, d, e]) => xous::return_scalar5(msg.sender, a, b, c, d, e),
    };
    if sent.is_err() {
        log::warn!("baogfx service: could not answer message {id}");
    }
}
