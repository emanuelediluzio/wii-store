use crate::library::Library;
use serde_json::json;
use std::{
    fs::{self, File},
    io::{self, Read, Seek, SeekFrom},
    path::{Path, PathBuf},
    sync::{Arc, Mutex},
    thread,
    time::SystemTime,
};
use tiny_http::{Header, Request, Response, Server};

pub struct Session {
    pub inbox: Option<PathBuf>,
    pub online: crate::catalog::Online,
    pub covers: crate::covers::Covers,
    pub games: Mutex<Library>,
    pub key: String,
    pub saves: PathBuf,
    pub event: Mutex<String>,
}

impl Session {
    pub fn start(self, ip: std::net::IpAddr) -> io::Result<(Arc<Self>, Arc<Server>)> {
        let server = Arc::new(Server::http((ip, 8090)).map_err(io::Error::other)?);
        let session = Arc::new(self);
        for _ in 0..4 {
            let session = session.clone();
            let listener = server.clone();
            thread::spawn(move || {
                while let Ok(req) = listener.recv() {
                    if let Err(e) = session.handle(req) {
                        *session.event.lock().unwrap() = e.to_string()
                    }
                }
            });
        }
        Ok((session, server))
    }

    pub(crate) fn handle(self: &Arc<Self>, mut req: Request) -> io::Result<()> {
        let url = req.url().to_owned();
        let (path, query) = url.split_once('?').unwrap_or((&url, ""));
        let pieces: Vec<_> = path.split('/').collect();
        if let ["", "pair", code] = pieces.as_slice() {
            if !crate::pair::check(code) {
                return req.respond(Response::empty(403));
            }
            let host = req
                .headers()
                .iter()
                .find(|h| h.field.equiv("Host"))
                .map(|h| h.value.as_str().to_owned())
                .unwrap_or_default();
            let body = format!("server = http://{}/{}\n", host, self.key);
            return req.respond(Response::from_string(body));
        }
        let ["", key, "api", "v1", route @ ..] = pieces.as_slice() else {
            return req.respond(Response::empty(404));
        };
        if route == ["friends"] && (*key == crate::friends::key() || *key == self.key) {
            return crate::friends::serve(req);
        }
        if *key != self.key {
            return req.respond(Response::empty(404));
        }
        let method = req.method().as_str().to_owned();
        if method == "GET" {
            if let ["homebrew", rest @ ..] = route {
                if rest.is_empty() {
                    for _ in 0..200 {
                        if !matches!(
                            crate::browse::snapshot(crate::browse::Source::Apps),
                            Ok(None)
                        ) {
                            break;
                        }
                        thread::sleep(std::time::Duration::from_millis(100));
                    }
                }
                return crate::shop::serve(req, rest, query);
            }
            if let ["online", key, "art"] = route {
                if let Some(card) = crate::browse::lookup(key) {
                    if !self.online.enabled && card.url.starts_with("https:") {
                        return req.respond(Response::empty(403));
                    }
                    return match crate::browse::image(&card) {
                        Some(bytes) if !bytes.is_empty() => req.respond(
                            Response::from_data(bytes.as_ref().clone())
                                .with_chunked_threshold(usize::MAX),
                        ),
                        Some(_) => req.respond(Response::empty(404)),
                        None => req.respond(Response::empty(202)),
                    };
                }
                return req.respond(Response::empty(404));
            }
        }
        if route == ["stats"] && method == "POST" {
            if req.body_length().is_none_or(|n| n > 65536) {
                return req.respond(Response::empty(413));
            }
            let mut body = String::new();
            req.as_reader().take(65537).read_to_string(&mut body)?;
            let n = crate::stats::merge(&body);
            return req.respond(Response::from_string(n.to_string()));
        }
        if route.first() == Some(&"online") {
            if !self.online.enabled {
                return req.respond(Response::empty(403));
            }
            return match (method.as_str(), route) {
                ("GET", ["online"]) => match self.online.page(query) {
                    Ok(data) => reply(req, data),
                    Err(msg) => reply(req, json!({"error":msg,"apps":[]})),
                },
                ("POST", ["online", key]) if crate::catalog::Online::start(self.clone(), key) => {
                    req.respond(Response::empty(202))
                }
                ("GET", ["online", key]) => match self.online.status(key) {
                    Some(data) => reply(req, data),
                    None => req.respond(Response::empty(404)),
                },
                ("POST", ["online", key, "cancel"]) => {
                    self.online.cancel(key);
                    req.respond(Response::empty(204))
                }
                _ => req.respond(Response::empty(409)),
            };
        }
        if method == "GET" && route == ["games"] {
            let params: std::collections::HashMap<_, _> = form_urlencoded::parse(query.as_bytes())
                .into_owned()
                .collect();
            let q = params.get("q").cloned().unwrap_or_default().to_lowercase();
            let library = self.games.lock().unwrap();
            let folder = match params.get("folder") {
                Some(s) => match s.parse::<usize>() {
                    Ok(n) if n < library.folders.len() => Some(n),
                    _ => return req.respond(Response::empty(404)),
                },
                None => None, // Flat catalog for older clients.
            };
            let category = params.get("category").map_or("", String::as_str);
            let mut list = Vec::new();
            if let Some(parent) = folder.filter(|_| q.is_empty() && category.is_empty()) {
                for (idx, child) in library.folders.iter().enumerate().skip(1) {
                    if child.parent == parent {
                        list.push(json!({"title":child.name,"directory":idx}));
                    }
                }
            }
            for g in library.games.values() {
                let visible = folder.is_none_or(|f| {
                    if q.is_empty() && category.is_empty() {
                        g.folder == f
                    } else {
                        library.within(g.folder, f)
                    }
                });
                if visible
                    && (category.is_empty() || category == g.category)
                    && (g.title.to_lowercase().contains(&q) || g.id.to_lowercase().contains(&q))
                {
                    list.push(json!({"id":g.id,"title":g.title,"platform":g.platform,"category":g.category,"size":g.size,"state":g.state}));
                }
            }
            let current = &library.folders[folder.unwrap_or_default()];
            let data = json!({"folderName":current.name,"parent":current.parent,"categories":["Wii","GameCube"],"games":list});
            drop(library);
            return reply(req, data);
        }
        if let ("GET", ["covers", file]) = (method.as_str(), route) {
            let Some((id, ext)) = file.split_once('.') else {
                return req.respond(Response::empty(404));
            };
            let cover = self.games.lock().unwrap().games.get(id).map(|g| g.cover_id().to_owned());
            let Some(cover) = cover.filter(|_| matches!(ext, "png" | "rgb")) else {
                return req.respond(Response::empty(404));
            };
            return self.covers.serve(req, &cover, ext, query == "refresh=1");
        }
        if route.first() == Some(&"mods") {
            return crate::mods::handle(self, req, &method, &route[1..], query);
        }
        if let ["incoming", platform, id, parts] = route {
            return crate::incoming::handle(self, req, platform, id, parts);
        }
        if let ["saves", platform, id] = route {
            if !crate::incoming::valid_id(id) || !matches!(*platform, "wii" | "gamecube") {
                return req.respond(Response::empty(404));
            }
            let folder = self.saves.join(platform).join(id);
            return match method.as_str() {
                "POST" => {
                    let Some(n @ 1..=67108864) = req.body_length() else {
                        return req.respond(Response::empty(413));
                    };
                    fs::create_dir_all(&folder)?;
                    let mut tmp = tempfile::NamedTempFile::new_in(&folder)?;
                    if io::copy(&mut req.as_reader().take(n as u64), &mut tmp)? != n as u64 {
                        return req.respond(Response::empty(400));
                    }
                    tmp.as_file().sync_all()?;
                    let stamp = SystemTime::now()
                        .duration_since(SystemTime::UNIX_EPOCH)
                        .unwrap_or_default()
                        .as_nanos();
                    tmp.persist_noclobber(folder.join(format!("{stamp:030}.save")))?;
                    *self.event.lock().unwrap() = format!("Saved a new backup for {id}");
                    req.respond(Response::empty(201))
                }
                "GET" => {
                    let file = fs::read_dir(folder)
                        .into_iter()
                        .flatten()
                        .flatten()
                        .map(|e| e.path())
                        .filter(|p| p.extension().is_some_and(|s| s == "save") && !p.is_symlink())
                        .max();
                    if let Some(p) = file {
                        let n = p.metadata()?.len();
                        return stream(req, &p, 0, n);
                    }
                    req.respond(Response::empty(404))
                }
                _ => req.respond(Response::empty(405)),
            };
        }
        let Some(id) = route.get(1) else {
            return req.respond(Response::empty(404));
        };
        let Some(game) = self.games.lock().unwrap().games.get(*id).cloned() else {
            return req.respond(Response::empty(404));
        };
        match (method.as_str(), route) {
            ("GET", ["games", _]) => reply(req, json!(game)),
            ("POST", ["games", _, "prepare"]) => {
                let mut games = self.games.lock().unwrap();
                let g = games.games.get_mut(*id).unwrap();
                if matches!(g.state, "not_prepared" | "error") {
                    g.state = "preparing";
                    let mut job = g.clone();
                    let shared = self.clone();
                    thread::spawn(move || {
                        if let Err(e) = job.convert() {
                            job.error = e.to_string();
                            job.state = "error";
                        }
                        shared
                            .games
                            .lock()
                            .unwrap()
                            .games
                            .insert(job.id.clone(), job);
                    });
                }
                drop(games);
                req.respond(Response::empty(202))
            }
            ("GET", ["files", _, name]) => {
                if let Some(part) = game.parts.iter().find(|p| p.name == *name) {
                    *self.event.lock().unwrap() = format!("Sending {}", part.name);
                    return stream(req, &part.path, part.start, part.size);
                }
                req.respond(Response::empty(404))
            }
            _ => req.respond(Response::empty(404)),
        }
    }
}

pub(crate) fn reply(req: Request, data: serde_json::Value) -> io::Result<()> {
    req.respond(
        Response::from_string(data.to_string())
            .with_header("Content-Type: application/json".parse::<Header>().unwrap())
            .with_chunked_threshold(usize::MAX),
    )
}

fn stream(req: Request, path: &Path, start: u64, size: u64) -> io::Result<()> {
    let mut f = File::open(path)?;
    if path.is_symlink() || f.metadata()?.len() < start + size {
        return req.respond(Response::empty(409));
    }
    let range = req.headers().iter().find(|h| h.field.equiv("Range"));
    let mut offset = 0;
    let mut headers = vec![];
    if let Some(h) = range {
        let value = h
            .value
            .as_str()
            .strip_prefix("bytes=")
            .and_then(|v| v.strip_suffix('-'))
            .and_then(|v| v.parse::<u64>().ok());
        let Some(n) = value.filter(|n| *n < size) else {
            return req.respond(Response::empty(416));
        };
        offset = n;
        headers.push(
            format!("Content-Range: bytes {n}-{}/{size}", size - 1)
                .parse::<Header>()
                .unwrap(),
        );
    }
    f.seek(SeekFrom::Start(start + offset))?;
    let length = size - offset;
    let status = if range.is_some() { 206 } else { 200 };
    req.respond(
        Response::new(
            tiny_http::StatusCode(status),
            headers,
            f.take(length),
            Some(length as usize),
            None,
        )
        .with_chunked_threshold(usize::MAX),
    )
}
