fn main() {
    #[cfg(windows)]
    {
        println!("cargo:rerun-if-changed=assets/WiiStore.ico");
        winresource::WindowsResource::new()
            .set_icon("assets/WiiStore.ico")
            .compile()
            .expect("Embed Wii Store icon");
    }
}
