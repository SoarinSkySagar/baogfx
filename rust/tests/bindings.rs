// Host tests for the Rust bindings. build.rs compiles the portable half of the
// driver against tests/stub_bus.c for non-RISC-V targets, so these run on a PC
// without a board: `cargo test`.

use baogfx::{
    Canvas, CanvasBuffer, Color, Config, Display, NO_PIN, Panel, Rotation, TextBg, pin_c,
};

#[test]
fn canvas_drawing() {
    let mut px = [0u16; 40 * 30];
    let mut buf = CanvasBuffer::new(&mut px, 40, 30).unwrap();
    {
        let mut c = buf.canvas();
        assert_eq!(c.width(), 40);
        assert_eq!(c.height(), 30);
        assert!(c.row(29).is_some() && c.row(30).is_none());

        c.clear(Color::BLACK);
        c.pixel(3, 4, Color::RED);
        assert_eq!(c.row(4).unwrap()[3], Color::RED.raw());

        c.fill_rect(-5, -5, 10, 10, Color::GREEN);
        assert_eq!(c.row(0).unwrap()[0], Color::GREEN.raw());
        assert_eq!(c.row(4).unwrap()[5], Color::BLACK.raw());

        c.clear(Color::BLACK);
        c.circle(20, 15, 5, Color::BLUE);
        assert_eq!(c.row(15).unwrap()[25], Color::BLUE.raw());
        assert_eq!(c.row(15).unwrap()[20], Color::BLACK.raw());

        c.clear(Color::BLACK);
        let width = c.text(1, 1, "H", Color::WHITE, TextBg::Transparent, 2);
        assert_eq!(width, 12);
        assert_eq!(
            c.row(1).unwrap()[0],
            Color::BLACK.raw(),
            "transparent, outside the glyph"
        );
        // The top two font rows of 'H' are blank; row 2 (doubled, at y = 1 + 2*2) has ink.
        assert!(
            c.row(5).unwrap()[1..13]
                .iter()
                .any(|&p| p == Color::WHITE.raw())
        );

        assert_eq!(Canvas::text_width("abc", 1), 18);
        assert_eq!(Canvas::text_width("abc", 2), 36);
    }
    // Nothing after the final clear drew outside the canvas.
    assert_eq!(px[0], Color::BLACK.raw());
}

#[test]
fn canvas_blits() {
    let mut px = [0u16; 8 * 8];
    let mut buf = CanvasBuffer::new(&mut px, 8, 8).unwrap();
    let mut c = buf.canvas();

    let img: [u16; 4] = [10, 11, 12, 13];
    c.blit(1, 1, 2, 2, &img, 2);
    assert_eq!(c.row(1).unwrap()[1], 10);
    assert_eq!(c.row(2).unwrap()[2], 13);

    let idx: [u8; 3] = [0, 1, 2];
    let mut pal = [0u16; 256];
    pal[0] = 100;
    pal[1] = 101;
    pal[2] = 102;
    c.blit_indexed(4, 4, 3, 1, &idx, 3, &pal);
    assert_eq!(&c.row(4).unwrap()[4..7], &[100, 101, 102]);

    c.blit_scaled(0, 5, 8, 3, &img, 2, 2, 2);
    assert_eq!(c.row(5).unwrap()[0], 10);
    assert_eq!(c.row(7).unwrap()[7], 13);
}

#[test]
fn colors() {
    assert_eq!(Color::rgb(255, 255, 255), Color::WHITE);
    assert_eq!(Color::rgb(0, 0, 0), Color::BLACK);
    assert_eq!(Color::rgb(255, 0, 0), Color::RED);
    assert_eq!(Color::rgb(0, 0, 0).raw(), 0);
    assert_eq!(Color::from(0xF800u16), Color::RED);
}

#[test]
fn display_lifecycle() {
    let cfg = Config::new(Panel::ST7789_240X280)
        .rotation(Rotation::Deg90)
        .spi_hz(20_000_000)
        .fps_limit(30);

    let mut d = Display::create(&cfg).unwrap();
    let info = d.info();
    assert_eq!(info.panel(), "ST7789 1.69in 240x280 IPS");
    assert_eq!((info.width(), info.height()), (280, 240));
    assert_eq!(info.spi_hz(), 16_666_666);
    assert_eq!(info.refresh_hz(), 60);
    assert_eq!(info.rotation(), Some(Rotation::Deg90));
    assert!(info.dma());

    {
        let mut c = d.canvas();
        assert_eq!((c.width(), c.height()), (280, 240));
        c.clear(Color::BLACK);
        c.fill_circle(140, 120, 30, Color::RED);
        c.text(20, 20, "baogfx", Color::WHITE, TextBg::Transparent, 2);
    }
    d.present();
    assert_eq!(d.info().frames(), 1);

    assert!(d.set_rotation(Rotation::Deg0));
    assert_eq!(d.info().width(), 240);
    assert_eq!(d.set_refresh(40), 40);
    assert_eq!(d.set_contrast(10), -1, "TFTs have no contrast setting");
    assert_eq!(d.error(), 0);

    d.console_clear(Color::BLACK);
    d.console_color(Color::WHITE, Color::BLACK);
    d.console_print("A");
    d.console_putc(b'\n');

    // One instance at a time, with a useful message.
    let err = Display::create(&cfg).err().expect("second display refused");
    assert!(err.as_str().contains("already"), "{err}");
    drop(d);

    // The slot is free again; a mono OLED over I2C also creates.
    let d = Display::create(&Config::new(Panel::ST7789_240X280)).unwrap();
    assert_eq!(d.info().width(), 240);
    drop(d);

    let mono = Config::new(Panel::SSD1306_128X64)
        .i2c(pin_c(7), pin_c(8), 0x3C, 400_000)
        .pins(pin_c(2), NO_PIN, NO_PIN);
    let mut mono = Display::create(&mono).unwrap();
    assert_eq!(mono.info().format(), baogfx::sys::BG_MONO);
    {
        let mut c = mono.canvas();
        c.clear(Color::BLACK);
        c.pixel(0, 0, Color::WHITE);
    }
    mono.present();
    drop(mono);

    // Refused settings come back as errors, not panics.
    let bad = Config::new(Panel::SSD1306_128X64).i2c(pin_c(7), pin_c(7), 0x3C, 400_000);
    let err = Display::create(&bad).err().expect("same pin twice refused");
    assert!(err.as_str().contains("two different pins"), "{err}");
    assert!(baogfx::last_error().as_str().contains("two different pins"));
}
