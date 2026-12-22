use image::ImageFormat;
use std::{
    collections::HashMap,
    fs,
    io::{self, Write},
    path::{Path, PathBuf},
    sync::{Arc, Mutex},
    thread,
    time::{Duration, Instant},
};
use tiny_http::{Header, Request, Response};

pub struct Covers {
    dir: PathBuf,
    // None marks an in-flight lookup. Expire misses to allow offline retries.
    jobs: Arc<Mutex<HashMap<String, Option<Instant>>>>,
}

impl Covers {
    pub fn new(dir: PathBuf) -> Self {
        Self {
            dir,
            jobs: Default::default(),
        }
    }

    pub fn serve(&self, req: Request, id: &str, ext: &str, refresh: bool) -> io::Result<()> {
        let path = self.dir.join(format!("{id}.png"));
        let mut jobs = self.jobs.lock().unwrap();
        let pending = matches!(jobs.get(id), Some(None));
        let missed = matches!(jobs.get(id),Some(Some(t)) if t.elapsed()<Duration::from_secs(300));
        if !refresh && !pending {
            if let Ok(bytes) = fs::read(&path) {
                if let Some((data, mime)) = render(&bytes, ext) {
                    drop(jobs);
                    let h = Header::from_bytes("Content-Type", mime).unwrap();
                    return req.respond(
                        Response::from_data(data)
                            .with_header(h)
                            .with_chunked_threshold(usize::MAX),
                    );
                }
            }
            if missed {
                return req.respond(Response::empty(404));
            }
        }
        // Preview requests return immediately, so the Wii can keep scrolling.
        if ext == "rgb" {
            if !pending && jobs.values().filter(|v| v.is_none()).count() < 3 {
                jobs.insert(id.into(), None);
                let state = self.jobs.clone();
                let id = id.to_owned();
                thread::spawn(move || {
                    let ok = fetch(&path, &id).is_some();
                    let mut jobs = state.lock().unwrap();
                    if ok {
                        jobs.remove(&id);
                    } else {
                        jobs.insert(id, Some(Instant::now()));
                    }
                });
            }
            return req.respond(Response::empty(202));
        }
        drop(jobs);
        if let Some(bytes) = fetch(&path, id) {
            return req.respond(
                Response::from_data(bytes)
                    .with_header(Header::from_bytes("Content-Type", "image/png").unwrap())
                    .with_chunked_threshold(usize::MAX),
            );
        }
        req.respond(Response::empty(404))
    }
}

pub(crate) fn fetch(path: &Path, id: &str) -> Option<Vec<u8>> {
    let dir = path.parent()?;
    fs::create_dir_all(dir).ok()?;
    let agent: ureq::Agent = ureq::Agent::config_builder()
        .timeout_global(Some(Duration::from_secs(4)))
        .build()
        .into();
    let regions = match id.as_bytes()[3] {
        b'J' => ["JA", "EN", "US"],
        b'E' => ["US", "EN", "IT"],
        _ => ["IT", "EN", "US"],
    };
    for region in regions {
        let url = format!("https://art.gametdb.com/wii/cover3D/{region}/{id}.png");
        let Ok(mut response) = agent.get(&url).call() else {
            continue;
        };
        let Ok(bytes) = response
            .body_mut()
            .with_config()
            .limit(1024 * 1024)
            .read_to_vec()
        else {
            continue;
        };
        render(&bytes, "png")?;
        let mut tmp = tempfile::NamedTempFile::new_in(dir).ok()?;
        tmp.write_all(&bytes).ok()?;
        tmp.persist(path).ok()?;
        return Some(bytes);
    }
    None
}

fn render(bytes: &[u8], ext: &str) -> Option<(Vec<u8>, &'static str)> {
    let mut reader = image::ImageReader::with_format(io::Cursor::new(bytes), ImageFormat::Png);
    let mut limits = image::Limits::default();
    limits.max_image_width = Some(1024);
    limits.max_image_height = Some(1024);
    reader.limits(limits);
    let cover = reader.decode().ok()?;
    if ext == "png" {
        return Some((bytes.to_vec(), "image/png"));
    }
    let thumb = cover
        .resize(160, 224, image::imageops::FilterType::Triangle)
        .into_rgba8();
    let mut card = image::RgbaImage::from_pixel(176, 240, image::Rgba([22, 35, 49, 255]));
    image::imageops::overlay(
        &mut card,
        &thumb,
        ((176 - thumb.width()) / 2).into(),
        ((240 - thumb.height()) / 2).into(),
    );
    Some((
        image::DynamicImage::ImageRgba8(card).into_rgb8().into_raw(),
        "application/octet-stream",
    ))
}
