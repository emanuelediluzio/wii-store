# wii-store — skeleton

> 🧱 **Work in progress.** The library server + Open Shop Channel proxy work and
> are tested; the Wii app implements HTTP networking (`http.c`), JSON parsing
> (`ws_json.c`), search, categories, and Open Shop Channel downloads, and awaits
> compilation & hardware testing with `devkitPro` (`devkitPPC`).

A store that runs **on the Wii**: browse your library of **personal backups**
(discs you own, dumped with CleanRip) hosted on a home Linux server, pick the
target drive, and install games directly to your USB stick/drive, ready for
**USB Loader GX**. No more swapping the USB drive back and forth to your Mac.

## Architecture

```
 Home Linux Server                               Wii (Homebrew Channel)
┌──────────────────────────────┐   HTTP (LAN)   ┌──────────────────────────────┐
│ library_server.py            │◄──────────────►│ wii-store (boot.dol)         │
│  • scans ~/wii/library       │   JSON catalog │  • picks SD / USB            │
│    (.iso / .wbfs)            │                │  • lists games               │
│  • wit → .wbfs split 4 GiB   │   files with   │  • downloads parts with      │
│    (cached)                  │   Range        │    resume (Range)            │
│  • serves files with Range   │                │  • usb:/wbfs/Title [ID]/     │
└──────────────────────────────┘                └──────────────────────────────┘
        ▲ Tailscale (remote access: API & phone)
```

Why conversion runs on the server: converting ISO → WBFS on the Wii is slow and
complex; `wit` on Linux does it in seconds/minutes, leaving the Wii to simply
download and write files. This keeps the Wii app small and fast.

## Structure

```
wii-store/
├── server/library_server.py   home library + OSC proxy server (Python, stdlib only)
├── desktop/wii_store_pc.py    cross-platform PC Drag & Drop client (Win/macOS/Linux)
└── wii/
    ├── Makefile               devkitPPC template for Wii
    ├── meta.xml               Homebrew Channel metadata
    ├── config.example.ini     → sd:/apps/wii-store/config.ini
    └── source/
        ├── main.c             flow: drive → list → details → install
        ├── config.c/.h        reads config.ini                        ✅
        ├── storage.c/.h       mounts SD/USB, free space, USBLGX dirs  ✅
        ├── install.c/.h       prepares, checks space, downloads,      ✅ logic
        │                      resumes, renames on completion
        ├── catalog.c/.h       server API (search + categories)        ✅
        ├── http.c/.h          HTTP/1.1 client over libogc sockets     ✅
        ├── ws_json.c/.h       lightweight JSON parser                 ✅
        ├── ui.c/.h            text console UI + search keyboard       ✅
        └── homebrew.c/.h      Open Shop Channel section               ✅
```

## Starting the Server (on Linux)

```bash
sudo apt install wit        # Wiimms ISO Tools (or from wit.wiimm.de)
python3 server/library_server.py --library ~/wii/library --cache ~/wii/cache
```

## API (v1)

| Method | Path | Response |
|---|---|---|
| GET  | `/api/v1/games[?q=&platform=&region=&category=]` | `{"games":[...],"categories":[...]}` |
| GET  | `/api/v1/categories` | `{"categories":[...]}` |
| GET  | `/api/v1/games/<ID>` | game details + `"parts":[{"name","size"}]`, `"install_dir"`, `"error"` |
| POST | `/api/v1/games/<ID>/prepare` | `202 {"id","state"}` — runs `wit` (and `dolphin-tool` for `.rvz`) in background |
| GET  | `/api/v1/files/<ID>/<ID>.wbfs` (`.wbf1`…) | file download; `Range: bytes=N-` → `206` |
| POST | `/api/v1/rescan` | rescans the library folder |
| POST | `/api/v1/upload?filename=<name>&queue=1` | upload backup from PC client & optionally queue |
| GET  | `/api/v1/queue` | list games queued for Wii install |
| POST / DELETE | `/api/v1/queue/<ID>` | add or remove a game in the Wii install queue |
| GET  | `/api/v1/homebrew[?q=&category=&refresh=1]` | Open Shop Channel catalog proxy |
| GET  | `/api/v1/homebrew/<slug>/files` | downloads & extracts OSC zip on server, lists files |
| GET  | `/api/v1/homebrew/<slug>/file/<relpath>` | serves extracted homebrew file (`Range` supported) |
| GET  | `/api/v1/covers/<ID>.png` | fetches & caches 2D cover PNG from GameTDB |
| GET  | `/api/v1/cheats/<ID>.txt` | fetches & caches Ocarina cheat codes from `codes.rc24.xyz` |

`state`: `not_prepared` → `preparing` → `ready` (or `error`).

## Remote PC Client (Windows / macOS / Linux + Tailscale)

Run the cross-platform Drag & Drop client from any PC (on your LAN or remotely
over **Tailscale**):

```bash
python3 desktop/wii_store_pc.py --server http://<home-server-or-tailscale-ip>:8090
```

Drag & drop `.iso`, `.wbfs`, `.rvz`, or `.nkit.iso` files into the window: it
uploads them to your home server, converts them in the background, and queues
them so your Wii can pull and install them via **Remote Queue**.

## Building the Wii App

```bash
# devkitPro: https://devkitpro.org/wiki/Getting_Started
sudo dkp-pacman -S wii-dev
cd wii && make
WIILOAD=tcp:<Wii-IP> make run    # sends it to the Homebrew Channel
```

To install it: place `boot.dol` + `meta.xml` in `sd:/apps/wii-store/`, along
with `config.ini`. To launch it directly from the Wii System Menu as a normal
channel, see [docs/forwarder.md](docs/forwarder.md).

## TODO

**Implemented**
- [x] `http.c`: GET/POST and chunked download with `Range`
- [x] `ws_json.c` / `catalog.c`: JSON parsing, search (`?q=`), and categories
- [x] `install.c`: clean cancellation (`B` → `INST_CANCELLED`), preparation wait + cancel
- [x] Covers: server caches 2D covers from GameTDB and Wii saves them for USB Loader GX
- [x] GameCube games → `/games/Title [ID]/game.iso` for Nintendont
- [x] `.rvz` / `.nkit.iso` support on the server (via `dolphin-tool` + `wit`)
- [x] Homebrew section: Open Shop Channel proxy (`GET /api/v1/homebrew`)
- [x] Installed Drive Manager on Wii: list/delete Wii/GC games & apps, download covers & cheat codes (`txtcodes`)
- [x] GameCube controller support (`PAD_*`) alongside Wii Remote

**Next**
- [ ] compile with devkitPPC and test on real Wii hardware
- [ ] graphical UI with GRRLIB (cover grid, IR pointer)
- [ ] Classic Controller support
- [ ] mobile web UI on the server to queue installations from a phone
- [ ] NTFS partitions (currently FAT32 only)

## Notes

- Intended for your own personal backups only.
- The server has no authentication: keep it on your LAN / tailnet, never expose it to the public internet.
