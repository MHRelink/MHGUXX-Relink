fn main() {
    println!("cargo:rerun-if-changed=layout.ld");
    println!("cargo:rustc-link-arg-bin=relink-gu=-Tlayout.ld");
    println!("cargo:rustc-link-arg-bin=relink-gu=--oformat=binary");
}
