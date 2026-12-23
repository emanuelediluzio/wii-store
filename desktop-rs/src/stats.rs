// Ratings and play statistics. Kept on this computer only (stats.json in the app folder);
// Wiis that use this computer send theirs so the shop can suggest games.
use serde::{Deserialize, Serialize};
use std::{
    collections::BTreeMap,
    fs,
    path::{Path, PathBuf},
    sync::{Mutex, OnceLock},
    time::{SystemTime, UNIX_EPOCH},
};

#[derive(Clone, Default, Serialize, Deserialize, PartialEq, Debug)]
pub struct Entry {
    pub title: String,
    #[serde(default)]
    pub platform: String,
    /// 0 = not rated, otherwise 1-5 stars.
    #[serde(default)]
    pub rating: u8,
    #[serde(default)]
    pub sessions: u32,
    #[serde(default)]
    pub seconds: u64,
    /// Unix time of the last session.
    #[serde(default)]
    pub last: u64,
}

#[derive(Default)]
struct Store {
    path: Option<PathBuf>,
    games: BTreeMap<String, Entry>,
}
static STORE: OnceLock<Mutex<Store>> = OnceLock::new();
fn store() -> &'static Mutex<Store> {
    STORE.get_or_init(Default::default)
}
pub fn now() -> u64 {
    SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map_or(0, |d| d.as_secs())
}
fn valid_id(id: &str) -> bool {
    id.len() == 6 && id.bytes().all(|c| c.is_ascii_alphanumeric())
}
pub fn open(home: &Path) {
    let path = home.join("stats.json");
    let games = fs::read(&path)
        .ok()
        .and_then(|b| serde_json::from_slice(&b).ok())
        .unwrap_or_default();
    *store().lock().unwrap() = Store {
        path: Some(path),
        games,
    };
}
fn save(s: &Store) {
    if let Some(p) = &s.path {
        if let Ok(data) = serde_json::to_vec_pretty(&s.games) {
            let tmp = p.with_extension("tmp");
            if fs::write(&tmp, data).is_ok() {
                let _ = fs::rename(tmp, p);
            }
        }
    }
}
pub fn get(id: &str) -> Entry {
    store().lock().unwrap().games.get(id).cloned().unwrap_or_default()
}
pub fn all() -> Vec<(String, Entry)> {
    store()
        .lock()
        .unwrap()
        .games
        .iter()
        .map(|(k, v)| (k.clone(), v.clone()))
        .collect()
}
fn with(id: &str, title: &str, platform: &str, f: impl FnOnce(&mut Entry)) {
    if !valid_id(id) {
        return;
    }
    let mut s = store().lock().unwrap();
    let e = s.games.entry(id.into()).or_default();
    if !title.is_empty() {
        e.title = title.chars().take(64).collect();
    }
    if !platform.is_empty() {
        e.platform = platform.into();
    }
    f(e);
    save(&s);
}
pub fn rate(id: &str, title: &str, platform: &str, stars: u8) {
    with(id, title, platform, |e| e.rating = stars.min(5));
}
pub fn started(id: &str, title: &str, platform: &str) {
    with(id, title, platform, |e| {
        e.sessions += 1;
        e.last = now();
    });
}
pub fn played(id: &str, seconds: u64) {
    with(id, "", "", |e| e.seconds += seconds.min(86_400));
}

/// "ID|rating|sessions|seconds|last|title" lines from a Wii. The Wii keeps the full
/// history, so its numbers replace ours when they are larger.
pub fn merge(body: &str) -> usize {
    let mut n = 0;
    let mut s = store().lock().unwrap();
    for line in body.lines().take(500) {
        let f: Vec<_> = line.splitn(7, '|').collect();
        let &[id, rating, sessions, seconds, last, title, platform] = f.as_slice() else {
            continue;
        };
        if !valid_id(id) || !title.bytes().all(|c| (32..127).contains(&c)) {
            continue;
        }
        let e = s.games.entry(id.into()).or_default();
        if !title.is_empty() {
            e.title = title.chars().take(64).collect();
        }
        if matches!(platform, "wii" | "gamecube") {
            e.platform = platform.into();
        }
        let num = |v: &str| v.parse::<u64>().unwrap_or(0);
        if let Ok(r @ 0..=5) = rating.parse::<u8>() {
            if r > 0 {
                e.rating = r;
            }
        }
        e.sessions = e.sessions.max(num(sessions).min(1_000_000) as u32);
        e.seconds = e.seconds.max(num(seconds).min(1 << 40));
        e.last = e.last.max(num(last).min(now() + 86_400));
        n += 1;
    }
    save(&s);
    n
}

pub fn stars(r: u8) -> String {
    (1..=5).map(|i| if i <= r { '★' } else { '☆' }).collect()
}
pub fn duration(seconds: u64) -> String {
    match seconds {
        0 => "no time yet".into(),
        s if s < 3600 => format!("{} min", s.div_ceil(60)),
        s => format!("{} h {} min", s / 3600, s % 3600 / 60),
    }
}
/// "Played 3 times · 2 h 5 min · last 22 Dec 2026"
pub fn summary(e: &Entry) -> String {
    if e.sessions == 0 {
        return "Not played yet".into();
    }
    let times = if e.sessions == 1 {
        "Played once".to_string()
    } else {
        format!("Played {} times", e.sessions)
    };
    let mut out = format!("{times} · {}", duration(e.seconds));
    if e.last > 0 {
        out += &format!(" · last {}", date(e.last));
    }
    out
}
pub fn date(unix: u64) -> String {
    // Civil from days (Howard Hinnant), UTC.
    let z = (unix / 86_400) as i64 + 719_468;
    let era = z.div_euclid(146_097);
    let doe = z - era * 146_097;
    let yoe = (doe - doe / 1460 + doe / 36_524 - doe / 146_096) / 365;
    let doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    let mp = (5 * doy + 2) / 153;
    let d = doy - (153 * mp + 2) / 5 + 1;
    let m = if mp < 10 { mp + 3 } else { mp - 9 };
    let y = yoe + era * 400 + (m <= 2) as i64;
    const M: [&str; 12] = [
        "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec",
    ];
    format!("{d} {} {y}", M[(m - 1) as usize])
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn merge_and_format() {
        let dir = std::env::temp_dir().join(format!("ws-stats-{}", std::process::id()));
        fs::create_dir_all(&dir).unwrap();
        open(&dir);
        started("RMCP01", "Mario Kart Wii", "wii");
        played("RMCP01", 125);
        assert_eq!(get("RMCP01").sessions, 1);
        assert_eq!(
            merge("RMCP01|5|4|7200|1798000000|Mario Kart Wii|wii\nbad|line\nGZLE01|0|1|0|0|Wind Waker|gamecube"),
            2
        );
        let e = get("RMCP01");
        assert_eq!((e.rating, e.sessions, e.seconds), (5, 4, 7200));
        assert_eq!(get("GZLE01").platform, "gamecube");
        assert_eq!(stars(3), "★★★☆☆");
        assert_eq!(duration(7500), "2 h 5 min");
        assert_eq!(date(1798000000), "23 Dec 2026");
        open(&dir);
        assert_eq!(get("RMCP01").rating, 5, "saved to disk");
        let _ = fs::remove_dir_all(dir);
    }
}
