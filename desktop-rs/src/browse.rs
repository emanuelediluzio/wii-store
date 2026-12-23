use serde_json::{json, Value};
use std::{
    collections::{HashMap, HashSet},
    fs,
    io::{self, Write},
    sync::{Arc, Mutex, OnceLock},
    thread,
    time::{Duration, Instant},
};

const BASE: &str = "https://www.romsgames.net";
const META:&str="https://raw.githubusercontent.com/saemaqazi/vgsales.csv/a158045f698af9bd83752ef146f40bb7354efd0f/vgsales.csv";
pub const GENRES: [&str; 13] = [
    "All genres",
    "Action",
    "Adventure",
    "Fighting",
    "Misc",
    "Platform",
    "Puzzle",
    "Racing",
    "Role-Playing",
    "Shooter",
    "Simulation",
    "Sports",
    "Strategy",
];
pub const SORTS: [&str; 4] = ["Popular", "A to Z", "Newest", "Oldest"];

#[derive(Clone, Debug, Default)]
pub struct Card {
    pub title: String,
    pub url: String,
    pub art: String,
    pub token: String,
    pub year: u16,
    pub genre: String,
    pub publisher: String,
    pub version: String,
    pub description: String,
    pub size: u64,
    pub installed: u64,
    pub gc: bool,
    /// Worldwide sales in millions (vgsales), 0 when unknown.
    pub sales: f32,
}
impl Card {
    pub fn meta(&self) -> String {
        [
            self.year_label(),
            self.genre.clone(),
            self.publisher.clone(),
        ]
        .into_iter()
        .filter(|x| !x.is_empty())
        .collect::<Vec<_>>()
        .join("   ·   ")
    }
    fn year_label(&self) -> String {
        if self.year > 0 {
            self.year.to_string()
        } else {
            String::new()
        }
    }
    fn row(&self, apps: bool) -> Value {
        json!({"name":if apps{&self.url}else{&self.token},"display_name":self.title,"year":self.year_label(),
        "category":self.genre,"author":self.publisher,"icon":self.token,"version":self.version,"short_desc":self.description,"archive_size":self.size,"installed_size":self.installed,"platform":if self.gc{"gamecube"}else{"wii"}})
    }
}
#[derive(Clone, Default, PartialEq)]
pub struct Filters {
    pub q: String,
    pub initial: String,
    pub genre: String,
    pub year: u16,
    pub sort: usize,
    pub gc: bool,
}
pub fn key(name: &str) -> String {
    let mut name = name.to_lowercase().replace('é', "e").replace('&', "and");
    if let Some((a, b)) = name.split_once(", the") {
        name = format!("the {a}{b}");
    }
    name.chars().filter(|c| c.is_alphanumeric()).collect()
}
impl Filters {
    fn parse(query: &str) -> (Self, usize, bool) {
        let (mut f, mut page, mut grid) = (Self::default(), 1, false);
        for (k, v) in form_urlencoded::parse(query.as_bytes()) {
            match k.as_ref() {
                "page" => page = v.parse::<usize>().unwrap_or(1).clamp(1, 1000),
                "q" => f.q = v.chars().take(127).collect(),
                "genre" | "category" => f.genre = v.into_owned(),
                "initial" => f.initial = v.to_ascii_uppercase(),
                "year" => f.year = v.parse().unwrap_or(0),
                "sort" => f.sort = v.parse().unwrap_or(0),
                "view" => grid = v == "grid",
                "platform" => f.gc = v == "gamecube",
                _ => (),
            }
        }
        (f, page, grid)
    }
    pub fn apply<'a>(&self, cards: &'a [Card]) -> Vec<&'a Card> {
        let q = key(&self.q);
        let mut rows: Vec<_> = cards
            .iter()
            .filter(|g| {
                let title = key(&g.title);
                (q.is_empty() || title.contains(&q))
                    && (self.initial.is_empty()
                        || if self.initial == "0" {
                            title.starts_with(|c: char| c.is_ascii_digit())
                        } else {
                            title.starts_with(&self.initial.to_ascii_lowercase())
                        })
                    && (self.genre.is_empty() || self.genre.eq_ignore_ascii_case(&g.genre))
                    && (self.year == 0 || self.year == g.year)
            })
            .collect();
        match self.sort {
            1 => rows.sort_by_cached_key(|g| key(&g.title)),
            2 => rows.sort_by_key(|g| std::cmp::Reverse(g.year)),
            3 => rows.sort_by_key(|g| (g.year == 0, g.year)),
            _ => (),
        }
        rows
    }
}
pub fn bytes(url: &str, limit: u64) -> io::Result<Vec<u8>> {
    static CLIENT: OnceLock<ureq::Agent> = OnceLock::new();
    let client = CLIENT.get_or_init(|| {
        ureq::Agent::config_builder()
            .timeout_global(Some(Duration::from_secs(18)))
            .build()
            .into()
    });
    client
        .get(url)
        .call()
        .map_err(io::Error::other)?
        .body_mut()
        .with_config()
        .limit(limit)
        .read_to_vec()
        .map_err(io::Error::other)
}
fn cached(url: &str, name: &str, limit: u64) -> io::Result<Vec<u8>> {
    let Some(dir) = dirs::cache_dir().map(|p| p.join("WiiStore/catalog-v1")) else {
        return bytes(url, limit);
    };
    let path = dir.join(name);
    if fs::metadata(&path).is_ok_and(|m| {
        m.len() <= limit
            && m.modified()
                .ok()
                .and_then(|d| d.elapsed().ok())
                .is_some_and(|t| t.as_secs() < 86400)
    }) {
        return fs::read(path);
    }
    let data = match bytes(url, limit) {
        Ok(b) => b,
        Err(e) => return fs::read(path).or(Err(e)),
    };
    if fs::create_dir_all(&dir).is_ok() {
        if let Ok(mut tmp) = tempfile::NamedTempFile::new_in(&dir) {
            if tmp.write_all(&data).is_ok() {
                let _ = tmp.persist(path);
            }
        }
    }
    Ok(data)
}
fn entries(html: &str, src: Source) -> Vec<Card> {
    let prefix = src.card_prefix();
    html.split(&format!("<a href=\"{prefix}"))
        .skip(1)
        .filter_map(|s| {
            let (slug, rest) = s.split_once("/\"")?;
            if slug.is_empty() || !slug.bytes().all(|c| c.is_ascii_alphanumeric() || c == b'-') {
                return None;
            }
            let card = rest.split_once("</a>")?.0;
            let title = card
                .split_once("alt=\"")?
                .1
                .split_once('"')?
                .0
                .replace("&amp;", "&")
                .replace("&#39;", "'")
                .replace("&quot;", "\"");
            let art = card
                .split_once("src=\"")
                .and_then(|(_, v)| v.split('"').next())
                .filter(|v| {
                    v.starts_with("https://cache.downloadroms.io/static/")
                        || v.starts_with("https://cache.lategames.net/static/")
                })
                .unwrap_or("");
            Some(Card {
                title,
                url: format!("{BASE}{prefix}{slug}/"),
                gc: src.gc(),
                art: art.into(),
                token: token(),
                ..Default::default()
            })
        })
        .take(100)
        .collect()
}
pub fn token() -> String {
    uuid::Uuid::new_v4().simple().to_string()[..24].to_owned()
}
fn page(n: usize, src: Source) -> io::Result<String> {
    let bytes = cached(
        &format!("{BASE}/roms/{}/?page={n}&sort=popularity", src.path()),
        &if src.gc() {
            format!("gc-page-{n}")
        } else {
            format!("page-{n}")
        },
        2_000_000,
    )?;
    String::from_utf8(bytes).map_err(io::Error::other)
}
type Meta = (u16, String, String, f32);
fn metadata(data: &[u8], src: Source) -> HashMap<String, Meta> {
    let platform = if src.gc() { "GC" } else { "Wii" };
    let mut map = HashMap::new();
    for row in csv::Reader::from_reader(data).records().flatten() {
        if row.get(2) == Some(platform) && row.len() >= 6 {
            map.insert(
                key(&row[1]),
                (
                    row[3].parse().unwrap_or(0),
                    row[4].into(),
                    row[5].into(),
                    row.get(10).and_then(|v| v.parse().ok()).unwrap_or(0.),
                ),
            );
        }
    }
    map
}
fn build(src: Source) -> io::Result<(Vec<Card>, bool)> {
    let first = page(1, src)?;
    let count = first
        .split(&format!("/roms/{}/?page=", src.path()))
        .skip(1)
        .filter_map(|v| v.split('&').next()?.parse::<usize>().ok())
        .max()
        .unwrap_or(1)
        .clamp(1, 100);
    let mut pages = vec![entries(&first, src)];
    let meta = thread::spawn(move || {
        cached(META, "metadata.csv", 4_000_000)
            .map(|v| metadata(&v, src))
            .unwrap_or_default()
    });
    for start in (2..=count).step_by(4) {
        let tasks = (start..=(start + 3).min(count))
            .map(|n| {
                thread::spawn(move || page(n, src).map(|s| entries(&s, src)).unwrap_or_default())
            })
            .collect::<Vec<_>>();
        for t in tasks {
            pages.push(t.join().unwrap_or_default());
        }
    }
    let map = meta.join().unwrap_or_default();
    let partial = pages.iter().any(Vec::is_empty) || map.is_empty();
    let mut seen = HashSet::new();
    let mut cards = Vec::new();
    for mut c in pages.into_iter().flatten() {
        if !seen.insert(c.url.clone()) {
            continue;
        }
        if let Some((y, g, p, sales)) = map.get(&key(&c.title)) {
            c.year = *y;
            c.genre = g.clone();
            c.publisher = p.clone();
            c.sales = *sales;
        }
        cards.push(c);
    }
    if cards.is_empty() {
        return Err(io::Error::other("Catalog unavailable"));
    }
    Ok((cards, partial))
}

#[derive(Default)]
struct Index {
    data: Arc<Vec<Card>>,
    partial: bool,
    running: bool,
    updated: Option<Instant>,
    error: Option<String>,
}
static GAMES: Mutex<Option<Index>> = Mutex::new(None);
static CUBE: Mutex<Option<Index>> = Mutex::new(None);
static APPS: Mutex<Option<Index>> = Mutex::new(None);
fn index(src: Source) -> &'static Mutex<Option<Index>> {
    match src {
        Source::Wii => &GAMES,
        Source::GameCube => &CUBE,
        Source::Apps => &APPS,
    }
}
/// Which online catalog to read.
#[derive(Clone, Copy, PartialEq, Debug)]
pub enum Source {
    Wii,
    GameCube,
    Apps,
}
impl Source {
    pub fn of(apps: bool, gc: bool) -> Self {
        match (apps, gc) {
            (true, _) => Self::Apps,
            (false, true) => Self::GameCube,
            _ => Self::Wii,
        }
    }
    fn gc(self) -> bool {
        self == Self::GameCube
    }
    fn path(self) -> &'static str {
        if self.gc() {
            "gamecube"
        } else {
            "nintendo-wii"
        }
    }
    fn card_prefix(self) -> &'static str {
        if self.gc() {
            "/gamecube-rom-"
        } else {
            "/nintendo-wii-rom-"
        }
    }
}
pub type Snapshot = Result<Option<(Arc<Vec<Card>>, bool)>, String>;
pub fn snapshot(src: Source) -> Snapshot {
    let mut state = index(src).lock().unwrap();
    let db = state.get_or_insert_with(Index::default);
    if !db.running
        && db.updated.is_none_or(|t| {
            t.elapsed().as_secs()
                > if db.error.is_some() || db.partial {
                    60
                } else {
                    86400
                }
        })
    {
        db.running = true;
        db.error = None;
        thread::spawn(move || {
            let result = if src == Source::Apps {
                crate::shop::catalog().map(|c| (c, false))
            } else {
                build(src)
            };
            let mut state = index(src).lock().unwrap();
            let db = state.as_mut().unwrap();
            match result {
                Ok((rows, partial)) => {
                    db.data = Arc::new(rows);
                    db.partial = partial;
                }
                Err(e) => {
                    db.error = Some(e.to_string());
                    db.partial = true;
                }
            }
            db.updated = Some(Instant::now());
            db.running = false;
        });
    }
    if db.data.is_empty() {
        return match &db.error {
            Some(e) => Err(e.clone()),
            None => Ok(None),
        };
    }
    Ok(Some((db.data.clone(), db.partial)))
}
/// Cards already indexed, without starting a refresh.
pub fn loaded(src: Source) -> Vec<Card> {
    index(src)
        .lock()
        .unwrap()
        .as_ref()
        .map(|d| d.data.to_vec())
        .unwrap_or_default()
}
pub fn lookup(token: &str) -> Option<Card> {
    for src in [Source::Wii, Source::GameCube, Source::Apps] {
        if let Some(card) = index(src)
            .lock()
            .unwrap()
            .as_ref()
            .and_then(|db| db.data.iter().find(|c| c.token == token).cloned())
        {
            return Some(card);
        }
    }
    None
}
pub fn response(query: &str, apps: bool) -> Result<Value, String> {
    let (f, page, grid) = Filters::parse(query);
    let Some((data, partial)) = snapshot(Source::of(apps, f.gc))? else {
        return Ok(json!({"loading":1,"apps":[]}));
    };
    if !apps && query.split('&').any(|p| p == "home=1") {
        let rows = crate::home::wii_rows(&data);
        let list: Vec<_> = rows
            .iter()
            .flat_map(|r| r.cards.iter().map(|c| c.row(false)))
            .collect();
        return Ok(json!({"apps":list,"total":data.len(),"partial":partial as u8,
            "pages":data.len().div_ceil(10).max(1),"home":1,
            "categories":rows.iter().map(|r| r.title).collect::<Vec<_>>(),
            "counts":rows.iter().map(|r| r.cards.len()).collect::<Vec<_>>()}));
    }
    let rows = f.apply(&data);
    let size = if apps {
        1000
    } else if grid {
        10
    } else {
        36
    };
    let list = rows
        .iter()
        .skip((page - 1) * size)
        .take(size)
        .map(|c| c.row(apps))
        .collect::<Vec<_>>();
    Ok(
        json!({"apps":list,"total":rows.len(),"partial":partial as u8,"pages":rows.len().div_ceil(size).max(1),
        "categories":if apps{vec!["games","emulators","media","utilities","demos"]}else{vec![]}}),
    )
}
type Images = HashMap<String, Option<Arc<Vec<u8>>>>;
static ART: OnceLock<Mutex<Images>> = OnceLock::new();
pub fn image(card: &Card) -> Option<Arc<Vec<u8>>> {
    if card.art.is_empty() {
        return None;
    }
    let cache = ART.get_or_init(Default::default);
    let mut images = cache.lock().unwrap();
    if let Some(img) = images.get(&card.token) {
        return img.clone();
    }
    if images.values().filter(|v| v.is_none()).count() >= 4 {
        return None;
    }
    if images.len() > 100 {
        images.retain(|_, v| v.is_none());
    }
    images.insert(card.token.clone(), None);
    let card = card.clone();
    thread::spawn(move || {
        let result = thumbnail(&card).unwrap_or_default();
        cache
            .lock()
            .unwrap()
            .insert(card.token, Some(Arc::new(result)));
    });
    None
}
fn thumbnail(c: &Card) -> Option<Vec<u8>> {
    let app = c.art.starts_with("https://hbb1.oscwii.org/");
    let name = if app {
        format!("osc-{}.png", c.url)
    } else {
        let hash = c.art.split('/').rev().nth(1)?;
        if !hash.bytes().all(|b| b.is_ascii_hexdigit()) {
            return None;
        }
        format!("cover-{hash}.jpg")
    };
    let data = cached(&c.art, &name, 2_000_000).ok()?;
    let mut src = image::ImageReader::new(io::Cursor::new(data))
        .with_guessed_format()
        .ok()?;
    let mut limits = image::Limits::default();
    limits.max_image_width = Some(1500);
    limits.max_image_height = Some(1500);
    src.limits(limits);
    let src = src.decode().ok()?;
    let mut frame = image::RgbImage::from_pixel(176, 240, image::Rgb([22, 35, 49]));
    if app {
        let icon = src
            .resize(160, 88, image::imageops::FilterType::Triangle)
            .into_rgba8();
        let mut canvas = image::DynamicImage::ImageRgb8(frame).into_rgba8();
        image::imageops::overlay(
            &mut canvas,
            &icon,
            ((176 - icon.width()) / 2).into(),
            ((240 - icon.height()) / 2).into(),
        );
        return Some(
            image::DynamicImage::ImageRgba8(canvas)
                .into_rgb8()
                .into_raw(),
        );
    }
    let cover = src
        .resize_exact(151, 222, image::imageops::FilterType::Triangle)
        .into_rgb8();
    for x in 0u32..162 {
        let margin = if x < 11 {
            9 + (11 - x) / 2
        } else {
            9 + (x - 11) / 24
        };
        let h = 240 - margin * 2;
        for y in 0..h {
            let mut px = *cover.get_pixel(x.saturating_sub(11), y * 222 / h);
            if x < 11 {
                for channel in &mut px.0 {
                    *channel = if x == 9 { 212 } else { *channel / 2 + 45 };
                }
            }
            frame.put_pixel(7 + x, y + margin, px);
        }
    }
    Some(frame.into_raw())
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn links() {
        let c = entries(
            r#"<a href="/nintendo-wii-rom-good/"><img src="https://evil.local/" alt="A &amp; B"></a><a href="/nintendo-wii-rom-../evil/"><img alt="bad"></a><a href="/gamecube-rom-other/"><img alt="GC"></a>"#,
            Source::Wii,
        );
        assert_eq!(c.len(), 1);
        assert!(c[0].art.is_empty());
        assert_eq!(c[0].title, "A & B");
        let gc = entries(
            r#"<a href="/gamecube-rom-super-mario-sunshine-1/"><img src="https://cache.downloadroms.io/static/ab12/image.jpeg" alt="Super Mario Sunshine"></a>"#,
            Source::GameCube,
        );
        assert_eq!(gc.len(), 1);
        assert!(gc[0].gc);
        assert_eq!(
            gc[0].url,
            "https://www.romsgames.net/gamecube-rom-super-mario-sunshine-1/"
        );
        assert_eq!(gc[0].row(false)["platform"], "gamecube");
        assert!(Filters::parse("platform=gamecube").0.gc);
        assert!(!Filters::parse("platform=wii").0.gc);
    }
    #[test]
    fn combined() {
        let cards = [
            ("Wii Play", 2006),
            ("Wii Play Motion", 2011),
            ("Wii Play Pack", 0),
            ("Other", 2006),
        ]
        .map(|(t, y)| Card {
            title: t.into(),
            year: y,
            genre: "Misc".into(),
            ..Default::default()
        });
        let (mut f, _, _) = Filters::parse("q=play&initial=W&genre=Misc&year=2006&sort=3");
        assert_eq!(f.apply(&cards).len(), 1);
        f.year = 0;
        assert_eq!(f.apply(&cards)[2].year, 0);
        f.sort = 2;
        assert_eq!(f.apply(&cards)[0].year, 2011);
    }
    #[test]
    #[ignore = "live catalog"]
    fn live_index() {
        let (games, partial) = build(Source::Wii).unwrap();
        println!(
            "{} games, {} dated, partial {partial}",
            games.len(),
            games.iter().filter(|g| g.year > 0).count()
        );
        assert!(games
            .iter()
            .any(|g| g.title == "Wii Play" && g.year == 2006 && !g.art.is_empty()));
        let (cube, _) = build(Source::GameCube).unwrap();
        println!("{} GameCube games", cube.len());
        assert!(cube
            .iter()
            .any(|g| g.gc && g.title.contains("Melee") && g.year == 2001 && !g.art.is_empty()));
    }
}
