//! A whole session against the real Python sync server, with a stand-in for
//! Dolphin that changes the save and one for the wake server and the Wii.
#![cfg(unix)]
use std::io::{Read, Write};
use std::net::{TcpListener, TcpStream};
use std::os::unix::fs::PermissionsExt;
use std::path::{Path, PathBuf};
use std::process::{Child, Command, Stdio};
use std::sync::{Arc, Mutex};
use std::time::Duration;
use std::{fs, thread};
use wrp::api::Server;
use wrp::games::scan;
use wrp::saves::{sync, Outcome};
use wrp::session::{End, Session, State, Step};
use wrp::settings::Settings;

struct Env {
    dir: PathBuf,
    server: Child,
    url: String,
}
impl Drop for Env {
    fn drop(&mut self) {
        let _ = self.server.kill();
        let _ = self.server.wait();
        let _ = fs::remove_dir_all(&self.dir);
    }
}

fn free_port() -> u16 {
    TcpListener::bind("127.0.0.1:0").unwrap().local_addr().unwrap().port()
}

fn start(name: &str) -> Env {
    let dir = std::env::temp_dir().join(format!("wrp-{name}-{}", std::process::id()));
    fs::create_dir_all(&dir).unwrap();
    let port = free_port();
    let url = format!("http://127.0.0.1:{port}");

    // Wake server and Wii in one: when armed, the "Wii" reports a finished sync.
    let wake = TcpListener::bind("127.0.0.1:0").unwrap();
    let wake_url = format!("http://{}", wake.local_addr().unwrap());
    let sync_url = url.clone();
    thread::spawn(move || {
        for c in wake.incoming().flatten() {
            let mut c = c;
            let _ = c.read(&mut [0; 1024]);
            let _ = c.write_all(b"HTTP/1.1 200 OK\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
            let srv = Server::new(&sync_url);
            thread::spawn(move || {
                thread::sleep(Duration::from_millis(500));
                let _ = srv.post("/api/v1/devices/wii/done", serde_json::json!({}));
            });
        }
    });
    let script = Path::new(env!("CARGO_MANIFEST_DIR")).join("../sync/sync_server.py");
    let server = Command::new("python3")
        .arg(script)
        .arg("--store")
        .arg(dir.join("store"))
        .args(["--port", &port.to_string(), "--wake-url", &wake_url])
        .stdout(Stdio::null())
        .stderr(Stdio::null())
        .spawn()
        .unwrap();
    for _ in 0..100 {
        if TcpStream::connect(("127.0.0.1", port)).is_ok() {
            break;
        }
        thread::sleep(Duration::from_millis(50));
    }
    Env { dir, server, url }
}

fn save_file(user: &Path) -> PathBuf {
    user.join("Wii/title/00010000/53564d50/data/savedata.bin")
}
fn write_save(user: &Path, text: &str) {
    fs::create_dir_all(save_file(user).parent().unwrap()).unwrap();
    fs::write(save_file(user), text).unwrap();
}

const TITLE: &str = "00010000/53564d50";

#[test]
fn wii_to_dolphin_and_back() {
    let env = start("round");
    let srv = Server::new(&env.url);
    let wii = env.dir.join("wii");
    write_save(&wii, "world 1");
    assert_eq!(sync(&srv, "wii", &wii, TITLE), Ok(Outcome::Uploaded));

    let library = env.dir.join("games/Some Game");
    fs::create_dir_all(&library).unwrap();
    let mut disc = vec![0u8; 0x300];
    disc[0x200..0x206].copy_from_slice(b"SVMP01");
    disc[0x218..0x21C].copy_from_slice(&[0x5D, 0x1C, 0x9E, 0xA3]);
    disc[0x220..0x229].copy_from_slice(b"Test Game");
    fs::write(library.join("SVMP01.wbfs"), &disc).unwrap();
    // The same game twice counts once; RVZ images keep the disc header at 0x58.
    let more = env.dir.join("more");
    fs::create_dir_all(&more).unwrap();
    let mut rvz = b"RVZ\x01".to_vec();
    rvz.resize(0x58, 0);
    rvz.extend_from_slice(&disc[0x200..0x260]);
    fs::write(more.join("copy.rvz"), &rvz).unwrap();
    rvz[0x58..0x5E].copy_from_slice(b"SVMP02");
    fs::write(more.join("other.rvz"), &rvz).unwrap();
    let games = scan(&[env.dir.join("games"), more, env.dir.join("missing")]);
    assert_eq!(games.iter().map(|g| (g.id.as_str(), g.title.as_str())).collect::<Vec<_>>(),
        [("SVMP01", "Test Game"), ("SVMP02", "Test Game")]);

    // "Dolphin": expects the Wii's save, then makes progress. $2 = -u folder
    let dolphin = env.dir.join("dolphin.sh");
    fs::write(&dolphin, "#!/bin/sh\nf=\"$2/Wii/title/00010000/53564d50/data/savedata.bin\"\n\
        [ \"$(cat \"$f\")\" = 'world 1' ] || exit 9\nprintf 'world 2' > \"$f\"\n").unwrap();
    fs::set_permissions(&dolphin, fs::Permissions::from_mode(0o755)).unwrap();

    let cfg = Settings {
        server: env.url.clone(),
        library: env.dir.join("games"),
        dolphin,
        dolphin_user: env.dir.join("user"),
        ..Settings::default()
    };
    let calls = Arc::new(Mutex::new(vec![]));
    let log = calls.clone();
    let s = Session {
        hook: Some(Arc::new(move |g, time| log.lock().unwrap().push((g.id.clone(), time.is_some())))),
        ..Default::default()
    };
    s.run(&cfg, &games[0]);
    assert_eq!(*calls.lock().unwrap(), [("SVMP01".into(), false), ("SVMP01".into(), true)]);
    assert_eq!(*s.end.lock().unwrap(), Some(End::Finished));
    let steps = s.steps.lock().unwrap().clone();
    assert_eq!(steps.iter().map(|x| x.0).collect::<Vec<_>>(),
        [Step::Wake, Step::Fetch, Step::Play, Step::Save, Step::SendHome]);
    assert!(steps.iter().all(|x| x.1 == State::Done), "{steps:?}");

    assert_eq!(sync(&srv, "wii", &wii, TITLE), Ok(Outcome::Downloaded));
    assert_eq!(fs::read_to_string(save_file(&wii)).unwrap(), "world 2");
    assert!(wii.join("wrp-backups").is_dir(), "the old save is kept");
}

#[test]
fn both_changed_is_a_conflict_the_player_resolves() {
    let env = start("conflict");
    let srv = Server::new(&env.url);
    let (wii, pc) = (env.dir.join("wii"), env.dir.join("pc"));
    write_save(&wii, "start");
    sync(&srv, "wii", &wii, TITLE).unwrap();
    assert_eq!(sync(&srv, "pc-1", &pc, TITLE), Ok(Outcome::Downloaded));
    write_save(&wii, "from the wii");
    write_save(&pc, "from the pc");
    assert_eq!(sync(&srv, "wii", &wii, TITLE), Ok(Outcome::Uploaded));
    assert_eq!(sync(&srv, "pc-1", &pc, TITLE), Ok(Outcome::Conflict));
    assert_eq!(fs::read_to_string(save_file(&pc)).unwrap(), "from the pc");

    let t = srv.status().unwrap().titles[TITLE].clone();
    srv.resolve(TITLE, t.conflicts[0].version).unwrap();
    assert_eq!(sync(&srv, "wii", &wii, TITLE), Ok(Outcome::Downloaded));
    assert_eq!(fs::read_to_string(save_file(&wii)).unwrap(), "from the pc");
}
