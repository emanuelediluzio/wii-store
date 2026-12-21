// External links only. Never send local filenames, pairing keys or saves.
use eframe::egui;
use std::{sync::mpsc, time::Duration};

const BASE: &str = "https://www.romsgames.net";
type Entries = Vec<(String, String)>;
type ResultPage = Result<Entries, String>;

#[derive(Default)]
pub struct Catalog {
    open: bool,
    page: u32,
    result: Option<ResultPage>,
    pending: Option<mpsc::Receiver<ResultPage>>,
}

fn entries(html: &str) -> Entries {
    html.split("<a href=\"/nintendo-wii-rom-")
        .skip(1)
        .filter_map(|s| {
            let (slug, rest) = s.split_once("/\"")?;
            if slug.is_empty() || !slug.bytes().all(|c| c.is_ascii_alphanumeric() || c == b'-') {
                return None;
            }
            let card = rest.split_once("</a>")?.0;
            let title = card.split_once("alt=\"")?.1.split_once('"')?.0;
            let title = title
                .replace("&amp;", "&")
                .replace("&#39;", "'")
                .replace("&quot;", "\"");
            Some((title, format!("{BASE}/nintendo-wii-rom-{slug}/")))
        })
        .take(100)
        .collect()
}

fn fetch(page: u32) -> ResultPage {
    let agent: ureq::Agent = ureq::Agent::config_builder()
        .timeout_global(Some(Duration::from_secs(12)))
        .build()
        .into();
    let url = format!("{BASE}/roms/nintendo-wii/?page={page}&sort=popularity");
    let mut response = agent.get(url).call().map_err(|e| e.to_string())?;
    let html = response
        .body_mut()
        .with_config()
        .limit(2_000_000)
        .read_to_string()
        .map_err(|e| e.to_string())?;
    let titles = entries(&html);
    if titles.is_empty() {
        Err("No titles found on this page.".into())
    } else {
        Ok(titles)
    }
}

impl Catalog {
    fn load(&mut self, page: u32, ctx: egui::Context) {
        let (tx, rx) = mpsc::channel();
        self.pending = Some(rx);
        self.page = page;
        self.result = None;
        std::thread::spawn(move || {
            let _ = tx.send(fetch(page));
            ctx.request_repaint();
        });
    }

    pub fn show(&mut self, ui: &mut egui::Ui) {
        if ui.button("Browse Roms Games ↗").clicked() {
            self.open = true;
            if self.page == 0 {
                self.load(1, ui.ctx().clone());
            }
        }
        let mut open = self.open;
        egui::Window::new("Wii catalog · Roms Games").open(&mut open).default_width(430.).show(ui.ctx(),|ui|{
            ui.label("Titles open in your browser. To install, put a supported image in a shared folder and restart sharing.");
            if let Some(rx) = &self.pending {
                if let Ok(result) = rx.try_recv() {
                    self.result = Some(result);
                    self.pending = None;
                }
            }
            ui.horizontal(|ui|{
                let ready = self.pending.is_none();
                if ui.add_enabled(ready && self.page>1,egui::Button::new("Previous")).clicked(){self.load(self.page-1,ui.ctx().clone());}
                ui.label(format!("Page {}",self.page));
                if ui.add_enabled(ready && matches!(self.result,Some(Ok(_))),egui::Button::new("Next")).clicked(){self.load(self.page+1,ui.ctx().clone());}
            });
            match &self.result {
                None => {ui.spinner();}
                Some(Err(e)) => {ui.label(e); if ui.button("Retry").clicked(){self.load(self.page,ui.ctx().clone());}}
                Some(Ok(titles)) => {egui::ScrollArea::vertical().max_height(350.).show(ui,|ui|{
                    for (title,url) in titles {ui.hyperlink_to(title,url);}
                });}
            }
        });
        self.open = open;
    }
}

#[test]
fn accepts_only_local_title_links() {
    let list = entries(
        r#"<a href="/nintendo-wii-rom-a-b/"><img alt="A &amp; B"></a><a href="/nintendo-wii-rom-../evil/"><img alt="bad"></a>"#,
    );
    assert_eq!(
        list,
        vec![("A & B".to_string(), format!("{BASE}/nintendo-wii-rom-a-b/"))]
    );
}

#[test]
#[ignore = "requires live catalog"]
fn live_page() {
    assert!(fetch(1).unwrap().len() > 1);
}
