<p align="center"><img src="docs/img/logo.svg" width="128" alt="Wii Remote Play logo"></p>
<h1 align="center">Wii Remote Play</h1>

<p align="center">
  <b>Press "Play on my Wii" anywhere and continue your game with your real Wii's progress.</b><br>
  Wakes a modded Wii from standby, syncs its saves with Dolphin, and sends your progress back home.
</p>

<p align="center">
  <img alt="status" src="https://img.shields.io/badge/status-works%20on%20a%20real%20Wii-brightgreen">
  <img alt="console" src="https://img.shields.io/badge/console-Nintendo%20Wii-lightgrey">
  <img alt="app" src="https://img.shields.io/badge/app-Windows%20%7C%20macOS%20%7C%20Linux-1d7fe0">
  <img alt="license" src="https://img.shields.io/badge/license-MIT-blue">
</p>

<p align="center"><img src="docs/img/app.png" width="760" alt="The app: a library of games with a Play button, and buttons to turn on and sync the Wii"></p>

<table align="center"><tr>
<td align="center"><img src="docs/img/play.png" width="420" alt="The session screen, waiting for the Wii to wake up"><br><sub>Press Play: it wakes the Wii and gets your saves</sub></td>
<td align="center"><img src="docs/img/setup.png" width="420" alt="The setup screen: home server, games folder and Dolphin"><br><sub>First start: three things to choose</sub></td>
</tr></table>

<p align="center"><sub>Screenshots with made-up games. With your own, the app can show the covers from GameTDB.</sub></p>

---

> ✅ **Works on a real Wii (23 December 2026):** woken from standby over the network, it synced its saves and went back to standby with nobody touching it.
>
> 🟡 **Leave the Wii in standby, with the yellow light.** See [the light tells you if it will work](#-the-light-tells-you-if-it-will-work).
>
> ⚠️ Tested on **one** console. It modifies system files in the NAND: **always make a full NAND backup before touching anything**, and have Priiloader installed.

> 🎮 **You play in Dolphin on your computer, with your Wii's saves.** The picture is not streamed from the console. Games come from your own backups: this project does not include or download any.

## 🖥️ The app

One window for everything, in English or Italian ([app/](app/), written in Rust):

- **Play** (Wii in standby, yellow light): wakes the Wii, fetches its saves, opens Dolphin on the game and, when you close it, sends your progress back to the Wii.
- **Your whole collection**: games that are only on the Wii's USB drive show up dimmed. Games run on the computer, so copy the ones you want to play into your games folder.
- **Turn on the Wii** / **Sync the Wii**: wakes the console from anywhere, and leaves it on or puts it back to sleep.
- **Saves changed in two places?** It asks which one to keep; the other stays on the server.

**Download it** from the [latest release](https://github.com/emanuelediluzio/wii-remote-play/releases/latest), then install [Dolphin](https://dolphin-emu.org):

| System | File | First start |
|---|---|---|
| Windows | `wii-remote-play-windows-x86_64.zip` | Unzip and open the program. If SmartScreen stops it: *More info → Run anyway* |
| macOS (Intel and Apple) | `wii-remote-play-macos-universal.zip` | Unzip and open the app. If macOS stops it: *System Settings → Privacy & Security → Open Anyway* |
| Linux (x86-64) | `wii-remote-play-linux-x86_64.tar.gz` | Unpack and run `wii-remote-play` |

Those warnings appear because the app is not signed. If you prefer to build it yourself: `cd app && cargo run --release` with [Rust](https://rustup.rs).

At the first start it asks for the address of your home server, your games folder and Dolphin. Then use *Set up the controllers in Dolphin*, since the app keeps its own Dolphin settings.

It needs the home server and a Wii prepared as in [Setup](#-setup-step-by-step). To play away from home, put the computers on the same [Tailscale](https://tailscale.com) network and use the server's Tailscale address. **Never expose the server to the internet:** it has no password.

## 🟡 The light tells you if it will work

Before you press **Play**, **Turn on the Wii** or **Sync the Wii**, the console must be in standby:

| Light on the Wii | State | Will the order work? |
|---|---|---|
| 🟡 Yellow | Standby, connected | ✅ **Yes**, within about 12 minutes |
| 🟢 Green | On | ❌ No: the order is not carried out while it is on |
| 🔴 Red | Off, not connected | ❌ No: it cannot receive orders |

- **Green?** Press Power once on the console or the remote, and check that the light turns yellow.
- **Red?** Turn it on, go to *Wii Settings → WiiConnect24*, set WiiConnect24 **and** *Standby Connection* to **On**, then press Power once. Do not hold the button: that turns it off completely.

## 🕹️ How Remote Play works

1. **Wake** — the launcher asks the home server to wake the Wii from WiiConnect24 standby (see below).
2. **Fetch** — the Wii runs the sync homebrew and uploads the saves that changed.
3. **Play** — the launcher copies them into Dolphin and opens your game (from your own library on the computer).
4. **Send home** — when you close Dolphin, the new saves go to the server and the Wii is woken again to write them back, then returns to standby.

All behind a loading screen. Saves are versioned on the server; if a save changed on both sides, both copies are kept and you choose. Design, API and TODO: [docs/remote-play.md](docs/remote-play.md).

```bash
# home computer (Linux): starts both servers, now and at every boot
sh server/install-services.sh <your Wii's 16-digit friend code>
```

Without the app, `launcher/remote_play.py` does the same from Python.

## 💡 Waking the Wii

The PS5 has Remote Play: leave it in rest mode, wake it from your phone, play. The Wii doesn't. However:

- In **WiiConnect24 standby** (yellow LED), the main CPU (Broadway) is off, but the secondary processor **Starlet** stays powered on and runs **IOS** with the **KD** daemon, which periodically polls a mail server and a list of downloads.
- With **RiiConnect24**, the Wii can still stay online in standby today.
- Wii reverse engineering documents a feature that **Nintendo never used**: **WC24 title booting**. If the Wii, while in standby, downloads a special WC24 mail with a `NANDBOOTINFO` attachment, KD calls `STM_Wakeup` and **the console powers on and boots the specified title**.

So: **if we add our own entry to the Wii's download list, we can wake it up by serving it an email.** The normal mailbox does not work for this: see [what we learned](#-what-we-learned-on-real-hardware).

```
 ┌──────────┐   "wake up"    ┌──────────────────────┐   GET /bootmail (poll)  ┌───────────────┐
 │  Phone   │ ─────────────► │ Our WC24 Server      │ ◄────────────────────── │ Wii in standby│
 │   / PC   │   (Tailscale)  │ (home Linux box)     │ ──── boot mail ───────► │ (yellow LED)  │
 └──────────┘                └──────────────────────┘                         └───────┬───────┘
                                                                                      │ STM_Wakeup
                                                                                      ▼
                                                                        powers on; Priiloader runs
                                                                        wii-bootpick → sync channel
```

## 🗺️ Roadmap

| # | Phase | Status |
|---|-------|--------|
| 1 | Technical documentation gathering ([docs/research.md](docs/research.md)) | ✅ |
| 2 | Tool to read/edit `nwc24msg.cfg` (`wakeup` flag, URLs, checksum) ([tools/nwc24msg.py](tools/nwc24msg.py)) | ✅ |
| 3 | Extraction from a real NAND dump and checksum verification ([tools/nand_extract.py](tools/nand_extract.py)) | ✅ |
| 4 | Minimal WC24 server on home Linux machine ([server/](server/)) | ✅ on a real Wii |
| 5 | Boot mail builder + `NANDBOOTINFO` attachment ([tools/nandbootinfo.py](tools/nandbootinfo.py)) | ✅ on a real Wii |
| 6 | **Hardware test: does the Wii wake up?** | ✅ **yes**, 2.5 to 8 minutes after the order |
| 7 | `check.cgi` + HMAC accepted by Dolphin's WiiConnect24 emulation ([research §10](docs/research.md)) | ✅ |
| 8 | Save sync server with versions and conflicts ([sync/](sync/)) | ✅ |
| 9 | Desktop app for Windows, macOS and Linux ([app/](app/)) | ✅ |
| 10 | Wii sync homebrew ([wii-sync/](wii-sync/)) | ✅ on a real Wii, both directions |
| 10b | Unattended round: wake → sync → standby ([wii-bootpick/](wii-bootpick/)) | ✅ on a real Wii |
| 11 | Remote access outside the LAN via **Tailscale** (home Linux as subnet router) | ⏳ |
| 12 | iPhone client | 💭 |

## 🧱 Setup (step by step)

You need a modded Wii with the Homebrew Channel, **Priiloader** and a fresh NAND backup, plus an always-on computer on the same network. CI builds every program (artifact `wii-sync`); send them to the Homebrew Channel with `tools/wiiload.py`.

1. On the Wii: Settings → WiiConnect24 **on**, standby connection **on** (yellow LED when off).
2. Start the two servers on the home computer: `sh server/install-services.sh <friend code>`. Give that computer a fixed address in your router.
3. Build the hidden sync channel from your own dump (`tools/make_channel.py`) and install the WAD.
4. Run **wii-waketask** and press A: it adds one entry to `/shared2/wc24/nwc24dl.bin` that polls `/bootmail`. It saves a copy first; button 1 removes the entry.
5. Copy **wii-bootpick** to `apps/` on the USB drive (**wii-fetch** does it over the network). In Priiloader: *Load/Install File*, try it with **1**, install it with **A**, then *Settings → Autoboot: Installed File*.
6. Turn the Wii off with one press of Power, **check that the light is yellow**, and `POST /api/v1/wake` to the sync server.

The computer's address (`192.168.1.15`) is a constant in `wii-waketask` and `wii-fetch`: change it for your network.

**To undo:** hold RESET at power-on → Priiloader → Settings → *Autoboot: System Menu*; then run wii-waketask and press 1.

## 🔬 What we learned on real hardware

- **The normal mailbox cannot wake the Wii.** Mail served through `check.cgi`/`receive.cgi` was downloaded and then discarded every time, whatever its format. The download list (a type 2, "message board" entry) works.
- **The boot mail does wake it.** KD writes `NANDBOOTINFO` exactly as sent and powers the console on.
- **The Wii Menu ignored the boot order** on this console (its menu is started by Priiloader; we do not know if that is the reason), with `apptype` 0x80 and 0x81. `wii-bootpick` solves it: Priiloader starts it at every power-on, it opens the sync channel if the order is ours, otherwise the Wii Menu.
- **An order that arrives while the Wii is on is not carried out:** it stays in the mailbox.
- **No 24-hour limit seen:** WiiBrew describes a timer in `misc.bin` that blocks a second wake for a day. Four wakes in one day worked and the timer always read zero.

### Known limitations

- ⏱️ **Not instant**: the Wii does not listen, it polls. The entry asks for every 2 minutes; we saw gaps of up to about 12.
- 💿 **NAND-installed titles only**, not discs.
- 🔁 `wii-bootpick` runs at **every** power-on, adding a moment of black screen.

## 📂 Structure

```
wii-remote-play/
├── README.md
├── docs/
│   ├── remote-play.md   # Remote Play design, sync protocol, TODO
│   └── research.md      # technical notes from reverse engineering (WiiBrew, RiiConnect24)
├── tools/
│   ├── nand_extract.py  # extracts files from a BootMii NAND dump (read-only)
│   ├── nandbootinfo.py  # creates/reads NANDBOOTINFO (the title to boot)
│   └── nwc24msg.py      # reads/edits nwc24msg.cfg and recalculates the checksum
├── server/
│   └── wii_wake_server.py  # WC24 server: /arm, /bootmail, check/receive/delete.cgi
│   └── install-services.sh # starts both servers at every boot
├── sync/
│   ├── sync_server.py   # versioned save store + /wake
│   ├── store.py         # versions, per-device bases, conflicts
│   └── client.py        # syncs a NAND-layout folder (Dolphin's Wii/ folder)
├── app/                 # the desktop app (Rust)
├── launcher/
│   └── remote_play.py   # the same session from Python
├── wii-sync/            # homebrew: reads/writes saves on the NAND and memory cards
├── wii-waketask/        # adds/removes our entry in the WC24 download list
├── wii-bootpick/        # Priiloader autoboot file: sync channel or Wii Menu
├── wii-fetch/           # copies wii-bootpick to the USB drive over the network
└── wii-*/               # diagnostics: maildump, wakegate, wakecfg, launch
```

## 🔧 Tool Usage (Experimental)

First, extract `nwc24msg.cfg` from your Wii, for example from a BootMii NAND dump:

```bash
# Extract the file from the dump (read-only, requires: pip install cryptography)
python3 tools/nand_extract.py nand.bin keys.bin get /shared2/wc24/nwc24msg.cfg nwc24msg.cfg

# Show contents and verify checksum
python3 tools/nwc24msg.py info nwc24msg.cfg

# Enable the wakeup flag (creates a .bak backup and recalculates the checksum)
python3 tools/nwc24msg.py set-wakeup nwc24msg.cfg 1
```

> The tool will refuse to modify anything if the original file's checksum doesn't match: that indicates the format isn't as expected.

## 📚 Sources

- [WiiBrew – WiiConnect24 (WC24 title booting)](https://wiibrew.org/wiki/WiiConnect24)
- [WiiBrew – /shared2/wc24/nwc24msg.cfg](https://wiibrew.org/wiki//shared2/wc24/nwc24msg.cfg)
- [WiiBrew – /dev/net/kd](https://wiibrew.org/wiki//dev/net/kd) · [/dev/net/kd/request](https://wiibrew.org/wiki//dev/net/kd/request)
- [WiiBrew – /dev/stm/immediate](https://wiibrew.org/wiki//dev/stm/immediate)
- [WiiBrew – WiiConnect24/Mail](https://wiibrew.org/wiki/WiiConnect24/Mail)
- [RiiConnect24 on GitHub](https://github.com/RiiConnect24) (Mail-Go, Kaitai-Files, Flowcharts)

## ⚖️ Disclaimer

Hobbyist project, not affiliated with Nintendo or RiiConnect24. Use only on your own console. Modifying NAND files can brick your Wii: always back up first.

## 📄 License

MIT
