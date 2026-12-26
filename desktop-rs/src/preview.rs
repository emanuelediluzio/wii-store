use crate::{
    browse::{self, Card, Filters},
    catalog, covers, library, shop,
    theme::{self, BLUE, INK, MUTED, WHITE},
    Session,
};
use eframe::egui::{self, vec2, Color32, RichText, Ui};
use std::{
    collections::HashMap,
    fs,
    io::{self, Read, Seek, Write},
    path::{Path, PathBuf},
    sync::{mpsc, Arc, Mutex},
    time::Duration,
};

type Task = (Arc<Session>, mpsc::Receiver<String>);
#[derive(Default)]
pub struct Preview {
    pub(crate) tab: usize,
    filters: Filters,
    page: usize,
    selected: Option<Card>,
    textures: HashMap<String, egui::TextureHandle>,
    pub(crate) destination: Option<PathBuf>,
    task: Option<Task>,
    message: String,
    browse_all: bool,
    home: Option<(std::time::Instant, bool, Vec<crate::home::Section>)>,
}

fn space(dir: &Path, need: u64) -> io::Result<()> {
    if fs2::available_space(dir)? < need.saturating_add(64 * 1024 * 1024) {
        return Err(io::Error::other(
            "Insufficient space including 64 MiB reserve",
        ));
    }
    Ok(())
}

pub(crate) fn export(dir: &Path, game: &library::Game) -> io::Result<PathBuf> {
    space(dir, game.size)?;
    let title: String = game
        .title
        .chars()
        .filter(|c| c.is_alphanumeric() || " -_".contains(*c))
        .take(75)
        .collect();
    let dest = dir.join(format!("{} [{}]", title.trim(), game.id));
    if dest.try_exists()? {
        return Err(io::Error::new(
            io::ErrorKind::AlreadyExists,
            "Game folder already exists",
        ));
    }
    let stage = tempfile::tempdir_in(dir)?;
    for part in &game.parts {
        let mut src = fs::File::open(&part.path)?;
        src.seek(io::SeekFrom::Start(part.start))?;
        let mut out = fs::File::create_new(stage.path().join(&part.name))?;
        if io::copy(&mut src.take(part.size), &mut out)? != part.size {
            return Err(io::ErrorKind::UnexpectedEof.into());
        }
        out.sync_all()?;
    }
    fs::rename(stage.path(), &dest)?;
    Ok(dest)
}

fn save(
    s: &Session,
    app: bool,
    card: &Card,
    dir: &Path,
) -> Result<PathBuf, Box<dyn std::error::Error>> {
    if app {
        space(dir, card.size)?;
        let dest = dir.join(format!("{}.zip", card.url));
        let mut tmp = tempfile::NamedTempFile::new_in(dir)?;
        tmp.write_all(&shop::archive(&card.url)?)?;
        tmp.as_file().sync_all()?;
        tmp.persist_noclobber(&dest)?;
        return Ok(dest);
    }
    let mut game = catalog::download(s, &card.url, &card.title)?;
    if game.state != "ready" {
        game.convert()?;
    }
    *s.event.lock().unwrap() = "Writing game files…".into();
    Ok(export(dir, &game)?)
}

impl Preview {
    pub fn navigation(&mut self, ui: &mut Ui, active: bool) {
        let next = crate::theme::header(ui, active, self.tab);
        if next != self.tab {
            self.tab = next;
            self.filters = Filters::default();
            self.page = 0;
            self.selected = None;
        }
    }
    pub fn transfer(&mut self, ui: &mut Ui) {
        if let Some((session, rx)) = &self.task {
            match rx.try_recv() {
                Err(mpsc::TryRecvError::Empty) => {
                    ui.horizontal(|ui| {
                        ui.spinner();
                        ui.label(session.event.lock().unwrap().as_str());
                    });
                    ui.ctx().request_repaint_after(Duration::from_millis(300));
                    return;
                }
                result => {
                    self.message = result.unwrap_or_else(|_| "Transfer interrupted".into());
                    self.task = None;
                }
            }
        }
        if !self.message.is_empty() {
            ui.horizontal(|ui| {
                if ui.button("Dismiss").clicked() {
                    self.message.clear();
                }
                ui.add(egui::Label::new(&self.message).truncate())
                    .on_hover_text(&self.message);
            });
        }
    }
    fn start(&mut self, home: &Path, dir: PathBuf, card: Card) {
        let s = Arc::new(Session {
            inbox: None,
            online: catalog::Online::new(true),
            covers: covers::Covers::new(home.join("covers-3d")),
            games: Mutex::default(),
            key: String::new(),
            saves: home.join("desktop/saves"),
            event: Mutex::new(format!("Downloading {}…", card.title)),
        });
        let app = self.tab == 2;
        let (tx, rx) = mpsc::channel();
        self.task = Some((s.clone(), rx));
        std::thread::spawn(move || {
            let result = save(&s, app, &card, &dir).map_or_else(
                |e| format!("Download failed · {e}"),
                |p| {
                    format!(
                        "Saved · {} · Restart sharing to refresh your library.",
                        p.display()
                    )
                },
            );
            let _ = tx.send(result);
        });
    }
    fn art(&mut self, ui: &mut Ui, c: &Card, h: f32) {
        // App icons occupy the central 160 × 88 pixels in the shared Wii texture.
        let apps = self.tab == 2;
        let size = if apps {
            let width = ui.available_width().min(172.).min(h * 1.65);
            vec2(width, width * 96. / 176.)
        } else {
            vec2(h * 176. / 240., h)
        };
        let (r, _) = ui.allocate_exact_size(size, egui::Sense::hover());
        if !self.textures.contains_key(&c.token) && !c.art.is_empty() {
            match browse::image(c) {
                Some(raw) if !raw.is_empty() => {
                    let mut image = egui::ColorImage::from_rgb([176, 240], &raw);
                    for p in &mut image.pixels {
                        if *p == Color32::from_rgb(22, 35, 49) {
                            *p = Color32::TRANSPARENT;
                        }
                    }
                    if self.textures.len() > 100 {
                        self.textures.clear();
                    }
                    self.textures.insert(
                        c.token.clone(),
                        ui.ctx().load_texture(&c.token, image, Default::default()),
                    );
                }
                None => ui.ctx().request_repaint_after(Duration::from_millis(150)),
                _ => (),
            }
        }
        if let Some(tex) = self.textures.get(&c.token) {
            ui.painter().image(
                tex.id(),
                r,
                if apps {
                    egui::Rect::from_min_max(egui::pos2(0., 0.3), egui::pos2(1., 0.7))
                } else {
                    egui::Rect::from_min_max(egui::Pos2::ZERO, egui::pos2(1., 1.))
                },
                WHITE,
            );
        } else {
            ui.painter().text(
                r.center(),
                egui::Align2::CENTER_CENTER,
                if apps {
                    "App"
                } else if c.gc {
                    "GC"
                } else {
                    "Wii"
                },
                egui::FontId::proportional(22.),
                BLUE,
            );
        }
    }
    fn filters(&mut self, ui: &mut Ui, apps: bool) {
        let f = &mut self.filters;
        let old = f.clone();
        let search_width = ui.available_width() - if apps { 401. } else { 666. };
        ui.horizontal(|ui| {
            ui.add(
                egui::TextEdit::singleline(&mut f.q)
                    .hint_text(if apps {
                        "Search apps by name"
                    } else {
                        "Search games by title"
                    })
                    .margin(egui::Margin::symmetric(13, 7))
                    .desired_width(search_width),
            );
            egui::ComboBox::from_id_salt("letter")
                .width(124.)
                .selected_text(match f.initial.as_str() {
                    "" => "Any initial",
                    "0" => "0–9",
                    s => s,
                })
                .show_ui(ui, |ui| {
                    ui.selectable_value(&mut f.initial, String::new(), "Any initial");
                    ui.selectable_value(&mut f.initial, "0".into(), "0–9");
                    for c in 'A'..='Z' {
                        ui.selectable_value(&mut f.initial, c.to_string(), c.to_string());
                    }
                });
            let options: &[&str] = if apps {
                &[
                    "All categories",
                    "games",
                    "emulators",
                    "media",
                    "utilities",
                    "demos",
                ]
            } else {
                &browse::GENRES
            };
            egui::ComboBox::from_id_salt("genre")
                .width(158.)
                .selected_text(if f.genre.is_empty() {
                    options[0]
                } else {
                    &f.genre
                })
                .show_ui(ui, |ui| {
                    for (i, &s) in options.iter().enumerate() {
                        ui.selectable_value(
                            &mut f.genre,
                            if i == 0 { String::new() } else { s.into() },
                            s,
                        );
                    }
                });
            if !apps {
                egui::ComboBox::from_id_salt("year")
                    .width(120.)
                    .selected_text(if f.year == 0 {
                        "Any year".into()
                    } else {
                        f.year.to_string()
                    })
                    .show_ui(ui, |ui| {
                        ui.selectable_value(&mut f.year, 0, "Any year");
                        for y in (if f.gc { 2001..=2008 } else { 2006..=2020 }).rev() {
                            ui.selectable_value(&mut f.year, y, y.to_string());
                        }
                    });
                egui::ComboBox::from_id_salt("sort").width(120.).show_index(
                    ui,
                    &mut f.sort,
                    4,
                    |i| browse::SORTS[i],
                );
            }
            if ui
                .add_sized([ui.available_width(), 34.], egui::Button::new("Reset"))
                .clicked()
            {
                *f = Filters {
                    gc: f.gc,
                    ..Filters::default()
                };
            }
        });
        if old != *f {
            self.page = 0;
        }
    }
    pub fn store(&mut self, ui: &mut Ui, home: &Path, roots: &[PathBuf]) -> bool {
        if self.tab == 0 {
            return false;
        }
        let apps = self.tab == 2;
        ui.spacing_mut().item_spacing = vec2(14., 14.);
        theme::panel()
            .inner_margin(egui::Margin::symmetric(18, 16))
            .show(ui, |ui| {
                ui.set_width(ui.available_width());
                ui.spacing_mut().interact_size.y = 34.;
                ui.spacing_mut().item_spacing = vec2(10., 12.);
                ui.horizontal(|ui| {
                    if self.selected.is_none() {
                        if apps {
                            ui.label(theme::bold("Homebrew apps", 22.));
                        } else {
                            for (gc, name) in [(false, "Wii"), (true, "GameCube")] {
                                if ui
                                    .add(theme::segment(name, 118., self.filters.gc == gc))
                                    .clicked()
                                    && self.filters.gc != gc
                                {
                                    self.filters.gc = gc;
                                    self.filters.year = 0;
                                    self.page = 0;
                                }
                            }
                        }
                    } else if ui.button("‹   Back to results").clicked() {
                        self.selected = None;
                    }
                    ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                        if ui.button("Download folder…").clicked() {
                            if let Some(dir) = rfd::FileDialog::new().pick_folder() {
                                self.destination = Some(dir);
                            }
                        }
                        if self.destination.is_some()
                            && !roots.is_empty()
                            && ui.button("Use shared folder").clicked()
                        {
                            self.destination = None;
                        }
                        if let Some(dir) = self.destination.as_ref().or(roots.first()) {
                            if let Ok(n) = fs2::available_space(dir) {
                                ui.colored_label(
                                    BLUE,
                                    format!("{:.1} GiB free", n as f64 / 1073741824.),
                                );
                            }
                            ui.add(
                                egui::Label::new(
                                    dir.file_name().unwrap_or(dir.as_os_str()).to_string_lossy(),
                                )
                                .truncate(),
                            )
                            .on_hover_text(dir.display().to_string());
                        } else {
                            ui.colored_label(MUTED, "Choose where to save downloads");
                        }
                    });
                });
                if self.selected.is_none() {
                    self.filters(ui, apps);
                }
            });
        if let Some(c) = self.selected.clone() {
            crate::theme::panel().show(ui, |ui| {
                ui.horizontal(|ui|{
                    self.art(ui,&c,300.);
                    ui.add_space(18.);
                    ui.vertical(|ui|{
                        ui.label(crate::theme::bold(&c.title,27.));
                        ui.colored_label(BLUE,c.meta());
                        if apps{
                            ui.label(format!("{}   ·   {:.1} MiB   ·   Open Shop Channel",c.version,c.size as f64/1048576.));
                            ui.label(&c.description);
                        }else{
                            ui.label(if c.gc{"GameCube   ·   ISO for Nintendont"}else{"Wii   ·   WBFS"});
                            ui.label("Only download titles you have rights to use.");
                            ui.label("Conversion may require external tools and extra temporary disk space.");
                        }
                        let dir=self.destination.as_ref().or(roots.first());
                        let label=if apps{"Download ZIP"}else{"Download game"};
                        let button=crate::theme::button(label,190.,true);
                        if ui.add_enabled(dir.is_some()&&self.task.is_none(),button).clicked(){
                            if let Some(dir)=dir.cloned(){self.start(home,dir,c);}
                        }
                    });
                });
            });
            return true;
        }

        let (data, partial) = match browse::snapshot(browse::Source::of(apps, self.filters.gc)) {
            Ok(Some(d)) => d,
            Ok(None) => {
                ui.spinner();
                ui.label("Loading catalog…");
                ui.ctx().request_repaint_after(Duration::from_millis(200));
                return true;
            }
            Err(e) => {
                ui.label(format!(
                    "Catalog unavailable · {e} · Retrying in one minute"
                ));
                ui.ctx().request_repaint_after(Duration::from_secs(2));
                return true;
            }
        };
        let plain = self.filters
            == Filters {
                gc: self.filters.gc,
                ..Filters::default()
            };
        if !apps && plain && !self.browse_all {
            self.home_page(ui, &data);
            return true;
        }
        let rows = self.filters.apply(&data);
        let pages = rows.len().div_ceil(10).max(1);
        self.page = self.page.min(pages - 1);
        ui.horizontal(|ui| {
            ui.heading(
                RichText::new(if apps {
                    "Open Shop Channel"
                } else if self.filters.gc {
                    "GameCube games"
                } else {
                    "Wii games"
                })
                .color(INK),
            );
            ui.colored_label(BLUE, format!("{} results", rows.len()));
            if !apps && plain && ui.button("‹  Home").clicked() {
                self.browse_all = false;
            }
            if partial {
                ui.label("Partial catalog");
            }
            ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                if ui
                    .add_enabled(self.page + 1 < pages, egui::Button::new("Next  ›"))
                    .clicked()
                {
                    self.page += 1;
                }
                ui.label(format!("{} / {}", self.page + 1, pages));
                if ui
                    .add_enabled(self.page > 0, egui::Button::new("‹  Previous"))
                    .clicked()
                {
                    self.page -= 1;
                }
            });
        });
        if rows.is_empty() {
            ui.label("No matches. Try a shorter title or reset the filters.");
        }
        let h = ((ui.available_height() - 177.) / 2.).clamp(96., 210.);
        egui::ScrollArea::vertical()
            .auto_shrink([false, false])
            .show(ui, |ui| {
                for line in rows
                    .iter()
                    .skip(10 * self.page)
                    .take(10)
                    .collect::<Vec<_>>()
                    .chunks(5)
                {
                    ui.columns(5, |cols| {
                        for (col, &&c) in cols.iter_mut().zip(line) {
                            if self.tile(col, c, h) {
                                self.selected = Some(c.clone());
                            }
                        }
                    });
                }
            });
        true
    }
    fn tile(&mut self, col: &mut Ui, c: &Card, h: f32) -> bool {
        let tile = theme::panel()
            .corner_radius(18)
            .inner_margin(egui::Margin::symmetric(11, 12))
            .show(col, |ui| {
                ui.set_width(ui.available_width());
                ui.spacing_mut().item_spacing.y = 4.;
                ui.vertical_centered(|ui| {
                    if self.tab == 2 {
                        let width = ui.available_width();
                        let (r, _) =
                            ui.allocate_exact_size(vec2(width, h.min(119.)), egui::Sense::hover());
                        ui.painter()
                            .rect_filled(r, 12, egui::Color32::from_rgb(240, 249, 255));
                        ui.scope_builder(
                            egui::UiBuilder::new().max_rect(r).layout(
                                egui::Layout::centered_and_justified(egui::Direction::TopDown),
                            ),
                            |ui| self.art(ui, c, r.height()),
                        );
                    } else {
                        self.art(ui, c, h);
                    }
                    ui.add_space(3.);
                    ui.add(egui::Label::new(theme::bold(&c.title, 16.).color(INK)).truncate());
                    let mut meta = c.meta();
                    if self.tab == 1 && ui.available_width() < 166. {
                        meta = meta
                            .split('·')
                            .take(2)
                            .map(str::trim)
                            .collect::<Vec<_>>()
                            .join("  ·  ");
                    }
                    ui.add(egui::Label::new(RichText::new(meta).color(BLUE).size(13.)).truncate());
                });
            })
            .response
            .interact(egui::Sense::click())
            .on_hover_text(&c.title)
            .on_hover_cursor(egui::CursorIcon::PointingHand);
        if tile.hovered() {
            col.painter().rect_stroke(
                tile.rect,
                16,
                egui::Stroke::new(2_f32, BLUE),
                egui::StrokeKind::Inside,
            );
        }
        tile.clicked()
    }
    fn home_page(&mut self, ui: &mut Ui, data: &[Card]) {
        let gc = self.filters.gc;
        let stale = self
            .home
            .as_ref()
            .is_none_or(|(t, g, _)| *g != gc || t.elapsed() > Duration::from_secs(5));
        if stale {
            self.home = Some((
                std::time::Instant::now(),
                gc,
                crate::home::sections(data, 5),
            ));
        }
        let sections = std::mem::take(&mut self.home.as_mut().unwrap().2);
        let rows = sections.len().max(1) as f32;
        let h = ((ui.available_height() - 138. * rows) / rows).clamp(148., 228.);
        egui::ScrollArea::vertical()
            .auto_shrink([false, false])
            .show(ui, |ui| {
                for (index, sec) in sections.iter().enumerate() {
                    ui.horizontal(|ui| {
                        ui.label(theme::bold(sec.title, 25.));
                        if index == 0 {
                            ui.colored_label(
                                MUTED,
                                format!(
                                    "{} {} games",
                                    data.len(),
                                    if gc { "GameCube" } else { "Wii" }
                                ),
                            );
                            ui.with_layout(
                                egui::Layout::right_to_left(egui::Align::Center),
                                |ui| {
                                    if ui
                                        .add(theme::segment("Browse all games  ›", 176., true))
                                        .clicked()
                                    {
                                        self.browse_all = true;
                                    }
                                },
                            );
                        }
                    });
                    ui.columns(5, |cols| {
                        for (col, c) in cols.iter_mut().zip(&sec.cards) {
                            if self.tile(col, c, h) {
                                self.selected = Some(c.clone());
                            }
                        }
                    });
                    ui.add_space(4.);
                }
                if !sections.iter().any(|s| s.title == "For you") {
                    ui.vertical_centered(|ui| {
                        ui.colored_label(
                            MUTED,
                            "Rate titles in My games for personalized suggestions.",
                        );
                    });
                }
            });
        if let Some(h) = self.home.as_mut() {
            h.2 = sections;
        }
    }
}
