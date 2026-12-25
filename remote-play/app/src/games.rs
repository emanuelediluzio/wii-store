//! Your own disc images on this computer (.iso, .wbfs and .rvz).
use std::fs::{self, File};
use std::io::{Read, Seek, SeekFrom};
use std::path::{Path, PathBuf};

#[derive(Clone, Debug, PartialEq)]
pub struct Game {
    pub id: String,
    pub title: String,
    pub gamecube: bool,
    pub path: PathBuf,
}

impl Game {
    /// Save title on the server: NAND title for Wii discs, card for GameCube.
    pub fn save_title(&self) -> String {
        let hex: String = self.id.bytes().take(4).map(|b| format!("{b:02x}")).collect();
        format!("{}/{hex}", if self.gamecube { "gc" } else { "00010000" })
    }
}

pub fn read_disc(path: &Path) -> Option<Game> {
    let ext = path.extension()?.to_str()?.to_ascii_lowercase();
    let base = match ext.as_str() {
        "iso" => 0,
        "wbfs" => 0x200,
        "rvz" => 0x58,
        _ => return None,
    };
    let mut h = [0u8; 0x60];
    let mut f = File::open(path).ok()?;
    f.seek(SeekFrom::Start(base)).ok()?;
    f.read_exact(&mut h).ok()?;
    let wii = h[0x18..0x1C] == [0x5D, 0x1C, 0x9E, 0xA3];
    let gamecube = h[0x1C..0x20] == [0xC2, 0x33, 0x9F, 0x3D];
    if !(wii || gamecube) || !h[..6].iter().all(u8::is_ascii_alphanumeric) {
        return None;
    }
    let id = String::from_utf8_lossy(&h[..6]).into_owned();
    let name = h[0x20..].split(|b| *b == 0).next().unwrap_or_default();
    let title = String::from_utf8_lossy(name).trim().to_string();
    Some(Game { title: if title.is_empty() { id.clone() } else { title }, id, gamecube: !wii, path: path.into() })
}

pub fn scan(folders: &[PathBuf]) -> Vec<Game> {
    fn walk(dir: &Path, depth: u8, out: &mut Vec<Game>) {
        let Ok(entries) = fs::read_dir(dir) else { return };
        for e in entries.flatten() {
            let Ok(kind) = e.file_type() else { continue };
            if kind.is_dir() && depth < 4 {
                walk(&e.path(), depth + 1, out);
            } else if !kind.is_dir() {
                out.extend(read_disc(&e.path()));
            }
        }
    }
    let mut out = Vec::new();
    for folder in folders {
        walk(folder, 0, &mut out);
    }
    out.sort_by(|a, b| (a.title.to_lowercase(), &a.id).cmp(&(b.title.to_lowercase(), &b.id)));
    out.dedup_by(|a, b| a.id == b.id);
    out
}
