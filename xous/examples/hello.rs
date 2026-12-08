//! A Xous program that draws through the display service: no hardware access, no `server`
//! feature. Start `baogfx-service` (or run `baogfx_xous::server::run` in a thread) first.

use baogfx_xous::baogfx::{Color, TextBg};
use baogfx_xous::client::Client;

fn main() {
    let client = Client::connect().expect("display service");
    let info = client.info();

    // a frame is an ordinary baogfx canvas in memory this program owns
    let mut frame = client.new_frame().expect("a frame");
    {
        let mut buffer = frame.canvas();
        let mut canvas = buffer.canvas();
        canvas.clear(Color::BLACK);
        canvas.fill_circle(info.width as i32 / 2, info.height as i32 / 2, 30, Color::RED);
        canvas.text(8, 8, "hello from a Xous app", Color::WHITE, TextBg::Transparent, 2);
    }

    // lend it to the service, which sends it to the panel
    client.present(&frame).expect("present");
}
