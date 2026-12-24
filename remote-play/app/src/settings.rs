use crate::{msg, Res};
use serde::{Deserialize, Serialize};
use std::path::{Path, PathBuf};
use std::{env, fs};

#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
#[serde(default)]
pub struct Settings {
    pub server: String,
    pub library: PathBuf,
    pub dolphin: PathBuf,
    /// Dolphin user folder used only by this app.
    pub dolphin_user: PathBuf,
    /// Get the latest saves from the Wii before playing.
    pub wake_first: bool,
    pub covers: bool,
    /// Name of this computer on the server. One per installation: the server
    /// remembers which version of a save each device has.
    pub device: String,
}

impl Default for Settings {
    fn default() -> Self {
        let base = dirs::data_dir().unwrap_or_default().join("wii-remote-play");
        let seed = format!("{:?}{:?}{}", dirs::home_dir(), std::time::SystemTime::now(), std::process::id());
        Settings {
            server: String::new(),
            library: PathBuf::new(),
            dolphin: find_dolphin().unwrap_or_default(),
            dolphin_user: base.join("dolphin"),
            wake_first: true,
            covers: true,
            device: format!("pc-{}", &crate::api::sha1_hex(seed.as_bytes())[..12]),
        }
    }
}

fn file() -> PathBuf {
    if let Some(p) = env::var_os("WRP_CONFIG") {
        return p.into();
    }
    dirs::config_dir().unwrap_or_default().join("wii-remote-play").join("settings.json")
}

impl Settings {
    pub fn load() -> Self {
        let s: Option<Settings> = fs::read(file()).ok().and_then(|b| serde_json::from_slice(&b).ok());
        s.unwrap_or_default()
    }

    pub fn save(&self) -> Res<()> {
        let f = file();
        fs::create_dir_all(f.parent().unwrap_or(Path::new("."))).map_err(msg)?;
        fs::write(f, serde_json::to_vec_pretty(self).map_err(msg)?).map_err(msg)
    }

    pub fn ready(&self) -> bool {
        !self.server.trim().is_empty() && self.library.is_dir() && self.dolphin_exe().is_file()
    }

    /// On macOS people pick Dolphin.app; the program is inside it.
    pub fn dolphin_exe(&self) -> PathBuf {
        if self.dolphin.extension().is_some_and(|e| e == "app") {
            self.dolphin.join("Contents/MacOS/Dolphin")
        } else {
            self.dolphin.clone()
        }
    }
}

pub fn find_dolphin() -> Option<PathBuf> {
    let mut places: Vec<PathBuf> = Vec::new();
    if cfg!(target_os = "macos") {
        places.push("/Applications/Dolphin.app".into());
        places.extend(dirs::home_dir().map(|h| h.join("Applications/Dolphin.app")));
    } else if cfg!(windows) {
        for var in ["ProgramFiles", "LOCALAPPDATA", "USERPROFILE"] {
            if let Some(root) = env::var_os(var).map(PathBuf::from) {
                for dir in ["Dolphin", "Dolphin-x64", "Dolphin Emulator", "Downloads/Dolphin-x64"] {
                    places.push(root.join(dir).join("Dolphin.exe"));
                }
            }
        }
    } else {
        for dir in env::split_paths(&env::var_os("PATH").unwrap_or_default()) {
            places.push(dir.join("dolphin-emu"));
        }
    }
    places.into_iter().find(|p| p.exists())
}
