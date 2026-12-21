#![cfg_attr(target_os = "windows", windows_subsystem = "windows")]
mod browse;
mod catalog;
mod covers;
mod library;
mod preview;
mod server;
mod shop;
use eframe::egui;
use server::Session;
use std::{
    fs,
    net::IpAddr,
    path::PathBuf,
    sync::{Arc, Mutex},
};

struct App {
    preview: preview::Preview,
    online: bool,
    home: PathBuf,
    roots: Vec<PathBuf>,
    ip: IpAddr,
    key: String,
    active: Option<(Arc<Session>, Arc<tiny_http::Server>)>,
    status: String,
}
impl App {
    fn new(home: PathBuf) -> Self {
        let mut roots: Vec<PathBuf> = fs::read(home.join("folders.json"))
            .ok()
            .and_then(|b| serde_json::from_slice(&b).ok())
            .unwrap_or_default();
        roots.retain(|p| p.is_dir());
        let key = fs::read_to_string(home.join("key"))
            .ok()
            .filter(|s| uuid::Uuid::parse_str(s).is_ok())
            .unwrap_or_else(|| uuid::Uuid::new_v4().simple().to_string());
        Self {
            preview: Default::default(),
            online: false,
            home,
            roots,
            key,
            ip: local_ip_address::local_ip().unwrap_or_else(|_| [127, 0, 0, 1].into()),
            active: None,
            status: String::new(),
        }
    }
    fn start(&mut self) -> std::io::Result<()> {
        fs::create_dir_all(&self.home)?;
        fs::write(
            self.home.join("folders.json"),
            serde_json::to_vec(&self.roots)?,
        )?;
        fs::write(self.home.join("key"), &self.key)?;
        let games = library::scan(&self.roots);
        let session = Session {
            online: catalog::Online::new(self.online),
            covers: covers::Covers::new(self.home.join("covers-3d")),
            games: Mutex::new(games),
            key: self.key.clone(),
            saves: self.home.join("saves"),
            event: Mutex::new("Waiting for your Wii".into()),
        };
        self.active = Some(session.start(self.ip)?);
        Ok(())
    }
    fn url(&self) -> String {
        format!("http://{}:8090/{}", self.ip, self.key)
    }
}
impl eframe::App for App {
    fn update(&mut self, ctx: &egui::Context, _: &mut eframe::Frame) {
        let blue = egui::Color32::from_rgb(0, 102, 190);
        egui::CentralPanel::default()
            .frame(
                egui::Frame::new()
                    .inner_margin(18)
                    .fill(egui::Color32::from_rgb(233, 246, 255)),
            )
            .show(ctx, |ui| self.panel(ui, ctx, blue));
    }
}
impl App {
    fn panel(&mut self, ui: &mut egui::Ui, ctx: &egui::Context, blue: egui::Color32) {
        ui.spacing_mut().item_spacing = egui::vec2(10., 10.);
        ui.add_space(8.);
        ui.horizontal(|ui| {
            ui.heading(egui::RichText::new("Wii Store").size(30.).strong());
            self.preview.tabs(ui);

            ui.label(
                egui::RichText::new(if self.active.is_some() {
                    "●  SHARING"
                } else {
                    "○  OFFLINE"
                })
                .color(blue),
            );
        });
        ui.separator();
        self.preview.transfer(ui);
        if self.preview.store(ui, &self.home, &self.roots) {
            return;
        }
        if let Some((session, server)) = self.active.clone() {
            ctx.request_repaint_after(std::time::Duration::from_secs(1));
            ui.label("Use this server address in apps/wii-store/config.ini on SD or USB");
            ui.monospace(self.url());
            let mut stop = false;
            ui.horizontal(|ui| {
                if ui.button("Save config.ini…").clicked() {
                    if let Some(path) = rfd::FileDialog::new()
                        .set_file_name("config.ini")
                        .save_file()
                    {
                        self.status = fs::write(path, format!("server = {}\n", self.url()))
                            .map_or_else(|e| e.to_string(), |_| "Configuration saved.".into());
                    }
                }
                if ui.button("Copy address").clicked() {
                    ctx.copy_text(self.url());
                }
                stop = ui.button("Stop sharing").clicked();
            });
            ui.colored_label(blue, session.event.lock().unwrap().as_str());
            ui.label(format!("Save backups: {}", session.saves.display()));
            ui.separator();
            let catalog = session.games.lock().unwrap();
            let games = &catalog.games;
            ui.heading(format!("Library  ·  {} games", games.len()));
            ui.weak("Stop and restart sharing to rescan or change folders.");
            if session.online.enabled {
                ui.label("Roms Games Shop enabled on your Wii.");
            }
            if games.is_empty() && !session.online.enabled {
                ui.label("No supported images found. Check the folders and disc headers.");
            }
            egui::ScrollArea::vertical()
                .max_height(310.)
                .show(ui, |ui| {
                    for g in games.values() {
                        ui.horizontal(|ui| {
                            ui.monospace(&g.id);
                            ui.strong(&g.title);
                            ui.label(g.category);
                            ui.colored_label(
                                blue,
                                match g.state {
                                    "not_prepared" => "Convert on request",
                                    other => other,
                                },
                            );
                        });
                        if !g.error.is_empty() {
                            ui.colored_label(egui::Color32::LIGHT_RED, &g.error);
                        }
                    }
                });
            drop(catalog);
            if stop {
                session.online.stop();
                for _ in 0..4 {
                    server.unblock();
                }
                self.active = None;
                self.status = "Sharing stopped. Active transfers may finish.".into();
            }
        } else {
            ui.heading("Share your library");
            ui.label("Choose the folders your Wii can browse. Select games on the console.");
            ui.weak("Subfolders are included. Only folders and supported games are visible.");
            if ui.button("Choose folders…").clicked() {
                for path in rfd::FileDialog::new()
                    .set_title("Share folders with your Wii")
                    .pick_folders()
                    .unwrap_or_default()
                {
                    if path.is_dir() && !self.roots.contains(&path) {
                        self.roots.push(path);
                    }
                }
            }
            egui::ScrollArea::vertical()
                .max_height(220.)
                .show(ui, |ui| {
                    self.roots.retain(|p| {
                        ui.horizontal(|ui| {
                            let remove = ui.small_button("Remove").clicked();
                            ui.label(p.display().to_string());
                            !remove
                        })
                        .inner
                    });
                });
            ui.separator();
            ui.horizontal(|ui| {
                ui.label("Network address");
                egui::ComboBox::from_id_salt("network")
                    .selected_text(self.ip.to_string())
                    .show_ui(ui, |ui| {
                        for (name, ip) in
                            local_ip_address::list_afinet_netifas().unwrap_or_default()
                        {
                            if ip.is_ipv4() {
                                ui.selectable_value(&mut self.ip, ip, format!("{name}  {ip}"));
                            }
                        }
                    });
            });
            ui.checkbox(&mut self.online, "Enable Roms Games Shop on the Wii");
            if self.online {
                ui.weak("Downloads use temporary disk space. Only download titles you have rights to use.");
            }
            ui.weak("Cover lookups send game IDs to GameTDB.");
            ui.weak("Use a trusted private network. Anyone with the address can read games and saves and add backups.");
            if ui
                .add_enabled(
                    self.online || !self.roots.is_empty(),
                    egui::Button::new(
                        egui::RichText::new("Start sharing").color(egui::Color32::WHITE),
                    )
                    .fill(blue)
                    .min_size(egui::vec2(156., 36.)),
                )
                .clicked()
            {
                self.status = self
                    .start()
                    .err()
                    .map(|e| e.to_string())
                    .unwrap_or_default();
            }
        }
        ui.label(&self.status);
    }
}
fn main() -> eframe::Result {
    let options = eframe::NativeOptions {
        viewport: egui::ViewportBuilder::default()
            .with_inner_size([1050., 790.])
            .with_min_inner_size([915., 670.])
            .with_drag_and_drop(false),
        ..Default::default()
    };
    eframe::run_native(
        "Wii Store",
        options,
        Box::new(|cc| {
            cc.egui_ctx.set_visuals(egui::Visuals::light());
            Ok(Box::new(App::new(
                dirs::data_local_dir()
                    .expect("No app data directory")
                    .join("WiiStore"),
            )))
        }),
    )
}

#[cfg(test)]
mod tests;
