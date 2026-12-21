#!/usr/bin/env python3
"""wii-store — server della libreria (gira sul Linux di casa).

Espone alla Wii, in rete locale o via Tailscale, il catalogo dei TUOI backup:
le copie dei dischi che possiedi, fatte con CleanRip (o con un lettore
compatibile sul PC) e messe in una cartella.

Cosa fa:
  * scansiona la cartella della libreria (.iso, .wbfs) e legge ID e titolo
    dall'header del disco;
  * su richiesta prepara il gioco nel formato che vuole USB Loader GX
    (.wbfs diviso in parti da 4 GiB per FAT32) usando `wit`
    (Wiimms ISO Tools), e lo tiene in una cache;
  * serve i file preparati con supporto a Range (download riprendibili).

API (JSON, versione 1):
  GET  /api/v1/games                  catalogo
  GET  /api/v1/games/<ID>             dettaglio + stato preparazione + parti
  POST /api/v1/games/<ID>/prepare     avvia la conversione in .wbfs
  GET  /api/v1/files/<ID>/<nome>      scarica una parte (Range supportato)
  GET  /api/v1/covers/<ID>.png        copertina (TODO)

Solo libreria standard. Nessuna autenticazione: NON esporlo su internet,
solo LAN / tailnet.
"""
from __future__ import annotations

import argparse
import json
import os
import re
import shutil
import struct
import subprocess
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

WII_MAGIC = 0x5D1C9EA3      # offset 0x18 nell'header di un disco Wii
GC_MAGIC = 0xC2339F3D       # offset 0x1C nell'header di un disco GameCube
WBFS_DISC_OFFSET = 0x200    # in un file .wbfs l'header del disco sta qui
ID_RE = re.compile(r"^[A-Z0-9]{6}$")
PART_RE = re.compile(r"^[A-Z0-9]{6}\.wb(fs|f[1-9])$")
CHUNK = 1 << 20

REGIONS = {"E": "USA", "P": "PAL", "J": "JPN", "K": "KOR",
           "D": "PAL", "F": "PAL", "I": "PAL", "S": "PAL", "X": "PAL", "Y": "PAL"}


# ---------------------------------------------------------------- libreria --

def read_disc_header(path: Path) -> dict | None:
    """Legge ID, titolo e tipo dall'header del disco. None se non è un disco."""
    base = WBFS_DISC_OFFSET if path.suffix.lower() == ".wbfs" else 0
    try:
        with path.open("rb") as f:
            f.seek(base)
            hdr = f.read(0x60)
    except OSError:
        return None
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
    return {
        "id": game_id,
        "title": title or game_id,
        "platform": "wii" if wii else "gamecube",
        "region": REGIONS.get(game_id[3], "?"),
    }


class Library:
    def __init__(self, root: Path, cache: Path, wit: str):
        self.root, self.cache, self.wit = root, cache, wit
        self.games: dict[str, dict] = {}
        self.jobs: dict[str, dict] = {}     # ID -> {"state", "error"}
        self.lock = threading.Lock()

    def scan(self) -> None:
        games = {}
        for p in sorted(self.root.rglob("*")):
            if p.suffix.lower() not in (".iso", ".wbfs") or not p.is_file():
                continue
            info = read_disc_header(p)
            if info is None:
                continue
            info["source"] = p
            info["size"] = p.stat().st_size
            games.setdefault(info["id"], info)
        # TODO: .rvz / .nkit.iso (wit non li legge tutti: valutare dolphin-tool)
        with self.lock:
            self.games = games

    def parts(self, game_id: str) -> list[dict]:
        d = self.cache / game_id
        if not d.is_dir():
            return []
        return [{"name": p.name, "size": p.stat().st_size}
                for p in sorted(d.iterdir()) if PART_RE.match(p.name)]

    def state(self, game_id: str) -> str:
        with self.lock:
            job = self.jobs.get(game_id)
        if job:
            return job["state"]
        return "ready" if self.parts(game_id) else "not_prepared"

    def public(self, g: dict, detail: bool = False) -> dict:
        out = {k: g[k] for k in ("id", "title", "platform", "region", "size")}
        out["state"] = self.state(g["id"])
        if detail:
            out["parts"] = self.parts(g["id"])
            # Cartella e nome che USB Loader GX si aspetta sulla periferica.
            out["install_dir"] = f"wbfs/{safe_dir_name(g['title'])} [{g['id']}]"
            with self.lock:
                job = self.jobs.get(g["id"])
            if job and job.get("error"):
                out["error"] = job["error"]
        return out

    def prepare(self, game_id: str) -> str:
        """Avvia (in background) la conversione in .wbfs diviso. Idempotente."""
        g = self.games[game_id]
        st = self.state(game_id)
        if st in ("ready", "preparing"):
            return st
        if g["platform"] != "wii":
            # TODO: i giochi GameCube vanno in /games/<Titolo> [ID]/game.iso
            #       (Nintendont), senza conversione. Da gestire a parte.
            raise ValueError("per ora solo giochi Wii")
        with self.lock:
            self.jobs[game_id] = {"state": "preparing"}
        threading.Thread(target=self._convert, args=(game_id,), daemon=True).start()
        return "preparing"

    def _convert(self, game_id: str) -> None:
        g = self.games[game_id]
        out_dir = self.cache / game_id
        tmp_dir = self.cache / f".{game_id}.tmp"
        shutil.rmtree(tmp_dir, ignore_errors=True)
        tmp_dir.mkdir(parents=True)
        # wit: .wbfs diviso a 4 GiB - 32 KiB (limite FAT32), rimuove le
        # partizioni di aggiornamento per risparmiare spazio.
        cmd = [self.wit, "copy", "--wbfs", "--split", "--split-size", str(4 * 2**30 - 32 * 2**10),
               "--psel", "data", str(g["source"]), str(tmp_dir / f"{game_id}.wbfs")]
        try:
            subprocess.run(cmd, check=True, capture_output=True, text=True)
            shutil.rmtree(out_dir, ignore_errors=True)
            tmp_dir.rename(out_dir)
            job = None
        except (OSError, subprocess.CalledProcessError) as e:
            err = getattr(e, "stderr", None) or str(e)
            job = {"state": "error", "error": err.strip()[-500:]}
            shutil.rmtree(tmp_dir, ignore_errors=True)
        with self.lock:
            if job is None:
                self.jobs.pop(game_id, None)
            else:
                self.jobs[game_id] = job


def safe_dir_name(title: str) -> str:
    """Titolo valido come nome di cartella FAT32."""
    s = re.sub(r'[\\/:*?"<>|]', "", title)
    s = re.sub(r"\s+", " ", s).strip(" .")
    return s[:64] or "Game"


# ------------------------------------------------------------------ HTTP --

class Handler(BaseHTTPRequestHandler):
    lib: Library
    server_version = "wii-store/0.1"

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
        p = self.path.split("?", 1)[0].rstrip("/").split("/")[1:]
        if p == ["api", "v1", "games"]:
            return self._json(200, {"games": [self.lib.public(g) for g in self.lib.games.values()]})
        if len(p) == 4 and p[:3] == ["api", "v1", "games"]:
            g = self._game(p[3])
            return self._json(200, self.lib.public(g, detail=True)) if g else self._json(404, {"error": "not found"})
        if len(p) == 5 and p[:3] == ["api", "v1", "files"]:
            return self._send_part(p[3], p[4])
        if len(p) == 4 and p[:3] == ["api", "v1", "covers"]:
            # TODO: copertine. Idea: scaricarle una volta da GameTDB
            #       (art.gametdb.com, per ID) in una cache e servirle da qui.
            return self._json(404, {"error": "covers not implemented"})
        self._json(404, {"error": "not found"})

    def do_POST(self):
        p = self.path.split("?", 1)[0].rstrip("/").split("/")[1:]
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
        self._json(404, {"error": "not found"})

    def _send_part(self, game_id: str, name: str) -> None:
        if not ID_RE.match(game_id) or not PART_RE.match(name) or not name.startswith(game_id):
            return self._json(404, {"error": "not found"})
        path = self.lib.cache / game_id / name
        if not path.is_file():
            return self._json(404, {"error": "not found"})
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
        self.send_header("Content-Type", "application/octet-stream")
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
    ap.add_argument("--library", required=True, type=Path, help="cartella con i tuoi backup (.iso/.wbfs)")
    ap.add_argument("--cache", type=Path, default=Path("wii_store_cache"), help="dove tenere i .wbfs preparati")
    ap.add_argument("--wit", default="wit", help="percorso di wit (Wiimms ISO Tools)")
    ap.add_argument("--host", default="0.0.0.0")
    ap.add_argument("--port", type=int, default=8090)
    a = ap.parse_args()

    a.cache.mkdir(parents=True, exist_ok=True)
    lib = Library(a.library, a.cache, a.wit)
    lib.scan()
    print(f"libreria: {len(lib.games)} giochi in {a.library}")
    if not shutil.which(a.wit):
        print(f"attenzione: '{a.wit}' non trovato, la preparazione dei giochi fallirà")
    Handler.lib = lib
    ThreadingHTTPServer((a.host, a.port), Handler).serve_forever()


if __name__ == "__main__":
    main()
