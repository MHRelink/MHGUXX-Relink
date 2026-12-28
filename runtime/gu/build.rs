use std::{env, path::PathBuf, process::Command};

// These controllers run in the ARM guest, never as host or third-party libraries.
fn compile(port: &str, sources: &[&str]) {
    let feature = port.replace('-', "_").to_ascii_uppercase();
    if env::var_os(format!("CARGO_FEATURE_{feature}")).is_none() {
        return;
    }
    let root = "src/ports/handoff";
    let assets =
        PathBuf::from(env::var_os("RELINK_GU_ASSETS").expect("import --frontier-handoff first"))
            .join(port)
            .join("target/assets");
    println!("cargo:rerun-if-env-changed=RELINK_GU_ASSETS");
    println!("cargo:rerun-if-env-changed=GU_CLANG");
    println!("cargo:rerun-if-changed={root}");
    println!("cargo:rerun-if-changed={}", assets.display());
    let out = PathBuf::from(env::var_os("OUT_DIR").unwrap());
    let clang = env::var_os("GU_CLANG").unwrap_or_else(|| "clang".into());
    for src in sources {
        let obj = out.join(format!("{}.o", src.replace('/', "_")));
        let status = Command::new(&clang)
            .args([
                "--target=arm-none-eabi",
                "-march=armv7-a",
                "-marm",
                "-mfloat-abi=softfp",
                "-mfpu=vfpv3",
                "-std=c11",
                "-Os",
                "-ffreestanding",
                "-fno-stack-protector",
                "-fno-strict-aliasing",
                "-fno-delete-null-pointer-checks",
                "-ffunction-sections",
                "-fdata-sections",
                "-Werror",
                "-iquote",
                root,
                "-iquote",
            ])
            .arg(&assets)
            .arg("-c")
            .arg(format!("{root}/{src}"))
            .arg("-o")
            .arg(&obj)
            .status()
            .expect("set GU_CLANG to an ARM-capable Clang executable");
        assert!(status.success(), "failed to compile {port}: {src}");
        println!("cargo:rustc-link-arg={}", obj.display());
    }
}

fn main() {
    compile(
        "hammer-extreme",
        &["hammer/hit.c", "hammer/s4_runtime/runtime.c"],
    );
    compile("hunting-horn-extreme", &["horn/cn_runtime/impact/turn25.c"]);
    compile(
        "lance-extreme",
        &[
            "lance/attack_adapter/lance_attack.c",
            "lance/guard_events/guard_charge.c",
            "lance/guard_events/guard_point.c",
            "lance/guard_events/lance_guard_events.c",
            "lance/guard_stock.c",
            "lance/lance_area_guard.c",
            "lance/lance_combat.c",
            "lance/lance_hud.c",
            "lance/lance_input.c",
            "lance/lance_motion.c",
            "lance/lance_run_gesture.c",
            "lance/lance_run_stamina.c",
            "lance/lance_style.c",
            "lance/lance_timeline.c",
            "lance/lance_transition.c",
            "lance/stock_adapter/stock_adapter.c",
        ],
    );
    println!("cargo:rerun-if-changed=layout.ld");
    println!("cargo:rustc-link-arg=-Tlayout.ld");
    println!("cargo:rustc-link-arg=--oformat=binary");
}
