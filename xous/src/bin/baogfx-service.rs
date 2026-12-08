//! A stand-alone display service for a 240x280 ST7789 on the Dabao's default pins
//! (DC PC2, reset PB4, backlight PB5), turned to landscape. Copy it and change the
//! configuration for another display; see `baogfx::Config` for every setting.

use baogfx::{Config, Panel, Rotation};

fn main() {
    log_server::init_wait().ok();
    let cfg = Config::new(Panel::ST7789_240X280).rotation(Rotation::Deg90).spi_hz(25_000_000);
    if let Err(e) = baogfx_xous::server::run(cfg) {
        log::error!("baogfx service stopped: {e}");
    }
}
