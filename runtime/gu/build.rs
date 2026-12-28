fn main() {
    println!("cargo:rerun-if-changed=layout.ld");
    println!("cargo:rustc-link-arg=-Tlayout.ld");
    println!("cargo:rustc-link-arg=--oformat=binary");
}
