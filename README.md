<p align="center">
  <img src="assets/logo.svg" alt="wii-store logo" width="128">
</p>

<h1 align="center">wii-store</h1>

<p align="center">
  <b>On-console game &amp; homebrew store, backup manager, and remote PC uploader for Nintendo Wii.</b><br>
  Manage your USB/SD drive directly on the Wii, or drag &amp; drop backups from any PC over LAN or Tailscale.
</p>

<p align="center">
  <img alt="platform" src="https://img.shields.io/badge/platform-Nintendo%20Wii%20%7C%20Win%20%7C%20macOS%20%7C%20Linux-blue">
  <img alt="formats" src="https://img.shields.io/badge/formats-.iso%20%7C%20.wbfs%20%7C%20.rvz%20%7C%20.nkit.iso-38bdf8">
  <img alt="license" src="https://img.shields.io/badge/license-MIT-green">
</p>

---

## ✨ Features

- **On-Wii Store &amp; Drive Manager** (`wii/`):
  - Browse your home library with **search** and **category filters**
  - Install **Wii** games to `usb:/wbfs/Title [ID]/` (auto-split under 4 GiB for FAT32) and **GameCube** games to `usb:/games/Title [ID]/game.iso` (for Nintendont)
  - Resumable HTTP downloads (`Range: bytes=...`) with clean `B`-button cancellation
  - **Remote Queue**: automatically pulls and installs games pushed from your PC
  - **Open Shop Channel** browser: search, browse by category, and install Wii homebrew apps directly to `sd:/apps/` or `usb:/apps/`
  - **Installed Drive Manager**: inspect installed Wii/GameCube games &amp; homebrew apps, view sizes, download **GameTDB covers** and **Ocarina cheat codes** (`txtcodes/`), or delete items from your drive
  - Supports **Wii Remote** and **GameCube Controller**
- **Home Library &amp; Proxy Server** (`server/library_server.py`):
  - Scans `.iso`, `.wbfs`, `.rvz`, and `.nkit.iso` backups
  - Converts on demand via `wit` (and `dolphin-tool` for `.rvz`) with partition stripping (`--psel data`) and FAT32 4 GiB splitting
  - Proxies &amp; caches **Open Shop Channel** (HTTPS → HTTP over LAN), **GameTDB** 2D covers, and **Ocarina cheat codes** (`codes.rc24.xyz`)
- **Cross-Platform PC Drag &amp; Drop Client** (`desktop/wii_store_pc.py`):
  - Runs on **Windows, macOS, and Linux** with zero external dependencies (Python 3 stdlib only)
  - Connects to your home server over **LAN** or remotely via **Tailscale / VPN**
  - Drag &amp; drop backups to upload, convert, and queue them for your Wii

## 🏗️ Architecture

```
 Anywhere (Win / macOS / Linux)          Home LAN / Tailscale                   Nintendo Wii
┌──────────────────────────────┐        ┌──────────────────────────────┐       ┌──────────────────────────────┐
│ wii_store_pc.py              │ HTTPS/ │ library_server.py            │ HTTP  │ wii-store (boot.dol)         │
│  • Drag & Drop .iso/.wbfs/   │ HTTP   │  • scans & converts backups  │ (LAN) │  • Browse, Search, Categories│
│    .rvz/.nkit.iso            ├───────►│  • wit -> 4 GiB split .wbfs  │◄─────►│  • Remote Queue auto-install │
│  • Search & Queue to Wii     │        │  • OSC + GameTDB + Cheats    │       │  • Open Shop Channel apps    │
└──────────────────────────────┘        │  • Persistent Remote Queue   │       │  • Manage Installed (USB/SD) │
                                        └──────────────────────────────┘       └──────────────────────────────┘
```

Why conversion runs on the home server: converting `.iso` / `.rvz` to FAT32-split `.wbfs` on the Wii's CPU is slow, whereas `wit` and `dolphin-tool` on your home machine finish quickly and the Wii simply streams the ready-to-play files straight to SD/USB.

## 📂 Repository Structure

```
wii-store/
├── assets/
│   └── logo.svg                 project logo
├── desktop/
│   └── wii_store_pc.py          cross-platform PC Drag & Drop client (Win/macOS/Linux)
├── server/
│   └── library_server.py        home library, converter, queue & OSC/GameTDB/cheats proxy
├── docs/
│   └── forwarder.md             guide to creating a Wii System Menu Forwarder Channel
└── wii/
    ├── Makefile                 devkitPPC build rules
    ├── meta.xml                 Homebrew Channel metadata
    ├── config.example.ini       copy to sd:/apps/wii-store/config.ini
    └── source/
        ├── main.c               app flow: drive -> mode -> games/queue/homebrew/installed
        ├── config.c/.h          loads config.ini
        ├── storage.c/.h         SD/USB FAT32 mount, space check, installed drive manager
        ├── install.c/.h         prepares, verifies space, downloads, resumes, fetches covers
        ├── catalog.c/.h         library, search, categories & remote queue client
        ├── homebrew.c/.h        Open Shop Channel client & installer
        ├── http.c/.h            HTTP/1.1 client over libogc sockets (GET/POST/DELETE/Range)
        ├── ws_json.c/.h         self-contained C99 JSON parser
        └── ui.c/.h              console UI, D-pad search keyboard, Wiimote & GC pad
```

## 🚀 Quick Start

### 1. Start the Home Server (Linux / macOS / Windows)

```bash
# Install Wiimms ISO Tools (`wit`), and optionally `dolphin-tool` for .rvz
python3 server/library_server.py --library ~/wii/library --cache ~/wii/cache
```

### 2. Run the PC Drag &amp; Drop Client (LAN or Tailscale)

```bash
python3 desktop/wii_store_pc.py --server http://<home-or-tailscale-ip>:8090
```

Drag &amp; drop any `.iso`, `.wbfs`, `.rvz`, or `.nkit.iso` into the window to upload, convert, and queue it for your Wii.

### 3. Build &amp; Install the Wii App

```bash
# Requires devkitPro: https://devkitpro.org/wiki/Getting_Started
sudo dkp-pacman -S wii-dev
cd wii && make
WIILOAD=tcp:<Wii-IP> make run    # send directly to Homebrew Channel
```

Copy `boot.dol`, `meta.xml`, and your `config.ini` (based on `wii/config.example.ini`) to `sd:/apps/wii-store/`.  
Want **wii-store** directly on your Wii System Menu? See [docs/forwarder.md](docs/forwarder.md).

## 🔌 API (v1)

| Method | Path | Description |
|---|---|---|
| `GET` | `/api/v1/games[?q=&platform=&region=&category=]` | Filtered library &amp; categories |
| `GET` | `/api/v1/categories` | List available game categories |
| `GET` | `/api/v1/games/<ID>` | Game details, parts &amp; preparation state |
| `POST` | `/api/v1/games/<ID>/prepare` | Start background `.wbfs` / `game.iso` preparation |
| `GET` | `/api/v1/files/<ID>/<part>` | Download game part (`Range` supported) |
| `POST` | `/api/v1/rescan` | Rescan the library folder |
| `POST` | `/api/v1/upload?filename=<name>&queue=1` | Upload backup from PC client &amp; optionally queue |
| `GET` | `/api/v1/queue` | List games queued for Wii install |
| `POST` / `DELETE` | `/api/v1/queue/<ID>` | Add or remove a game in the Wii install queue |
| `GET` | `/api/v1/covers/<ID>.png` | Cached 2D cover PNG from GameTDB |
| `GET` | `/api/v1/cheats/<ID>.txt` | Cached Ocarina cheat codes (`codes.rc24.xyz`) |
| `GET` | `/api/v1/homebrew[?q=&category=&refresh=1]` | Open Shop Channel catalog proxy |
| `GET` | `/api/v1/homebrew/<slug>/files` | Download &amp; extract OSC zip on server, list files |
| `GET` | `/api/v1/homebrew/<slug>/file/<relpath>` | Serve extracted homebrew file (`Range` supported) |

## 🗺️ Roadmap

- [x] HTTP/1.1 client (`http.c`) with `Range` resume &amp; clean cancellation
- [x] Self-contained JSON parser (`ws_json.c`)
- [x] Search, categories, `.rvz` &amp; `.nkit.iso` support
- [x] GameCube support (`/games/Title [ID]/game.iso` for Nintendont)
- [x] GameTDB cover cache &amp; Ocarina cheat codes (`txtcodes`)
- [x] Open Shop Channel proxy &amp; installer
- [x] Installed Drive Manager on Wii (list &amp; delete games/apps)
- [x] Cross-platform PC Drag &amp; Drop client + Remote Queue (LAN / Tailscale)
- [x] GameCube controller support alongside Wii Remote
- [ ] Compile &amp; verify on real Wii hardware with `devkitPPC`
- [ ] Graphical UI with GRRLIB (cover grid &amp; IR pointer)
- [ ] Classic Controller support
- [ ] NTFS partition support (currently FAT32 only)

## ⚠️ Notes

- Intended strictly for your own personal backups and legal homebrew.
- The server has no built-in authentication: run it on your LAN or Tailscale tailnet, never exposed directly to the public internet.

## 📄 License

MIT
