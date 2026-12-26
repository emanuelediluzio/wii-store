//! Mods page of a game in My games.
use crate::{library::Game, mods, theme};
use eframe::egui::{self, Ui};
use std::{
    path::{Path, PathBuf},
    sync::mpsc,
    time::Duration,
};

type Found = Result<Vec<mods::Mod>, String>;
pub struct Page {
    game: Game,
    home: PathBuf,
    list: Vec<mods::Mod>,
    loading: Option<mpsc::Receiver<Found>>,
    note: String,
    query: String,
    chosen: Option<mods::Mod>,
    picks: Vec<usize>,
    dest: PathBuf,
    first: String,
}

/// Next to the original when it is on a drive for the Wii, or else with this app's files.
fn destination(game: &Game, home: &Path) -> PathBuf {
    game.source
        .ancestors()
        .skip(1)
        .take(3)
        .find(|p| p.file_name().is_some_and(|n| n.eq_ignore_ascii_case("wbfs")))
        .map_or_else(|| mods::folder(home), Into::into)
}

impl Page {
    pub fn new(game: &Game, home: &Path) -> Self {
        mods::clear();
        let mut page = Self {
            game: game.clone(),
            home: home.into(),
            list: vec![],
            loading: None,
            note: String::new(),
            query: String::new(),
            chosen: None,
            picks: vec![],
            dest: destination(game, home),
            first: String::new(),
        };
        page.load();
        page
    }
    /// Goes straight to one mod.
    pub fn open(game: &Game, home: &Path, id: String) -> Self {
        Self { first: id, ..Self::new(game, home) }
    }
    fn load(&mut self) {
        let (tx, rx) = mpsc::channel();
        let (home, id) = (self.home.clone(), self.game.id.clone());
        self.loading = Some(rx);
        std::thread::spawn(move || tx.send(mods::for_game(&home, &id).map_err(|e| e.to_string())));
    }
    fn key(&self) -> Option<String> {
        self.chosen.as_ref().map(|m| format!("{}/{}", self.game.id, m.id))
    }
    fn begin(&mut self, m: mods::Mod, picked: Option<Vec<usize>>) {
        self.note.clear();
        if !mods::start(self.home.clone(), self.game.clone(), m.clone(), picked, self.dest.clone(), |_| ()) {
            self.note = "Another mod is being added: wait for it to finish.".into();
            return;
        }
        self.picks.clear();
        self.chosen = Some(m);
    }

    /// Returns true when it is time to go back; `made` says a new game was added.
    pub fn show(&mut self, ui: &mut Ui, made: &mut bool) -> bool {
        let job = mods::job();
        let busy = job.running;
        if ui.button(if self.chosen.is_some() { "‹   Back to mods" } else { "‹   Back to the game" }).clicked() {
            if self.chosen.take().is_none() {
                return true;
            }
            mods::clear();
        }
        if busy || self.loading.is_some() {
            ui.ctx().request_repaint_after(Duration::from_millis(200));
        }
        if let Some(Ok(found)) = self.loading.as_ref().map(|r| r.try_recv()) {
            self.loading = None;
            match found {
                Ok(l) => {
                    self.list = l;
                    let first = std::mem::take(&mut self.first);
                    if let Some(m) = self.list.iter().find(|m| m.id == first).cloned() {
                        self.begin(m, None);
                    }
                }
                Err(e) => self.note = e,
            }
        }
        if !self.note.is_empty() {
            ui.label(&self.note);
        }
        if let Some(m) = self.chosen.clone() {
            self.detail(ui, &m, &job, made);
        } else {
            self.browse(ui);
        }
        false
    }

    fn browse(&mut self, ui: &mut Ui) {
        ui.horizontal(|ui| {
            ui.heading(format!("Mods for {}", self.game.title));
            ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                if ui.button("Add a ZIP…").on_hover_text("A Riivolution mod you already have").clicked() {
                    if let Some(zip) = rfd::FileDialog::new().add_filter("Riivolution mod", &["zip"]).pick_file() {
                        match mods::import(&self.home, &zip) {
                            Ok(m) => {
                                self.note = format!("{} added. If it is not in the list, it is for another game.", m.name);
                                self.load();
                            }
                            Err(e) => self.note = e.to_string(),
                        }
                    }
                }
                ui.add(egui::TextEdit::singleline(&mut self.query).hint_text("Search mods").desired_width(180.));
            });
        });
        ui.colored_label(theme::MUTED, "Your game stays as it is: a mod makes a second copy. Mods by their authors, list by RiftWii.");
        if self.loading.is_some() {
            ui.spinner();
            return;
        }
        if self.list.is_empty() && self.note.is_empty() {
            ui.label("No mods for this game in the open list yet.");
        }
        let q = self.query.to_lowercase();
        let mut open = None;
        egui::ScrollArea::vertical().auto_shrink([false, false]).show(ui, |ui| {
            for m in self.list.iter().filter(|m| m.name.to_lowercase().contains(&q) || m.author.to_lowercase().contains(&q)) {
                theme::panel().inner_margin(12).show(ui, |ui| {
                    ui.set_width(ui.available_width());
                    ui.horizontal(|ui| {
                        ui.vertical(|ui| {
                            ui.set_width(ui.available_width() - 150.);
                            ui.spacing_mut().item_spacing.y = 3.;
                            ui.add(egui::Label::new(theme::bold(&m.name, 17.)).truncate());
                            let size = if m.size > 0 { format!("   ·   {:.1} MB", m.size as f64 / 1e6) } else { String::new() };
                            ui.colored_label(theme::BLUE, format!("{}{size}", m.author));
                            if !m.about.is_empty() {
                                ui.add(egui::Label::new(egui::RichText::new(&m.about).color(theme::MUTED)).truncate()).on_hover_text(&m.about);
                            }
                        });
                        ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                            if ui.add(theme::button("Choose", 120., false)).clicked() {
                                open = Some(m.clone());
                            }
                        });
                    });
                });
            }
        });
        if let Some(m) = open {
            self.begin(m, None);
        }
    }

    fn detail(&mut self, ui: &mut Ui, m: &mods::Mod, job: &mods::Job, made: &mut bool) {
        let mine = Some(&job.key) == self.key().as_ref();
        theme::panel().inner_margin(18).show(ui, |ui| {
            ui.set_width(ui.available_width());
            ui.label(theme::bold(&m.name, 25.));
            ui.horizontal(|ui| {
                ui.colored_label(theme::BLUE, format!("by {}  {}", m.author, m.version));
                if m.page.starts_with("https://") {
                    ui.hyperlink_to("Author's page", &m.page);
                }
            });
            ui.label(&m.about);
            ui.add_space(8.);
            if !mine {
                return;
            }
            if job.running {
                ui.horizontal(|ui| {
                    ui.spinner();
                    ui.label(&job.message);
                });
                return;
            }
            if job.failed {
                ui.colored_label(egui::Color32::DARK_RED, &job.message);
                if ui.add(theme::button("Try again", 150., false)).clicked() {
                    self.begin(m.clone(), None);
                }
                return;
            }
            if let Some(g) = &job.game {
                *made = true;
                ui.label(theme::bold("Ready", 19.).color(theme::BLUE));
                ui.label(format!("{} is in My games.", g.title));
                ui.add(egui::Label::new(egui::RichText::new(g.source.display().to_string()).color(theme::MUTED)).truncate());
                return;
            }
            let options = job.options.as_deref().unwrap_or_default();
            if self.picks.len() != options.len() {
                self.picks = options.iter().map(|o| o.selected).collect();
            }
            egui::ScrollArea::vertical().max_height((ui.available_height() - 130.).max(90.)).show(ui, |ui| {
                egui::Grid::new("options").num_columns(2).spacing([24., 8.]).show(ui, |ui| {
                    for (i, (o, pick)) in options.iter().zip(&mut self.picks).enumerate() {
                        ui.label(if o.name.is_empty() { "Option" } else { &o.name });
                        let name = |n: usize| if n == 0 { "Off" } else { o.choices.get(n - 1).map(|c| c.name.as_str()).filter(|n| !n.is_empty()).unwrap_or("On") };
                        egui::ComboBox::from_id_salt(i).width(260.).selected_text(name(*pick)).show_ui(ui, |ui| {
                            for n in 0..=o.choices.len() {
                                ui.selectable_value(pick, n, name(n));
                            }
                        });
                        ui.end_row();
                    }
                });
            });
            ui.add_space(8.);
            ui.horizontal(|ui| {
                ui.label("Save in");
                if ui.button("Change…").on_hover_text("Choose the SD card or USB drive of your Wii, or a folder").clicked() {
                    if let Some(dir) = rfd::FileDialog::new().pick_folder() {
                        // The top of a drive for the Wii: games live in its wbfs folder.
                        let drive = dir.join("wbfs").is_dir() || dir.join("apps").is_dir();
                        self.dest = if drive { dir.join("wbfs") } else { dir };
                    }
                }
                ui.add(egui::Label::new(egui::RichText::new(self.dest.display().to_string()).color(theme::MUTED)).truncate());
            });
            ui.add_space(6.);
            if ui.add(theme::button("Add to the game", 210., true)).clicked() {
                let picks = self.picks.clone();
                self.begin(m.clone(), Some(picks));
            }
            ui.colored_label(theme::MUTED, format!("Makes a second copy, up to {:.1} GB. The original stays as it is.", self.game.size as f64 / 1e9));
        });
    }
}
