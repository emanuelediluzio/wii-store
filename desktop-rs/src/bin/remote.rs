use std::env;
use std::fs;
use std::io::{self, Read, Write};
use std::net::{TcpListener, TcpStream};
use std::path::PathBuf;
use std::process::{Command, Stdio};
use std::thread;
use std::time::Duration;

const HTML_PAGE: &str = r#"<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>wii-store PC</title>
<style>
  :root { --bg:#0f1117; --card:#181b24; --border:#2a2f3d; --accent:#3b82f6; --ok:#22c55e; --text:#e5e7eb; --muted:#9ca3af; }
  * { box-sizing:border-box; }
  body { margin:0; font-family:system-ui,-apple-system,sans-serif; background:var(--bg); color:var(--text); padding:24px; max-width:980px; margin:0 auto; }
  h1 { margin:0 0 6px; font-size:22px; }
  .sub { color:var(--muted); font-size:13px; margin-bottom:20px; }
  .card { background:var(--card); border:1px solid var(--border); border-radius:12px; padding:16px; margin-bottom:16px; }
  .row { display:flex; gap:10px; flex-wrap:wrap; align-items:center; }
  input[type=text], select { background:#0f1117; color:var(--text); border:1px solid var(--border); border-radius:8px; padding:8px 10px; font-size:14px; }
  input[type=text] { flex:1; min-width:200px; }
  button { background:var(--accent); color:#fff; border:0; border-radius:8px; padding:8px 14px; font-size:14px; cursor:pointer; font-weight:600; }
  button.sec { background:#2a2f3d; }
  button.ok { background:var(--ok); color:#052e16; }
  #drop { border:2px dashed var(--border); border-radius:12px; padding:34px 20px; text-align:center; cursor:pointer; transition:.15s; }
  #drop.over { border-color:var(--accent); background:rgba(59,130,246,.08); }
  progress { width:100%; height:10px; margin-top:10px; display:none; }
  table { width:100%; border-collapse:collapse; font-size:14px; }
  th, td { text-align:left; padding:8px 6px; border-bottom:1px solid var(--border); }
  .badge { font-size:12px; padding:2px 8px; border-radius:99px; background:#2a2f3d; }
  .badge.ready { background:#14532d; color:#86efac; }
  .badge.preparing { background:#713f12; color:#fde047; }
  #status { font-size:13px; color:var(--muted); margin-top:8px; }
</style>
</head>
<body>
  <h1>wii-store PC</h1>
  <div class="sub">Drag &amp; drop Wii / GameCube backups to your home server (LAN or Tailscale) and queue them for your Wii.</div>

  <div class="card">
    <div class="row">
      <label>Home Server:</label>
      <input id="srv" type="text" placeholder="http://192.168.1.50:8090 or http://tailscale-host:8090">
      <button onclick="saveCfg()">Connect</button>
      <button class="sec" onclick="refreshAll()">Refresh</button>
    </div>
    <div id="status">Not connected.</div>
  </div>

  <div class="card">
    <div id="drop">
      <strong>Drag &amp; drop</strong> a <code>.iso</code>, <code>.wbfs</code>, <code>.rvz</code>, or <code>.nkit.iso</code> here<br>
      <span style="color:var(--muted);font-size:13px">or click to choose a file — uploads, converts, and queues for Wii</span>
      <input id="fileInput" type="file" accept=".iso,.wbfs,.rvz" style="display:none">
      <progress id="prog" value="0" max="100"></progress>
    </div>
  </div>

  <div class="card">
    <div class="row" style="justify-content:space-between;margin-bottom:8px">
      <strong>Wii Install Queue</strong>
      <span style="color:var(--muted);font-size:12px">Wii pulls these via "Remote Queue"</span>
    </div>
    <table><thead><tr><th>ID</th><th>Title</th><th>State</th><th></th></tr></thead><tbody id="qBody"></tbody></table>
  </div>

  <div class="card">
    <div class="row" style="margin-bottom:10px">
      <strong>Home Library</strong>
      <input id="q" type="text" placeholder="Search title or ID..." oninput="loadGames()">
      <select id="cat" onchange="loadGames()"><option value="">All categories</option></select>
    </div>
    <table><thead><tr><th>ID</th><th>Title</th><th>Platform</th><th>State</th><th></th></tr></thead><tbody id="gBody"></tbody></table>
  </div>

<script>
const $ = id => document.getElementById(id);

async function init() {
  const cfg = await (await fetch('/local/config')).json();
  $('srv').value = cfg.server || '';
  if (cfg.server) refreshAll();
}

async function saveCfg() {
  await fetch('/local/config', {
    method:'POST', headers:{'Content-Type':'application/json'},
    body: JSON.stringify({server: $('srv').value.trim()})
  });
  refreshAll();
}

async function refreshAll() {
  await Promise.all([loadGames(), loadQueue()]);
}

async function loadGames() {
  const q = encodeURIComponent($('q').value.trim());
  const cat = encodeURIComponent($('cat').value);
  const res = await fetch(`/proxy/api/v1/games?q=${q}&category=${cat}`);
  if (!res.ok) { $('status').textContent = 'Connection error to home server.'; return; }
  const data = await res.json();
  $('status').textContent = `Connected — ${data.games.length} game(s) shown.`;

  const curCat = $('cat').value;
  $('cat').innerHTML = '<option value="">All categories</option>' +
    (data.categories || []).map(c => `<option value="${c}" ${c===curCat?'selected':''}>${c}</option>`).join('');

  $('gBody').innerHTML = data.games.map(g => `
    <tr>
      <td><code>${g.id}</code></td>
      <td>${g.title}</td>
      <td>${g.platform}</td>
      <td><span class="badge ${g.state}">${g.state}</span></td>
      <td><button class="ok" onclick="queueGame('${g.id}')">Send to Wii</button></td>
    </tr>`).join('');
}

async function loadQueue() {
  const res = await fetch('/proxy/api/v1/queue');
  if (!res.ok) return;
  const data = await res.json();
  $('qBody').innerHTML = (data.queue || []).map(g => `
    <tr>
      <td><code>${g.id}</code></td>
      <td>${g.title}</td>
      <td><span class="badge ${g.state}">${g.state}</span></td>
      <td><button class="sec" onclick="dequeueGame('${g.id}')">Remove</button></td>
    </tr>`).join('') || '<tr><td colspan="4" style="color:var(--muted)">Queue is empty.</td></tr>';
}

async function queueGame(id) {
  await fetch(`/proxy/api/v1/queue/${id}`, {method:'POST'});
  refreshAll();
}

async function dequeueGame(id) {
  await fetch(`/proxy/api/v1/queue/${id}`, {method:'DELETE'});
  refreshAll();
}

function uploadFile(file) {
  const prog = $('prog');
  prog.style.display = 'block';
  prog.value = 0;
  $('status').textContent = `Uploading ${file.name}...`;
  const xhr = new XMLHttpRequest();
  xhr.open('POST', `/proxy/api/v1/upload?filename=${encodeURIComponent(file.name)}&queue=1`);
  xhr.upload.onprogress = e => { if (e.lengthComputable) prog.value = (e.loaded / e.total) * 100; };
  xhr.onload = () => {
    prog.style.display = 'none';
    if (xhr.status >= 200 && xhr.status < 300) {
      const r = JSON.parse(xhr.responseText);
      $('status').textContent = `Uploaded & queued: ${r.title} (${r.id})`;
      refreshAll();
    } else {
      $('status').textContent = `Upload failed: ${xhr.responseText}`;
    }
  };
  xhr.onerror = () => { prog.style.display = 'none'; $('status').textContent = 'Upload network error.'; };
  xhr.send(file);
}

const drop = $('drop');
drop.onclick = () => $('fileInput').click();
$('fileInput').onchange = e => { if (e.target.files[0]) uploadFile(e.target.files[0]); };
drop.ondragover = e => { e.preventDefault(); drop.classList.add('over'); };
drop.ondragleave = () => drop.classList.remove('over');
drop.ondrop = e => { e.preventDefault(); drop.classList.remove('over'); if (e.dataTransfer.files[0]) uploadFile(e.dataTransfer.files[0]); };

setInterval(loadQueue, 5000);
init();
</script>
</body>
</html>
"#;

fn config_path() -> PathBuf {
    let home = env::var_os("HOME")
        .or_else(|| env::var_os("USERPROFILE"))
        .map(PathBuf::from)
        .unwrap_or_else(|| PathBuf::from("."));
    home.join(".wii_store_pc.txt")
}

fn load_server() -> String {
    fs::read_to_string(config_path())
        .map(|s| s.trim().trim_end_matches('/').to_string())
        .unwrap_or_default()
}

fn save_server(srv: &str) {
    let _ = fs::write(config_path(), srv.trim().trim_end_matches('/'));
}

fn send_response(stream: &mut TcpStream, status: &str, ctype: &str, body: &[u8]) {
    let hdr = format!(
        "HTTP/1.1 {status}\r\nContent-Type: {ctype}\r\nContent-Length: {}\r\nConnection: close\r\n\r\n",
        body.len()
    );
    let _ = stream.write_all(hdr.as_bytes());
    let _ = stream.write_all(body);
}

fn json_escape(s: &str) -> String {
    let mut out = String::with_capacity(s.len());
    for c in s.chars() {
        match c {
            '"' => out.push_str("\\\""),
            '\\' => out.push_str("\\\\"),
            '\n' => out.push_str("\\n"),
            '\r' => out.push_str("\\r"),
            _ => out.push(c),
        }
    }
    out
}

fn extract_server_from_json(body: &str) -> String {
    if let Some(idx) = body.find("\"server\"") {
        let rest = &body[idx + 8..];
        if let Some(q1) = rest.find('"') {
            let after = &rest[q1 + 1..];
            if let Some(q2) = after.find('"') {
                return after[..q2].to_string();
            }
        }
    }
    String::new()
}

fn parse_host_port(srv: &str) -> Option<String> {
    let rest = srv.strip_prefix("http://")?;
    let host_port = rest.split('/').next()?.trim();
    if host_port.is_empty() {
        return None;
    }
    if host_port.contains(':') {
        Some(host_port.to_string())
    } else {
        Some(format!("{host_port}:80"))
    }
}

fn proxy_request(
    client: &mut TcpStream,
    method: &str,
    path: &str,
    req_ctype: &str,
    content_len: usize,
    initial_body: &[u8],
) {
    let srv = load_server();
    let Some(host_port) = parse_host_port(&srv) else {
        send_response(
            client,
            "400 Bad Request",
            "application/json",
            b"{\"error\":\"home server URL must start with http://\"}",
        );
        return;
    };

    let Ok(mut upstream) = TcpStream::connect(&host_port) else {
        send_response(
            client,
            "502 Bad Gateway",
            "application/json",
            b"{\"error\":\"cannot connect to home server\"}",
        );
        return;
    };
    let _ = upstream.set_read_timeout(Some(Duration::from_secs(300)));

    let mut hdr = format!("{method} {path} HTTP/1.1\r\nHost: {host_port}\r\nConnection: close\r\n");
    if content_len > 0 {
        hdr.push_str(&format!("Content-Length: {content_len}\r\n"));
        if !req_ctype.is_empty() {
            hdr.push_str(&format!("Content-Type: {req_ctype}\r\n"));
        }
    }
    hdr.push_str("\r\n");

    if upstream.write_all(hdr.as_bytes()).is_err() {
        send_response(
            client,
            "502 Bad Gateway",
            "application/json",
            b"{\"error\":\"write failed\"}",
        );
        return;
    }

    if content_len > 0 {
        let first = initial_body.len().min(content_len);
        if upstream.write_all(&initial_body[..first]).is_err() {
            return;
        }
        let mut left = content_len - first;
        let mut buf = vec![0u8; 64 * 1024];
        while left > 0 {
            let want = left.min(buf.len());
            match client.read(&mut buf[..want]) {
                Ok(0) | Err(_) => return,
                Ok(n) => {
                    if upstream.write_all(&buf[..n]).is_err() {
                        return;
                    }
                    left -= n;
                }
            }
        }
    }

    let mut buf = [0u8; 64 * 1024];
    loop {
        match upstream.read(&mut buf) {
            Ok(0) | Err(_) => break,
            Ok(n) => {
                if client.write_all(&buf[..n]).is_err() {
                    break;
                }
            }
        }
    }
}

fn handle_client(mut stream: TcpStream) {
    let mut hdr_buf = Vec::with_capacity(8192);
    let mut tmp = [0u8; 4096];
    let mut sep_pos = None;

    while hdr_buf.len() < 64 * 1024 {
        match stream.read(&mut tmp) {
            Ok(0) | Err(_) => return,
            Ok(n) => {
                hdr_buf.extend_from_slice(&tmp[..n]);
                if let Some(pos) = hdr_buf.windows(4).position(|w| w == b"\r\n\r\n") {
                    sep_pos = Some(pos);
                    break;
                }
            }
        }
    }

    let Some(pos) = sep_pos else { return };
    let hdr_str = String::from_utf8_lossy(&hdr_buf[..pos]);
    let initial_body = &hdr_buf[pos + 4..];

    let mut lines = hdr_str.split("\r\n");
    let first_line = lines.next().unwrap_or("");
    let mut parts = first_line.split_whitespace();
    let method = parts.next().unwrap_or("");
    let path = parts.next().unwrap_or("/");

    let mut content_len = 0usize;
    let mut ctype = String::new();
    for line in lines {
        if let Some((k, v)) = line.split_once(':') {
            if k.eq_ignore_ascii_case("content-length") {
                content_len = v.trim().parse().unwrap_or(0);
            } else if k.eq_ignore_ascii_case("content-type") {
                ctype = v.trim().to_string();
            }
        }
    }

    if method == "GET" && path == "/" {
        send_response(
            &mut stream,
            "200 OK",
            "text/html; charset=utf-8",
            HTML_PAGE.as_bytes(),
        );
    } else if method == "GET" && path == "/local/config" {
        let srv = load_server();
        let json = format!("{{\"server\":\"{}\"}}", json_escape(&srv));
        send_response(&mut stream, "200 OK", "application/json", json.as_bytes());
    } else if method == "POST" && path == "/local/config" {
        let mut body = initial_body.to_vec();
        while body.len() < content_len {
            let mut b = [0u8; 1024];
            match stream.read(&mut b) {
                Ok(0) | Err(_) => break,
                Ok(n) => body.extend_from_slice(&b[..n]),
            }
        }
        let srv = extract_server_from_json(&String::from_utf8_lossy(&body));
        save_server(&srv);
        let json = format!("{{\"server\":\"{}\"}}", json_escape(&srv));
        send_response(&mut stream, "200 OK", "application/json", json.as_bytes());
    } else if let Some(target) = path.strip_prefix("/proxy") {
        proxy_request(
            &mut stream,
            method,
            target,
            &ctype,
            content_len,
            initial_body,
        );
    } else {
        send_response(
            &mut stream,
            "404 Not Found",
            "application/json",
            b"{\"error\":\"not found\"}",
        );
    }
}

fn open_browser(url: &str) {
    #[cfg(target_os = "macos")]
    {
        let chrome = "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome";
        if PathBuf::from(chrome).exists()
            && Command::new(chrome)
                .arg(format!("--app={url}"))
                .stdout(Stdio::null())
                .stderr(Stdio::null())
                .spawn()
                .is_ok()
        {
            return;
        }
        let _ = Command::new("open").arg(url).spawn();
    }
    #[cfg(target_os = "windows")]
    {
        for bin in [
            r"C:\Program Files\Google\Chrome\Application\chrome.exe",
            r"C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe",
        ] {
            if PathBuf::from(bin).exists()
                && Command::new(bin)
                    .arg(format!("--app={url}"))
                    .spawn()
                    .is_ok()
            {
                return;
            }
        }
        let _ = Command::new("cmd").args(["/C", "start", "", url]).spawn();
    }
    #[cfg(target_os = "linux")]
    {
        for bin in ["google-chrome", "chromium", "chromium-browser"] {
            if Command::new(bin)
                .arg(format!("--app={url}"))
                .stdout(Stdio::null())
                .stderr(Stdio::null())
                .spawn()
                .is_ok()
            {
                return;
            }
        }
        let _ = Command::new("xdg-open").arg(url).spawn();
    }
}

fn main() -> io::Result<()> {
    let args: Vec<String> = env::args().collect();
    let mut no_browser = false;
    let mut i = 1;
    while i < args.len() {
        if args[i] == "--server" && i + 1 < args.len() {
            save_server(&args[i + 1]);
            i += 2;
        } else if args[i] == "--no-browser" {
            no_browser = true;
            i += 1;
        } else {
            i += 1;
        }
    }

    let listener = TcpListener::bind("127.0.0.1:0")?;
    let port = listener.local_addr()?.port();
    let url = format!("http://127.0.0.1:{port}/");
    println!("wii-store PC running at {url} (Ctrl+C to quit)");

    if !no_browser {
        let u = url.clone();
        thread::spawn(move || {
            thread::sleep(Duration::from_millis(250));
            open_browser(&u);
        });
    }

    for stream in listener.incoming().flatten() {
        thread::spawn(move || handle_client(stream));
    }
    Ok(())
}
