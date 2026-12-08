// SPDX-License-Identifier: GPL-2.0-or-later
// Built for WebAssembly (wasm32-wasip1, the page's lifter: docs/building-in-the-page.md) there are no threads to give
// a larger stack (src/main.rs): the main stack is made 256 MiB instead, by the link. The backwards walk to a jump
// table's bound is recursive.
fn main() {
    if std::env::var("CARGO_CFG_TARGET_FAMILY").is_ok_and(|f| f.split(',').any(|x| x == "wasm")) {
        println!("cargo:rustc-link-arg=-zstack-size=268435456");
    }
}
