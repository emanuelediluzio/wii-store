// One authenticated request carries 1–4 disc parts followed by their combined
// big-endian CRC32. Publish the directory only after every part is on disk.
use crate::{library, Session};
use std::{
    fs,
    io::{self, Read, Write},
    path::Path,
};
use tiny_http::{Request, Response};

pub fn valid_id(id: &str) -> bool {
    id.len() == 6 && id.bytes().all(|c| c.is_ascii_alphanumeric())
}

fn receive(
    root: &Path,
    platform: &str,
    id: &str,
    sizes: &[u64],
    mut input: impl Read,
) -> io::Result<library::Game> {
    let dest = root.join(id);
    if dest.try_exists()? {
        return Err(io::ErrorKind::AlreadyExists.into());
    }
    let stage = tempfile::tempdir_in(root)?;
    let mut hash = crc32fast::Hasher::new();
    let mut buf = vec![0; 128 * 1024];
    let first = if platform == "gamecube" {
        "game.iso".into()
    } else {
        format!("{id}.wbfs")
    };
    for (i, &size) in sizes.iter().enumerate() {
        let name = if i == 0 {
            first.clone()
        } else {
            format!("{id}.wbf{i}")
        };
        let mut f = fs::File::create_new(stage.path().join(name))?;
        let mut left = size;
        while left > 0 {
            let n = left.min(buf.len() as u64) as usize;
            input.read_exact(&mut buf[..n])?;
            hash.update(&buf[..n]);
            f.write_all(&buf[..n])?;
            left -= n as u64;
        }
        f.sync_all()?;
    }
    let mut checksum = [0; 4];
    input.read_exact(&mut checksum)?;
    if hash.finalize() != u32::from_be_bytes(checksum) {
        return Err(io::ErrorKind::InvalidData.into());
    }
    let valid = |dir: &Path| {
        library::inspect(&dir.join(&first))
            .filter(|g| {
                g.id == id
                    && g.platform == platform
                    && g.state == "ready"
                    && g.size == sizes.iter().sum::<u64>()
            })
            .ok_or_else(|| io::Error::from(io::ErrorKind::InvalidData))
    };
    valid(stage.path())?;
    fs::rename(stage.path(), &dest)?;
    valid(&dest)
}

pub fn handle(
    s: &Session,
    mut req: Request,
    platform: &str,
    id: &str,
    parts: &str,
) -> io::Result<()> {
    let Some(root) = &s.inbox else {
        return req.respond(Response::empty(403));
    };
    let sizes: Vec<u64> = parts
        .split(',')
        .take(5)
        .map(|p| p.parse().unwrap_or(0))
        .collect();
    if !valid_id(id)
        || !matches!(platform, "wii" | "gamecube")
        || sizes.len() > 4
        || sizes.iter().any(|&v| v == 0 || v > 0xffff8000)
        || (platform == "gamecube" && sizes.len() != 1)
    {
        return req.respond(Response::empty(400));
    }
    let total = sizes.iter().sum::<u64>();
    if total > 9_500_000_000 || fs2::available_space(root)? < total + 64 * 1024 * 1024 {
        return req.respond(Response::empty(507));
    }
    if root.join(id).try_exists()? {
        return req.respond(Response::empty(409));
    }
    if req.method().as_str() == "GET" {
        return req.respond(Response::empty(200));
    }
    if req.method().as_str() != "POST" || req.body_length() != Some((total + 4) as usize) {
        return req.respond(Response::empty(400));
    }
    *s.event.lock().unwrap() = format!("Receiving {id} from Wii…");
    match receive(root, platform, id, &sizes, req.as_reader()) {
        Ok(game) => {
            s.games
                .lock()
                .unwrap()
                .games
                .entry(id.into())
                .or_insert(game);
            *s.event.lock().unwrap() = format!("Verified {id} in {}", root.display());
            req.respond(Response::empty(201))
        }
        Err(_) => {
            *s.event.lock().unwrap() =
                format!("Transfer failed for {id}. Keep the original on your Wii.");
            req.respond(Response::empty(422))
        }
    }
}
