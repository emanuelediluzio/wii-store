// Online catalog. Only server-issued tokens can select a download.
use crate::{library, server::Session};
use serde_json::{json, Value};
use std::time::Duration;
use std::{
    io::{self, Read},
    path::Path,
    sync::{Arc, Mutex},
};

const BASE: &str = "https://www.romsgames.net";
type Entries = Vec<(String, String)>;
pub(crate) type ResultPage = Result<Entries, String>;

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

pub(crate) fn fetch(page: u32, query: &str) -> ResultPage {
    let agent: ureq::Agent = ureq::Agent::config_builder()
        .timeout_global(Some(Duration::from_secs(12)))
        .build()
        .into();
    let url = if query.is_empty() {
        format!("{BASE}/roms/nintendo-wii/?page={page}&sort=popularity")
    } else {
        let q = form_urlencoded::byte_serialize(query.as_bytes()).collect::<String>();
        format!("{BASE}/search/?q={q}&page={page}")
    };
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
    assert!(fetch(1, "").unwrap().len() > 1);
    assert!(fetch(1, "Wii Play")
        .unwrap()
        .iter()
        .any(|(title, _)| title == "Wii Play"));
}

#[derive(Default)]
pub struct Online {
    pub enabled: bool,
    rows: Mutex<Vec<(String, String, String)>>,
    job: Mutex<Job>,
}
#[derive(Default)]
struct Job {
    token: String,
    message: String,
    running: bool,
    game: Option<String>,
    cancel: bool,
}
impl Online {
    pub fn new(enabled: bool) -> Self {
        Self {
            enabled,
            ..Default::default()
        }
    }
    pub fn page(&self, query: &str) -> Result<Value, String> {
        let mut page = 1;
        let mut search = String::new();
        for (k, v) in form_urlencoded::parse(query.as_bytes()) {
            match k.as_ref() {
                "page" => page = v.parse::<u32>().unwrap_or(1).clamp(1, 100),
                "q" => search = v.chars().take(64).collect(),
                _ => {}
            }
        }
        let entries = fetch(page, &search)?;
        let mut rows = self.rows.lock().unwrap();
        rows.clear();
        let mut apps = Vec::new();
        for (title, url) in entries {
            let token = uuid::Uuid::new_v4().simple().to_string()[..24].to_string();
            apps.push(json!({"name":token,"display_name":title,"category":"Wii"}));
            rows.push((token, title, url));
        }
        Ok(json!({"apps":apps}))
    }

    pub fn status(&self, token: &str) -> Option<Value> {
        let job = self.job.lock().unwrap();
        (job.token == token && !token.is_empty())
            .then(|| json!({"message":job.message,"id":job.game,"running":job.running as u8}))
    }
    pub fn cancel(&self, token: &str) {
        let mut job = self.job.lock().unwrap();
        if job.token == token {
            job.cancel = true;
        }
    }
    pub fn stop(&self) {
        self.job.lock().unwrap().cancel = true;
    }

    pub fn start(session: Arc<Session>, key: &str) -> bool {
        let Some((token, title, url)) = session
            .online
            .rows
            .lock()
            .unwrap()
            .iter()
            .find(|r| r.0 == key)
            .cloned()
        else {
            return false;
        };
        let mut job = session.online.job.lock().unwrap();
        if job.running {
            return false;
        }
        *job = Job {
            token,
            message: "Contacting Roms Games...".into(),
            running: true,
            ..Default::default()
        };
        drop(job);
        std::thread::spawn(move || {
            let result = download(&session, &url, &title);
            let mut job = session.online.job.lock().unwrap();
            job.running = false;
            job.message = match result {
                Ok(game) if !job.cancel => {
                    let id = game.id.clone();
                    session
                        .games
                        .lock()
                        .unwrap()
                        .games
                        .entry(id.clone())
                        .or_insert(game);
                    job.game = Some(id);
                    "Ready to install".into()
                }
                Ok(_) => "Cancelled".into(),
                Err(e) => e.to_string(),
            };
            *session.event.lock().unwrap() = job.message.clone();
        });
        true
    }
}
fn progress(s: &Session, msg: String) -> io::Result<()> {
    let mut job = s.online.job.lock().unwrap();
    if job.cancel {
        return Err(io::Error::other("Cancelled"));
    }
    job.message = msg.clone();
    *s.event.lock().unwrap() = msg;
    Ok(())
}

fn download(
    s: &Session,
    url: &str,
    title: &str,
) -> Result<library::Game, Box<dyn std::error::Error>> {
    let agent: ureq::Agent = ureq::Agent::config_builder()
        .max_redirects(0)
        .timeout_global(Some(Duration::from_secs(3600)))
        .timeout_recv_response(Some(Duration::from_secs(25)))
        .build()
        .into();
    let html = agent
        .get(url)
        .call()?
        .body_mut()
        .with_config()
        .limit(2_000_000)
        .read_to_string()?;
    let id = html
        .split_once("data-media-id=\"")
        .and_then(|(_, v)| v.split('"').next())
        .filter(|s| !s.is_empty() && s.bytes().all(|c| c.is_ascii_digit()))
        .ok_or("Download unavailable")?;
    let endpoint = format!("{url}?download");
    let payload: Value = serde_json::from_str(
        &agent
            .post(&endpoint)
            .header("Accept", "application/json")
            .send_form([("mediaId", id)])?
            .body_mut()
            .with_config()
            .limit(512000)
            .read_to_string()?,
    )?;
    let link = payload["downloadUrl"]
        .as_str()
        .filter(|v| v.starts_with("https://static.romsgames.net/") && !v.contains(['?', '#']))
        .ok_or("Site did not offer a direct download")?;
    let attach = payload["downloadName"]
        .as_str()
        .ok_or("Missing archive name")?;
    let size = payload["media"]["size"]
        .as_u64()
        .filter(|n| (1..=9_500_000_000).contains(n))
        .ok_or("Invalid archive size")?;
    let args = form_urlencoded::Serializer::new(String::new())
        .append_pair("mediaId", id)
        .append_pair("attach", attach)
        .finish();
    progress(s, format!("Downloading {} MB", size / 1_000_000))?;
    let cache = s
        .saves
        .parent()
        .ok_or("Missing app directory")?
        .join("downloads");
    std::fs::create_dir_all(&cache)?;
    let path = cache.join(format!("{id}-{size}.part"));
    let mut file = std::fs::OpenOptions::new()
        .append(true)
        .create(true)
        .open(&path)?;
    let mut received = file.metadata()?.len();
    if received > size {
        file.set_len(0)?;
        received = 0;
    }
    let mut failures = 0;
    while received < size {
        let mut request = agent
            .get(format!("{link}?{args}"))
            .header("Referer", &endpoint);
        if received > 0 {
            request = request.header("Range", format!("bytes={received}-"));
        }
        let mut response = request.call()?;
        if received == 0 {
            if response.status() != 200 {
                return Err("Unexpected download response".into());
            }
        } else {
            let range = format!("bytes {}-{}/{}", received, size - 1, size);
            if response.status() != 206
                || response
                    .headers()
                    .get("Content-Range")
                    .and_then(|v| v.to_str().ok())
                    != Some(&range)
            {
                return Err("Invalid download range".into());
            }
        }
        let mut reader = response.body_mut().as_reader();
        let mut buf = [0; 65536];
        while received < size {
            let count = buf.len().min((size - received) as usize);
            let n = match reader.read(&mut buf[..count]) {
                Ok(0) | Err(_) => break,
                Ok(n) => n,
            };
            std::io::Write::write_all(&mut file, &buf[..n])?;
            received += n as u64;
            progress(
                s,
                format!(
                    "Downloading  {} / {} MB  ({}%)",
                    received / 1_000_000,
                    size / 1_000_000,
                    received * 100 / size
                ),
            )?;
        }
        if received < size {
            failures += 1;
            if failures >= 3 {
                return Err("Interrupted. Select again to resume.".into());
            }
        }
    }
    drop(file);
    progress(s, "Extracting on computer...".into())?;
    let dir = Arc::new(tempfile::tempdir()?);
    let result = unpack(&path, dir.path());
    if result.is_ok()
        || result
            .as_ref()
            .is_err_and(|e| e.kind() == io::ErrorKind::InvalidData)
    {
        let _ = std::fs::remove_file(path);
    }
    let mut game = result?;
    if game.state == "ready" {
        let input = dir.path().join("game.nkit.iso");
        if input.is_file() {
            let _ = std::fs::remove_file(input);
        }
    }
    game.title = title.into();
    game.cache = Some(dir);
    Ok(game)
}

// Stream one image to a fixed file. No archive member name is used as a path.
fn unpack(path: &Path, dir: &Path) -> io::Result<library::Game> {
    use std::process::Stdio;
    let mut child = library::tool_command("7z")
        .args(["x", "-so", "-r", "-p-"])
        .arg(path)
        .args(["*.iso", "*.wbfs", "*.rvz"])
        .stdin(Stdio::null())
        .stdout(Stdio::piped())
        .stderr(Stdio::null())
        .spawn()
        .map_err(|_| io::Error::other("Install 7-Zip (7z) on the computer"))?;
    let raw = dir.join("image");
    let result = (|| {
        let mut f = std::fs::File::create(&raw)?;
        io::copy(
            &mut child.stdout.take().unwrap().take(9_500_000_001),
            &mut f,
        )
    })();
    if result.is_err() || matches!(result, Ok(9_500_000_001)) {
        let _ = child.kill();
    }
    let status = child.wait()?;
    if !status.success() || result? < 608 {
        return Err(io::Error::new(
            io::ErrorKind::InvalidData,
            "Incomplete or unsupported archive",
        ));
    }
    let mut header = [0; 608];
    std::fs::File::open(&raw)?.read_exact(&mut header)?;
    let ext = match &header[..4] {
        b"WBFS" => "wbfs",
        b"RVZ\x01" => "rvz",
        _ if &header[512..516] == b"NKIT" => "nkit.iso",
        _ => "iso",
    };
    let image = dir.join(format!("game.{ext}"));
    std::fs::rename(raw, &image)?;
    let image = if ext == "nkit.iso" {
        restore(&image, dir)?
    } else {
        image
    };
    library::inspect(&image)
        .filter(|g| g.platform == "wii")
        .ok_or_else(|| io::Error::other("Unsupported Wii disc image"))
}
fn restore(image: &Path, dir: &Path) -> io::Result<std::path::PathBuf> {
    let out = dir.join("converted");
    std::fs::create_dir(&out)?;
    let status = library::tool_command("nkit")
        .args(["convert", "--no-config", "--format", "wbfs", "--output"])
        .arg(&out)
        .arg("--temp")
        .arg(dir)
        .arg(image)
        .current_dir(dir)
        .stdin(std::process::Stdio::null())
        .status()
        .map_err(|_| io::Error::other("Install the NKit CLI on the computer"))?;
    if !status.success() {
        return Err(io::Error::other("NKit conversion failed"));
    }
    let result = walkdir::WalkDir::new(out)
        .into_iter()
        .flatten()
        .find(|f| {
            f.file_type().is_file()
                && f.path()
                    .extension()
                    .is_some_and(|x| x.eq_ignore_ascii_case("wbfs"))
        })
        .ok_or_else(|| io::Error::other("NKit did not produce a WBFS"))?;
    Ok(result.into_path())
}

#[test]
fn rejects_stale_requests_and_keeps_cancellation_scoped() {
    let online = Online::new(true);
    assert!(online.status("stale").is_none());
    *online.job.lock().unwrap() = Job {
        token: "current".into(),
        running: true,
        ..Default::default()
    };
    online.cancel("stale");
    assert!(!online.job.lock().unwrap().cancel);
    assert_eq!(online.status("current").unwrap()["running"], 1);
    online.cancel("current");
    assert!(online.job.lock().unwrap().cancel);
}

#[test]
#[ignore = "requires 7z"]
fn extract_archive_without_using_member_paths() {
    let tmp = tempfile::tempdir().unwrap();
    let mut wbfs = vec![0u8; 4096];
    wbfs[..4].copy_from_slice(b"WBFS");
    wbfs[8] = 9;
    wbfs[512..518].copy_from_slice(b"TEST01");
    wbfs[536..540].copy_from_slice(&[0x5d, 0x1c, 0x9e, 0xa3]);
    std::fs::write(tmp.path().join("source.wbfs"), &wbfs).unwrap();
    assert!(library::tool_command("7z")
        .current_dir(tmp.path())
        .args(["a", "-t7z", "download.part", "source.wbfs"])
        .status()
        .unwrap()
        .success());
    let game = unpack(&tmp.path().join("download.part"), tmp.path()).unwrap();
    assert_eq!(game.id, "TEST01");
    assert_eq!(std::fs::read(game.source).unwrap(), wbfs);
}
