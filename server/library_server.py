#!/usr/bin/env python3
"""wii-store — home library & Open Shop Channel proxy server.

Exposes over LAN / Tailscale:
  1. Your personal disc backups (.iso, .wbfs, .nkit.iso, .rvz), converted on
     demand into FAT32-split .wbfs via `wit` (and `dolphin-tool` for .rvz).
  2. Search & category filtering for the Wii client.
  3. An HTTP proxy/cache for the Open Shop Channel (HTTPS -> HTTP in LAN) so
     the Wii can browse, search, and install homebrew apps directly.

API (JSON, v1):
  GET  /api/v1/games[?q=&platform=&region=&category=]
  GET  /api/v1/categories
  GET  /api/v1/games/<ID>
  POST /api/v1/games/<ID>/prepare
  GET  /api/v1/files/<ID>/<name>          (Range supported)
  POST /api/v1/rescan
  POST /api/v1/upload?filename=<name>    upload backup from PC (optional &queue=1)
  GET  /api/v1/queue                      list games queued for Wii install
  POST /api/v1/queue/<ID>                 queue game for Wii (& starts prepare)
  DELETE /api/v1/queue/<ID>               remove game from queue
  GET  /api/v1/homebrew[?q=&category=&refresh=1]
  GET  /api/v1/homebrew/<slug>/files
  GET  /api/v1/homebrew/<slug>/file/<relpath>

Stdlib only. No authentication: keep on LAN / tailnet only.
"""
from __future__ import annotations

import argparse
import io
import json
import os
import re
import shutil
import struct
import subprocess
import tempfile
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
import zipfile
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

WII_MAGIC = 0x5D1C9EA3      # offset 0x18 in a Wii disc header
GC_MAGIC = 0xC2339F3D       # offset 0x1C in a GameCube disc header
WBFS_DISC_OFFSET = 0x200    # disc header offset inside a .wbfs file
ID_RE = re.compile(r"^[A-Z0-9]{6}$")
SLUG_RE = re.compile(r"^[A-Za-z0-9._-]+$")
PART_RE = re.compile(r"^([A-Z0-9]{6}\.wb(fs|f[1-9])|game\.iso)$")
CHUNK = 1 << 20

OSC_API_URL = "https://hbb1.oscwii.org/api/v4/contents"
OSC_TTL_SECONDS = 900
GAMETDB_COVER_URL = "https://art.gametdb.com/{platform}/cover/{lang}/{game_id}.png"
RC24_CODES_URL = "https://codes.rc24.xyz/txt.php?txt={game_id}"

REGIONS = {
    "E": "USA", "P": "PAL", "J": "JPN", "K": "KOR",
    "D": "PAL", "F": "PAL", "I": "PAL", "S": "PAL", "X": "PAL", "Y": "PAL",
}


def safe_dir_name(title: str) -> str:
    """Sanitize a title into a valid FAT32 folder name."""
    s = re.sub(r'[\\/:*?"<>|]', "", title)
    s = re.sub(r"\s+", " ", s).strip(" .")
    return s[:64] or "Game"


def _parse_disc_header_bytes(hdr: bytes) -> dict | None:
    if len(hdr) < 0x60:
        return None
    wii = struct.unpack(">I", hdr[0x18:0x1C])[0] == WII_MAGIC
    gc = struct.unpack(">I", hdr[0x1C:0x20])[0] == GC_MAGIC
    if not (wii or gc):
        return None
    game_id = hdr[0:6].decode("ascii", "replace")
    if not ID_RE.match(game_id):
        return None
    title = hdr[0x20:0x60].split(b"\0", 1)[0].decode("utf-8", "replace").strip()
    platform = "wii" if wii else "gamecube"
    return {
        "id": game_id,
        "title": title or game_id,
        "platform": platform,
        "region": REGIONS.get(game_id[3], "?"),
    }


def _read_rvz_header_with_dolphin(path: Path, dolphin_tool: str) -> dict | None:
    if not shutil.which(dolphin_tool):
        return None
    try:
        res = subprocess.run(
            [dolphin_tool, "header", "-i", str(path)],
            check=True, capture_output=True, text=True, timeout=15,
        )
    except (OSError, subprocess.SubprocessError):
        return None
    game_id = ""
    title = ""
    for line in res.stdout.splitlines():
        k, _, v = line.partition(":")
        k = k.strip().lower()
        v = v.strip()
        if k == "game id":
            game_id = v.upper()
        elif k in ("internal name", "title"):
            title = v
    if not ID_RE.match(game_id):
        return None
    return {
        "id": game_id,
        "title": title or game_id,
        "platform": "wii",
        "region": REGIONS.get(game_id[3], "?"),
    }


def read_disc_header(path: Path, root: Path, dolphin_tool: str = "dolphin-tool") -> dict | None:
    """Read ID, title, platform, and category from a disc image."""
    name_low = path.name.lower()
    if name_low.endswith(".rvz"):
        info = _read_rvz_header_with_dolphin(path, dolphin_tool)
        if info is None:
            return None
    else:
        base = WBFS_DISC_OFFSET if path.suffix.lower() == ".wbfs" else 0
        try:
            with path.open("rb") as f:
                f.seek(base)
                hdr = f.read(0x60)
        except OSError:
            return None
        info = _parse_disc_header_bytes(hdr)
        if info is None:
            return None

    # Use immediate subfolder under library root as category when present
    try:
        rel = path.relative_to(root)
        category = rel.parts[0] if len(rel.parts) > 1 else info["platform"].upper()
    except ValueError:
        category = info["platform"].upper()
    info["category"] = category
    return info


class Library:
    SUPPORTED_SUFFIXES = (".iso", ".wbfs", ".rvz")

    def __init__(self, root: Path, cache: Path, wit: str, dolphin_tool: str = "dolphin-tool"):
        self.root = root
        self.cache = cache
        self.wit = wit
        self.dolphin_tool = dolphin_tool
        self.games: dict[str, dict] = {}
        self.jobs: dict[str, dict] = {}
        self.lock = threading.Lock()
        self.queue_file = self.cache / "_queue.json"
        self.queue: list[dict] = self._load_queue()

    def _load_queue(self) -> list[dict]:
        if self.queue_file.is_file():
            try:
                return json.loads(self.queue_file.read_text(encoding="utf-8"))
            except (OSError, json.JSONDecodeError):
                pass
        return []

    def _save_queue(self) -> None:
        try:
            self.queue_file.write_text(json.dumps(self.queue, indent=2), encoding="utf-8")
        except OSError:
            pass

    def queue_add(self, game_id: str, device: str = "usb") -> dict:
        if game_id not in self.games:
            raise KeyError("not found")
        self.prepare(game_id)
        with self.lock:
            for q in self.queue:
                if q["id"] == game_id:
                    q["device"] = device
                    self._save_queue()
                    return q
            entry = {"id": game_id, "device": device, "added_at": int(time.time())}
            self.queue.append(entry)
            self._save_queue()
            return entry

    def queue_remove(self, game_id: str) -> bool:
        with self.lock:
            before = len(self.queue)
            self.queue = [q for q in self.queue if q["id"] != game_id]
            if len(self.queue) != before:
                self._save_queue()
                return True
            return False

    def queue_list(self) -> list[dict]:
        with self.lock:
            items = list(self.queue)
        out = []
        for q in items:
            g = self.games.get(q["id"])
            if not g:
                continue
            info = self.public(g, detail=True)
            info["device"] = q.get("device", "usb")
            out.append(info)
        return out

    def scan(self) -> None:
        games: dict[str, dict] = {}
        if not self.root.exists():
            with self.lock:
                self.games = games
            return
        for p in sorted(self.root.rglob("*")):
            if not p.is_file():
                continue
            low = p.name.lower()
            if not (low.endswith(self.SUPPORTED_SUFFIXES) or low.endswith(".nkit.iso")):
                continue
            info = read_disc_header(p, self.root, self.dolphin_tool)
            if info is None:
                continue
            info["source"] = p
            info["size"] = p.stat().st_size
            games.setdefault(info["id"], info)
        with self.lock:
            self.games = games

    def categories(self) -> list[str]:
        with self.lock:
            cats = {g["category"] for g in self.games.values()}
        return sorted(cats)

    def query_games(self, q: str = "", platform: str = "", region: str = "", category: str = "") -> list[dict]:
        q_low = q.strip().lower()
        plat_low = platform.strip().lower()
        reg_up = region.strip().upper()
        cat_low = category.strip().lower()
        with self.lock:
            items = list(self.games.values())
        out = []
        for g in items:
            if q_low and q_low not in g["title"].lower() and q_low not in g["id"].lower():
                continue
            if plat_low and g["platform"].lower() != plat_low:
                continue
            if reg_up and g["region"].upper() != reg_up:
                continue
            if cat_low and g["category"].lower() != cat_low:
                continue
            out.append(self.public(g))
        out.sort(key=lambda x: x["title"].lower())
        return out

    def parts(self, game_id: str) -> list[dict]:
        g = self.games.get(game_id)
        if g and g["platform"] == "gamecube" and g["source"].suffix.lower() == ".iso":
            return [{"name": "game.iso", "size": g["source"].stat().st_size}]
        d = self.cache / game_id
        if not d.is_dir():
            return []
        return [
            {"name": p.name, "size": p.stat().st_size}
            for p in sorted(d.iterdir()) if PART_RE.match(p.name)
        ]

    def state(self, game_id: str) -> str:
        with self.lock:
            job = self.jobs.get(game_id)
        if job:
            return job["state"]
        return "ready" if self.parts(game_id) else "not_prepared"

    def public(self, g: dict, detail: bool = False) -> dict:
        out = {k: g[k] for k in ("id", "title", "platform", "region", "category", "size")}
        out["state"] = self.state(g["id"])
        if detail:
            out["parts"] = self.parts(g["id"])
            prefix = "games" if g["platform"] == "gamecube" else "wbfs"
            out["install_dir"] = f"{prefix}/{safe_dir_name(g['title'])} [{g['id']}]"
            with self.lock:
                job = self.jobs.get(g["id"])
            if job and job.get("error"):
                out["error"] = job["error"]
        return out

    def prepare(self, game_id: str) -> str:
        """Start background conversion to FAT32-split .wbfs (or .iso for GC). Idempotent."""
        g = self.games[game_id]
        st = self.state(game_id)
        if st in ("ready", "preparing"):
            return st
        with self.lock:
            self.jobs[game_id] = {"state": "preparing"}
        threading.Thread(target=self._convert, args=(game_id,), daemon=True).start()
        return "preparing"

    def _convert(self, game_id: str) -> None:
        g = self.games[game_id]
        src: Path = g["source"]
        out_dir = self.cache / game_id
        tmp_dir = self.cache / f".{game_id}.tmp"
        shutil.rmtree(tmp_dir, ignore_errors=True)
        tmp_dir.mkdir(parents=True)

        tmp_iso: Path | None = None
        wit_input = src
        try:
            if g["platform"] == "gamecube":
                if src.name.lower().endswith(".rvz"):
                    if not shutil.which(self.dolphin_tool):
                        raise RuntimeError(f"'{self.dolphin_tool}' not found (needed for .rvz)")
                    subprocess.run(
                        [self.dolphin_tool, "convert", "-f", "iso", "-i", str(src), "-o", str(tmp_dir / "game.iso")],
                        check=True, capture_output=True, text=True,
                    )
                else:
                    shutil.copy2(src, tmp_dir / "game.iso")
                shutil.rmtree(out_dir, ignore_errors=True)
                tmp_dir.rename(out_dir)
                job = None
            else:
                if src.name.lower().endswith(".rvz"):
                    if not shutil.which(self.dolphin_tool):
                        raise RuntimeError(f"'{self.dolphin_tool}' not found (needed for .rvz)")
                    tmp_iso = tmp_dir / f"{game_id}.iso"
                    subprocess.run(
                        [self.dolphin_tool, "convert", "-f", "iso", "-i", str(src), "-o", str(tmp_iso)],
                        check=True, capture_output=True, text=True,
                    )
                    wit_input = tmp_iso

                cmd = [
                    self.wit, "copy", "--wbfs", "--split", "--split-size",
                    str(4 * 2**30 - 32 * 2**10),
                    "--psel", "data", str(wit_input), str(tmp_dir / f"{game_id}.wbfs"),
                ]
                subprocess.run(cmd, check=True, capture_output=True, text=True)
                if tmp_iso and tmp_iso.exists():
                    tmp_iso.unlink()
                shutil.rmtree(out_dir, ignore_errors=True)
                tmp_dir.rename(out_dir)
                job = None
        except (OSError, RuntimeError, subprocess.CalledProcessError) as e:
            err = getattr(e, "stderr", None) or str(e)
            job = {"state": "error", "error": err.strip()[-500:]}
            shutil.rmtree(tmp_dir, ignore_errors=True)
        with self.lock:
            if job is None:
                self.jobs.pop(game_id, None)
            else:
                self.jobs[game_id] = job

    def get_cover(self, game_id: str) -> Path | None:
        """Fetch and cache 2D cover PNG from GameTDB."""
        g = self.games.get(game_id)
        if not g:
            return None
        covers_dir = self.cache / "_covers"
        covers_dir.mkdir(parents=True, exist_ok=True)
        dest = covers_dir / f"{game_id}.png"
        if dest.is_file():
            return dest

        plat = "wii" if g["platform"] == "wii" else "wii"
        langs = ["EN", "US"] if g["region"] == "USA" else ["IT", "EN", "US"]
        if g["region"] == "JPN":
            langs = ["JA", "EN"]
        for lang in langs:
            url = GAMETDB_COVER_URL.format(platform=plat, lang=lang, game_id=game_id)
            req = urllib.request.Request(url, headers={"User-Agent": "wii-store/0.2"})
            try:
                with urllib.request.urlopen(req, timeout=10) as resp:
                    data = resp.read()
                if data.startswith(b"\x89PNG"):
                    dest.write_bytes(data)
                    return dest
            except (urllib.error.URLError, OSError):
                continue
        return None

    def get_cheats(self, game_id: str) -> Path | None:
        """Fetch and cache Ocarina cheat codes (.txt) from codes.rc24.xyz."""
        if not ID_RE.match(game_id):
            return None
        cheats_dir = self.cache / "_cheats"
        cheats_dir.mkdir(parents=True, exist_ok=True)
        dest = cheats_dir / f"{game_id}.txt"
        if dest.is_file():
            return dest

        url = RC24_CODES_URL.format(game_id=game_id)
        req = urllib.request.Request(url, headers={"User-Agent": "wii-store/0.2"})
        try:
            with urllib.request.urlopen(req, timeout=10) as resp:
                data = resp.read()
            if data and b"404" not in data[:32]:
                dest.write_bytes(data)
                return dest
        except (urllib.error.URLError, OSError):
            pass
        return None


# ---------------------------------------------------- Open Shop Channel --

class OscProxy:
    """Caches Open Shop Channel v4 catalog and extracts requested app zips."""

    def __init__(self, cache_dir: Path, api_url: str = OSC_API_URL):
        self.cache_dir = cache_dir
        self.api_url = api_url
        self.lock = threading.Lock()
        self._apps: list[dict] = []
        self._by_slug: dict[str, dict] = {}
        self._fetched_at: float = 0.0

    def _ensure_catalog(self, force: bool = False) -> list[dict]:
        now = time.time()
        with self.lock:
            if not force and self._apps and (now - self._fetched_at) < OSC_TTL_SECONDS:
                return self._apps

        req = urllib.request.Request(
            self.api_url,
            headers={"User-Agent": "wii-store/0.2"},
        )
        with urllib.request.urlopen(req, timeout=20) as resp:
            raw = json.loads(resp.read().decode("utf-8"))

        apps = []
        by_slug = {}
        for item in raw:
            slug = item.get("slug") or ""
            if not SLUG_RE.match(slug):
                continue
            desc = item.get("description") or {}
            short_desc = (desc.get("short") or "").replace("\n", " ").strip()
            archive = (item.get("assets") or {}).get("archive") or {}
            entry = {
                "name": slug,
                "display_name": (item.get("name") or slug)[:63],
                "category": (item.get("category") or "utilities")[:31],
                "author": (item.get("author") or "")[:31],
                "short_desc": short_desc[:127],
                "archive_url": archive.get("url") or "",
                "archive_size": int(archive.get("size") or 0),
            }
            apps.append(entry)
            by_slug[slug] = entry

        with self.lock:
            self._apps = apps
            self._by_slug = by_slug
            self._fetched_at = time.time()
            return self._apps

    def query(self, q: str = "", category: str = "", refresh: bool = False) -> dict:
        apps = self._ensure_catalog(force=refresh)
        q_low = q.strip().lower()
        cat_low = category.strip().lower()
        cats = sorted({a["category"] for a in apps})
        filtered = []
        for a in apps:
            if q_low and q_low not in a["display_name"].lower() and q_low not in a["name"].lower() and q_low not in a["short_desc"].lower():
                continue
            if cat_low and a["category"].lower() != cat_low:
                continue
            filtered.append({
                k: a[k] for k in ("name", "display_name", "category", "author", "short_desc", "archive_size")
            })
        return {"apps": filtered, "categories": cats}

    def prepare_app_files(self, slug: str) -> list[dict]:
        if not SLUG_RE.match(slug):
            raise FileNotFoundError("invalid slug")
        self._ensure_catalog()
        with self.lock:
            entry = self._by_slug.get(slug)
        if not entry or not entry.get("archive_url"):
            raise FileNotFoundError("app not found")

        app_dir = (self.cache_dir / slug).resolve()
        if not app_dir.is_dir() or not any(app_dir.rglob("*")):
            app_dir.mkdir(parents=True, exist_ok=True)
            req = urllib.request.Request(entry["archive_url"], headers={"User-Agent": "wii-store/0.2"})
            with urllib.request.urlopen(req, timeout=60) as resp:
                data = resp.read()
            with zipfile.ZipFile(io.BytesIO(data)) as zf:
                for member in zf.infolist():
                    if member.is_dir():
                        continue
                    rel = Path(member.filename)
                    if rel.is_absolute() or ".." in rel.parts:
                        continue
                    dest = (app_dir / rel).resolve()
                    if not str(dest).startswith(str(app_dir) + os.sep):
                        continue
                    dest.parent.mkdir(parents=True, exist_ok=True)
                    with zf.open(member) as src_f, dest.open("wb") as dst_f:
                        shutil.copyfileobj(src_f, dst_f)

        files = []
        for p in sorted(app_dir.rglob("*")):
            if p.is_file():
                files.append({
                    "path": p.relative_to(app_dir).as_posix(),
                    "size": p.stat().st_size,
                })
        return files

    def resolve_file(self, slug: str, relpath: str) -> Path | None:
        if not SLUG_RE.match(slug):
            return None
        app_dir = (self.cache_dir / slug).resolve()
        rel = Path(urllib.parse.unquote(relpath))
        if rel.is_absolute() or ".." in rel.parts:
            return None
        target = (app_dir / rel).resolve()
        if not str(target).startswith(str(app_dir) + os.sep) or not target.is_file():
            return None
        return target


# ------------------------------------------------------------------ HTTP --

class Handler(BaseHTTPRequestHandler):
    lib: Library
    osc: OscProxy
    server_version = "wii-store/0.2"

    def _json(self, code: int, obj) -> None:
        body = json.dumps(obj, ensure_ascii=False).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def _game(self, game_id: str):
        if not ID_RE.match(game_id):
            return None
        return self.lib.games.get(game_id)

    def do_GET(self):
        parsed = urllib.parse.urlsplit(self.path)
        qs = urllib.parse.parse_qs(parsed.query)
        p = [x for x in parsed.path.split("/") if x]

        if p == ["api", "v1", "games"]:
            games = self.lib.query_games(
                q=qs.get("q", [""])[0],
                platform=qs.get("platform", [""])[0],
                region=qs.get("region", [""])[0],
                category=qs.get("category", [""])[0],
            )
            return self._json(200, {"games": games, "categories": self.lib.categories()})
        if p == ["api", "v1", "categories"]:
            return self._json(200, {"categories": self.lib.categories()})
        if p == ["api", "v1", "queue"]:
            return self._json(200, {"queue": self.lib.queue_list()})
        if len(p) == 4 and p[:3] == ["api", "v1", "games"]:
            g = self._game(p[3])
            return self._json(200, self.lib.public(g, detail=True)) if g else self._json(404, {"error": "not found"})
        if len(p) == 5 and p[:3] == ["api", "v1", "files"]:
            return self._send_part(p[3], p[4])
        if len(p) == 4 and p[:3] == ["api", "v1", "covers"] and p[3].endswith(".png"):
            gid = p[3][:-4]
            if not ID_RE.match(gid):
                return self._json(404, {"error": "not found"})
            cover = self.lib.get_cover(gid)
            if not cover:
                return self._json(404, {"error": "cover not found"})
            return self._send_file(cover, content_type="image/png")
        if len(p) == 4 and p[:3] == ["api", "v1", "cheats"] and p[3].endswith(".txt"):
            gid = p[3][:-4]
            if not ID_RE.match(gid):
                return self._json(404, {"error": "not found"})
            txt = self.lib.get_cheats(gid)
            if not txt:
                return self._json(404, {"error": "cheats not found"})
            return self._send_file(txt, content_type="text/plain; charset=utf-8")
        if p == ["api", "v1", "homebrew"]:
            try:
                res = self.osc.query(
                    q=qs.get("q", [""])[0],
                    category=qs.get("category", [""])[0],
                    refresh=qs.get("refresh", ["0"])[0] == "1",
                )
                return self._json(200, res)
            except (urllib.error.URLError, OSError, json.JSONDecodeError) as e:
                return self._json(502, {"error": f"osc error: {e}"})
        if len(p) == 5 and p[:3] == ["api", "v1", "homebrew"] and p[4] == "files":
            try:
                files = self.osc.prepare_app_files(p[3])
                return self._json(200, {"app": p[3], "files": files})
            except FileNotFoundError:
                return self._json(404, {"error": "not found"})
            except (urllib.error.URLError, OSError, zipfile.BadZipFile) as e:
                return self._json(502, {"error": f"osc download error: {e}"})
        if len(p) >= 6 and p[:3] == ["api", "v1", "homebrew"] and p[4] == "file":
            relpath = "/".join(p[5:])
            target = self.osc.resolve_file(p[3], relpath)
            if not target:
                return self._json(404, {"error": "not found"})
            return self._send_file(target)
        self._json(404, {"error": "not found"})

    def do_POST(self):
        parsed = urllib.parse.urlsplit(self.path)
        p = [x for x in parsed.path.split("/") if x]
        if len(p) == 5 and p[:3] == ["api", "v1", "games"] and p[4] == "prepare":
            g = self._game(p[3])
            if not g:
                return self._json(404, {"error": "not found"})
            try:
                return self._json(202, {"id": g["id"], "state": self.lib.prepare(g["id"])})
            except ValueError as e:
                return self._json(400, {"error": str(e)})
        if p == ["api", "v1", "rescan"]:
            self.lib.scan()
            return self._json(200, {"games": len(self.lib.games)})
        if len(p) == 4 and p[:3] == ["api", "v1", "queue"]:
            g = self._game(p[3])
            if not g:
                return self._json(404, {"error": "not found"})
            qs = urllib.parse.parse_qs(parsed.query)
            dev = qs.get("device", ["usb"])[0]
            try:
                entry = self.lib.queue_add(g["id"], device=dev if dev in ("sd", "usb") else "usb")
                return self._json(202, entry)
            except ValueError as e:
                return self._json(400, {"error": str(e)})
        if p == ["api", "v1", "upload"]:
            return self._handle_upload(urllib.parse.parse_qs(parsed.query))
        self._json(404, {"error": "not found"})

    def do_DELETE(self):
        parsed = urllib.parse.urlsplit(self.path)
        p = [x for x in parsed.path.split("/") if x]
        if len(p) == 4 and p[:3] == ["api", "v1", "queue"]:
            removed = self.lib.queue_remove(p[3])
            return self._json(200, {"removed": removed})
        self._json(404, {"error": "not found"})

    def _handle_upload(self, qs: dict) -> None:
        raw_name = Path(qs.get("filename", [""])[0]).name
        low = raw_name.lower()
        if not raw_name or not (low.endswith(Library.SUPPORTED_SUFFIXES) or low.endswith(".nkit.iso")):
            return self._json(400, {"error": "unsupported filename (expected .iso, .wbfs, .rvz, .nkit.iso)"})
        try:
            length = int(self.headers.get("Content-Length", "0"))
        except ValueError:
            return self._json(400, {"error": "invalid Content-Length"})
        if length <= 0:
            return self._json(400, {"error": "Content-Length required"})

        up_dir = self.lib.root / "_uploads"
        up_dir.mkdir(parents=True, exist_ok=True)
        dest = up_dir / raw_name
        tmp = up_dir / f".{raw_name}.part"
        left = length
        try:
            with tmp.open("wb") as f:
                while left > 0:
                    buf = self.rfile.read(min(CHUNK, left))
                    if not buf:
                        raise IOError("unexpected EOF during upload")
                    f.write(buf)
                    left -= len(buf)
            tmp.rename(dest)
        except OSError as e:
            tmp.unlink(missing_ok=True)
            return self._json(500, {"error": str(e)})

        self.lib.scan()
        info = read_disc_header(dest, self.lib.root, self.lib.dolphin_tool)
        if not info:
            dest.unlink(missing_ok=True)
            self.lib.scan()
            return self._json(400, {"error": "uploaded file is not a valid Wii/GameCube disc image"})

        auto_q = qs.get("queue", ["0"])[0] == "1"
        dev = qs.get("device", ["usb"])[0]
        if auto_q:
            self.lib.queue_add(info["id"], device=dev if dev in ("sd", "usb") else "usb")
        return self._json(201, {"id": info["id"], "title": info["title"], "queued": auto_q})

    def _send_part(self, game_id: str, name: str) -> None:
        if not ID_RE.match(game_id) or not PART_RE.match(name):
            return self._json(404, {"error": "not found"})
        if name == "game.iso":
            g = self.lib.games.get(game_id)
            if g and g["platform"] == "gamecube" and g["source"].suffix.lower() == ".iso":
                return self._send_file(g["source"])
            path = self.lib.cache / game_id / "game.iso"
        else:
            if not name.startswith(game_id):
                return self._json(404, {"error": "not found"})
            path = self.lib.cache / game_id / name
        if not path.is_file():
            return self._json(404, {"error": "not found"})
        self._send_file(path)

    def _send_file(self, path: Path, content_type: str = "application/octet-stream") -> None:
        size = path.stat().st_size
        start, end = 0, size - 1
        rng = self.headers.get("Range")
        m = re.match(r"bytes=(\d+)-(\d*)$", rng or "")
        if rng and not m:
            return self._json(416, {"error": "bad range"})
        if m:
            start = int(m.group(1))
            end = int(m.group(2)) if m.group(2) else size - 1
            if start >= size or end < start:
                self.send_response(416)
                self.send_header("Content-Range", f"bytes */{size}")
                self.end_headers()
                return
            end = min(end, size - 1)
        self.send_response(206 if m else 200)
        self.send_header("Content-Type", content_type)
        self.send_header("Accept-Ranges", "bytes")
        self.send_header("Content-Length", str(end - start + 1))
        if m:
            self.send_header("Content-Range", f"bytes {start}-{end}/{size}")
        self.end_headers()
        with path.open("rb") as f:
            f.seek(start)
            left = end - start + 1
            while left > 0:
                buf = f.read(min(CHUNK, left))
                if not buf:
                    break
                try:
                    self.wfile.write(buf)
                except (BrokenPipeError, ConnectionResetError):
                    return
                left -= len(buf)


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--library", required=True, type=Path, help="folder with your backups (.iso/.wbfs/.rvz)")
    ap.add_argument("--cache", type=Path, default=Path("wii_store_cache"), help="cache for prepared .wbfs and OSC apps")
    ap.add_argument("--wit", default="wit", help="path to wit (Wiimms ISO Tools)")
    ap.add_argument("--dolphin-tool", default="dolphin-tool", help="path to dolphin-tool (for .rvz)")
    ap.add_argument("--host", default="0.0.0.0")
    ap.add_argument("--port", type=int, default=8090)
    a = ap.parse_args()

    a.cache.mkdir(parents=True, exist_ok=True)
    lib = Library(a.library, a.cache, a.wit, a.dolphin_tool)
    lib.scan()
    osc = OscProxy(a.cache / "_homebrew")
    print(f"library: {len(lib.games)} games in {a.library}")
    if not shutil.which(a.wit):
        print(f"warning: '{a.wit}' not found, game preparation will fail")
    Handler.lib = lib
    Handler.osc = osc
    ThreadingHTTPServer((a.host, a.port), Handler).serve_forever()


if __name__ == "__main__":
    main()
