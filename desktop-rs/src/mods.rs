//! Mods for Wii games: an open list of Riivolution packs, or a ZIP of your own. The chosen one
//! is built into a separate copy of the game, so the original stays as it is.
use crate::{disc, library::Game, riivolution as riiv, server, Session};
use serde_json::{json, Value};
use sha2::{Digest, Sha256};
use std::{
    fs,
    io::{self, Read},
    path::{Path, PathBuf},
    sync::{Arc, Mutex},
    thread,
    time::{Duration, SystemTime},
};
use tiny_http::{Request, Response};

/// Kept up to date by the RiftWii project; the packs stay on their authors' pages.
const LIST: &str = "https://riftwii.github.io/mods/mods.json";
const LIMIT: u64 = 8 << 30;

#[derive(Clone, Debug, Default)]
pub struct Mod {
    pub id: String,
    pub name: String,
    pub author: String,
    pub version: String,
    pub about: String,
    pub page: String,
    pub size: u64,
    /// Starts of the game IDs it is for.
    games: Vec<String>,
    url: String,
    sha256: String,
}

fn other(e: impl std::fmt::Display) -> io::Error {
    io::Error::other(e.to_string())
}

/// Where the copies with mods go.
pub fn folder(home: &Path) -> PathBuf {
    home.join("Modded games")
}

/// The original of a modded copy, from the note kept beside it.
pub fn made_from(image: &Path) -> Option<String> {
    let note: Value = serde_json::from_slice(&fs::read(image.with_file_name("mod.json")).ok()?).ok()?;
    note["base"].as_str().filter(|b| crate::incoming::valid_id(b)).map(Into::into)
}

fn agent(seconds: u64) -> ureq::Agent {
    ureq::Agent::config_builder()
        .https_only(true)
        .timeout_connect(Some(Duration::from_secs(20)))
        .timeout_recv_response(Some(Duration::from_secs(30)))
        .timeout_global(Some(Duration::from_secs(seconds)))
        .build()
        .into()
}

fn read_list(raw: &[u8]) -> Option<Vec<Mod>> {
    let data: Value = serde_json::from_slice(raw).ok()?;
    let text = |v: &Value| v.as_str().unwrap_or("").to_owned();
    let mods = data["apps"].as_array()?.iter().filter_map(|m| {
        let d = &m["download"];
        let id = text(&m["id"]);
        let sha256 = text(&d["sha256"]).to_lowercase();
        let fine = d["format"] == "zip"
            && !id.is_empty()
            && id.bytes().all(|b| b.is_ascii_alphanumeric() || b == b'-' || b == b'_')
            && sha256.len() == 64
            && text(&d["url"]).starts_with("https://");
        fine.then(|| Mod {
            id,
            name: text(&m["name"]),
            author: text(&m["author"]),
            version: text(&m["version"]),
            about: text(&m["description"]),
            page: text(&m["page"]),
            size: d["size"].as_u64().unwrap_or(0),
            games: m["games"].as_array().into_iter().flatten().map(text).filter(|g| g.len() >= 3).collect(),
            url: text(&d["url"]),
            sha256,
        })
    });
    Some(mods.collect())
}

/// The open list, kept for half a day; an old copy is better than none.
fn list(home: &Path) -> io::Result<Vec<Mod>> {
    static BUSY: Mutex<()> = Mutex::new(());
    let _one = BUSY.lock().unwrap_or_else(|e| e.into_inner());
    let path = home.join("mods/list.json");
    let age = path.metadata().and_then(|m| m.modified()).ok().and_then(|t| SystemTime::now().duration_since(t).ok());
    if age.is_none_or(|a| a > Duration::from_secs(12 * 3600)) {
        let got = agent(60).get(LIST).call().map_err(other).and_then(|mut r| r.body_mut().with_config().limit(16 << 20).read_to_vec().map_err(other));
        match got {
            Ok(raw) if read_list(&raw).is_some() => {
                fs::create_dir_all(home.join("mods"))?;
                fs::write(&path, raw)?;
            }
            _ if age.is_some() => (),
            Ok(_) => return Err(other("The list of mods cannot be read")),
            Err(e) => return Err(other(format!("The list of mods is not reachable: {e}"))),
        }
    }
    read_list(&fs::read(&path)?).ok_or_else(|| other("The list of mods cannot be read"))
}

/// Mods for a game: your own first, then the open list by name.
pub fn for_game(home: &Path, id: &str) -> io::Result<Vec<Mod>> {
    let mut own: Vec<Mod> = fs::read_dir(home.join("mods"))
        .into_iter()
        .flatten()
        .flatten()
        .filter_map(|e| {
            let id = e.file_name().into_string().ok().filter(|n| n.starts_with("own-"))?;
            Some(Mod { name: fs::read_to_string(e.path().join("name.txt")).ok()?, id, author: "Your ZIP".into(), ..Default::default() })
        })
        .filter(|m| packs(&home.join("mods").join(&m.id), id, 0, 0).is_ok_and(|p| !p.is_empty()))
        .collect();
    own.sort_by_key(|m| m.name.to_lowercase());
    match list(home) {
        Ok(mut all) => {
            all.retain(|m| m.games.iter().any(|g| id.starts_with(g.as_str())));
            all.sort_by_key(|m| m.name.to_lowercase());
            own.extend(all);
        }
        Err(e) if own.is_empty() => return Err(e),
        Err(_) => (),
    }
    Ok(own)
}

/// Unpacks a ZIP so that `riivolution/` and the folders beside it are at the top.
fn unpack(zip: &Path, dest: &Path) -> io::Result<()> {
    let mut zip = zip::ZipArchive::new(fs::File::open(zip)?).map_err(|_| other("Not a ZIP file"))?;
    let names: Vec<(usize, PathBuf)> = (0..zip.len())
        .filter_map(|i| {
            let f = zip.by_index_raw(i).ok()?;
            let p = f.enclosed_name()?;
            (!f.is_dir() && !f.is_symlink() && !p.starts_with("__MACOSX")).then_some((i, p))
        })
        .collect();
    let is_xml = |p: &Path| p.extension().is_some_and(|e| e.eq_ignore_ascii_case("xml"));
    let in_riiv = |p: &Path| p.parent().and_then(|d| d.file_name()).is_some_and(|d| d.eq_ignore_ascii_case("riivolution"));
    let top = names
        .iter()
        .filter(|(_, p)| is_xml(p) && in_riiv(p))
        .filter_map(|(_, p)| p.parent()?.parent())
        .min_by_key(|p| p.components().count())
        .ok_or_else(|| other("There is no Riivolution mod in this ZIP"))?
        .to_owned();
    let mut left = LIMIT.min(fs2::available_space(dest)?.saturating_sub(256 << 20));
    for (i, path) in &names {
        let Ok(inner) = path.strip_prefix(&top) else { continue };
        let to = dest.join(inner);
        fs::create_dir_all(to.parent().unwrap())?;
        let mut out = match fs::File::create_new(&to) {
            Err(e) if e.kind() == io::ErrorKind::AlreadyExists => continue, // same name, other case
            f => f?,
        };
        let f = zip.by_index(*i).map_err(other)?;
        let n = io::copy(&mut f.take(left + 1), &mut out)?;
        left = left.checked_sub(n).ok_or_else(|| other("Not enough space to unpack the mod"))?;
    }
    Ok(())
}

/// The packs in an unpacked mod that are for this game.
pub fn packs(dir: &Path, id: &str, version: u8, disc: u8) -> io::Result<Vec<riiv::Pack>> {
    let mut xmls: Vec<PathBuf> = fs::read_dir(dir)?
        .flatten()
        .filter(|e| e.file_name().eq_ignore_ascii_case("riivolution"))
        .filter_map(|e| fs::read_dir(e.path()).ok())
        .flat_map(|d| d.flatten().map(|e| e.path()))
        .filter(|p| p.is_file() && p.extension().is_some_and(|e| e.eq_ignore_ascii_case("xml")))
        .collect();
    xmls.sort();
    let (mut all, mut bad) = (vec![], None);
    for xml in xmls {
        match riiv::parse(dir, &xml, id, version, disc) {
            Ok(Some(p)) => all.push(p),
            Ok(None) => (),
            Err(e) => bad = Some(e),
        }
    }
    match bad {
        Some(e) if all.is_empty() => Err(e),
        _ => Ok(all),
    }
}

/// Adds a mod from a ZIP on the computer.
pub fn import(home: &Path, zip: &Path) -> io::Result<Mod> {
    let root = home.join("mods");
    fs::create_dir_all(&root)?;
    let stage = tempfile::tempdir_in(&root)?;
    unpack(zip, stage.path())?;
    let name = zip.file_stem().unwrap_or_default().to_string_lossy().replace(['_', '.'], " ");
    fs::write(stage.path().join("name.txt"), &name)?;
    let hash = Sha256::digest(name.as_bytes());
    let id = format!("own-{:02x}{:02x}{:02x}{:02x}", hash[0], hash[1], hash[2], hash[3]);
    let dest = root.join(&id);
    if dest.is_dir() {
        fs::remove_dir_all(&dest)?; // the same ZIP again: a newer version
    }
    fs::rename(stage.keep(), dest)?;
    Ok(Mod { id, name, author: "Your ZIP".into(), ..Default::default() })
}

/// Downloads and unpacks a mod, once.
fn fetch(home: &Path, m: &Mod, say: &dyn Fn(String)) -> io::Result<PathBuf> {
    let root = home.join("mods");
    let dest = root.join(&m.id);
    let mark = dest.join("version.txt");
    if m.url.is_empty() || fs::read_to_string(&mark).is_ok_and(|v| v == m.sha256) {
        return Ok(dest);
    }
    fs::create_dir_all(&root)?;
    say(format!("Downloading {}...", m.name));
    let mut res = agent(3600).get(&m.url).call().map_err(|e| other(format!("Could not download the mod: {e}")))?;
    let mut from = res.body_mut().with_config().limit(m.size.max(1) + 1).reader();
    let mut file = tempfile::NamedTempFile::new_in(&root)?;
    let (mut hash, mut buf, mut got) = (Sha256::new(), vec![0; 1 << 16], 0u64);
    loop {
        let n = from.read(&mut buf).map_err(|e| other(format!("The download stopped: {e}")))?;
        if n == 0 {
            break;
        }
        hash.update(&buf[..n]);
        io::Write::write_all(&mut file, &buf[..n])?;
        got += n as u64;
        say(format!("Downloading {}  {}%", m.name, got * 100 / m.size.max(1)));
    }
    if hash.finalize().iter().map(|b| format!("{b:02x}")).collect::<String>() != m.sha256 {
        return Err(other("The download does not match the list: try again tomorrow, when the list is renewed"));
    }
    say(format!("Unpacking {}...", m.name));
    let stage = tempfile::tempdir_in(&root)?;
    unpack(file.path(), stage.path())?;
    fs::write(stage.path().join("version.txt"), &m.sha256)?;
    if dest.is_dir() {
        fs::remove_dir_all(&dest)?;
    }
    fs::rename(stage.keep(), &dest)?;
    Ok(dest)
}

/// Work under way, shown by the app and asked for by the Wii.
#[derive(Clone, Default)]
pub struct Job {
    pub key: String, // game/mod
    pub running: bool,
    pub message: String,
    pub failed: bool,
    /// The options of the mod, once downloaded.
    pub options: Option<Vec<riiv::Opt>>,
    /// The finished copy.
    pub game: Option<Game>,
}
static JOB: Mutex<Option<Job>> = Mutex::new(None);

pub fn job() -> Job {
    JOB.lock().unwrap().clone().unwrap_or_default()
}
fn update(f: impl FnOnce(&mut Job)) {
    f(JOB.lock().unwrap().get_or_insert_default())
}
pub fn clear() {
    let mut job = JOB.lock().unwrap();
    if !job.as_ref().is_some_and(|j| j.running) {
        *job = None;
    }
}

/// Gets the mod and, with `picked`, builds the copy into `dest`. One job at a time.
pub fn start(home: PathBuf, game: Game, m: Mod, picked: Option<Vec<usize>>, dest: PathBuf, done: impl FnOnce(&Game) + Send + 'static) -> bool {
    {
        let mut job = JOB.lock().unwrap();
        if job.as_ref().is_some_and(|j| j.running) {
            return false;
        }
        *job = Some(Job { key: format!("{}/{}", game.id, m.id), running: true, message: "Getting ready...".into(), ..Default::default() });
    }
    thread::spawn(move || {
        let work = std::panic::AssertUnwindSafe(|| run(&home, game, &m, picked, &dest));
        let result = std::panic::catch_unwind(work).unwrap_or_else(|_| Err(other("This game or mod cannot be read")));
        match result {
            Ok((options, made)) => {
                if let Some(g) = &made {
                    done(g);
                }
                update(|j| {
                    j.message = if made.is_some() { "Ready".into() } else { String::new() };
                    (j.options, j.game, j.running) = (Some(options), made, false);
                });
            }
            Err(e) => update(|j| (j.message, j.failed, j.running) = (e.to_string(), true, false)),
        }
    });
    true
}

fn run(home: &Path, mut game: Game, m: &Mod, picked: Option<Vec<usize>>, dest: &Path) -> io::Result<(Vec<riiv::Opt>, Option<Game>)> {
    let say = |s: String| update(|j| j.message = s);
    if game.platform != "wii" || !game.base.is_empty() {
        return Err(other("Choose an original Wii game"));
    }
    let dir = fetch(home, m, &say)?;
    let mut head = [0; 8];
    if game.state == "ready" {
        disc::open(&game.source, &game.parts)?.read_exact(&mut head)?;
    }
    let mut packs = packs(&dir, &game.id, head[7], head[6])?;
    if packs.is_empty() {
        return Err(other("This mod is for another version of the game"));
    }
    if let Some(picked) = &picked {
        for (o, &n) in packs.iter_mut().flat_map(|p| &mut p.options).zip(picked) {
            o.selected = n.min(o.choices.len());
        }
    }
    let options: Vec<_> = packs.iter().flat_map(|p| p.options.clone()).collect();
    if picked.is_none() {
        return Ok((options, None));
    }
    if game.state != "ready" {
        say(format!("Preparing {}...", game.title));
        game.convert()?;
    }
    fs::create_dir_all(dest)?;
    if fs2::available_space(dest)? < game.size + (512 << 20) {
        return Err(other(format!("Not enough space: {:.1} GB needed", (game.size + (512 << 20)) as f64 / 1e9)));
    }
    let stage = tempfile::Builder::new().prefix(".wiistore-").tempdir_in(dest)?;
    let label: Vec<String> = options.iter().map(|o| o.selected.to_string()).collect();
    let image = disc::open(&game.source, &game.parts)?;
    let id = riiv::build(image, &packs, &m.name, &format!("{}/{}", m.id, label.join(",")), stage.path(), &mut |p| {
        say(format!("Adding {} to {}  {p}%", m.name, game.title))
    })?;
    fs::write(stage.path().join("mod.json"), json!({"base":game.id,"mod":m.id,"name":m.name,"author":m.author,"page":m.page}).to_string())?;
    let title: String = m.name.chars().filter(|c| c.is_alphanumeric() || " -_".contains(*c)).take(60).collect();
    let to = dest.join(format!("{} [{id}]", title.trim()));
    if to.exists() {
        if made_from(&to.join("x")).is_none() {
            return Err(other("A folder with that name is already there"));
        }
        fs::remove_dir_all(&to)?; // the same mod with the same choices
    }
    fs::rename(stage.keep(), &to)?;
    // On a drive for the Wii, tell Wii Store whose cover to show.
    let store = dest.parent().map(|d| d.join("apps/wii-store")).filter(|d| d.is_dir());
    if let Some(covers) = store.map(|d| d.join("covers")) {
        if fs::create_dir_all(&covers).is_ok() {
            let _ = fs::write(covers.join(format!("{id}.base")), &game.id);
        }
    }
    let made = crate::library::inspect(&to.join(format!("{id}.wbfs"))).filter(|g| g.state == "ready");
    Ok((options, Some(made.ok_or_else(|| other("The new copy cannot be read"))?)))
}

fn describe(job: &Job) -> Value {
    let options = job.options.iter().flatten().map(|o| {
        let names: Vec<_> = o.choices.iter().map(|c| &c.name).collect();
        json!({"name":o.name,"choices":names,"selected":o.selected})
    });
    json!({"running":job.running as u8,"failed":job.failed as u8,"message":job.message,
        "ready":job.options.is_some() as u8,"options":options.collect::<Vec<_>>(),"id":job.game.as_ref().map(|g| &g.id)})
}

/// What the Wii asks for: `mods/<game>` lists, POST `mods/<game>/<mod>` downloads,
/// `?o=1,0` builds, and GET on the same address tells how it is going.
pub fn handle(session: &Arc<Session>, req: Request, method: &str, route: &[&str], query: &str) -> io::Result<()> {
    let Some(home) = session.saves.parent().map(Path::to_owned) else {
        return req.respond(Response::empty(404));
    };
    let Some(id) = route.first().filter(|i| crate::incoming::valid_id(i)) else {
        return req.respond(Response::empty(404));
    };
    let game = session.games.lock().unwrap().games.get(*id).cloned();
    match (method, route) {
        ("GET", [_]) => {
            let mods = match for_game(&home, id) {
                Ok(m) => m,
                Err(e) => return server::reply(req, json!({"here":game.is_some() as u8,"error":e.to_string(),"mods":[]})),
            };
            let mods: Vec<_> = mods.iter().map(|m| json!({"id":m.id,"name":m.name,"author":m.author,"about":m.about,"size":m.size})).collect();
            server::reply(req, json!({"here":game.is_some() as u8,"backups":session.inbox.is_some() as u8,"mods":mods}))
        }
        ("GET", [_, m]) => {
            let job = job();
            if job.key != format!("{id}/{m}") {
                return req.respond(Response::empty(404));
            }
            server::reply(req, describe(&job))
        }
        ("POST", [_, m]) => {
            let Some(game) = game else { return req.respond(Response::empty(404)) };
            let Some(m) = for_game(&home, id).ok().and_then(|l| l.into_iter().find(|x| x.id == *m)) else {
                return req.respond(Response::empty(404));
            };
            let picked = query.strip_prefix("o=").map(|o| o.split(',').map(|n| n.parse().unwrap_or(0)).collect());
            let shared = session.clone();
            let dest = folder(&home);
            let ok = start(home, game, m, picked, dest, move |g| {
                shared.games.lock().unwrap().games.insert(g.id.clone(), g.clone());
                *shared.event.lock().unwrap() = format!("{} is ready for your Wii", g.title);
            });
            req.respond(Response::empty(if ok { 202 } else { 409 }))
        }
        _ => req.respond(Response::empty(405)),
    }
}

#[test]
#[ignore = "MOD_ZIPS=<folder>: reads every mod in it"]
fn read_every_mod() {
    let raw = fs::read(std::env::var("MOD_LIST").unwrap()).unwrap();
    let all = read_list(&raw).unwrap();
    let zips = PathBuf::from(std::env::var("MOD_ZIPS").unwrap());
    let (mut fine, mut seen) = (0, 0);
    for m in all {
        let zip = zips.join(format!("{}.zip", m.id));
        if !zip.is_file() {
            continue;
        }
        seen += 1;
        let dir = tempfile::tempdir().unwrap();
        if let Err(e) = unpack(&zip, dir.path()) {
            println!("{} {}: {e}", m.id, m.name);
            continue;
        }
        let ids: Vec<String> = m.games.iter().flat_map(|g| "EPJK".chars().map(move |r| format!("{:0<6}", if g.len() == 3 { format!("{g}{r}01") } else { format!("{g}01") }))).collect();
        let tries: Vec<_> = ids.iter().map(|i| packs(dir.path(), &i[..6], 0, 0)).collect();
        if tries.iter().any(|t| t.as_ref().is_ok_and(|p| p.iter().any(|p| !p.options.is_empty()))) {
            fine += 1;
        } else {
            println!("{} {} {:?}: {:?}", m.id, m.name, m.games, tries.into_iter().find_map(|t| t.err()));
        }
        for p in ids.iter().filter_map(|i| packs(dir.path(), &i[..6], 0, 0).ok()).find(|p| !p.is_empty()).into_iter().flatten() {
            if let Some(s) = p.outside() {
                println!("   {} {}: {s}", m.id, m.name);
            }
        }
    }
    println!("{fine} of {seen} readable");
}

/// MOD_HOME and MOD_ZIP: adds a ZIP the way the button does.
#[test]
#[ignore = "helper to try the app"]
fn add_zip() {
    let var = |n: &str| PathBuf::from(std::env::var(n).unwrap());
    println!("{:?}", import(&var("MOD_HOME"), &var("MOD_ZIP")).unwrap());
}
