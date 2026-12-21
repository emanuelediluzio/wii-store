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
    let games = library::scan(&[path]);
    assert_eq!(games.len(), 1);
    let g = &games["ABCE01"];
    assert_eq!(g.platform, "wii");
    assert_eq!(g.parts[1].name, "ABCE01.wbf1");
    assert_eq!(g.parts[1].size, 3);
}

#[test]
fn library_range_and_versioned_saves() {
    let tmp = tempfile::tempdir().unwrap();
    let disc = image(true);
    fs::write(tmp.path().join("disc.iso"), &disc).unwrap();
    let session = Arc::new(Session {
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
}
