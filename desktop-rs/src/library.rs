use serde::Serialize;
use std::{
    collections::BTreeMap,
    fs::{self, File},
    io::{self, Read, Seek, SeekFrom},
    path::{Path, PathBuf},
    process::Command,
    sync::Arc,
};
use tempfile::TempDir;
use walkdir::WalkDir;

#[derive(Default)]
pub struct Library {
    pub games: BTreeMap<String, Game>,
    pub folders: Vec<Folder>,
}

#[derive(Default)]
pub struct Folder {
    pub name: String,
    pub parent: usize,
}

impl Library {
    pub fn within(&self, mut child: usize, ancestor: usize) -> bool {
        while child > ancestor {
            child = self.folders[child].parent;
        }
        child == ancestor
    }
}

#[derive(Clone, Serialize)]
pub struct Part {
    pub name: String,
    pub size: u64,
    #[serde(skip)]
    pub path: PathBuf,
    #[serde(skip)]
    pub start: u64,
}

#[derive(Clone, Serialize)]
pub struct Game {
    pub folder: usize,
    pub id: String,
    pub title: String,
    pub platform: &'static str,
    pub category: &'static str,
    pub size: u64,
    pub state: &'static str,
    /// The game a modded copy was made from, or empty.
    pub base: String,
    pub parts: Vec<Part>,
    #[serde(skip)]
    pub source: PathBuf,
    #[serde(skip)]
    pub cache: Option<Arc<TempDir>>,
    #[serde(skip)]
    pub error: String,
}

pub fn scan(roots: &[PathBuf]) -> Library {
    let mut library = Library::default();
    library.folders.push(Folder {
        name: "Shared folders".into(),
        parent: 0,
    });
    for root in roots {
        if !root.is_dir() || root.is_symlink() {
            continue;
        }
        let mut stack = vec![0];
        for entry in WalkDir::new(root)
            .follow_root_links(false)
            .sort_by_file_name()
            .into_iter()
            .flatten()
        {
            stack.truncate(entry.depth() + 1);
            let parent = *stack.last().unwrap();
            if entry.file_type().is_dir() {
                let name = entry
                    .file_name()
                    .to_string_lossy()
                    .replace(char::is_control, " ");
                stack.push(library.folders.len());
                library.folders.push(Folder { name, parent });
            } else if entry.file_type().is_file() {
                if let Some(mut game) = inspect(entry.path()) {
                    game.folder = parent;
                    library.games.entry(game.id.clone()).or_insert(game);
                }
            }
        }
    }
    library
}

pub(crate) fn inspect(path: &Path) -> Option<Game> {
    let ext = path.extension()?.to_str()?.to_ascii_lowercase();
    if !matches!(ext.as_str(), "wbfs" | "iso" | "rvz")
        || path.to_string_lossy().to_lowercase().ends_with(".nkit.iso")
    {
        return None;
    }
    let mut file = File::open(path).ok()?;
    let mut h = [0; 96];
    file.read_exact(&mut h).ok()?;
    if ext != "iso" {
        let start = match ext.as_str() {
            "wbfs" if &h[..4] == b"WBFS" && (9..=16).contains(&h[8]) => 1u64 << h[8],
            "rvz" if &h[..4] == b"RVZ\x01" => 0x58,
            _ => return None,
        };
        file.seek(SeekFrom::Start(start)).ok()?;
        file.read_exact(&mut h).ok()?;
    }
    if !h[..6].iter().all(u8::is_ascii_alphanumeric) {
        return None;
    }
    let id = String::from_utf8(h[..6].to_vec()).ok()?;
    let title = String::from_utf8_lossy(h[32..].split(|b| *b == 0).next()?)
        .trim()
        .to_owned();
    let (platform, category) = if h[24..28] == [0x5d, 0x1c, 0x9e, 0xa3] {
        ("wii", "Wii")
    } else if ext != "wbfs" && h[28..32] == [0xc2, 0x33, 0x9f, 0x3d] {
        ("gamecube", "GameCube")
    } else {
        return None;
    };
    let mut game = Game {
        folder: 0,
        id: id.clone(),
        title: if title.is_empty() { id } else { title },
        platform,
        category,
        source: path.into(),
        size: file.metadata().ok()?.len(),
        parts: vec![],
        state: "not_prepared",
        base: crate::mods::made_from(path).unwrap_or_default(),
        cache: None,
        error: String::new(),
    };
    if ext == "wbfs" || (ext == "iso" && platform == "gamecube") {
        game.ready(path).ok()?;
    }
    Some(game)
}

impl Game {
    /// Covers are filed under the original game.
    pub fn cover_id(&self) -> &str {
        if self.base.is_empty() { &self.id } else { &self.base }
    }

    fn ready(&mut self, path: &Path) -> io::Result<()> {
        const LIMIT: u64 = 0xffff8000;
        let mut parts = vec![];
        let gc = self.platform == "gamecube";
        for i in 0..=4 {
            let input = if i == 0 {
                path.to_owned()
            } else {
                path.with_extension(format!("wbf{i}"))
            };
            let meta = match fs::symlink_metadata(&input) {
                Err(e) if i > 0 && e.kind() == io::ErrorKind::NotFound => continue,
                other => other?,
            };
            let size = meta.len();
            if !meta.is_file() || size == 0 || (gc && size > LIMIT) || (i > 0 && parts.len() != i) {
                return Err(io::Error::other("Invalid or missing disc part"));
            }
            for start in (0..size).step_by(LIMIT as usize) {
                let n = parts.len();
                if n >= 4 {
                    return Err(io::Error::other("Too many parts"));
                }
                let name = if gc {
                    "game.iso".into()
                } else if n == 0 {
                    format!("{}.wbfs", self.id)
                } else {
                    format!("{}.wbf{n}", self.id)
                };
                parts.push(Part {
                    name,
                    size: (size - start).min(LIMIT),
                    path: input.clone(),
                    start,
                });
            }
            if gc {
                break;
            }
        }
        self.size = parts.iter().map(|p| p.size).sum();
        self.parts = parts;
        self.state = "ready";
        Ok(())
    }

    pub fn convert(&mut self) -> io::Result<()> {
        let dir = Arc::new(tempfile::tempdir()?);
        let mut iso = self.source.clone();
        if iso
            .extension()
            .is_some_and(|s| s.eq_ignore_ascii_case("rvz"))
        {
            iso = dir.path().join("game.iso");
            run(
                "dolphin-tool",
                &["convert", "-f", "iso", "-i"],
                &self.source,
                Some("-o"),
                &iso,
            )?;
        }
        if self.platform == "gamecube" {
            self.ready(&iso)?
        } else {
            let out = dir.path().join(format!("{}.wbfs", self.id));
            run(
                "wit",
                &["copy", "--wbfs", "--psel", "data"],
                &iso,
                None,
                &out,
            )?;
            self.ready(&out)?;
        }
        self.cache = Some(dir);
        Ok(())
    }
}

fn run(tool: &str, args: &[&str], input: &Path, flag: Option<&str>, out: &Path) -> io::Result<()> {
    let mut cmd = tool_command(tool);
    let status = cmd
        .args(args)
        .arg(input)
        .args(flag)
        .arg(out)
        .status()
        .map_err(|e| io::Error::other(format!("{tool}: {e}")))?;
    if status.success() {
        Ok(())
    } else {
        Err(io::Error::other(format!("{tool} failed ({status})")))
    }
}
pub(crate) fn tool_command(tool: &str) -> Command {
    if let Some(home) = dirs::data_local_dir() {
        let bin = home
            .join("WiiStore")
            .join("tools")
            .join(format!("{tool}{}", std::env::consts::EXE_SUFFIX));
        if bin.is_file() {
            return Command::new(bin);
        }
    }
    #[allow(unused_mut)]
    let mut cmd = Command::new(tool);
    #[cfg(target_os = "macos")]
    for prefix in [
        "/usr/local/bin",
        "/opt/homebrew/bin",
        "/Applications/Dolphin.app/Contents/MacOS",
    ] {
        let bin = Path::new(prefix).join(tool);
        if bin.is_file() {
            cmd = Command::new(bin);
            break;
        }
    }
    cmd
}
