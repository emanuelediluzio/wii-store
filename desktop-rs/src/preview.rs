use crate::catalog::{fetch, ResultPage};
use eframe::egui;
use std::sync::mpsc;

#[derive(Default)]
pub struct Preview {
    open: bool,
    page: u32,
    search: String,
    query: String,
    result: Option<ResultPage>,
    pending: Option<mpsc::Receiver<ResultPage>>,
}

impl Preview {
    fn load(&mut self, page: u32, ctx: egui::Context) {
        let (tx, rx) = mpsc::channel();
        self.pending = Some(rx);
        self.page = page;
        self.result = None;
        let query = self.query.clone();
        std::thread::spawn(move || {
            let _ = tx.send(fetch(page, &query));
            ctx.request_repaint();
        });
    }

    pub fn button(&mut self, ui: &mut egui::Ui) {
        if ui.button("Wii catalog").clicked() {
            self.open = true;
            if self.page == 0 {
                self.load(1, ui.ctx().clone());
            }
        }
        let mut open = self.open;
        egui::Window::new("Roms Games  ·  Wii")
            .open(&mut open)
            .default_width(445.)
            .show(ui.ctx(), |ui| {
                ui.label("On your Wii, choose Game library → Roms Games to install a title.");
                if let Some(rx) = &self.pending {
                    if let Ok(result) = rx.try_recv() {
                        self.result = Some(result);
                        self.pending = None;
                    }
                }
                ui.horizontal(|ui| {
                    let enter = ui
                        .add(
                            egui::TextEdit::singleline(&mut self.search)
                                .hint_text("Search Wii titles")
                                .char_limit(63),
                        )
                        .lost_focus()
                        && ui.input(|i| i.key_pressed(egui::Key::Enter));
                    if (ui.button("Search").clicked() || enter) && self.pending.is_none() {
                        self.query = self.search.trim().to_owned();
                        self.load(1, ui.ctx().clone());
                    }
                });
                ui.separator();
                match &self.result {
                    None => {
                        ui.spinner();
                    }
                    Some(Err(e)) => {
                        ui.label(e);
                        if ui.button("Retry").clicked() {
                            self.load(self.page, ui.ctx().clone());
                        }
                    }
                    Some(Ok(rows)) => {
                        egui::ScrollArea::vertical()
                            .id_salt((self.page, &self.query))
                            .max_height(320.)
                            .show(ui, |ui| {
                                for (i, (title, _)) in rows.iter().enumerate() {
                                    ui.horizontal(|ui| {
                                        ui.weak(format!("{:02}", i + 1));
                                        ui.strong(title);
                                    });
                                }
                            });
                    }
                }
                ui.separator();
                ui.horizontal(|ui| {
                    let ready = self.pending.is_none();
                    if ui
                        .add_enabled(ready && self.page > 1, egui::Button::new("Previous"))
                        .clicked()
                    {
                        self.load(self.page - 1, ui.ctx().clone());
                    }
                    ui.label(format!("Page {}", self.page));
                    if ui
                        .add_enabled(
                            ready && self.page < 100 && matches!(self.result, Some(Ok(_))),
                            egui::Button::new("Next"),
                        )
                        .clicked()
                    {
                        self.load(self.page + 1, ui.ctx().clone());
                    }
                });
            });
        self.open = open;
    }
}
