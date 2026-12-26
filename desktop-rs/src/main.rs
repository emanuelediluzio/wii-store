#![cfg_attr(target_os = "windows", windows_subsystem = "windows")]
mod avatars;
mod browse;
mod catalog;
mod covers;
mod disc;
mod friends;
mod home;
mod incoming;
mod library;
mod mods;
mod mods_page;
mod pair;
mod player;
mod preview;
mod riivolution;
mod server;
mod shop;
mod stats;
mod theme;
use eframe::egui;
use server::Session;
use std::{
    fs,
    net::IpAddr,
    path::PathBuf,
    sync::{Arc, Mutex},
};

struct App {
    frames: u32,
    /// Remote Play tab, created the first time it is opened.
    remote: Option<wrp::ui::App>,
    player: player::Player,
    chat: friends::Chat,
    preview: preview::Preview,
    online: bool,
    receive: bool,
    home: PathBuf,
    roots: Vec<PathBuf>,
    ip: IpAddr,
    key: String,
    active: Option<(Arc<Session>, Arc<tiny_http::Server>)>,
    status: String,
}
impl App {
    fn new(home: PathBuf) -> Self {
        stats::open(&home);
        let mut roots: Vec<PathBuf> = fs::read(home.join("folders.json"))
            .ok()
            .and_then(|b| serde_json::from_slice(&b).ok())
            .unwrap_or_default();
        roots.retain(|p| p.is_dir());
        let key = fs::read_to_string(home.join("key"))
            .ok()
            .filter(|s| uuid::Uuid::parse_str(s).is_ok())
            .unwrap_or_else(|| uuid::Uuid::new_v4().simple().to_string());
        let mut preview: preview::Preview = Default::default();
        // WIISTORE_TAB=5 opens a tab at start (for screenshots and tests).
        if let Some(tab) = std::env::var("WIISTORE_TAB").ok().and_then(|t| t.parse().ok()) {
            preview.tab = tab;
        }
        Self {
            frames: 0,
            remote: None,
            preview,
            player: player::Player::new(&home),
            chat: friends::Chat::new(&home),
            online: false,
            receive: false,
            home,
            roots,
            key,
            // WIISTORE_IP hides the real address in screenshots.
            ip: std::env::var("WIISTORE_IP")
                .ok()
                .and_then(|ip| ip.parse().ok())
                .or_else(|| local_ip_address::local_ip().ok())
                .unwrap_or_else(|| [127, 0, 0, 1].into()),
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
        let mut shared = self.roots.clone();
        let inbox = if self.receive {
            let path = self.home.join("From Wii");
            fs::create_dir_all(&path)?;
            if !shared.contains(&path) {
                shared.push(path.clone());
            }
            Some(path)
        } else {
            None
        };
        let made = mods::folder(&self.home);
        if made.is_dir() && !shared.contains(&made) {
            shared.push(made);
        }
        let games = library::scan(&shared);
        let session = Session {
            inbox,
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
    /// Remote Play, started the first time it is needed, with this app's folders and Dolphin.
    fn remote(&mut self, ctx: &egui::Context) -> &mut wrp::ui::App {
        // The rest of the app is in English.
        if self.remote.is_none() && std::env::var_os("WRP_LANG").is_none() {
            std::env::set_var("WRP_LANG", "en");
        }
        let host = wrp::ui::Host {
            folders: player::Player::folders(
                &self.home,
                &self.roots,
                self.preview.destination.as_ref(),
            ),
            dolphin: self.player.dolphin(),
        };
        let remote = self.remote.get_or_insert_with(|| {
            let mut app = wrp::ui::App::with_context(ctx, false);
            // Play time and "now playing" count here as in My games.
            app.on_play(Arc::new(|g, time| match time {
                None => {
                    let platform = if g.gamecube { "gamecube" } else { "wii" };
                    stats::started(&g.id, &g.title, platform);
                    friends::announce(&g.title);
                }
                Some(t) => stats::played(&g.id, t.as_secs()),
            }));
            app
        });
        remote.set_host(ctx, host);
        remote
    }
    fn url(&self) -> String {
        format!("http://{}:8090/{}", self.ip, self.key)
    }
}
/// For checking the window: WIISTORE_SCREENSHOT=<png> saves a picture of it and quits.
fn screenshot(ctx: &egui::Context, frames: &mut u32) {
    let Some(path) = std::env::var_os("WIISTORE_SCREENSHOT") else { return };
    *frames += 1;
    ctx.request_repaint();
    // WIISTORE_FRAMES waits longer, for pages that load from the network.
    let wait = std::env::var("WIISTORE_FRAMES").ok().and_then(|n| n.parse().ok()).unwrap_or(240);
    if *frames == wait {
        ctx.send_viewport_cmd(egui::ViewportCommand::Screenshot(Default::default()));
    }
    let shot = ctx.input(|i| {
        i.events.iter().find_map(|e| match e {
            egui::Event::Screenshot { image, .. } => Some(image.clone()),
            _ => None,
        })
    });
    if let Some(img) = shot {
        let _ = image::save_buffer(
            path,
            img.as_raw(),
            img.width() as u32,
            img.height() as u32,
            image::ColorType::Rgba8,
        );
        ctx.send_viewport_cmd(egui::ViewportCommand::Close);
    }
}

impl eframe::App for App {
    fn update(&mut self, ctx: &egui::Context, _: &mut eframe::Frame) {
        screenshot(ctx, &mut self.frames);
        egui::CentralPanel::default()
            .frame(egui::Frame::NONE)
            .show(ctx, |ui| {
                theme::sky(ui);
                self.preview.navigation(ui, self.active.is_some());
                if self.preview.tab != 4 {
                    self.chat.background(ctx, self.active.as_ref().map(|_| self.ip));
                }
                egui::Frame::new()
                    .inner_margin(egui::Margin::symmetric(28, 14))
                    .show(ui, |ui| {
                        self.preview.transfer(ui);
                        if self.preview.tab == 5 {
                            let remote = self.remote(ctx);
                            egui::ScrollArea::vertical()
                                .auto_shrink([false, false])
                                .show(ui, |ui| {
                                    ui.vertical_centered(|ui| {
                                        ui.set_max_width(ui.available_width().min(980.));
                                        ui.with_layout(
                                            egui::Layout::top_down(egui::Align::Min),
                                            |ui| remote.embedded(ui),
                                        );
                                    });
                                });
                            return;
                        }
                        if self.preview.tab == 4 {
                            let frame = if self.chat.joined() { crate::theme::panel() } else { egui::Frame::NONE };
                            frame.show(ui, |ui| {
                                self.chat.show(
                                    ui,
                                    &self.home,
                                    self.active.as_ref().map(|_| self.ip),
                                );
                            });
                            return;
                        }
                        if self.preview.tab == 3 {
                            self.player.show(
                                ui,
                                &self.home,
                                &self.roots,
                                self.preview.destination.as_ref(),
                            );
                            if let Some(g) = self.player.remote.take() {
                                let game = wrp::games::Game {
                                    id: g.id,
                                    title: g.title,
                                    gamecube: g.platform == "gamecube",
                                    path: g.source,
                                };
                                self.remote(ctx).play_game(ctx, game);
                                self.preview.tab = 5;
                            }
                            return;
                        }
                        if self.preview.store(ui, &self.home, &self.roots) {
                            return;
                        }
                        egui::ScrollArea::vertical()
                            .auto_shrink([false, false])
                            .show(ui, |ui| {
                                ui.vertical_centered(|ui| {
                                    ui.set_max_width(ui.available_width().min(912.));
                                    ui.add_space(12.);
                                    ui.with_layout(
                                        egui::Layout::top_down(egui::Align::Min),
                                        |ui| {
                                            self.library(ui, ctx);
                                            if !self.status.is_empty() {
                                                ui.label(&self.status);
                                            }
                                            ui.add_space(16.);
                                        },
                                    );
                                });
                            });
                    });
            });
    }
}
impl App {
    fn pick(&mut self) {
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
    fn library(&mut self, ui: &mut egui::Ui, ctx: &egui::Context) {
        use theme::*;
        if let Some((session, server)) = self.active.clone() {
            ctx.request_repaint_after(std::time::Duration::from_secs(1));
            panel().show(ui, |ui| {
                ui.set_width(ui.available_width());
                ui.horizontal(|ui| {
                    ui.heading("Connect your Wii");
                    ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                        if ui.add(button("Stop sharing", 160., false)).clicked() {
                            session.online.stop();
                            for _ in 0..4 {
                                server.unblock();
                            }
                            self.active = None;
                            self.status = "Sharing stopped. Active transfers may finish.".into();
                        }
                    });
                });
                ui.label(
                    egui::RichText::new(format!(
                        "On the Wii open Connect a computer and type   {}   code   {}",
                        self.ip,
                        pair::code()
                    ))
                    .size(17.)
                    .strong(),
                );
                let setup_hint =
                    "Or save config.ini in apps/wii-store on SD or USB. Keep this app open.";
                ui.colored_label(MUTED, setup_hint);
                ui.horizontal(|ui| {
                    if ui.add(button("Save config.ini…", 177., true)).clicked() {
                        if let Some(path) = rfd::FileDialog::new()
                            .set_file_name("config.ini")
                            .save_file()
                        {
                            self.status = fs::write(
                                path,
                                format!(
                                    "server = {}\nchat_id = {}\n",
                                    self.url(),
                                    uuid::Uuid::new_v4().simple()
                                ),
                            )
                            .map_or_else(|e| e.to_string(), |_| "Configuration saved.".into());
                        }
                    }
                    if ui.add(button("Copy address", 148., false)).clicked() {
                        ctx.copy_text(self.url());
                        self.status = "Private address copied.".into();
                    }
                });
                if let Some(dir) = &session.inbox {
                    ui.colored_label(MUTED, format!("Game backups · {}", dir.display()));
                }
                ui.collapsing("Show private address", |ui| {
                    ui.monospace(self.url());
                });
                ui.colored_label(BLUE, session.event.lock().unwrap().as_str());
                ui.colored_label(MUTED, format!("Save backups · {}", session.saves.display()));
            });
            ui.add_space(6.);
            panel().show(ui, |ui| {
                ui.set_width(ui.available_width());
                ui.spacing_mut().item_spacing.y = 6.;
                let catalog = session.games.lock().unwrap();
                ui.horizontal(|ui| {
                    ui.heading(format!("Shared games  ·  {}", catalog.games.len()));
                    if session.online.enabled {
                        ui.colored_label(BLUE, "Roms Games Shop enabled");
                    }
                });
                ui.colored_label(
                    MUTED,
                    "Stop and restart sharing to rescan or change folders.",
                );
                if catalog.games.is_empty() && !session.online.enabled {
                    ui.label("No supported images found. Check the folders and disc headers.");
                }
                for g in catalog.games.values() {
                    ui.separator();
                    ui.horizontal(|ui| {
                        ui.monospace(&g.id);
                        ui.add_sized(
                            [ui.available_width() - 265., 26.],
                            egui::Label::new(bold(&g.title, 16.))
                                .truncate()
                                .halign(egui::Align::Min),
                        )
                        .on_hover_text(&g.title);
                        ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                            ui.colored_label(
                                BLUE,
                                match g.state {
                                    "not_prepared" => "Convert on request",
                                    other => other,
                                },
                            );
                            ui.colored_label(MUTED, g.category);
                        });
                    });
                    if !g.error.is_empty() {
                        ui.colored_label(egui::Color32::DARK_RED, &g.error);
                    }
                }
            });
            return;
        }
        let count = self.roots.len();
        panel().show(ui, |ui| {
            ui.set_width(ui.available_width());
            if count == 0 {
                ui.vertical_centered(|ui| {
                    ui.spacing_mut().item_spacing.y = 6.;
                    if ui.ctx().screen_rect().height() >= 760. {
                        folder_hero(ui);
                    }
                    ui.label(bold("Share your library", 29.));
                    ui.colored_label(
                        MUTED,
                        "Choose folders on this computer, then browse their games on your Wii.",
                    );
                    ui.add_space(9.);
                    if ui.add(button("Choose folders…", 220., true)).clicked() {
                        self.pick();
                    }
                });
            } else {
                ui.horizontal(|ui| {
                    ui.heading(format!("Shared folders  ·  {count}"));
                    ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                        if ui.add(button("+  Add folders", 155., false)).clicked() {
                            self.pick();
                        }
                    });
                });
                ui.colored_label(
                    MUTED,
                    "Your Wii can browse these folders and their subfolders.",
                );
                egui::ScrollArea::vertical()
                    .max_height(172.)
                    .show(ui, |ui| {
                        self.roots.retain(|p| {
                            let mut remove = false;
                            ui.separator();
                            ui.horizontal(|ui| {
                                let (r, _) = ui.allocate_exact_size(
                                    egui::vec2(48., 46.),
                                    egui::Sense::hover(),
                                );
                                folder(ui.painter(), r.center(), 0.48);
                                ui.vertical(|ui| {
                                    ui.set_width(ui.available_width() - 114.);
                                    ui.spacing_mut().item_spacing.y = 0.;
                                    ui.add(
                                        egui::Label::new(bold(
                                            p.file_name()
                                                .unwrap_or(p.as_os_str())
                                                .to_string_lossy(),
                                            17.,
                                        ))
                                        .truncate(),
                                    );
                                    ui.add(
                                        egui::Label::new(
                                            egui::RichText::new(p.display().to_string())
                                                .color(MUTED),
                                        )
                                        .truncate(),
                                    )
                                    .on_hover_text(p.display().to_string());
                                });
                                remove = ui.button("Remove").clicked();
                            });
                            !remove
                        });
                    });
            }
        });
        ui.add_space(6.);
        panel().show(ui, |ui| {
            ui.set_width(ui.available_width());
            ui.horizontal(|ui| {
                let (r, _) = ui.allocate_exact_size(egui::vec2(46., 46.), egui::Sense::hover());
                ui.painter().circle_filled(r.center(), 23., PALE);
                shop_icon(ui.painter(), r.center(), BLUE, PALE);
                ui.vertical(|ui| {
                    ui.spacing_mut().item_spacing.y = 2.;
                    ui.label(bold("Roms Games Shop", 18.));
                    ui.colored_label(
                        MUTED,
                        "Allow shop access on your Wii, even without a shared folder.",
                    );
                });
                ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                    let label = if self.online { "Turn off" } else { "Turn on" };
                    let toggle = egui::Button::new(bold(label, 15.).color(if self.online {
                        WHITE
                    } else {
                        MUTED
                    }))
                    .min_size(egui::vec2(112., 36.))
                    .fill(if self.online { BLUE } else { PALE })
                    .corner_radius(18);
                    if ui
                        .add(toggle)
                        .on_hover_text("Toggle shop access on the Wii")
                        .clicked()
                    {
                        self.online = !self.online;
                    }
                });
            });
            if self.online {
                let notice =
                    "Allow temporary space. Only download games you have permission to use.";
                ui.colored_label(MUTED, notice);
            }
            ui.separator();
            ui.horizontal(|ui| {
                let (r, _) = ui.allocate_exact_size(egui::vec2(46., 46.), egui::Sense::hover());
                let p = ui.painter();
                p.circle_filled(r.center(), 23., PALE);
                let c = r.center() + egui::vec2(0., 8.);
                p.circle_filled(c, 2.4, BLUE);
                for radius in [8., 14., 20.] {
                    let points = (0..=20)
                        .map(|i| {
                            let a = (i as f32 - 10.) * 0.072;
                            c + egui::vec2(a.sin(), -a.cos()) * radius
                        })
                        .collect();
                    p.add(egui::Shape::line(points, egui::Stroke::new(2.6_f32, BLUE)));
                }
                ui.vertical(|ui| {
                    ui.spacing_mut().item_spacing.y = 2.;
                    ui.label(bold("Network address", 18.));
                    ui.colored_label(MUTED, "Connect both devices to the same private network.");
                });
                ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                    egui::ComboBox::from_id_salt("network")
                        .width(176.)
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
            });
        });
        ui.checkbox(
            &mut self.receive,
            "Allow game backups from Wii and share the From Wii folder",
        );
        if self.receive {
            ui.colored_label(MUTED, self.home.join("From Wii").display().to_string());
        }
        ui.add_space(8.);
        ui.horizontal(|ui| {
            ui.vertical(|ui| {
                ui.set_width(ui.available_width() - 243.);
                ui.spacing_mut().item_spacing.y = 2.;
                ui.colored_label(
                    INK,
                    "Anyone with the private link can read games and saves and add backups.",
                );
                ui.colored_label(MUTED, "Cover lookups send game IDs to GameTDB.");
            });
            if ui
                .add_enabled(
                    self.online || self.receive || !self.roots.is_empty(),
                    button("Start sharing", 222., true),
                )
                .on_disabled_hover_text("Choose a folder, allow backups or enable the shop first.")
                .clicked()
            {
                self.status = self
                    .start()
                    .err()
                    .map(|e| e.to_string())
                    .unwrap_or_default();
            }
        });
    }
}
fn main() -> eframe::Result {
    let options = eframe::NativeOptions {
        viewport: egui::ViewportBuilder::default()
            .with_inner_size([1100., 790.])
            .with_min_inner_size([1020., 670.])
            .with_icon(
                eframe::icon_data::from_png_bytes(include_bytes!("../assets/logo.png"))
                    .expect("Wii Store icon"),
            )
            .with_drag_and_drop(false),
        ..Default::default()
    };
    eframe::run_native(
        "Wii Store",
        options,
        Box::new(|cc| {
            theme::setup(&cc.egui_ctx);
            let home = std::env::var_os("WIISTORE_HOME").map(PathBuf::from).unwrap_or_else(|| {
                dirs::data_local_dir()
                    .expect("No app data directory")
                    .join("WiiStore")
            });
            Ok(Box::new(App::new(home)))
        }),
    )
}

#[cfg(test)]
mod tests;
