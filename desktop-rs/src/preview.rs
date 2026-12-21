use crate::{
    browse::{self, Card, Filters},
    catalog, covers, library, shop, Session,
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

const BLUE: Color32 = Color32::from_rgb(0, 103, 195);
const INK: Color32 = Color32::from_rgb(19, 52, 88);
const WHITE: Color32 = Color32::WHITE;
type Task = (Arc<Session>, mpsc::Receiver<String>);
#[derive(Default)]
pub struct Preview {
    tab: usize,
    filters: Filters,
    page: usize,
    selected: Option<Card>,
    textures: HashMap<String, egui::TextureHandle>,
    destination: Option<PathBuf>,
    task: Option<Task>,
    message: String,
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
    pub fn tabs(&mut self, ui: &mut Ui) {
        for (i, title) in ["Shared folders", "Roms Games Shop", "Homebrew"]
            .iter()
            .enumerate()
        {
            let shop = i == 1;
            let response = ui.add(
                egui::Button::new(
                    RichText::new(if shop {
                        format!("        {title}")
                    } else {
                        title.to_string()
                    })
                    .strong()
                    .size(if shop { 21. } else { 16. })
                    .color(if shop { WHITE } else { INK }),
                )
                .min_size(vec2(if shop { 274. } else { 150. }, 50.))
                .corner_radius(16)
                .fill(if shop { BLUE } else { WHITE })
                .stroke(egui::Stroke::new(
                    if self.tab == i { 3_f32 } else { 0_f32 },
                    Color32::from_rgb(0, 187, 238),
                )),
            );
            if shop {
                let p = response.rect.left_center() + vec2(29., 0.);
                let paint = ui.painter();
                paint.circle_stroke(p - vec2(0., 6.), 7., egui::Stroke::new(2_f32, WHITE));
                paint.rect_filled(
                    egui::Rect::from_center_size(p + vec2(0., 3.), vec2(30., 21.)),
                    5,
                    WHITE,
                );
                paint.text(
                    p + vec2(-6., 2.),
                    egui::Align2::CENTER_CENTER,
                    "+",
                    egui::FontId::proportional(17.),
                    BLUE,
                );
                for i in [0., 1.] {
                    paint.circle_filled(p + vec2(4. + 5. * i, 5. - 5. * i), 2., BLUE);
                }
            }
            if response.clicked() && self.tab != i {
                self.tab = i;
                self.filters = Filters::default();
                self.page = 0;
                self.selected = None;
            }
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
        let (r, _) = ui.allocate_exact_size(vec2(h * 176. / 240., h), egui::Sense::hover());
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
                egui::Rect::from_min_max(egui::Pos2::ZERO, egui::pos2(1., 1.)),
                WHITE,
            );
        } else {
            ui.painter().text(
                r.center(),
                egui::Align2::CENTER_CENTER,
                "Wii",
                egui::FontId::proportional(26.),
                BLUE,
            );
        }
    }
    fn filters(&mut self, ui: &mut Ui, apps: bool) {
        let f = &mut self.filters;
        let old = f.clone();
        if !apps {
            ui.horizontal(|ui| {
                for (gc, name) in [(false, "Wii"), (true, "GameCube")] {
                    let on = f.gc == gc;
                    let button =
                        egui::Button::new(RichText::new(name).strong().size(17.).color(if on {
                            WHITE
                        } else {
                            INK
                        }))
                        .min_size(vec2(130., 36.))
                        .fill(if on { BLUE } else { WHITE });
                    if ui.add(button).clicked() {
                        f.gc = gc;
                    }
                }
            });
        }
        ui.horizontal(|ui| {
            ui.add(
                egui::TextEdit::singleline(&mut f.q)
                    .hint_text("Search by full title…")
                    .desired_width(229.),
            );
            egui::ComboBox::from_id_salt("letter")
                .width(92.)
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
                .width(129.)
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
                    .width(97.)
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
                egui::ComboBox::from_id_salt("sort").width(98.).show_index(
                    ui,
                    &mut f.sort,
                    4,
                    |i| browse::SORTS[i],
                );
            }
            if ui.button("Reset").clicked() {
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
        ui.spacing_mut().item_spacing = vec2(9., 8.);
        ui.horizontal(|ui| {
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
                    ui.colored_label(BLUE, format!("{:.1} GiB free", n as f64 / 1073741824.));
                }
                ui.add(egui::Label::new(dir.display().to_string()).truncate())
                    .on_hover_text(dir.display().to_string());
            } else {
                ui.weak("Choose where to save downloads.");
            }
        });
        if let Some(c) = self.selected.clone() {
            if ui.button("‹   Back to results").clicked() {
                self.selected = None;
            }
            egui::Frame::new().fill(WHITE).corner_radius(22).inner_margin(24).show(ui,|ui|{
                ui.horizontal(|ui|{
                    self.art(ui,&c,300.);
                    ui.vertical(|ui|{
                        ui.heading(RichText::new(&c.title).size(27.).color(INK));
                        ui.colored_label(BLUE,c.meta());
                        if apps{ui.label(format!("{}   ·   {:.1} MiB   ·   Open Shop Channel",c.version,c.size as f64/1048576.));ui.label(&c.description);}
                        else{ui.label(if c.gc{"GameCube   ·   ISO for Nintendont   ·   Roms Games Shop"}else{"Wii   ·   WBFS   ·   Roms Games Shop"});ui.label("Only download titles you have rights to use. Conversion may require external tools and extra temporary disk space.");}
                        let dir=self.destination.as_ref().or(roots.first());
                        if ui.add_enabled(dir.is_some()&&self.task.is_none(),egui::Button::new(RichText::new(if apps{"Download ZIP"}else{"Download game"}).color(WHITE).size(18.)).min_size(vec2(190.,44.)).fill(BLUE)).clicked(){
                            if let Some(dir)=dir.cloned(){self.start(home,dir,c);}
                        }
                    });
                });
            });
            return true;
        }
        self.filters(ui, apps);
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
        let h = ((ui.available_height() - 153.) / 2.).clamp(100., 214.);
        for line in rows
            .iter()
            .skip(10 * self.page)
            .take(10)
            .collect::<Vec<_>>()
            .chunks(5)
        {
            ui.columns(5, |cols| {
                for (col, &&c) in cols.iter_mut().zip(line) {
                    let tile = egui::Frame::new()
                        .fill(WHITE)
                        .corner_radius(16)
                        .inner_margin(9)
                        .show(col, |ui| {
                            ui.vertical_centered(|ui| {
                                self.art(ui, c, h);
                                ui.add(
                                    egui::Label::new(
                                        RichText::new(&c.title).color(INK).size(15.).strong(),
                                    )
                                    .truncate(),
                                );
                                ui.add(
                                    egui::Label::new(RichText::new(c.meta()).color(BLUE).size(12.))
                                        .truncate(),
                                );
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
                    if tile.clicked() {
                        self.selected = Some(c.clone());
                    }
                }
            });
        }
        true
    }
}
