use crate::browse::{self, Card};
use serde_json::{json, Value};
use std::{
    collections::HashSet,
    io::{self, Read},
    sync::{Arc, Mutex},
};
use tiny_http::{Request, Response};

fn valid(s: &str) -> bool {
    !s.is_empty()
        && s.len() < 80
        && !s.starts_with('.')
        && s.bytes()
            .all(|c| c.is_ascii_alphanumeric() || b"._-".contains(&c))
}
pub fn catalog() -> io::Result<Vec<Card>> {
    let data = browse::bytes("https://hbb1.oscwii.org/api/v4/contents", 4_000_000)?;
    let records: Vec<Value> = serde_json::from_slice(&data)?;
    let mut apps = Vec::new();
    for r in records {
        let text = |field: &str| r[field].as_str().unwrap_or("").to_string();
        let slug = text("slug");
        if !valid(&slug) {
            continue;
        }
        apps.push(Card {
            title: text("name"),
            art: format!("https://hbb1.oscwii.org/api/contents/{slug}/icon.png"),
            token: browse::token(),
            url: slug,
            genre: text("category"),
            publisher: text("author"),
            version: text("version"),
            description: r["description"]["short"]
                .as_str()
                .unwrap_or("")
                .replace(['\n', '\r'], " "),
            size: r["assets"]["archive"]["size"].as_u64().unwrap_or(0),
            installed: r["uncompressed_size"].as_u64().unwrap_or(0),
            ..Default::default()
        });
    }
    if apps.is_empty() {
        return Err(io::Error::other("Empty Open Shop Channel response"));
    }
    Ok(apps)
}
pub struct File {
    pub path: String,
    pub bytes: Vec<u8>,
}
fn safe(path: &str) -> bool {
    path.len() <= 300
        && !path.contains(['\\', ':', '\0'])
        && !path.chars().any(char::is_control)
        && path
            .split('/')
            .all(|c| !c.is_empty() && c != "." && c != ".." && !c.ends_with(['.', ' ']))
}
pub fn archive(slug: &str) -> io::Result<Vec<u8>> {
    let app = browse::snapshot(browse::Source::Apps)
        .ok()
        .flatten()
        .and_then(|(rows, _)| rows.iter().find(|g| g.url == slug).cloned())
        .ok_or(io::ErrorKind::NotFound)?;
    let url = format!("https://hbb1.oscwii.org/api/contents/{slug}/{slug}.zip");
    let bytes = browse::bytes(&url, 200_000_000)?;
    if bytes.len() as u64 != app.size {
        return Err(io::Error::other("Archive length mismatch"));
    }
    Ok(bytes)
}
pub fn package(slug: &str) -> io::Result<Vec<File>> {
    let bytes = archive(slug)?;
    let mut zip = zip::ZipArchive::new(io::Cursor::new(bytes))?;
    let mut files = Vec::new();
    let mut seen = HashSet::new();
    let mut budget = 256_000_000u64;
    for i in 0..zip.len() {
        let mut f = zip.by_index(i)?;
        if f.is_dir() {
            continue;
        }
        let path = f.name().to_owned();
        if !safe(&path)
            || f.is_symlink()
            || f.size() > budget
            || !seen.insert(path.to_lowercase())
            || files.len() >= 4096
        {
            return Err(io::Error::other("Unsupported archive layout"));
        }
        let mut buf = Vec::new();
        let size = f.size();
        f.by_ref().take(size + 1).read_to_end(&mut buf)?;
        if buf.len() as u64 != size {
            return Err(io::ErrorKind::InvalidData.into());
        }
        budget -= size;
        files.push(File { path, bytes: buf });
    }
    files.sort_by_key(|file| file.path.ends_with("/boot.dol") || file.path.ends_with("/boot.elf"));
    Ok(files)
}
type Package = (String, Arc<Vec<File>>);
static CURRENT: Mutex<Option<Package>> = Mutex::new(None);
pub fn serve(req: Request, parts: &[&str], query: &str) -> io::Result<()> {
    match parts {
        [] => match browse::response(query, true) {
            Ok(data) => crate::server::reply(req, data),
            Err(_) => req.respond(Response::empty(502)),
        },
        [slug, "files"] => {
            let Ok(files) = package(slug) else {
                return req.respond(Response::empty(502));
            };
            let key = browse::token();
            let list = files
                .iter()
                .enumerate()
                .map(
                    |(i, f)| json!({"key":format!("{key}-{i}"),"path":f.path,"size":f.bytes.len()}),
                )
                .collect::<Vec<_>>();
            *CURRENT.lock().unwrap() = Some((format!("{slug}/{key}"), Arc::new(files)));
            crate::server::reply(req, json!({"files":list}))
        }
        [slug, "file", id] => {
            let Some((key, index)) = id.split_once('-') else {
                return req.respond(Response::empty(404));
            };
            let Some((_, files)) = CURRENT
                .lock()
                .unwrap()
                .as_ref()
                .filter(|(k, _)| k == &format!("{slug}/{key}"))
                .cloned()
            else {
                return req.respond(Response::empty(404));
            };
            let Some(file) = index.parse::<usize>().ok().and_then(|i| files.get(i)) else {
                return req.respond(Response::empty(404));
            };
            req.respond(Response::from_data(file.bytes.clone()).with_chunked_threshold(usize::MAX))
        }
        _ => req.respond(Response::empty(404)),
    }
}
#[test]
fn archive_paths() {
    assert!(safe("apps/game/boot.dol"));
    for p in [
        "../bad",
        "/tmp/x",
        "apps/../x",
        "apps/a\\b",
        "usb:/bad",
        "apps/. /bad",
    ] {
        assert!(!safe(p));
    }
}
