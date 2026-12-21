#!/usr/bin/env python3
"""wii-store PC client (Windows / macOS / Linux).

Opens a local Drag & Drop web app that connects to your home wii-store server
over LAN or Tailscale/VPN, uploads .iso / .wbfs / .rvz / .nkit.iso backups,
triggers server-side conversion, and queues them for automatic installation on
your Wii.

Stdlib only — no pip packages required.
"""
from __future__ import annotations

import argparse
import http.client
import json
import os
import shutil
import subprocess
import sys
import threading
import urllib.error
import urllib.parse
import urllib.request
import webbrowser
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

CONFIG_PATH = Path.home() / ".wii_store_pc.json"
CHUNK = 1 << 20

HTML_PAGE = r"""<!doctype html>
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
  button:disabled { opacity:.5; cursor:default; }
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
"""


def load_cfg() -> dict:
    if CONFIG_PATH.is_file():
        try:
            return json.loads(CONFIG_PATH.read_text(encoding="utf-8"))
        except (OSError, json.JSONDecodeError):
            pass
    return {"server": ""}


def save_cfg(cfg: dict) -> None:
    CONFIG_PATH.write_text(json.dumps(cfg, indent=2), encoding="utf-8")


class LocalHandler(BaseHTTPRequestHandler):
    def log_message(self, fmt, *args):
        pass

    def _json(self, code: int, obj) -> None:
        body = json.dumps(obj).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        if self.path == "/":
            body = HTML_PAGE.encode("utf-8")
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return
        if self.path == "/local/config":
            return self._json(200, load_cfg())
        if self.path.startswith("/proxy/"):
            return self._proxy("GET")
        self._json(404, {"error": "not found"})

    def do_POST(self):
        if self.path == "/local/config":
            n = int(self.headers.get("Content-Length", "0"))
            data = json.loads(self.rfile.read(n).decode("utf-8"))
            cfg = load_cfg()
            cfg["server"] = data.get("server", "").rstrip("/")
            save_cfg(cfg)
            return self._json(200, cfg)
        if self.path.startswith("/proxy/"):
            return self._proxy("POST")
        self._json(404, {"error": "not found"})

    def do_DELETE(self):
        if self.path.startswith("/proxy/"):
            return self._proxy("DELETE")
        self._json(404, {"error": "not found"})

    def _proxy(self, method: str) -> None:
        srv = load_cfg().get("server", "").rstrip("/")
        if not srv:
            return self._json(400, {"error": "server not configured"})
        u = urllib.parse.urlsplit(srv)
        cls = http.client.HTTPSConnection if u.scheme == "https" else http.client.HTTPConnection
        conn = cls(u.netloc, timeout=300)
        target_path = self.path[len("/proxy"):]
        length = int(self.headers.get("Content-Length", "0"))
        try:
            conn.putrequest(method, target_path)
            if length > 0:
                conn.putheader("Content-Length", str(length))
            if self.headers.get("Content-Type"):
                conn.putheader("Content-Type", self.headers["Content-Type"])
            conn.endheaders()
            left = length
            while left > 0:
                buf = self.rfile.read(min(CHUNK, left))
                if not buf:
                    break
                conn.send(buf)
                left -= len(buf)
            resp = conn.getresponse()
            body = resp.read()
            self.send_response(resp.status)
            self.send_header("Content-Type", resp.getheader("Content-Type", "application/json"))
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
        except (OSError, http.client.HTTPException) as e:
            self._json(502, {"error": str(e)})
        finally:
            conn.close()


def open_app_window(url: str) -> None:
    """Try opening in app-mode (Edge/Chrome) for a native feel; fallback to browser."""
    candidates = [
        shutil.which("google-chrome"),
        shutil.which("chromium"),
        shutil.which("msedge"),
        "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome",
        r"C:\Program Files\Google\Chrome\Application\chrome.exe",
        r"C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe",
    ]
    for bin_path in candidates:
        if bin_path and Path(bin_path).exists():
            try:
                subprocess.Popen([bin_path, f"--app={url}"],
                                 stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                return
            except OSError:
                pass
    webbrowser.open(url)


def main() -> None:
    ap = argparse.ArgumentParser(description="wii-store PC Drag & Drop client")
    ap.add_argument("--server", help="home server URL (e.g. http://192.168.1.50:8090)")
    ap.add_argument("--no-browser", action="store_true")
    a = ap.parse_args()
    if a.server:
        cfg = load_cfg()
        cfg["server"] = a.server.rstrip("/")
        save_cfg(cfg)

    srv = ThreadingHTTPServer(("127.0.0.1", 0), LocalHandler)
    port = srv.server_address[1]
    url = f"http://127.0.0.1:{port}/"
    print(f"wii-store PC running at {url} (Ctrl+C to quit)")
    if not a.no_browser:
        threading.Timer(0.3, open_app_window, args=(url,)).start()
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
