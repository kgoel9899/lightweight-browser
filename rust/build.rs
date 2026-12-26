//! Puts the icon, the version and the manifest into the program.
fn main() {
    println!("cargo:rerun-if-changed=res");
    println!("cargo:rerun-if-changed=../shared");
    embed_resource::compile("res/app.rc", embed_resource::NONE).manifest_required().unwrap();
}
