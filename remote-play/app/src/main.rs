//! Wii Remote Play on its own window.
#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]
use eframe::egui;
use wrp::ui::{App, ICON};

fn main() -> eframe::Result {
    let mut window = egui::ViewportBuilder::default().with_title("Wii Remote Play").with_inner_size([980.0, 680.0]).with_min_inner_size([760.0, 480.0]);
    if let Ok(icon) = eframe::icon_data::from_png_bytes(ICON) {
        window = window.with_icon(icon);
    }
    let options = eframe::NativeOptions { viewport: window, ..Default::default() };
    eframe::run_native("wii-remote-play", options, Box::new(|cc| Ok(Box::new(App::new(cc)))))
}
