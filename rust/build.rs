// Builds the baogfx C library and links it into the crate.
//
// For a RISC-V bare-metal target this runs the project's Makefile with
// `riscv64-unknown-elf-gcc` (override with BAOGFX_CC / BAOGFX_AR).
// For a Xous target (or with the `backend-xous` feature, which the xous/ crate
// turns on) it builds the portable core plus src/backend_xous.c, whose hardware
// access is supplied by the Rust side, with no libc.
// For any other (host) target it builds a small stub-bus library from
// tests/stub_bus.c so the bindings, and `cargo test`, work on a PC.

use std::env;
use std::path::{Path, PathBuf};
use std::process::Command;

fn main() {
    let manifest = PathBuf::from(env::var("CARGO_MANIFEST_DIR").unwrap());
    let root = manifest.parent().expect("rust/ has a parent").to_path_buf();
    let out = PathBuf::from(env::var("OUT_DIR").unwrap());
    let target = env::var("TARGET").unwrap();
    let profile = env::var("PROFILE").unwrap_or_default();

    for p in [
        "include",
        "src",
        "tests/stub_bus.c",
        "tests/stub_bus.h",
        "Makefile",
        "baogfx.mk",
    ] {
        println!("cargo:rerun-if-changed={}", root.join(p).display());
    }
    for v in [
        "BAOGFX_SDK",
        "BAOGFX_PORT",
        "BAOGFX_CC",
        "BAOGFX_AR",
        "BAOGFX_PICOLIBC_INC",
        "BAOGFX_LIBC_DIR",
        "BAOGFX_NO_LIBC",
        "CARGO_FEATURE_BACKEND_XOUS",
    ] {
        println!("cargo:rerun-if-env-changed={v}");
    }

    let board = target.starts_with("riscv") && target.contains("none");
    let xous = env::var_os("CARGO_FEATURE_BACKEND_XOUS").is_some() || target.contains("xous");
    let archive = if xous {
        build_xous(&root, &out, &target)
    } else if board {
        build_board(&root, &out, &target, &profile)
    } else {
        build_host(&root, &out)
    };

    println!(
        "cargo:rustc-link-search=native={}",
        archive.parent().unwrap().display()
    );
    println!("cargo:rustc-link-lib=static=baogfx");

    if board && !xous {
        link_picolibc();
    }
}

/// Build libbaogfx.a for the board with the project's own Makefile.
fn build_board(root: &Path, out: &Path, target: &str, profile: &str) -> PathBuf {
    let sdk = env::var_os("BAOGFX_SDK")
        .map(PathBuf::from)
        .unwrap_or_else(|| root.parent().unwrap().join("baochip-sdk"));
    let port = env::var("BAOGFX_PORT").unwrap_or_else(|_| "sdk".into());
    let cc = env::var("BAOGFX_CC").unwrap_or_else(|_| "riscv64-unknown-elf-gcc".into());
    let ar = env::var("BAOGFX_AR").unwrap_or_else(|_| "riscv64-unknown-elf-ar".into());
    let picolibc_inc = env::var("BAOGFX_PICOLIBC_INC")
        .unwrap_or_else(|_| "/usr/lib/picolibc/riscv64-unknown-elf/include".into());

    // One object directory per target/profile so host and board builds coexist.
    let obj = out.join(format!("obj-{}-{}", target, profile));
    let mut cmd = Command::new("make");
    cmd.current_dir(root)
        .arg("-s")
        .arg(format!("OUT={}", obj.display()))
        .arg(format!("SDK={}", sdk.display()))
        .arg(format!("PORT={port}"))
        .arg(format!("CC={cc}"))
        .arg(format!("AR={ar}"))
        .arg(format!("PICOLIBC_INC={picolibc_inc}"));
    run(cmd, "make (baogfx board library)");
    obj.join("libbaogfx.a")
}

/// Build the core with the Xous glue (src/backend_xous.c). For a RISC-V Xous target
/// this uses the cross compiler, freestanding, with no libc: the Rust side supplies
/// the `bgx_*` functions (see xous/). On a host target (the xous crate's own tests)
/// it uses the host compiler.
fn build_xous(root: &Path, out: &Path, target: &str) -> PathBuf {
    let cross = target.starts_with("riscv");
    let cc = if cross {
        env::var("BAOGFX_CC").unwrap_or_else(|_| "riscv64-unknown-elf-gcc".into())
    } else {
        env::var("CC").unwrap_or_else(|_| "cc".into())
    };
    let ar = if cross {
        env::var("BAOGFX_AR").unwrap_or_else(|_| "riscv64-unknown-elf-ar".into())
    } else {
        env::var("AR").unwrap_or_else(|_| "ar".into())
    };
    let obj = out.join(format!("obj-xous-{target}"));
    std::fs::create_dir_all(&obj).unwrap();

    let sources = [
        "src/canvas.c",
        "src/display.c",
        "src/st77xx.c",
        "src/ssd13xx.c",
        "src/backend_xous.c",
    ];
    let mut objects = Vec::new();
    for src in sources {
        let stem = Path::new(src).file_stem().unwrap().to_string_lossy();
        let o = obj.join(format!("{stem}.o"));
        let mut cmd = Command::new(&cc);
        cmd.current_dir(root).args(["-Wall", "-Wextra"]);
        if cross {
            cmd.args([
                "-march=rv32imac",
                "-mabi=ilp32",
                "-mstrict-align",
                "-Os",
                "-ffreestanding",
                "-fno-tree-loop-distribute-patterns",
                "-ffunction-sections",
                "-fdata-sections",
            ]);
        } else {
            cmd.args(["-O1", "-g"]);
        }
        cmd.arg("-DBG_STAGING_BYTES=16384")
            .arg(format!("-I{}", root.join("include").display()))
            .arg(format!("-I{}", root.join("src").display()))
            .arg("-c")
            .arg(src)
            .arg("-o")
            .arg(&o);
        run(cmd, &format!("{cc} {src}"));
        objects.push(o);
    }

    let lib = obj.join("libbaogfx.a");
    let _ = std::fs::remove_file(&lib);
    let mut cmd = Command::new(&ar);
    cmd.current_dir(&obj).arg("rcs").arg(&lib);
    for o in &objects {
        cmd.arg(o);
    }
    run(cmd, "ar (baogfx Xous library)");
    lib
}

/// Build a host library from the portable half of the driver plus the stub bus
/// used by the project's own host tests. Allows `cargo test` without hardware.
fn build_host(root: &Path, out: &Path) -> PathBuf {
    let cc = env::var("CC").unwrap_or_else(|_| "cc".into());
    let ar = env::var("AR").unwrap_or_else(|_| "ar".into());
    let obj = out.join("obj-host");
    std::fs::create_dir_all(&obj).unwrap();

    let sources = [
        "src/canvas.c",
        "src/display.c",
        "src/st77xx.c",
        "src/ssd13xx.c",
        "tests/stub_bus.c",
    ];
    let mut objects = Vec::new();
    for src in sources {
        let stem = Path::new(src).file_stem().unwrap().to_string_lossy();
        let o = obj.join(format!("{stem}.o"));
        let mut cmd = Command::new(&cc);
        cmd.current_dir(root)
            .args(["-O1", "-g", "-Wall", "-Wextra"])
            .arg(format!("-I{}", root.join("include").display()))
            .arg(format!("-I{}", root.join("src").display()))
            .arg(format!("-I{}", root.join("tests").display()))
            .arg("-c")
            .arg(src)
            .arg("-o")
            .arg(&o);
        run(cmd, &format!("{cc} {src}"));
        objects.push(o);
    }

    let lib = obj.join("libbaogfx.a");
    let mut cmd = Command::new(&ar);
    cmd.current_dir(&obj).arg("rcs").arg(&lib);
    for o in &objects {
        cmd.arg(o);
    }
    run(cmd, "ar (baogfx host library)");
    lib
}

/// Picolibc supplies snprintf(), which display.c uses for its error messages.
/// Link the Debian/Ubuntu build automatically when it is where we expect it;
/// set BAOGFX_LIBC_DIR to point elsewhere, or BAOGFX_NO_LIBC=1 to opt out.
fn link_picolibc() {
    if env::var_os("BAOGFX_NO_LIBC").is_some() {
        return;
    }
    let candidates = [
        env::var("BAOGFX_LIBC_DIR").ok().map(PathBuf::from),
        Some(PathBuf::from(
            "/usr/lib/picolibc/riscv64-unknown-elf/lib/release/rv32imac/ilp32",
        )),
        Some(PathBuf::from(
            "/usr/lib/picolibc/riscv64-unknown-elf/lib/rv32imac/ilp32",
        )),
    ];
    if let Some(dir) = candidates
        .into_iter()
        .flatten()
        .find(|d| d.join("libc.a").exists())
    {
        println!("cargo:rustc-link-search=native={}", dir.display());
        println!("cargo:rustc-link-lib=static=c");
    }
}

fn run(mut cmd: Command, what: &str) {
    let status = cmd
        .status()
        .unwrap_or_else(|e| panic!("failed to run {what}: {e}"));
    if !status.success() {
        panic!("{what} failed with {status}");
    }
}
