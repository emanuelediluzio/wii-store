//! HTTP client of the sync server (see sync/sync_server.py).
use crate::{msg, Res};
use serde::{Deserialize, Serialize};
use serde_json::{json, Value};
use sha1::{Digest, Sha1};
use std::collections::BTreeMap;
use std::io::Read;
use std::time::Duration;

const MAX_BODY: u64 = 256 << 20;

#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub struct FileMeta {
    pub sha1: String,
    pub size: u64,
}
pub type Files = BTreeMap<String, FileMeta>;

#[derive(Clone, Debug, Deserialize)]
pub struct Version {
    pub version: u64,
    #[serde(default)]
    pub source: String,
    #[serde(default)]
    pub created: f64,
    pub files: Files,
}

#[derive(Clone, Debug, Default, Deserialize)]
pub struct Device {
    #[serde(default)]
    pub last_seen: f64,
    #[serde(default)]
    pub last_done: f64,
}

#[derive(Clone, Debug, Deserialize)]
pub struct ConflictCopy {
    pub version: u64,
    #[serde(default)]
    pub device: String,
    #[serde(default)]
    pub created: f64,
}

#[derive(Clone, Debug, Default, Deserialize)]
pub struct Title {
    #[serde(default)]
    pub head: u64,
    #[serde(default)]
    pub conflicts: Vec<ConflictCopy>,
}

/// A game on the Wii's USB drive, as reported by wii-sync.
#[derive(Clone, Debug, PartialEq, Deserialize)]
pub struct WiiGame {
    pub id: String,
    #[serde(default)]
    pub title: String,
}

#[derive(Clone, Debug, Default, Deserialize)]
pub struct Status {
    #[serde(default)]
    pub devices: BTreeMap<String, Device>,
    #[serde(default)]
    pub titles: BTreeMap<String, Title>,
    #[serde(default)]
    pub games: BTreeMap<String, Vec<WiiGame>>,
}

impl Status {
    pub fn wii_done(&self) -> f64 {
        self.devices.get("wii").map_or(0.0, |d| d.last_done)
    }

    /// Games on the Wii, once each and by title. Skips the "._" files that
    /// macOS leaves on USB drives.
    pub fn wii_games(&self) -> Vec<WiiGame> {
        let mut out: Vec<WiiGame> = self.games.get("wii").into_iter().flatten()
            .filter(|g| !g.title.starts_with("._"))
            .filter(|g| (4..=6).contains(&g.id.len()) && g.id.bytes().all(|b| b.is_ascii_alphanumeric()))
            .cloned()
            .collect();
        for g in &mut out {
            if g.title.trim().is_empty() {
                g.title = g.id.clone();
            }
        }
        out.sort_by_key(|g| (g.title.to_lowercase(), g.id.clone()));
        let mut seen = std::collections::HashSet::new();
        out.retain(|g| seen.insert(g.id.clone()));
        out
    }
}

pub fn sha1_hex(data: &[u8]) -> String {
    Sha1::digest(data).iter().map(|b| format!("{b:02x}")).collect()
}

#[derive(Clone)]
pub struct Server {
    url: String,
    http: ureq::Agent,
}

impl Server {
    pub fn new(url: &str) -> Self {
        let mut url = url.trim().trim_end_matches('/').to_string();
        if !url.is_empty() && !url.contains("://") {
            url = format!("http://{url}");
        }
        let http = ureq::AgentBuilder::new()
            .timeout_connect(Duration::from_secs(6))
            .timeout(Duration::from_secs(60))
            .build();
        Server { url, http }
    }

    fn get(&self, path: &str) -> Res<Vec<u8>> {
        let r = self.http.get(&format!("{}{path}", self.url)).call().map_err(msg)?;
        let mut out = Vec::new();
        r.into_reader().take(MAX_BODY).read_to_end(&mut out).map_err(msg)?;
        Ok(out)
    }

    pub fn post(&self, path: &str, body: Value) -> Res<Value> {
        self.http
            .post(&format!("{}{path}", self.url))
            .send_json(body)
            .map_err(msg)?
            .into_json()
            .map_err(msg)
    }

    pub fn status(&self) -> Res<Status> {
        serde_json::from_slice(&self.get("/api/v1/status")?).map_err(msg)
    }

    pub fn version(&self, title: &str, n: u64) -> Res<Version> {
        serde_json::from_slice(&self.get(&format!("/api/v1/titles/{title}/versions/{n}"))?).map_err(msg)
    }

    pub fn blob(&self, sha: &str) -> Res<Vec<u8>> {
        let data = self.get(&format!("/api/v1/blobs/{sha}"))?;
        if sha1_hex(&data) != sha {
            return Err(format!("corrupt file {sha}"));
        }
        Ok(data)
    }

    pub fn put_blob(&self, sha: &str, data: &[u8]) -> Res<()> {
        self.http
            .put(&format!("{}/api/v1/blobs/{sha}", self.url))
            .set("Content-Type", "application/octet-stream")
            .send_bytes(data)
            .map(|_| ())
            .map_err(msg)
    }

    /// Orders a wake-up. The Wii picks it up at its next check.
    pub fn wake(&self, stay_on: bool) -> Res<()> {
        self.post("/api/v1/wake", json!({ "stay_on": stay_on })).map(|_| ())
    }

    pub fn resolve(&self, title: &str, version: u64) -> Res<()> {
        let r = self.post(&format!("/api/v1/titles/{title}/resolve"), json!({ "version": version }))?;
        if r["ok"] == true { Ok(()) } else { Err("the server refused the choice".into()) }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn wii_games_are_clean() {
        let s: Status = serde_json::from_str(r#"{"games": {"wii": [
            {"id": "RMGP01", "title": "Super Mario Galaxy", "platform": "wii"},
            {"id": "RMGP01", "title": "._Super Mario Galaxy", "platform": "wii"},
            {"id": "RMGP01", "title": "Super Mario Galaxy"},
            {"id": "../../x", "title": "bad"},
            {"id": "ABCP01", "title": ""}]}}"#).unwrap();
        let g: Vec<_> = s.wii_games().into_iter().map(|g| g.title).collect();
        assert_eq!(g, ["ABCP01", "Super Mario Galaxy"]);
        assert!(serde_json::from_str::<Status>("{}").unwrap().wii_games().is_empty());
    }
}
