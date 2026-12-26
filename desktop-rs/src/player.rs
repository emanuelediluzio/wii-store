use crate::{covers, library, stats, theme};
use eframe::egui::{self, ColorImage, TextureHandle, Ui};
use rodio::{Decoder, OutputStream, Sink, Source};
use std::{
    collections::HashMap,
    fs, io,
    path::{Path, PathBuf},
    process::Command,
    sync::mpsc,
};

type Results = mpsc::Receiver<Vec<library::Game>>;
type Art = mpsc::Receiver<(String, Option<ColorImage>)>;
#[derive(Default)]
pub struct Player {
    games: Vec<library::Game>,
    scan: Option<Results>,
    art: Option<Art>,
    images: HashMap<String, TextureHandle>,
    query: String,
    platform: usize,
    initialized: bool,
    emulator: Option<PathBuf>,
    status: String,
    playing: Option<(OutputStream, Sink)>,
    volume: f32,
    detail: Option<String>,
    mods: Option<crate::mods_page::Page>,
    /// A mod made a new game: look again when leaving its page.
    stale: bool,
    /// "Play with Wii saves" was pressed: main.rs hands the game to Remote Play.
    pub(crate) remote: Option<library::Game>,
}
fn find() -> Option<PathBuf> {
    let mut paths = vec![
        PathBuf::from("/Applications/Dolphin.app/Contents/MacOS/Dolphin"),
        PathBuf::from(r"C:\Program Files\Dolphin\Dolphin.exe"),
    ];
    if let Some(home) = dirs::home_dir() {
        paths.push(home.join("Applications/Dolphin.app/Contents/MacOS/Dolphin"))
    }
    for dir in std::env::split_paths(&std::env::var_os("PATH").unwrap_or_default()) {
        if dir.is_absolute() {
            paths.push(dir.join(if cfg!(windows) {
                "Dolphin.exe"
            } else {
                "dolphin-emu"
            }));
        }
    }
    paths.into_iter().find(|p| p.is_file())
}
/// Starts Dolphin; when `game` is given, the session and its length are recorded and
/// the room you joined is told what you are playing.
pub fn launch(exe: &Path, path: &Path, game: Option<&library::Game>) -> io::Result<()> {
    if !exe.is_file() || !path.is_file() {
        return Err(io::Error::other(
            "Choose Dolphin and an existing game file.",
        ));
    }
    let mut child = Command::new(exe).arg("-e").arg(path).spawn()?;
    let id = game.map(|g| {
        stats::started(&g.id, &g.title, g.platform);
        crate::friends::announce(&g.title);
        g.id.clone()
    });
    let began = std::time::Instant::now();
    std::thread::spawn(move || {
        let _ = child.wait();
        if let Some(id) = id {
            stats::played(&id, began.elapsed().as_secs());
        }
    });
    Ok(())
}
impl Player {
    pub fn new(home: &Path) -> Self {
        Self {
            volume: 0.24,
            // WIISTORE_GAME=RMCP01 opens a game's page at start (for screenshots).
            detail: std::env::var("WIISTORE_GAME").ok(),
            emulator: fs::read_to_string(home.join("dolphin.txt"))
                .ok()
                .map(PathBuf::from)
                .filter(|p| p.is_file())
                .or_else(find),
            ..Default::default()
        }
    }
    /// Dolphin, as chosen in My games.
    pub fn dolphin(&self) -> Option<PathBuf> {
        self.emulator.clone()
    }
    /// The folders My games shows, which Remote Play shows too.
    pub fn folders(home: &Path, roots: &[PathBuf], dest: Option<&PathBuf>) -> Vec<PathBuf> {
        let mut dirs = roots.to_vec();
        if let Some(dir) = dest {
            if !dirs.contains(dir) {
                dirs.push(dir.clone())
            }
        }
        dirs.push(home.join("From Wii"));
        dirs.push(crate::mods::folder(home));
        dirs
    }
    fn scan(&mut self, roots: Vec<PathBuf>, home: &Path) {
        let dir = home.join("covers-3d");
        let (tx, rx) = mpsc::channel();
        self.scan = Some(rx);
        let (send, recv) = mpsc::channel();
        self.art = Some(recv);
        self.initialized = true;
        std::thread::spawn(move || {
            let mut games: Vec<_> = library::scan(&roots).games.into_values().collect();
            games.sort_by_key(|g| g.title.to_lowercase());
            let ids: Vec<_> = games
                .iter()
                .map(|g| (g.id.clone(), g.cover_id().to_owned()))
                .collect();
            if tx.send(games).is_err() {
                return;
            }
            for (id, cover) in ids {
                let p = dir.join(format!("{cover}.png"));
                let img = fs::read(&p)
                    .ok()
                    .or_else(|| covers::fetch(&p, &cover))
                    .and_then(|b| image::load_from_memory(&b).ok())
                    .map(|im| {
                        let v = im.thumbnail(176, 240).to_rgba8();
                        ColorImage::from_rgba_unmultiplied(
                            [v.width() as usize, v.height() as usize],
                            v.as_raw(),
                        )
                    });
                if send.send((id, img)).is_err() {
                    break;
                }
            }
        });
    }
    fn play(&mut self, custom: Option<PathBuf>) -> Result<(), Box<dyn std::error::Error>> {
        let (stream, handle) = OutputStream::try_default()?;
        let sink = Sink::try_new(&handle)?;
        sink.set_volume(self.volume);
        if let Some(p) = custom {
            let file = std::io::BufReader::new(fs::File::open(p)?);
            sink.append(Decoder::new_looped(file)?);
        } else {
            let data = include_bytes!("../../wii/assets/menu.pcm")
                .chunks_exact(2)
                .map(|p| i16::from_be_bytes([p[0], p[1]]))
                .collect::<Vec<_>>();
            sink.append(rodio::buffer::SamplesBuffer::new(1, 16000, data).repeat_infinite());
        }
        self.playing = Some((stream, sink));
        Ok(())
    }
    pub fn show(&mut self, ui: &mut Ui, home: &Path, roots: &[PathBuf], dest: Option<&PathBuf>) {
        if let Some(page) = &mut self.mods {
            if page.show(ui, &mut self.stale) {
                self.mods = None;
                if std::mem::take(&mut self.stale) {
                    self.initialized = false;
                    self.detail = None;
                }
            }
            return;
        }
        ui.spacing_mut().item_spacing = egui::vec2(14., 16.);
        theme::panel()
            .inner_margin(egui::Margin::symmetric(20, 16))
            .show(ui, |ui| {
                ui.set_width(ui.available_width());
                ui.spacing_mut().item_spacing = egui::vec2(12., 12.);
                ui.spacing_mut().interact_size.y = 36.;
                ui.horizontal(|ui| {
                    ui.label(theme::bold("My games", 25.).color(theme::INK));
                    ui.add_space((ui.available_width() - 430.).max(0.));
                    if ui.button("Refresh").clicked() || !self.initialized {
                        self.scan(Self::folders(home, roots, dest), home);
                    }
                    if ui.button("Choose Dolphin…").clicked() {
                        if let Some(mut f) = rfd::FileDialog::new().pick_file() {
                            if f.extension().is_some_and(|s| s == "app") {
                                f = f.join("Contents/MacOS/Dolphin")
                            }
                            if f.is_file() {
                                let _ = fs::create_dir_all(home);
                                let _ = fs::write(
                                    home.join("dolphin.txt"),
                                    f.to_string_lossy().as_bytes(),
                                );
                                self.emulator = Some(f);
                                self.status.clear();
                            }
                        }
                    }
                    if ui.add(theme::segment("Open game…", 132., true)).clicked() {
                        if let Some(path) = rfd::FileDialog::new()
                            .add_filter(
                                "Game",
                                &["iso", "wbfs", "rvz", "gcz", "ciso", "dol", "elf"],
                            )
                            .pick_file()
                        {
                            self.start(&path, None);
                        }
                    }
                });
                ui.horizontal(|ui| {
                    ui.add(
                        egui::TextEdit::singleline(&mut self.query)
                            .desired_width((ui.available_width() - 346.).max(120.))
                            .hint_text("Search your library"),
                    );
                    for (i, p) in ["All", "Wii", "GameCube"].iter().enumerate() {
                        if ui.add(theme::segment(p, 96., self.platform == i)).clicked() {
                            self.platform = i;
                        }
                    }
                });
            });
        egui::ScrollArea::vertical()
            .id_salt("library-content")
            .auto_shrink([false, false])
            .show(ui, |ui| self.library_content(ui, home));
    }

    fn library_content(&mut self, ui: &mut Ui, home: &Path) {
        theme::panel()
            .inner_margin(egui::Margin::symmetric(20, 12))
            .show(ui, |ui| {
                ui.set_width(ui.available_width());
                ui.spacing_mut().item_spacing = egui::vec2(12., 8.);
                ui.spacing_mut().interact_size.y = 34.;
                ui.horizontal_wrapped(|ui| {
                    ui.label(theme::bold("Menu music", 16.).color(theme::INK));
                    if ui.button("Wii Store").clicked() {
                        self.status = self
                            .play(None)
                            .err()
                            .map(|e| e.to_string())
                            .unwrap_or_default();
                    }
                    if ui.button("MP3 / WAV…").clicked() {
                        if let Some(p) = rfd::FileDialog::new()
                            .add_filter("Audio", &["wav", "mp3"])
                            .pick_file()
                        {
                            self.status = self
                                .play(Some(p))
                                .err()
                                .map(|e| e.to_string())
                                .unwrap_or_default();
                        }
                    }
                    if ui.button("Off").clicked() {
                        self.playing = None;
                    }
                    ui.add(egui::Slider::new(&mut self.volume, 0.0..=1.0).show_value(false));
                    if let Some((_, sink)) = &self.playing {
                        sink.set_volume(self.volume);
                    }
                });
            });
        if self.scan.is_some() || self.art.is_some() {
            ui.ctx()
                .request_repaint_after(std::time::Duration::from_millis(150));
        }
        if let Some(Ok(games)) = self.scan.as_ref().map(|r| r.try_recv()) {
            self.games = games;
            self.scan = None;
        }
        if let Some(r) = &self.art {
            loop {
                match r.try_recv() {
                    Ok((id, Some(img))) => {
                        self.images.insert(
                            id.clone(),
                            ui.ctx().load_texture(id, img, Default::default()),
                        );
                    }
                    Ok(_) => (),
                    Err(mpsc::TryRecvError::Disconnected) => {
                        self.art = None;
                        break;
                    }
                    Err(_) => break,
                }
            }
        }
        if !self.status.is_empty() {
            ui.label(&self.status);
        }
        if self.scan.is_some() {
            ui.spinner();
        } else if self.games.is_empty() {
            ui.add_space(6.);
            ui.vertical_centered(|ui| {
                ui.set_max_width(680.);
                theme::panel().inner_margin(egui::Margin::symmetric(30,22)).show(ui, |ui| {
                    ui.set_width(ui.available_width());
                    ui.vertical_centered(|ui| {
                        ui.spacing_mut().item_spacing.y = 10.;
                        theme::folder_hero(ui);
                        ui.label(theme::bold("Your Wii and GameCube library",24.).color(theme::INK));
                        ui.colored_label(theme::MUTED, "Choose folders in Shared folders, then refresh to see your games here.");
                        ui.colored_label(theme::MUTED, "You can also open a game directly in Dolphin.");
                    });
                });
            });
        }
        let mut selected = None;
        if let Some(id) = self.detail.clone() {
            if let Some(g) = self.games.iter().find(|g| g.id == id).cloned() {
                // WIISTORE_MODS=<mod id, or 1 for the list> opens its mods at start (for screenshots).
                if let Ok(id) = std::env::var("WIISTORE_MODS") {
                    std::env::remove_var("WIISTORE_MODS");
                    self.mods = Some(crate::mods_page::Page::open(&g, home, id));
                }
                self.game_detail(ui, &g, home);
                return;
            }
            if self.scan.is_none() {
                self.detail = None;
            }
        }
        let q = self.query.to_lowercase();
        ui.scope(|ui| {
            let visible: Vec<_> = self
                .games
                .iter()
                .filter(|g| {
                    (self.platform == 0 || g.platform == ["", "wii", "gamecube"][self.platform])
                        && g.title.to_lowercase().contains(&q)
                })
                .collect();
            let columns = (ui.available_width() / 199.).floor().max(1.) as usize;
            for row in visible.chunks(columns) {
                ui.horizontal_top(|ui| {
                    for g in row {
                        ui.allocate_ui_with_layout(
                            egui::vec2(184., 278.),
                            egui::Layout::top_down(egui::Align::Center),
                            |ui| {
                                theme::panel().inner_margin(12).show(ui, |ui| {
                                    ui.vertical_centered(|ui| {
                                        ui.set_width(158.);
                                        let art = if let Some(img) = self.images.get(&g.id) {
                                            ui.add(
                                                egui::Image::new(img)
                                                    .fit_to_exact_size(egui::vec2(132., 180.))
                                                    .sense(egui::Sense::click()),
                                            )
                                        } else {
                                            ui.allocate_ui(egui::vec2(132., 180.), |ui| {
                                                ui.centered_and_justified(|ui| ui.heading(&g.id));
                                            })
                                            .response
                                            .interact(egui::Sense::click())
                                        };
                                        let name = ui
                                            .add(
                                                egui::Label::new(&g.title)
                                                    .truncate()
                                                    .sense(egui::Sense::click()),
                                            )
                                            .on_hover_text(&g.title);
                                        let e = stats::get(&g.id);
                                        let line = if e.rating > 0 {
                                            stats::stars(e.rating)
                                        } else if e.sessions > 0 {
                                            stats::duration(e.seconds)
                                        } else {
                                            "Details".into()
                                        };
                                        let more = ui.add(
                                            egui::Label::new(
                                                egui::RichText::new(line)
                                                    .color(if e.rating > 0 {
                                                        egui::Color32::from_rgb(240, 166, 0)
                                                    } else {
                                                        theme::BLUE
                                                    })
                                                    .size(if e.rating > 0 { 17. } else { 13. }),
                                            )
                                            .sense(egui::Sense::click()),
                                        );
                                        if art.clicked() || name.clicked() || more.clicked() {
                                            self.detail = Some(g.id.clone());
                                        }
                                        art.on_hover_cursor(egui::CursorIcon::PointingHand);
                                        if ui
                                            .add(theme::button("Play in Dolphin", 148., true))
                                            .clicked()
                                        {
                                            selected = Some((*g).clone())
                                        }
                                    });
                                });
                            },
                        );
                    }
                });
            }
        });
        if let Some(g) = selected {
            self.start(&g.source.clone(), Some(&g))
        }
    }
    fn game_detail(&mut self, ui: &mut Ui, g: &library::Game, home: &Path) {
        if ui.button("‹   Back to My games").clicked() {
            self.detail = None;
            return;
        }
        let e = stats::get(&g.id);
        theme::panel().inner_margin(18).show(ui, |ui| {
            ui.horizontal(|ui| {
                if let Some(img) = self.images.get(&g.id) {
                    ui.add(egui::Image::new(img).fit_to_exact_size(egui::vec2(220., 300.)));
                } else {
                    ui.allocate_ui(egui::vec2(220., 300.), |ui| {
                        ui.centered_and_justified(|ui| ui.heading(&g.id));
                    });
                }
                ui.add_space(20.);
                ui.vertical(|ui| {
                    ui.label(
                        egui::RichText::new(if g.platform == "gamecube" {
                            "GAMECUBE"
                        } else {
                            "WII"
                        })
                        .color(theme::BLUE)
                        .size(14.)
                        .strong(),
                    );
                    ui.label(theme::bold(&g.title, 27.));
                    ui.add_space(10.);
                    ui.label(egui::RichText::new("Your rating").color(theme::MUTED).size(14.));
                    ui.horizontal(|ui| {
                        for i in 1..=5u8 {
                            let on = i <= e.rating;
                            let star = egui::Button::new(
                                egui::RichText::new(if on { "★" } else { "☆" })
                                    .size(30.)
                                    .color(if on {
                                        egui::Color32::from_rgb(255, 184, 28)
                                    } else {
                                        theme::MUTED
                                    }),
                            )
                            .frame(false);
                            if ui.add(star).on_hover_text(format!("{i} of 5")).clicked() {
                                let r = if e.rating == i { 0 } else { i };
                                stats::rate(&g.id, &g.title, g.platform, r);
                            }
                        }
                    });
                    ui.add_space(10.);
                    ui.label(egui::RichText::new("Progress").color(theme::MUTED).size(14.));
                    ui.label(egui::RichText::new(stats::summary(&e)).size(17.).color(theme::INK));
                    ui.add_space(18.);
                    ui.horizontal(|ui| {
                        if ui.add(theme::button("Play in Dolphin", 190., true)).clicked() {
                            self.start(&g.source.clone(), Some(g));
                        }
                        if ui.add(theme::button("Play with Wii saves", 220., false)).clicked() {
                            self.remote = Some(g.clone());
                        }
                        if g.platform == "wii" && g.base.is_empty() && ui.add(theme::button("Mods", 100., false)).clicked() {
                            self.mods = Some(crate::mods_page::Page::new(g, home));
                        }
                    });
                    ui.colored_label(
                        theme::MUTED,
                        "With Wii saves: Remote Play gets your progress from the Wii and sends it back.",
                    );
                    if !self.status.is_empty() {
                        ui.label(&self.status);
                    }
                });
            });
        });
    }
    fn start(&mut self, p: &Path, game: Option<&library::Game>) {
        self.status = match &self.emulator {
            None => "Choose the Dolphin executable first.".into(),
            Some(exe) => launch(exe, p, game)
                .map(|_| "Dolphin started".to_string())
                .unwrap_or_else(|e| e.to_string()),
        };
    }
}
