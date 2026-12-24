//! One title's saves between Dolphin's user folder and the sync server.
use crate::api::{sha1_hex, FileMeta, Files, Server};
use crate::{msg, Res};
use serde_json::json;
use std::collections::BTreeMap;
use std::fs;
use std::path::{Path, PathBuf};
use std::time::{SystemTime, UNIX_EPOCH};

#[derive(Debug, PartialEq)]
pub enum Outcome {
    Same,
    Uploaded,
    Downloaded,
    Conflict,
}

/// Same rule as the server's; also keeps a bad server from writing elsewhere.
fn safe(rel: &str) -> bool {
    !rel.is_empty()
        && !rel.contains("..")
        && rel.split('/').all(|p| {
            !p.is_empty() && p != "." && p.bytes().all(|b| b.is_ascii_alphanumeric() || b"_.-".contains(&b))
        })
}

fn data_dir(user: &Path, title: &str) -> PathBuf {
    user.join("Wii").join("title").join(title).join("data")
}

/// gc/<hex ID4> -> GC/wrp/<ID4>.<region>.raw, the name Dolphin looks for.
pub fn card_file(user: &Path, title: &str) -> Res<PathBuf> {
    let hex = title.strip_prefix("gc/").ok_or("not a GameCube title")?;
    let id: String = (0..hex.len() / 2)
        .filter_map(|i| u8::from_str_radix(hex.get(i * 2..i * 2 + 2)?, 16).ok())
        .map(char::from)
        .collect();
    if id.len() != 4 || !id.bytes().all(|b| b.is_ascii_uppercase() || b.is_ascii_digit()) {
        return Err(format!("bad GameCube id in {title}"));
    }
    let region = match &id[3..] {
        "E" => "USA",
        "J" => "JAP",
        _ => "EUR",
    };
    Ok(user.join("GC").join("wrp").join(format!("{id}.{region}.raw")))
}

fn path_of(user: &Path, title: &str, rel: &str) -> Res<PathBuf> {
    if title.starts_with("gc/") { card_file(user, title) } else { Ok(data_dir(user, title).join(rel)) }
}

fn scan(user: &Path, title: &str) -> Res<Files> {
    fn add(files: &mut Files, rel: String, path: &Path) -> Res<()> {
        let b = fs::read(path).map_err(msg)?;
        files.insert(rel, FileMeta { sha1: sha1_hex(&b), size: b.len() as u64 });
        Ok(())
    }
    fn walk(dir: &Path, prefix: &str, files: &mut Files) -> Res<()> {
        for e in fs::read_dir(dir).map_err(msg)? {
            let e = e.map_err(msg)?;
            let rel = format!("{prefix}{}", e.file_name().to_string_lossy());
            if !safe(&rel) {
                return Err(format!("unexpected file name in the save: {rel}"));
            }
            if e.file_type().map_err(msg)?.is_dir() {
                walk(&e.path(), &format!("{rel}/"), files)?;
            } else {
                add(files, rel, &e.path())?;
            }
        }
        Ok(())
    }
    let mut files = Files::new();
    if title.starts_with("gc/") {
        let card = card_file(user, title)?;
        if card.is_file() {
            add(&mut files, "card.raw".into(), &card)?;
        }
    } else {
        let dir = data_dir(user, title);
        if dir.is_dir() {
            walk(&dir, "", &mut files)?;
        }
    }
    Ok(files)
}

fn copy_dir(from: &Path, to: &Path) -> Res<()> {
    fs::create_dir_all(to).map_err(msg)?;
    for e in fs::read_dir(from).map_err(msg)? {
        let e = e.map_err(msg)?;
        let dest = to.join(e.file_name());
        if e.file_type().map_err(msg)?.is_dir() {
            copy_dir(&e.path(), &dest)?;
        } else {
            fs::copy(e.path(), dest).map_err(msg)?;
        }
    }
    Ok(())
}

/// Replaces the local save, after copying the old one to wrp-backups/.
fn apply(user: &Path, title: &str, files: &Files, blobs: &BTreeMap<String, Vec<u8>>) -> Res<()> {
    let stamp = SystemTime::now().duration_since(UNIX_EPOCH).map_err(msg)?.as_millis();
    let backup = user.join("wrp-backups").join(title.replace('/', "-")).join(stamp.to_string());
    if title.starts_with("gc/") {
        let card = card_file(user, title)?;
        let meta = files.get("card.raw").ok_or("the server sent no memory card")?;
        fs::create_dir_all(card.parent().unwrap()).map_err(msg)?;
        if card.exists() {
            fs::create_dir_all(&backup).map_err(msg)?;
            fs::copy(&card, backup.join("card.raw")).map_err(msg)?;
        }
        let tmp = card.with_extension("wrp-tmp");
        fs::write(&tmp, &blobs[&meta.sha1]).map_err(msg)?;
        return fs::rename(tmp, card).map_err(msg);
    }
    let dir = data_dir(user, title);
    let tmp = dir.with_file_name("data.wrp-tmp");
    if tmp.exists() {
        fs::remove_dir_all(&tmp).map_err(msg)?;
    }
    fs::create_dir_all(&tmp).map_err(msg)?;
    for (rel, meta) in files {
        let p = tmp.join(rel);
        fs::create_dir_all(p.parent().unwrap()).map_err(msg)?;
        fs::write(p, &blobs[&meta.sha1]).map_err(msg)?;
    }
    if dir.exists() {
        copy_dir(&dir, &backup)?;
        fs::remove_dir_all(&dir).map_err(msg)?;
    }
    fs::rename(tmp, dir).map_err(msg)
}

pub fn sync(srv: &Server, device: &str, user: &Path, title: &str) -> Res<Outcome> {
    let local = scan(user, title)?;
    let mut titles = serde_json::Map::new();
    if !local.is_empty() {
        titles.insert(title.into(), json!(local));
    }
    let plan = srv.post(&format!("/api/v1/devices/{device}/plan"), json!({ "titles": titles }))?;
    let act = &plan["actions"][title];
    match act["action"].as_str() {
        None | Some("none") => Ok(Outcome::Same),
        Some("upload" | "conflict") => {
            // On a conflict the server keeps this copy aside: nothing is lost.
            for sha in act["missing"].as_array().into_iter().flatten().filter_map(|v| v.as_str()) {
                let rel = local.iter().find(|(_, m)| m.sha1 == sha).ok_or("the server asked for an unknown file")?.0;
                srv.put_blob(sha, &fs::read(path_of(user, title, rel)?).map_err(msg)?)?;
            }
            let r = srv.post(&format!("/api/v1/devices/{device}/commit"), json!({ "title": title, "files": local }))?;
            if r["ok"] == true {
                Ok(Outcome::Uploaded)
            } else if r["conflict"].is_u64() {
                Ok(Outcome::Conflict)
            } else {
                Err("the server did not accept the save".into())
            }
        }
        Some("download") => {
            let rec = srv.version(title, act["version"].as_u64().ok_or("bad answer from the server")?)?;
            if let Some(bad) = rec.files.keys().find(|r| !safe(r)) {
                return Err(format!("unsafe file name from the server: {bad}"));
            }
            let mut blobs = BTreeMap::new();
            for m in rec.files.values() {
                blobs.insert(m.sha1.clone(), srv.blob(&m.sha1)?);
            }
            if !rec.files.is_empty() {
                apply(user, title, &rec.files, &blobs)?;
            }
            srv.post(&format!("/api/v1/devices/{device}/ack"), json!({ "title": title, "version": rec.version }))?;
            Ok(Outcome::Downloaded)
        }
        Some(other) => Err(format!("unknown action {other}")),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn only_plain_relative_paths() {
        assert!(safe("savedata.bin") && safe("sub/a-b_c.1"));
        for bad in ["", "../x", "/etc/x", "a//b", "a/../b", "C:\\x", "a b", "."] {
            assert!(!safe(bad), "{bad}");
        }
    }

    #[test]
    fn card_names() {
        let p = card_file(Path::new("u"), "gc/474d3450").unwrap();
        assert!(p.ends_with("GC/wrp/GM4P.EUR.raw"));
        assert!(card_file(Path::new("u"), "gc/2e2e2f2f").is_err());
    }
}
