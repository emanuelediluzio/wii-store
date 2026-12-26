use super::*;
use std::io::{Read, Write};

fn image(gc: bool) -> Vec<u8> {
    let mut h = vec![0; 65536];
    h[..6].copy_from_slice(b"ABCE01");
    if gc {
        h[28..32].copy_from_slice(&[0xc2, 0x33, 0x9f, 0x3d]);
    } else {
        h[24..28].copy_from_slice(&[0x5d, 0x1c, 0x9e, 0xa3]);
    }
    h[32..41].copy_from_slice(b"Test Disc");
    h
}

#[test]
fn split_wbfs_and_ignore_unselected_files() {
    let tmp = tempfile::tempdir().unwrap();
    let path = tmp.path().join("disc.wbfs");
    let mut header = vec![0; 512];
    header[..4].copy_from_slice(b"WBFS");
    header[8] = 9;
    header.extend(image(false));
    fs::write(&path, header).unwrap();
    fs::write(tmp.path().join("other.iso"), image(true)).unwrap();
    fs::write(path.with_extension("wbf1"), [1, 2, 3]).unwrap();
    assert!(library::scan(&[path]).games.is_empty());
    let games = library::scan(&[tmp.path().into()]).games;
    assert_eq!(games.len(), 1);
    let g = &games["ABCE01"];
    assert_eq!(g.platform, "wii");
    assert_eq!(g.parts[1].name, "ABCE01.wbf1");
    assert_eq!(g.parts[1].size, 3);
    let output = tempfile::tempdir().unwrap();
    let dest = preview::export(output.path(), g).unwrap();
    assert_eq!(fs::read(dest.join("ABCE01.wbf1")).unwrap(), [1, 2, 3]);
    assert!(preview::export(output.path(), g).is_err());
    assert_eq!(
        library::scan(&[output.path().into()]).games["ABCE01"].size,
        g.size
    );
}

#[test]
fn library_range_and_versioned_saves() {
    let tmp = tempfile::tempdir().unwrap();
    let disc = image(true);
    fs::create_dir(tmp.path().join("GameCube")).unwrap();
    fs::write(tmp.path().join("GameCube/disc.iso"), &disc).unwrap();
    fs::create_dir(tmp.path().join("Empty")).unwrap();
    image::RgbImage::new(160, 224)
        .save(tmp.path().join("ABCE01.png"))
        .unwrap();
    let session = Arc::new(Session {
        inbox: Some(tmp.path().to_owned()),
        online: Default::default(),
        covers: covers::Covers::new(tmp.path().into()),
        games: Mutex::new(library::scan(&[tmp.path().into()])),
        key: "test".into(),
        saves: tmp.path().join("backups"),
        event: Mutex::default(),
    });
    let listener = tiny_http::Server::http("127.0.0.1:0").unwrap();
    let addr = listener.server_addr().to_ip().unwrap();
    let request = |method: &str, path: &str, header: &str, data: &[u8], status: u16| {
        let mut socket = std::net::TcpStream::connect(addr).unwrap();
        socket
            .set_read_timeout(Some(std::time::Duration::from_secs(5)))
            .unwrap();
        write!(socket,"{method} /{path} HTTP/1.1\r\nHost: localhost\r\n{header}Content-Length: {}\r\nConnection: close\r\n\r\n",data.len()).unwrap();
        socket.write_all(data).unwrap();
        let worker = session.clone();
        let incoming = listener
            .recv_timeout(std::time::Duration::from_secs(5))
            .unwrap()
            .unwrap();
        let task = std::thread::spawn(move || worker.handle(incoming).unwrap());
        let mut response = vec![];
        socket.read_to_end(&mut response).unwrap();
        task.join().unwrap();
        let end = response.windows(4).position(|w| w == b"\r\n\r\n").unwrap();
        let head = String::from_utf8_lossy(&response[..end]);
        assert!(head.starts_with(&format!("HTTP/1.1 {status}")), "{head}");
        assert!(!head.to_lowercase().contains("chunked"));
        response[end + 4..].to_vec()
    };
    let chat = format!("{}/api/v1/friends", friends::key());
    let a = uuid::Uuid::new_v4().simple();
    let b = uuid::Uuid::new_v4().simple();
    request(
        "GET",
        &format!("{}/api/v1/games", friends::key()),
        "",
        &[],
        404,
    );
    request(
        "POST",
        "test/api/v1/friends",
        "",
        format!("{a}|Console|Star||say|HELLO").as_bytes(),
        200,
    );
    let talk = request(
        "POST",
        &chat,
        "",
        format!("{b}|Computer|Wave|Ready|invite|Wii 123").as_bytes(),
        200,
    );
    let transcript = String::from_utf8(talk).unwrap();
    assert!(
        transcript.contains("M|Console||say|HELLO")
            && transcript.contains("M|Computer||invite|Wii 123")
    );
    request("GET", "test/api/v1/online?page=1", "", &[], 403);
    request("POST", "wrong/api/v1/online/token", "", &[], 404);
    request("GET", "wrong/api/v1/games", "", &[], 404);
    let list = request(
        "GET",
        "test/api/v1/games?q=test%20disc&category=GameCube",
        "",
        &[],
        200,
    );
    let json: serde_json::Value = serde_json::from_slice(&list).unwrap();
    assert_eq!(json["games"][0]["id"], "ABCE01");
    let folder = |n| {
        let bytes = request(
            "GET",
            &format!("test/api/v1/games?folder={n}"),
            "",
            &[],
            200,
        );
        serde_json::from_slice::<serde_json::Value>(&bytes).unwrap()
    };
    assert_eq!(folder(0)["games"][0]["directory"], 1);
    assert_eq!(folder(1)["games"][1]["title"], "GameCube");
    assert_eq!(folder(2)["games"], serde_json::json!([]));
    assert_eq!(folder(3)["parent"], 1);
    assert_eq!(folder(3)["games"][0]["id"], "ABCE01");
    request("GET", "test/api/v1/games?folder=..", "", &[], 404);
    request("GET", "test/api/v1/covers/BAD.png", "", &[], 404);
    let rgb = request("GET", "test/api/v1/covers/ABCE01.rgb", "", &[], 200);
    assert_eq!(rgb.len(), 176 * 240 * 3);
    assert_eq!(
        &request("GET", "test/api/v1/covers/ABCE01.png", "", &[], 200)[..4],
        b"\x89PNG"
    );
    let file = "test/api/v1/files/ABCE01/game.iso";
    assert_eq!(
        request("GET", file, "Range: bytes=12-\r\n", &[], 206),
        disc[12..]
    );
    request("GET", file, "Range: bytes=65536-\r\n", &[], 416);
    request("GET", "test/api/v1/files/ABCE01/../disc.iso", "", &[], 404);
    let save = "test/api/v1/saves/gamecube/ABCE01";
    request("GET", save, "", &[], 404);
    request("POST", save, "", &[], 413);
    request("POST", save, "", b"old", 201);
    request("POST", save, "", b"new\0data", 201);
    assert_eq!(request("GET", save, "", &[], 200), b"new\0data");
    assert_eq!(
        fs::read_dir(session.saves.join("gamecube/ABCE01"))
            .unwrap()
            .count(),
        2
    );

    let mut gc = image(true);
    gc[..6].copy_from_slice(b"GZZE99");
    let path = format!("test/api/v1/incoming/gamecube/GZZE99/{}", gc.len());
    let mut data = gc.clone();
    data.extend(crc32fast::hash(&gc).to_be_bytes());
    data[50] ^= 1;
    request("POST", &path, "", &data, 422);
    assert!(!tmp.path().join("GZZE99").exists());
    data[50] ^= 1;
    request("POST", &path, "", &data, 201);
    assert_eq!(fs::read(tmp.path().join("GZZE99/game.iso")).unwrap(), gc);
    request("GET", &path, "", &[], 409);
    assert_eq!(
        request("GET", "test/api/v1/files/GZZE99/game.iso", "", &[], 200),
        gc
    );
    session.games.lock().unwrap().games.clear();
    assert_eq!(request("GET", save, "", &[], 200), b"new\0data");
}

/// Shares MOD_ROOT with MOD_HOME as the app's folder for MOD_SECONDS, to try the Wii side.
#[test]
#[ignore = "a server to try the Wii app against"]
fn share_for_a_while() {
    let var = |n: &str| std::env::var(n).unwrap();
    let home = PathBuf::from(var("MOD_HOME"));
    let session = Session {
        inbox: Some(home.join("From Wii")),
        online: Default::default(),
        covers: covers::Covers::new(home.join("covers-3d")),
        games: Mutex::new(library::scan(&[
            var("MOD_ROOT").into(),
            mods::folder(&home),
        ])),
        key: "0123456789abcdef0123456789abcdef".into(),
        saves: home.join("saves"),
        event: Mutex::default(),
    };
    fs::create_dir_all(home.join("From Wii")).unwrap();
    let _on = session.start([127, 0, 0, 1].into()).unwrap();
    std::thread::sleep(std::time::Duration::from_secs(
        var("MOD_SECONDS").parse().unwrap(),
    ));
}

/// Optional local server for the Dolphin shop smoke test. Never binds to a LAN.
#[test]
#[ignore = "requires WIISTORE_DOLPHIN_HOME and the emulator"]
fn dolphin_shop() {
    let dir = PathBuf::from(std::env::var_os("WIISTORE_DOLPHIN_HOME").unwrap());
    let mut app = App::new(dir.clone());
    app.ip = [127, 0, 0, 1].into();
    app.online = true;
    app.start().unwrap();
    for _ in 0..1200 {
        if dir.join("stop").exists() {
            break;
        }
        std::thread::sleep(std::time::Duration::from_secs(1));
    }
}
