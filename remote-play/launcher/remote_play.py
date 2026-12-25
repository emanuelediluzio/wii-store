#!/usr/bin/env python3
"""wii-remote-play — "Play on my Wii" launcher.

What the player sees is a loading screen, then their game opens with the
progress from their real Wii. Under the hood:

  1. Waking your Wii...       arm the wake server through the sync server and
                              wait for the Wii's sync homebrew to finish
  2. Fetching your saves...   sync Dolphin's NAND folder and memory cards
  3. Starting the game...     Dolphin -u <user dir> -b -e <game>
  4. Saving your progress...  when Dolphin closes, upload the new saves
  5. Sending them home...     wake the Wii again so it pulls them

Games come from your own library on this computer. Only saves travel to and
from the Wii.

    # window with your games (opens in the browser)
    python3 launcher/remote_play.py --server http://192.168.1.10:8091 \\
        --dolphin-user ~/wii-remote-play/dolphin --library ~/wii/library
    # straight into one game; add --terminal for no window
    ... --id RMCP01
"""
from __future__ import annotations

import argparse
import itertools
import platform
import shutil
import struct
import subprocess
import sys
import threading
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "sync"))
from client import Server, card_file, sync  # noqa: E402

WII_MAGIC, GC_MAGIC = 0x5D1C9EA3, 0xC2339F3D
EXTENSIONS = (".iso", ".wbfs")   # TODO: .rvz/.gcz (read the header with dolphin-tool)


# ------------------------------------------------------------------ games --

def read_disc(path: Path) -> dict | None:
    """{id, title, platform, path} from the disc header, or None."""
    base = 0x200 if path.suffix.lower() == ".wbfs" else 0
    try:
        with path.open("rb") as f:
            f.seek(base)
            h = f.read(0x60)
    except OSError:
        return None
    if len(h) < 0x60:
        return None
    wii = struct.unpack(">I", h[0x18:0x1C])[0] == WII_MAGIC
    gc = struct.unpack(">I", h[0x1C:0x20])[0] == GC_MAGIC
    gid = h[:6].decode("ascii", "replace")
    if not (wii or gc) or not gid.isalnum():
        return None
    title = h[0x20:0x60].split(b"\0", 1)[0].decode("utf-8", "replace").strip()
    return {"id": gid, "title": title or gid, "platform": "wii" if wii else "gamecube", "path": path}


def scan_library(library: Path) -> dict:
    games = {}
    for p in sorted(library.rglob("*")):
        if p.suffix.lower() in EXTENSIONS and p.is_file():
            g = read_disc(p)
            if g:
                games.setdefault(g["id"], g)
    return games


def save_title(game: dict) -> str:
    """NAND save title for Wii discs, memory card for GameCube."""
    prefix = "00010000/" if game["platform"] == "wii" else "gc/"
    return prefix + game["id"][:4].encode().hex()


def find_dolphin(explicit: str | None) -> str:
    if explicit:
        return explicit
    if platform.system() == "Darwin":
        return "/Applications/Dolphin.app/Contents/MacOS/Dolphin"
    return shutil.which("dolphin-emu") or shutil.which("Dolphin") or "dolphin-emu"


# ---------------------------------------------------------------- session --

class Config:
    def __init__(self, server: str, user: Path, dolphin: str | None,
                 wake: bool = True, wake_timeout: int = 1200):
        self.srv = Server(server)
        self.user, self.dolphin = user, find_dolphin(dolphin)
        self.nand, self.cards = user / "Wii", user / "GC" / "wrp"
        self.backups = user / "wrp-backups"
        self.wake, self.wake_timeout = wake, wake_timeout
        self.nand.mkdir(parents=True, exist_ok=True)
        self.cards.mkdir(parents=True, exist_ok=True)

    def command(self, game: dict) -> list[str]:
        cmd = [self.dolphin, "-u", str(self.user), "-b"]
        if game["platform"] == "gamecube":
            # Use the synced card in slot A (Dolphin keeps the region in the name).
            card = card_file(self.cards, save_title(game))
            cmd += ["-C", "Dolphin.Core.SlotA=1", "-C", f"Dolphin.Core.MemcardAPath={card}"]
        return cmd + ["-e", str(game["path"])]


class Conflict(Exception):
    pass


def wake_and_wait(cfg: Config) -> bool:
    """Arm the wake server and wait until the Wii finishes its sync."""
    def wii(key):
        return cfg.srv.get_json("/api/v1/status").get("devices", {}).get("wii", {}).get(key, 0)

    before = wii("last_done")
    cfg.srv.post("/api/v1/wake", {})
    end = time.time() + cfg.wake_timeout
    while time.time() < end:
        if wii("last_done") > before:
            return True
        time.sleep(3)
    return False


def pull(cfg: Config, only: set[str]) -> dict:
    res = sync(cfg.srv, "dolphin", cfg.nand, cfg.backups, only, log=lambda *_: None, cards=cfg.cards)
    bad = {t: r for t, r in res.items() if r.startswith("error")}
    if bad:
        raise OSError(f"save sync failed: {bad}")
    if any(r.startswith("conflict") for r in res.values()):
        raise Conflict
    return res


def play(cfg: Config, game: dict, ui) -> None:
    """The whole session. ui has step(msg), done(), warn(msg), playing()."""
    only = {save_title(game)}
    if cfg.wake:
        ui.step("Waking your Wii...")
        try:
            if wake_and_wait(cfg):
                ui.done()
            else:
                ui.warn("The Wii did not answer: using the last saves on the server.")
        except OSError as e:
            ui.warn(f"Could not wake the Wii ({e}): using the last saves on the server.")

    ui.step("Fetching your saves...")
    pull(cfg, only)
    ui.done()

    ui.step(f"Starting {game['title']}...")
    proc = subprocess.Popen(cfg.command(game), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(3)
    if proc.poll() not in (None, 0):
        raise OSError(f"Dolphin exited with code {proc.returncode}")
    ui.done()
    ui.playing()
    proc.wait()

    ui.step("Saving your progress...")
    res = pull(cfg, only)
    ui.done()

    if cfg.wake and "uploaded" in res.values():
        ui.step("Sending your progress home to the Wii...")
        try:
            cfg.srv.post("/api/v1/wake", {})
            ui.done()
        except OSError as e:
            ui.warn(f"Could not wake the Wii ({e}): it will sync next time it is on.")


CONFLICT_HELP = ("This save changed both here and on the Wii. "
                 "Choose which one to keep on the status page, then start again: {url}")


# ------------------------------------------------------- terminal screen --

class Terminal:
    def __init__(self):
        self._t, self._stop, self._msg = None, threading.Event(), ""

    def step(self, msg: str) -> None:
        self._end()
        self._msg, self._stop = msg, threading.Event()
        self._t = threading.Thread(target=self._spin, daemon=True)
        self._t.start()

    def _spin(self) -> None:
        for c in itertools.cycle("⠋⠙⠹⠸⠼⠴⠦⠧⠇⠏"):
            if self._stop.wait(0.1):
                return
            print(f"\r {c} {self._msg}   ", end="", flush=True)

    def _end(self, mark: str = "✓") -> None:
        if self._t:
            self._stop.set()
            self._t.join()
            self._t = None
            print(f"\r {mark} {self._msg}   ")

    def done(self) -> None:
        self._end()

    def warn(self, why: str) -> None:
        self._end("!")
        print(f"   {why}")

    def playing(self) -> None:
        print("   Have fun! Close Dolphin when you are done.\n")


# ------------------------------------------------------------------- main --

def main() -> None:
    ap = argparse.ArgumentParser(description="Play on my Wii (via Dolphin, saves synced with the console)")
    ap.add_argument("--server", required=True, help="sync server, e.g. http://192.168.1.10:8091")
    ap.add_argument("--dolphin-user", required=True, type=Path, help="Dolphin user folder dedicated to remote play")
    ap.add_argument("--dolphin", help="Dolphin executable (default: per OS)")
    ap.add_argument("--library", type=Path, help="folder with your own backups")
    g = ap.add_mutually_exclusive_group()
    g.add_argument("--game", type=Path, help="disc image to play")
    g.add_argument("--id", help="game ID to look up in --library, e.g. RMCP01")
    ap.add_argument("--no-wake", action="store_true", help="use the saves already on the server")
    ap.add_argument("--wake-timeout", type=int, default=1200)
    ap.add_argument("--terminal", action="store_true", help="no window")
    ap.add_argument("--port", type=int, default=0, help="port of the local window (default: any)")
    ap.add_argument("--no-browser", action="store_true", help="only print the window's address")
    ap.add_argument("--no-covers", action="store_true", help="do not load cover art from GameTDB")
    a = ap.parse_args()

    if not a.game and not a.library:
        ap.error("give --library (or --game)")
    if a.game:
        game = read_disc(a.game)
        if not game:
            sys.exit(f"{a.game} is not a readable .iso/.wbfs disc image")
        games = {game["id"]: game}
    else:
        games = scan_library(a.library)
    start = a.id or (next(iter(games)) if a.game else None)
    if start and start not in games:
        sys.exit(f"{start} not found in {a.library}")

    cfg = Config(a.server, a.dolphin_user, a.dolphin, not a.no_wake, a.wake_timeout)
    if a.terminal:
        if not start:
            ap.error("--terminal needs --id or --game")
        ui = Terminal()
        print("\n  Wii Remote Play\n")
        try:
            play(cfg, games[start], ui)
        except Conflict:
            ui.warn(CONFLICT_HELP.format(url=a.server))
            sys.exit(1)
        except OSError as e:
            ui.warn(str(e))
            sys.exit(1)
        return

    from window import serve
    serve(cfg, games, start, a.server, a.port, not a.no_browser, not a.no_covers)


if __name__ == "__main__":
    main()
