//! The window: your games, the state of the Wii, and one button to play.
//! `App` runs on its own (main.rs) or inside another egui app (`App::embedded`),
//! as the Remote Play tab of the Wii Store desktop app does.
use eframe::egui::{
    self, vec2, Align, Align2, Button, Color32, CornerRadius, FontId, Frame, Layout, Margin, RichText, Sense, Stroke,
    TextureHandle, Ui,
};
use std::collections::HashMap;
use std::io::Read;
use std::path::PathBuf;
use std::process::{Command, Stdio};
use std::sync::atomic::Ordering::Relaxed;
use std::sync::mpsc::{channel, Receiver, Sender};
use std::sync::{Arc, Mutex, OnceLock};
use std::thread;
use std::time::{Duration, Instant, SystemTime, UNIX_EPOCH};
use crate::api::{Server, Status, WiiGame};
use crate::games::{scan, Game};
use crate::session::{End, Hook, Session, State, Step, WAKE_TIMEOUT};
use crate::settings::Settings;
use crate::Res;

pub const ICON: &[u8] = include_bytes!("../assets/icon.png");
const BLUE: Color32 = Color32::from_rgb(0, 107, 200);
const INK: Color32 = Color32::from_rgb(20, 52, 88);
const SOFT: Color32 = Color32::from_rgb(70, 103, 135);
const PAGE: Color32 = Color32::from_rgb(231, 246, 255);
const LINE: Color32 = Color32::from_rgb(196, 228, 245);
const GREEN: Color32 = Color32::from_rgb(0x1f, 0x9d, 0x55);
const AMBER: Color32 = Color32::from_rgb(0xb8, 0x6e, 0x00);
const RED: Color32 = Color32::from_rgb(0xc8, 0x32, 0x32);

/// What the app that embeds this one already knows, so nobody chooses it twice:
/// the games folders and Dolphin. Settings then only asks for the home server.
#[derive(Clone, Default, PartialEq)]
pub struct Host {
    pub folders: Vec<PathBuf>,
    pub dolphin: Option<PathBuf>,
}

/// English or Italian, from the system language (WRP_LANG overrides it).
fn t(en: &'static str, it: &'static str) -> &'static str {
    static IT: OnceLock<bool> = OnceLock::new();
    let italian = *IT.get_or_init(|| {
        std::env::var("WRP_LANG").ok().or_else(sys_locale::get_locale).is_some_and(|l| l.starts_with("it"))
    });
    if italian { it } else { en }
}

/// A conflict, ready to show: (title, choices of (version, source, created)).
type Choice = (u64, String, f64);

enum Event {
    Status(String, Res<(Status, Vec<(String, Vec<Choice>)>)>),
    Games(Vec<PathBuf>, Vec<Game>),
    Cover(String, Option<egui::ColorImage>),
    Woken(bool, Res<f64>),
    Resolved(Res<()>),
}

struct WakeOrder {
    since: Instant,
    stay_on: bool,
    before: f64,
}

pub struct App {
    cfg: Settings,
    draft: Option<Settings>,
    /// The server address the status thread watches.
    watch: Arc<Mutex<String>>,
    tx: Sender<Event>,
    rx: Receiver<Event>,
    status: Option<Res<Status>>,
    conflicts: Vec<(String, Vec<Choice>)>,
    games: Vec<Game>,
    scanning: bool,
    covers: HashMap<String, Option<TextureHandle>>,
    search: String,
    session: Option<(Game, Arc<Session>)>,
    order: Option<WakeOrder>,
    notice: Option<(Color32, String)>,
    logo: TextureHandle,
    shot: Option<(PathBuf, u32)>,
    host: Option<Host>,
    hook: Option<Hook>,
    /// `--play RMCP01`: start this game as soon as the library is read.
    autoplay: Option<String>,
}

fn decode(png: &[u8]) -> Option<egui::ColorImage> {
    let img = image::load_from_memory_with_format(png, image::ImageFormat::Png).ok()?.into_rgba8();
    Some(egui::ColorImage::from_rgba_unmultiplied([img.width() as usize, img.height() as usize], &img))
}

fn fetch_status(url: &str) -> Res<(Status, Vec<(String, Vec<Choice>)>)> {
    let srv = Server::new(url);
    let status = srv.status()?;
    let mut conflicts = Vec::new();
    for (title, info) in status.titles.iter().filter(|(_, i)| !i.conflicts.is_empty()) {
        let head = srv.version(title, info.head)?;
        let mut choices = vec![(info.head, head.source, head.created)];
        choices.extend(info.conflicts.iter().map(|c| (c.version, c.device.clone(), c.created)));
        conflicts.push((title.clone(), choices));
    }
    Ok((status, conflicts))
}

/// Cover art from GameTDB, kept on disk after the first time.
fn fetch_cover(id: &str) -> Option<Vec<u8>> {
    let file = dirs::cache_dir()?.join("wii-remote-play/covers").join(format!("{id}.png"));
    if let Ok(b) = std::fs::read(&file) {
        return Some(b);
    }
    let region = match id.as_bytes().get(3) {
        Some(b'E') => "US",
        Some(b'J') => "JA",
        _ => "EN",
    };
    let url = format!("https://art.gametdb.com/wii/cover/{region}/{id}.png");
    let r = ureq::get(&url).timeout(Duration::from_secs(20)).call().ok()?;
    let mut b = Vec::new();
    r.into_reader().take(8 << 20).read_to_end(&mut b).ok()?;
    std::fs::create_dir_all(file.parent()?).ok()?;
    let _ = std::fs::write(file, &b);
    Some(b)
}

fn ago(when: f64) -> String {
    let now = SystemTime::now().duration_since(UNIX_EPOCH).map_or(0.0, |d| d.as_secs_f64());
    let min = ((now - when).max(0.0) / 60.0) as u64;
    match min {
        0 => t("just now", "adesso").into(),
        1..=59 => format!("{min} min {}", t("ago", "fa")),
        60..=2879 => format!("{} {} {}", min / 60, t("h", "h"), t("ago", "fa")),
        _ => format!("{} {} {}", min / 1440, t("days", "giorni"), t("ago", "fa")),
    }
}

fn clock(d: Duration) -> String {
    format!("{}:{:02}", d.as_secs() / 60, d.as_secs() % 60)
}

fn primary(text: &str) -> Button<'_> {
    Button::new(RichText::new(text).color(Color32::WHITE).strong()).fill(BLUE).min_size(vec2(0.0, 32.0)).corner_radius(16)
}

fn open_folder(dir: &std::path::Path) -> Res<()> {
    let program = if cfg!(target_os = "macos") {
        "open"
    } else if cfg!(windows) {
        "explorer"
    } else {
        "xdg-open"
    };
    Command::new(program).arg(dir).spawn().map(|_| ()).map_err(crate::msg)
}

fn step_name(step: Step) -> &'static str {
    match step {
        Step::Wake => t("Waking your Wii", "Sveglio la Wii"),
        Step::Fetch => t("Fetching your saves", "Prendo i salvataggi"),
        Step::Play => t("Playing. Close Dolphin when you are done", "Si gioca! Chiudi Dolphin quando hai finito"),
        Step::Save => t("Saving your progress", "Salvo i progressi"),
        Step::SendHome => t("Sending it home to the Wii", "Li rimando alla Wii"),
    }
}

/// A turning arc. egui's own spinner redraws without pause, which keeps a CPU
/// core busy for as long as the game runs; this one moves four times a second.
fn busy(ui: &Ui, rect: egui::Rect) {
    let turn = (ui.input(|i| i.time) * 4.0).floor() as f32 * std::f32::consts::TAU / 8.0;
    let r = rect.width() / 2.0 - 2.0;
    let arc = (0..=18).map(|i| rect.center() + r * egui::Vec2::angled(turn + i as f32 * 0.25)).collect();
    ui.painter().add(egui::Shape::line(arc, Stroke::new(2.5_f32, BLUE)));
    ui.ctx().request_repaint_after(Duration::from_millis(250));
}

fn card() -> Frame {
    Frame::new()
        .fill(Color32::WHITE)
        .stroke(Stroke::new(1.0_f32, LINE))
        .corner_radius(CornerRadius::same(18))
        .inner_margin(Margin::same(16))
}

impl App {
    pub fn new(cc: &eframe::CreationContext) -> Self {
        Self::with_context(&cc.egui_ctx, true)
    }

    /// `own_style`: set this window's colours and fonts (off when embedded in another app).
    pub fn with_context(ctx: &egui::Context, own_style: bool) -> Self {
        if own_style {
        ctx.set_theme(egui::Theme::Light);
        ctx.style_mut(|s| {
            s.visuals.panel_fill = PAGE;
            s.visuals.override_text_color = Some(INK);
            s.visuals.selection.bg_fill = BLUE.gamma_multiply(0.35);
            s.spacing.item_spacing = vec2(10.0, 8.0);
            s.spacing.button_padding = vec2(14.0, 7.0);
            for w in [&mut s.visuals.widgets.inactive, &mut s.visuals.widgets.hovered, &mut s.visuals.widgets.active] {
                w.corner_radius = CornerRadius::same(8);
                w.bg_stroke = Stroke::new(1.0_f32, LINE);
            }
            for (style, size) in [
                (egui::TextStyle::Body, 15.0),
                (egui::TextStyle::Button, 15.0),
                (egui::TextStyle::Small, 12.5),
                (egui::TextStyle::Heading, 22.0),
            ] {
                s.text_styles.insert(style, FontId::proportional(size));
            }
        });
        }
        let logo = ctx.load_texture("logo", decode(ICON).unwrap_or_default(), egui::TextureOptions::LINEAR);
        let cfg = Settings::load();
        let (tx, rx) = channel();
        let watch = Arc::new(Mutex::new(cfg.server.clone()));
        {
            let (watch, tx, ctx) = (watch.clone(), tx.clone(), ctx.clone());
            thread::spawn(move || loop {
                let url = watch.lock().unwrap().clone();
                if !url.trim().is_empty() {
                    let r = fetch_status(&url);
                    if tx.send(Event::Status(url.clone(), r)).is_err() {
                        return;
                    }
                    ctx.request_repaint();
                }
                for _ in 0..25 {
                    thread::sleep(Duration::from_millis(200));
                    if *watch.lock().unwrap() != url {
                        break;
                    }
                }
            });
        }
        let mut app = App {
            draft: (!cfg.ready()).then(|| cfg.clone()),
            cfg,
            watch,
            tx,
            rx,
            status: None,
            conflicts: vec![],
            games: vec![],
            scanning: false,
            covers: HashMap::new(),
            search: String::new(),
            session: None,
            order: None,
            notice: None,
            logo,
            host: None,
            hook: None,
            autoplay: std::env::args().skip_while(|a| a != "--play").nth(1),
            shot: std::env::var_os("WRP_SCREENSHOT").map(|p| (p.into(), 0)),
        };
        app.rescan(ctx);
        app
    }

    /// Runs `f` off the window's thread and hands its result back.
    fn spawn(&self, ctx: &egui::Context, f: impl FnOnce() -> Event + Send + 'static) {
        let (tx, ctx) = (self.tx.clone(), ctx.clone());
        thread::spawn(move || {
            let _ = tx.send(f());
            ctx.request_repaint();
        });
    }

    fn rescan(&mut self, ctx: &egui::Context) {
        let dirs = self.folders();
        if dirs.iter().any(|d| d.is_dir()) {
            self.scanning = true;
            self.spawn(ctx, move || {
                let games = scan(&dirs);
                Event::Games(dirs, games)
            });
        } else {
            self.scanning = false;
            self.games.clear();
        }
    }

    fn folders(&self) -> Vec<PathBuf> {
        self.host.as_ref().map_or_else(|| vec![self.cfg.library.clone()], |h| h.folders.clone())
    }

    /// The settings a game is played with: the host's Dolphin replaces ours.
    fn with_host(&self, cfg: &Settings) -> Settings {
        let mut cfg = cfg.clone();
        if let Some(h) = &self.host {
            cfg.dolphin = h.dolphin.clone().unwrap_or_default();
        }
        cfg
    }

    /// Enough to play: embedded, the folders may still be empty.
    fn enough(&self, cfg: &Settings) -> bool {
        match &self.host {
            Some(_) => !cfg.server.trim().is_empty(),
            None => cfg.ready(),
        }
    }

    /// Embedded: call it every frame; it does something only when the host's choices change.
    pub fn set_host(&mut self, ctx: &egui::Context, host: Host) {
        if self.host.as_ref() == Some(&host) {
            return;
        }
        let first = self.host.is_none();
        self.host = Some(host);
        if first && self.enough(&self.cfg) {
            self.draft = None;
        }
        self.rescan(ctx);
    }

    pub fn on_play(&mut self, hook: Hook) {
        self.hook = Some(hook);
    }

    /// Plays `game` with the Wii's saves; false when something is missing (the page says what).
    pub fn play_game(&mut self, ctx: &egui::Context, game: Game) -> bool {
        if self.session.is_some() {
            return true;   // the page shows the game already open
        }
        if !self.enough(&self.cfg) {
            self.draft = Some(self.cfg.clone());
            self.notice = Some((AMBER, t("Set up your home server first, then press Play again.", "Prima configura il server di casa, poi premi di nuovo Gioca.").into()));
            return false;
        }
        self.play(ctx, game);
        self.session.is_some()
    }

    fn events(&mut self, ctx: &egui::Context) {
        while let Ok(e) = self.rx.try_recv() {
            match e {
                Event::Status(url, _) if url != self.cfg.server => {}
                Event::Status(_, Ok((s, c))) => {
                    if let Some(o) = &self.order {
                        if s.wii_done() > o.before {
                            self.notice = Some((GREEN, if o.stay_on {
                                t("The Wii is on and its saves are up to date.", "La Wii è accesa e i salvataggi sono aggiornati.")
                            } else {
                                t("The Wii woke up, synced and went back to sleep.", "La Wii si è svegliata, ha sincronizzato ed è tornata a dormire.")
                            }.into()));
                            self.order = None;
                        } else if o.since.elapsed() > WAKE_TIMEOUT {
                            self.notice = Some((AMBER, t(
                                "The Wii did not answer. Is its light yellow?",
                                "La Wii non ha risposto. Ha la luce gialla?").into()));
                            self.order = None;
                        }
                    }
                    self.conflicts = c;
                    self.status = Some(Ok(s));
                }
                Event::Status(_, Err(e)) => self.status = Some(Err(e)),
                Event::Games(dirs, g) if dirs == self.folders() => {
                    self.scanning = false;
                    self.games = g;
                    if let Some(id) = self.autoplay.take() {
                        match self.games.iter().find(|g| g.id == id).cloned() {
                            Some(g) => self.play(ctx, g),
                            None => self.notice = Some((AMBER, format!("{id}: {}", t("not in your games folder", "non è nella cartella dei giochi")))),
                        }
                    }
                }
                Event::Games(..) => {}
                Event::Cover(id, img) => {
                    let tex = img.map(|i| ctx.load_texture(&id, i, egui::TextureOptions::LINEAR));
                    self.covers.insert(id, tex);
                }
                Event::Woken(stay_on, Ok(before)) => {
                    self.order = Some(WakeOrder { since: Instant::now(), stay_on, before });
                }
                Event::Woken(_, Err(e)) | Event::Resolved(Err(e)) => self.notice = Some((RED, e)),
                Event::Resolved(Ok(())) => {
                    self.conflicts.clear();
                    self.notice = Some((GREEN, t("Done: that save is now the current one.", "Fatto: ora vale quel salvataggio.").into()));
                }
            }
        }
    }

    fn wake(&mut self, ctx: &egui::Context, stay_on: bool) {
        self.notice = None;
        let url = self.cfg.server.clone();
        self.spawn(ctx, move || {
            let srv = Server::new(&url);
            Event::Woken(stay_on, srv.status().and_then(|s| srv.wake(stay_on).map(|_| s.wii_done())))
        });
    }

    fn play(&mut self, ctx: &egui::Context, game: Game) {
        self.notice = None;
        let cfg = self.with_host(&self.cfg);
        if !cfg.dolphin_exe().is_file() {
            self.notice = Some((AMBER, if self.host.is_some() {
                t("Choose Dolphin in My games first.", "Prima scegli Dolphin in My games.")
            } else {
                t("Choose Dolphin in Settings first.", "Prima scegli Dolphin nelle Impostazioni.")
            }.into()));
            return;
        }
        let s = Arc::new(Session { hook: self.hook.clone(), ..Default::default() });
        self.session = Some((game.clone(), s.clone()));
        let ctx = ctx.clone();
        thread::spawn(move || {
            s.run(&cfg, &game);
            ctx.request_repaint();
        });
    }

    // ------------------------------------------------------------ pieces --

    fn header(&mut self, ctx: &egui::Context) {
        let frame = Frame::new().fill(Color32::WHITE).inner_margin(Margin::symmetric(20, 12));
        egui::TopBottomPanel::top("header").frame(frame).show(ctx, |ui| self.header_row(ui));
    }

    /// Logo, state of the server and the Wii, and the Turn on / Sync / Settings buttons.
    fn header_row(&mut self, ui: &mut Ui) {
        let ctx = &ui.ctx().clone();
        {
            ui.horizontal(|ui| {
                if self.host.is_none() {
                    ui.image((self.logo.id(), vec2(40.0, 40.0)));
                }
                ui.vertical(|ui| {
                    ui.spacing_mut().item_spacing.y = 1.0;
                    if self.host.is_some() {
                        ui.heading("Remote Play");
                    } else {
                        ui.label(RichText::new("Wii Remote Play").size(19.0).strong());
                    }
                    let (color, text) = match &self.status {
                        _ if self.cfg.server.is_empty() => (SOFT, t("Not set up yet", "Da configurare").into()),
                        None => (SOFT, t("Connecting...", "Mi collego...").into()),
                        Some(Err(_)) => (RED, t("Home server not reachable", "Server di casa non raggiungibile").into()),
                        Some(Ok(s)) if s.wii_done() > 0.0 =>
                            (GREEN, format!("{} {}", t("Connected. Wii synced", "Collegato. Wii sincronizzata"), ago(s.wii_done()))),
                        Some(Ok(_)) => (AMBER, t("Connected. The Wii has never synced", "Collegato. La Wii non ha mai sincronizzato").into()),
                    };
                    let r = ui.label(RichText::new(text).small().color(color));
                    if let Some(Err(e)) = &self.status {
                        r.on_hover_text(e);
                    }
                });
                ui.with_layout(Layout::right_to_left(Align::Center), |ui| {
                    if self.draft.is_none() && ui.button(t("Settings", "Impostazioni")).clicked() {
                        self.draft = Some(self.cfg.clone());
                    }
                    let can = self.order.is_none() && matches!(self.status, Some(Ok(_)));
                    ui.add_enabled_ui(can, |ui| {
                        if ui.button(t("Sync the Wii", "Sincronizza la Wii"))
                            .on_hover_text(t("Wakes the Wii, syncs the saves and puts it back to sleep", "Sveglia la Wii, sincronizza i salvataggi e la rimette a dormire"))
                            .clicked()
                        {
                            self.wake(ctx, false);
                        }
                        if ui.add(primary(t("Turn on the Wii", "Accendi la Wii")))
                            .on_hover_text(t("Wakes the Wii, syncs the saves and leaves it on", "Sveglia la Wii, sincronizza i salvataggi e la lascia accesa"))
                            .clicked()
                        {
                            self.wake(ctx, true);
                        }
                    });
                });
            });
        }
    }

    /// Everything below the window title, drawn into `ui` (for embedding in another app).
    pub fn embedded(&mut self, ui: &mut Ui) {
        let ctx = ui.ctx().clone();
        self.events(&ctx);
        card().show(ui, |ui| {
            ui.set_width(ui.available_width());
            self.header_row(ui);
        });
        ui.add_space(12.0);
        if self.session.is_some() {
            self.playing(ui);
        } else {
            self.banners(ui);
            if self.draft.is_some() {
                self.setup(ui);
            } else {
                self.library(ui);
            }
        }
        ctx.request_repaint_after(Duration::from_millis(500));
    }

    fn banners(&mut self, ui: &mut Ui) {
        if let Some(o) = &self.order {
            card().show(ui, |ui| {
                ui.horizontal(|ui| {
                    let (dot, _) = ui.allocate_exact_size(vec2(22.0, 22.0), Sense::hover());
                    busy(ui, dot);
                    ui.vertical(|ui| {
                        ui.label(RichText::new(format!("{} {}", t("Order sent. Waiting for the Wii:", "Ordine inviato. Aspetto la Wii:"), clock(o.since.elapsed()))).strong());
                        ui.label(RichText::new(t(
                            "This can take up to 12 minutes. The Wii must be in standby, with the yellow light.",
                            "Possono volerci anche 12 minuti. La Wii dev'essere in standby, con la luce gialla.")).small().color(SOFT));
                    });
                    ui.allocate_space(vec2(ui.available_width(), 0.0));
                });
            });
        }
        let mut close = false;
        if let Some((color, text)) = &self.notice {
            card().show(ui, |ui| {
                ui.horizontal(|ui| {
                    ui.label(RichText::new(text).color(*color));
                    ui.with_layout(Layout::right_to_left(Align::Center), |ui| close = ui.button("OK").clicked());
                });
            });
        }
        if close {
            self.notice = None;
        }

        let mut picked = None;
        for (title, choices) in &self.conflicts {
            card().stroke(Stroke::new(1.5_f32, AMBER)).show(ui, |ui| {
                let name = self.games.iter().find(|g| g.save_title() == *title).map_or(title.as_str(), |g| g.title.as_str());
                ui.label(RichText::new(format!("{name}: {}", t("which save do you want to keep?", "quale salvataggio vuoi tenere?"))).strong());
                ui.label(RichText::new(t(
                    "It changed in two places. The other copy stays on the server.",
                    "È cambiato in due posti. L'altra copia resta sul server.")).small().color(SOFT));
                ui.horizontal_wrapped(|ui| {
                    for (version, source, created) in choices {
                        let from = if source.ends_with("wii") {
                            t("The Wii's", "Quello della Wii")
                        } else if *source == self.cfg.device {
                            t("This computer's", "Quello di questo computer")
                        } else {
                            t("Another computer's", "Quello di un altro computer")
                        };
                        if ui.button(format!("{from} ({})", ago(*created))).clicked() {
                            picked = Some((title.clone(), *version));
                        }
                    }
                });
                ui.allocate_space(vec2(ui.available_width(), 0.0));
            });
        }
        if let Some((title, version)) = picked {
            let url = self.cfg.server.clone();
            self.spawn(ui.ctx(), move || Event::Resolved(Server::new(&url).resolve(&title, version)));
        }
    }

    fn cover(&mut self, ui: &Ui, id: &str) -> Option<TextureHandle> {
        if !self.cfg.covers {
            return None;
        }
        if let Some(c) = self.covers.get(id) {
            return c.clone();
        }
        self.covers.insert(id.into(), None);
        let id = id.to_string();
        self.spawn(ui.ctx(), move || {
            // A few at a time: the library can be long.
            static TURN: Mutex<()> = Mutex::new(());
            let _turn = TURN.lock();
            let img = fetch_cover(&id).and_then(|b| decode(&b));
            Event::Cover(id, img)
        });
        None
    }

    fn library(&mut self, ui: &mut Ui) {
        ui.horizontal(|ui| {
            ui.heading(t("Your games", "I tuoi giochi"));
            ui.with_layout(Layout::right_to_left(Align::Center), |ui| {
                if ui.button(t("Refresh", "Aggiorna")).clicked() {
                    self.rescan(ui.ctx());
                }
                ui.add(egui::TextEdit::singleline(&mut self.search).hint_text(RichText::new(t("Search", "Cerca")).color(SOFT)).desired_width(170.0).margin(Margin::symmetric(8, 6)));
                if ui.checkbox(&mut self.cfg.wake_first, t("Get the Wii's saves first", "Prima prendi i salvataggi dalla Wii")).changed() {
                    if let Err(e) = self.cfg.save() {
                        self.notice = Some((RED, e));
                    }
                }
            });
        });
        let needle = self.search.to_lowercase();
        let list: Vec<Game> = self.games.iter().filter(|g| g.title.to_lowercase().contains(&needle)).cloned().collect();
        let away: Vec<WiiGame> = match &self.status {
            Some(Ok(s)) => s.wii_games().into_iter()
                .filter(|w| !self.games.iter().any(|g| g.id == w.id) && w.title.to_lowercase().contains(&needle))
                .collect(),
            _ => vec![],
        };
        let mut chosen = None;
        egui::ScrollArea::vertical().auto_shrink(false).show(ui, |ui| {
            if self.games.is_empty() {
                ui.add_space(24.0);
                ui.vertical_centered(|ui| {
                    if self.scanning {
                        let (dot, _) = ui.allocate_exact_size(vec2(22.0, 22.0), Sense::hover());
                        busy(ui, dot);
                    } else {
                        ui.label(RichText::new(t("No games in this folder", "Nessun gioco in questa cartella")).strong());
                        if self.host.is_some() {
                            ui.label(RichText::new(t("Add your games folders under Shared folders.", "Aggiungi le cartelle dei giochi in Shared folders.")).color(SOFT));
                            return;
                        }
                        ui.label(RichText::new(self.cfg.library.display().to_string()).color(SOFT));
                        ui.label(RichText::new(t("Put your own .iso or .wbfs backups there, then refresh.", "Mettici le tue copie .iso o .wbfs e poi aggiorna.")).color(SOFT));
                    }
                });
                ui.add_space(24.0);
            }
            ui.horizontal_wrapped(|ui| {
                ui.spacing_mut().item_spacing = vec2(14.0, 14.0);
                for g in &list {
                    if self.tile(ui, &g.id, &g.title, true) {
                        chosen = Some(g.clone());
                    }
                }
            });
            if !away.is_empty() {
                ui.add_space(14.0);
                ui.heading(format!("{} ({})", t("Only on your Wii", "Solo sulla Wii"), away.len()));
                ui.label(RichText::new(t(
                    "Games run on this computer. To play one of these here, copy its folder from \"wbfs\" on the Wii's USB drive to your games folder, then refresh.",
                    "I giochi girano su questo computer. Per giocarne uno qui, copia la sua cartella da \"wbfs\", sulla chiavetta della Wii, nella tua cartella dei giochi e poi aggiorna.")).color(SOFT));
                if let Some(dir) = self.folders().into_iter().find(|d| d.is_dir()) {
                    if ui.button(t("Open my games folder", "Apri la mia cartella dei giochi")).clicked() {
                        if let Err(e) = open_folder(&dir) {
                            self.notice = Some((RED, e));
                        }
                    }
                }
                ui.add_space(4.0);
                ui.horizontal_wrapped(|ui| {
                    ui.spacing_mut().item_spacing = vec2(14.0, 14.0);
                    for g in &away {
                        self.tile(ui, &g.id, &g.title, false);
                    }
                });
            }
        });
        if let Some(g) = chosen {
            self.play(ui.ctx(), g);
        }
    }

    /// One game. `here`: it is on this computer and can be played; otherwise
    /// it is drawn dimmed. True when clicked to play.
    fn tile(&mut self, ui: &mut Ui, id: &str, title: &str, here: bool) -> bool {
        let sense = if here { Sense::click() } else { Sense::hover() };
        let (rect, r) = ui.allocate_exact_size(vec2(168.0, 292.0), sense);
        if !ui.is_rect_visible(rect) {
            return false;
        }
        let hot = here && (r.hovered() || r.has_focus());
        let p = ui.painter();
        let paper = if here { Color32::WHITE } else { PAGE };
        p.rect(rect, 12, paper, Stroke::new(if hot { 2.0_f32 } else { 1.0 }, if hot { BLUE } else { LINE }), egui::StrokeKind::Inside);
        let art = egui::Rect::from_min_size(rect.min + vec2(9.0, 9.0), vec2(150.0, 210.0));
        if let Some(tex) = self.cover(ui, id) {
            egui::Image::new((tex.id(), tex.size_vec2())).corner_radius(8).paint_at(ui, art);
        } else {
            // No cover: a coloured tile, always the same for a game.
            let hue = id.bytes().fold(7u32, |a, b| (a ^ u32::from(b)).wrapping_mul(0x0100_0193)) / 7 % 360;
            let color = egui::ecolor::HsvaGamma { h: hue as f32 / 360.0, s: 0.62, v: 0.68, a: 1.0 };
            ui.painter().rect_filled(art, 8, color);
            let text = ui.painter().layout(title.to_string(), FontId::proportional(19.0), Color32::WHITE, 126.0);
            ui.painter().galley(art.center() - text.size() / 2.0, text, Color32::WHITE);
        }
        let p = ui.painter();
        if !here {
            p.rect_filled(art, 8, PAGE.gamma_multiply(0.62));
        }
        let mut name = title.to_string();
        if name.chars().count() > 20 {
            name = name.chars().take(19).collect::<String>().trim_end().to_string() + "…";
        }
        p.text(rect.min + vec2(11.0, 226.0), Align2::LEFT_TOP, name, FontId::proportional(14.0), if here { INK } else { SOFT });
        let button = egui::Rect::from_min_size(rect.min + vec2(9.0, 251.0), vec2(150.0, 32.0));
        if here {
            p.rect_filled(button, 8, if hot { BLUE } else { BLUE.gamma_multiply(0.12) });
            p.text(button.center(), Align2::CENTER_CENTER, t("Play", "Gioca"), FontId::proportional(15.0), if hot { Color32::WHITE } else { BLUE });
        } else {
            p.text(button.center(), Align2::CENTER_CENTER, t("Only on the Wii", "Solo sulla Wii"), FontId::proportional(13.0), SOFT);
        }
        let label = format!("{} {title}", if here { t("Play", "Gioca") } else { t("Only on the Wii:", "Solo sulla Wii:") });
        r.widget_info(|| egui::WidgetInfo::labeled(if here { egui::WidgetType::Button } else { egui::WidgetType::Label }, here, label.clone()));
        let r = r.on_hover_text(title);
        here && r.on_hover_cursor(egui::CursorIcon::PointingHand).clicked()
    }

    fn setup(&mut self, ui: &mut Ui) {
        let Some(mut d) = self.draft.take() else { return };
        let first = !self.enough(&self.cfg);
        let own = self.host.is_none();
        let dolphin = self.with_host(&d).dolphin_exe();
        let mut keep = true;
        egui::ScrollArea::vertical().show(ui, |ui| {
            ui.vertical_centered(|ui| {
                ui.set_max_width(600.0);
                ui.add_space(8.0);
                ui.heading(if first { t("Let's set it up", "Configuriamola") } else { t("Settings", "Impostazioni") });
                ui.add_space(6.0);
                card().show(ui, |ui| {
                    ui.with_layout(Layout::top_down(Align::Min), |ui| {
                        ui.label(RichText::new(t("Home server", "Server di casa")).strong());
                        ui.label(RichText::new(t("The always-on computer near the Wii, for example 192.168.1.10:8091", "Il computer sempre acceso vicino alla Wii, per esempio 192.168.1.10:8091")).small().color(SOFT));
                        ui.add(egui::TextEdit::singleline(&mut d.server).desired_width(f32::INFINITY).margin(Margin::symmetric(8, 7)));
                        ui.add_space(8.0);

                        let path_row = |ui: &mut Ui, name: &str, help: &str, path: &PathBuf, good: bool| {
                            ui.label(RichText::new(name).strong());
                            ui.label(RichText::new(help).small().color(SOFT));
                            let mut clicked = false;
                            ui.horizontal(|ui| {
                                clicked = ui.button(t("Choose...", "Scegli...")).clicked();
                                let text = if path.as_os_str().is_empty() { t("Not chosen", "Non scelto").to_string() } else { path.display().to_string() };
                                ui.add(egui::Label::new(RichText::new(text).color(if good { INK } else { RED })).truncate());
                            });
                            ui.add_space(8.0);
                            clicked
                        };
                        if own && path_row(ui, t("Games folder", "Cartella dei giochi"), t("Your own .iso and .wbfs backups", "Le tue copie .iso e .wbfs"), &d.library, d.library.is_dir()) {
                            if let Some(p) = rfd::FileDialog::new().pick_folder() {
                                d.library = p;
                            }
                        }
                        if own && path_row(ui, t("Dolphin emulator", "Emulatore Dolphin"), t("Install it from dolphin-emu.org", "Si installa da dolphin-emu.org"), &d.dolphin, d.dolphin_exe().is_file()) {
                            if let Some(p) = rfd::FileDialog::new().pick_file() {
                                d.dolphin = p;
                            }
                        }
                        if !own {
                            ui.label(RichText::new(t("Games and Dolphin are the ones of My games.", "Giochi e Dolphin sono quelli di My games.")).color(SOFT));
                            ui.add_space(8.0);
                        }
                        if path_row(ui, t("Dolphin's data", "Dati di Dolphin"), t("A folder only for this app, separate from your usual Dolphin", "Una cartella solo per questa app, separata dal tuo solito Dolphin"), &d.dolphin_user, true) {
                            if let Some(p) = rfd::FileDialog::new().pick_folder() {
                                d.dolphin_user = p;
                            }
                        }
                        ui.checkbox(&mut d.covers, t("Download covers from GameTDB", "Scarica le copertine da GameTDB"));
                        ui.add_space(4.0);
                        if ui.add_enabled(dolphin.is_file(), Button::new(t("Set up the controllers in Dolphin", "Configura i controller in Dolphin"))).clicked() {
                            let r = std::fs::create_dir_all(&d.dolphin_user).and_then(|_| {
                                Command::new(&dolphin).arg("-u").arg(&d.dolphin_user).stdout(Stdio::null()).stderr(Stdio::null()).spawn()
                            });
                            if let Err(e) = r {
                                self.notice = Some((RED, format!("Dolphin: {e}")));
                            }
                        }
                    });
                });
                ui.add_space(6.0);
                ui.horizontal(|ui| {
                    if ui.add_enabled(self.enough(&d), primary(t("Save", "Salva"))).clicked() {
                        d.server = d.server.trim().trim_end_matches('/').to_string();
                        match d.save() {
                            Ok(()) => {
                                keep = false;
                                self.status = None;
                                self.conflicts.clear();
                                self.games.clear();
                                self.notice = None;
                                self.cfg = d.clone();
                                *self.watch.lock().unwrap() = d.server.clone();
                                self.rescan(ui.ctx());
                            }
                            Err(e) => self.notice = Some((RED, e)),
                        }
                    }
                    if !first && ui.button(t("Cancel", "Annulla")).clicked() {
                        keep = false;
                    }
                });
            });
        });
        if keep {
            self.draft = Some(d);
        }
    }

    fn playing(&mut self, ui: &mut Ui) {
        let Some((game, s)) = self.session.clone() else { return };
        let end = s.end.lock().unwrap().clone();
        let steps = s.steps.lock().unwrap().clone();
        ui.add_space((ui.available_height() * 0.12).min(70.0));
        ui.vertical_centered(|ui| {
            ui.set_max_width(460.0);
            if self.host.is_none() {
                ui.image((self.logo.id(), vec2(76.0, 76.0)));
            }
            ui.add_space(4.0);
            ui.heading(&game.title);
            ui.add_space(8.0);
            card().inner_margin(Margin::same(20)).show(ui, |ui| {
                ui.with_layout(Layout::top_down(Align::Min), |ui| {
                    ui.set_width(ui.available_width());
                    for (step, state) in &steps {
                        let name = step_name(*step);
                        ui.horizontal(|ui| {
                            let (dot, _) = ui.allocate_exact_size(vec2(20.0, 20.0), Sense::hover());
                            let c = dot.center();
                            match state {
                                State::Running if end.is_none() => busy(ui, dot),
                                State::Done => {
                                    ui.painter().circle_filled(c, 9.0, GREEN);
                                    let w = Stroke::new(2.0_f32, Color32::WHITE);
                                    ui.painter().line_segment([c + vec2(-4.0, 0.0), c + vec2(-1.0, 3.5)], w);
                                    ui.painter().line_segment([c + vec2(-1.0, 3.5), c + vec2(4.5, -3.0)], w);
                                }
                                _ => {
                                    ui.painter().circle_filled(c, 9.0, AMBER);
                                    ui.painter().text(c, Align2::CENTER_CENTER, "!", FontId::proportional(14.0), Color32::WHITE);
                                }
                            }
                            ui.label(name);
                        });
                        if let State::Skipped(why) = state {
                            let text = if *step == Step::SendHome {
                                t("The Wii will get them the next time it syncs.", "La Wii li prenderà alla prossima sincronizzazione.")
                            } else {
                                t("Using the last saves on the server.", "Uso gli ultimi salvataggi sul server.")
                            };
                            ui.label(RichText::new(text).small().color(SOFT)).on_hover_text(why);
                        }
                    }
                    // What comes next, dimmed.
                    let all = [Step::Wake, Step::Fetch, Step::Play, Step::Save, Step::SendHome];
                    let now = steps.last().and_then(|(s, _)| all.iter().position(|a| a == s));
                    if let (Some(now), None) = (now, &end) {
                        for step in &all[now + 1..] {
                            ui.horizontal(|ui| {
                                let (dot, _) = ui.allocate_exact_size(vec2(20.0, 20.0), Sense::hover());
                                ui.painter().circle_stroke(dot.center(), 8.0, Stroke::new(1.5_f32, LINE));
                                ui.label(RichText::new(step_name(*step)).color(SOFT));
                            });
                        }
                    }
                });
            });
            ui.add_space(6.0);
            let waiting = matches!(steps.last(), Some((Step::Wake, State::Running)));
            let mut close = false;
            match &end {
                None if waiting => {
                    ui.label(RichText::new(t("It can take up to 12 minutes. The Wii must be in standby, with the yellow light.", "Può volerci fino a 12 minuti. La Wii dev'essere in standby, con la luce gialla.")).small().color(SOFT));
                    if ui.add(primary(t("Play now with the last saves", "Gioca subito con gli ultimi salvataggi"))).clicked() {
                        s.skip_wait.store(true, Relaxed);
                    }
                    if ui.button(t("Cancel", "Annulla")).clicked() {
                        s.cancel.store(true, Relaxed);
                    }
                }
                None => {}
                Some(End::Cancelled) => close = true,
                Some(e) => {
                    let (color, text) = match e {
                        End::Finished => (GREEN, t("All done. See you next time!", "Tutto fatto. Alla prossima!").to_string()),
                        End::Conflict => (AMBER, t("This save changed both here and on the Wii: choose which one to keep on the next page.", "Questo salvataggio è cambiato sia qui sia sulla Wii: scegli quale tenere nella prossima pagina.").to_string()),
                        End::Failed(why) => (RED, why.clone()),
                        End::Cancelled => unreachable!(),
                    };
                    ui.label(RichText::new(text).color(color));
                    close = ui.add(primary(t("Back to the games", "Torna ai giochi"))).clicked();
                }
            }
            if close {
                self.session = None;
            }
        });
    }

    /// WRP_SCREENSHOT=file.png: save a picture of the window and quit.
    fn screenshot(&mut self, ctx: &egui::Context) {
        let Some((path, frames)) = &mut self.shot else { return };
        *frames += 1;
        ctx.request_repaint();
        if *frames == 240 {
            ctx.send_viewport_cmd(egui::ViewportCommand::Screenshot(Default::default()));
        }
        let shot = ctx.input(|i| i.events.iter().find_map(|e| match e {
            egui::Event::Screenshot { image, .. } => Some(image.clone()),
            _ => None,
        }));
        if let Some(img) = shot {
            let _ = image::save_buffer(path, img.as_raw(), img.width() as u32, img.height() as u32, image::ColorType::Rgba8);
            ctx.send_viewport_cmd(egui::ViewportCommand::Close);
        }
    }
}

impl eframe::App for App {
    fn update(&mut self, ctx: &egui::Context, _: &mut eframe::Frame) {
        self.events(ctx);
        self.header(ctx);
        egui::CentralPanel::default().frame(Frame::new().fill(PAGE).inner_margin(Margin::same(20))).show(ctx, |ui| {
            if self.session.is_some() {
                self.playing(ui);
                return;
            }
            self.banners(ui);
            if self.draft.is_some() {
                self.setup(ui);
            } else {
                self.library(ui);
            }
        });
        ctx.request_repaint_after(Duration::from_millis(500));
        self.screenshot(ctx);
    }
}
