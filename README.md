<p align="center"><img src="assets/logo.svg" width="104" alt="Wii Store"></p>

<h1 align="center">Wii Store</h1>
<p align="center">Browse Wii and GameCube games from your Wii, or bring your own collection.</p>

Wii Store runs on the Wii by itself, from the Homebrew Channel or as a channel on the Wii Menu:

- **Home**: *Continue playing* starts your last game in one click; a Friends bar shows who is online, what they play and new messages; **Update available** updates Wii Store from the Wii itself.
- **Games Shop**: browse the Wii and GameCube catalog through a paired computer, install homebrew directly from Open Shop Channel, or open the disc and games on your drive.
- **My games**: a 3D shelf of box covers, with the disc in the drive first. Rate each game and see how often and how long you played it.
- **Mods**: press **+ Mods** on a Wii game's page and choose one. The computer app builds a copy of the game with it, saved on SD or USB; the original is never changed. [How it works](#mods).
- **Open Shop Channel**: every homebrew app, with icons, installed straight to SD or USB.
- **Friends**: friend codes that work anywhere, a profile page, unique nicknames, group and private chat, game invitations and "now playing". Wii-hosted rooms on the same Wi-Fi need no Internet.
- **Channel**: an optional Wii Menu channel with its own banner and animation. With it, leaving a Wii game brings you back to Wii Store.

**Remote Play** (desktop app, *Remote Play* tab): wake your Wii from standby, play its games in Dolphin with the Wii's own saves, and send your progress back to the console when you close Dolphin. It uses the same games folders and Dolphin as *My games*. It needs a home server and a prepared Wii; see [remote-play/](remote-play/README.md), merged from [wii-remote-play](https://github.com/emanuelediluzio/wii-remote-play).

A computer is optional. The desktop app for Windows, macOS and Linux shares the folders where you keep your own games, pairs with the Wii by address and a six-digit code, and plays games in Dolphin.

New to Wii Store? Read the **[Wii guide](docs/wii-guide.md)**.

**What you need today**: Wii games on the drive start in USB Loader GX and GameCube games in Nintendont; Wii Store installs both from Open Shop Channel when needed. Wii Store is a client and does not host any game. Only download and play content you own or have permission to use.

## Downloads

Install [Wii Store v0.8.0](https://github.com/emanuelediluzio/wii-store/releases/tag/v0.8.0) on the Wii; the computer app is optional. Keep the files in `apps/wii-store/` when upgrading: they hold your profile, ratings and covers.

| Platform | Download | Installation |
| --- | --- | --- |
| Wii | [Homebrew ZIP](https://github.com/emanuelediluzio/wii-store/releases/download/v0.8.0/Wii-Store-Homebrew.zip) | Extract the `apps` folder to the root of your SD card or FAT32 USB drive. |
| Wii Menu channel | [WAD](https://github.com/emanuelediluzio/wii-store/releases/download/v0.8.0/Wii-Store-Channel.wad) | Optional, after the Homebrew ZIP. Back up your NAND first, then follow the [channel steps](docs/wii-guide.md#wii-store-as-a-channel). |
| macOS · Apple silicon | [DMG](https://github.com/emanuelediluzio/wii-store/releases/download/v0.8.0/Wii-Store-macOS-arm64.dmg) | Open the disk image and copy Wii Store to Applications. |
| Windows · x64 | [EXE](https://github.com/emanuelediluzio/wii-store/releases/download/v0.8.0/Wii-Store-Windows-x86_64.exe) | Run the executable. |
| Linux · x64 | [TAR.GZ](https://github.com/emanuelediluzio/wii-store/releases/download/v0.8.0/Wii-Store-Linux-x86_64.tar.gz) | Extract the archive and run `./wii-store-pc`. |

[SHA-256 checksums](https://github.com/emanuelediluzio/wii-store/releases/download/v0.8.0/SHA256SUMS.txt) · [Release notes](https://github.com/emanuelediluzio/wii-store/releases/tag/v0.8.0) · [Optional tools for archived games](#desktop-conversion-tools)

These builds lack a publisher certificate. The Mac app is ad hoc signed and has not been notarized.

## From your computer to your Wii

### Desktop apps

| Windows x64 · Receive game backups | Linux x64 · Enable the catalog |
| --- | --- |
| ![Windows with two sample folders and incoming backups enabled](assets/screenshots/windows.png) | ![Linux with the shop enabled and two shared folders](assets/screenshots/linux.png) |
| **macOS · Choose folders** | **macOS · Check indexed games** |
| ![Games folder selected on Mac](assets/screenshots/mac-folders.jpg) | ![Six sample games indexed on Mac](assets/screenshots/mac-library.jpg) |
| **macOS · Browse the catalog** | **macOS · Explore homebrew** |
| ![Wii covers and search filters on Mac](assets/screenshots/mac-shop.jpg) | ![Open Shop Channel apps on Mac](assets/screenshots/mac-homebrew.jpg) |

The desktop screenshots use sample folders and example addresses. Windows, Linux and the newer macOS captures show the application content without window borders. On Linux, an X11 session needs the XKB Common X11 runtime (on Ubuntu, `libxkbcommon-x11-0`).

### On the Wii

![My games on the Wii: a 3D shelf with ratings and play time](assets/screenshots/wii-games.jpg)

| Home | Game page |
| --- | --- |
| ![Home with Continue playing, the six sections and Friends](assets/screenshots/home.jpg) | ![Mario Kart Wii with cover, play time, rating and Play](assets/screenshots/wii-game-page.jpg) |
| **Games Shop** | **Open Shop Channel** |
| ![Covers of the games on the drive](assets/screenshots/wii-games-shop.jpg) | ![Homebrew apps with icons and categories](assets/screenshots/wii-open-shop.jpg) |
| **Install homebrew** | **Choose SD or USB** |
| ![App details with download size and free space](assets/screenshots/wii-open-shop-app.jpg) | ![SD and USB storage selection](assets/screenshots/storage.jpg) |
| **Connect a computer** | **Add a mod to a game** |
| ![Typing the computer address and code on the Wii keyboard](assets/screenshots/wii-connect.jpg) | ![Mods for New Super Mario Bros. Wii, with authors and sizes](assets/screenshots/wii-mods.jpg) |

With a computer connected, the Wii also opens its shared folders:

| Open a shared folder | Browse GameCube covers |
| --- | --- |
| ![GameCube and Wii folders](assets/screenshots/platforms.jpg) | ![GameCube games in the selected folder](assets/screenshots/gamecube.jpg) |
| **Change pages** | **Check details before installing** |
| ![Second page of the Wii library](assets/screenshots/page-two.jpg) | ![Selected game and install button](assets/screenshots/game-details.jpg) |

The console screenshots were captured in Dolphin 2609b with emulated controllers. They use sample games and play times; the shared folder demo uses synthetic 128-byte disc headers, so the file sizes reflect test data. **On a physical Wii, use the computer’s LAN address instead of 127.0.0.1.**

## Get started

1. **Open the desktop app** using the package for your operating system. No Python installation is required.
2. **Extract the Wii ZIP** on your computer. Keep its `apps/wii-store` folder together.
3. **Choose a source.** For the online catalog, turn on **Roms Games Shop** in **Shared folders**. For a local library, click **+ Add folders** and select one or more library folders in Finder, File Explorer or your Linux file manager. Select your computer's LAN address, then choose **Start sharing**. Check the game list and keep the app open. Stop and restart sharing to rescan. The app remembers your selections and starts offline.
4. **Prepare storage.** Copy the Wii package’s `apps` folder to the root of your FAT32 SD card or USB drive. In the desktop app, choose **Save config.ini** and save it alongside `boot.dol` in `sd:/apps/wii-store/` or `usb:/apps/wii-store/`. A configured SD card takes priority. Wii Store mounts a single USB volume. Keep a copy of any existing configuration before replacing it.
5. **Install from the Wii.** Open Wii Store in the Homebrew Channel, select USB or SD, then open **Shared folders**. Use **A** to open a shared folder and **B** to go up one level. Point at a cover or move with the D-pad. Use **+ / −** to change pages. Press **1** to search or **2** to filter by Wii or GameCube within the current folder and its subfolders. **B** clears the filter first. Press **A** to inspect a game and select **Install** to confirm. **B** cancels a download. Select the same game again to resume it.

The computer and Wii must be able to reach each other on the same trusted network. Allow inbound TCP port 8090 on your private network. The configuration contains a private access key. Anyone with the full address can read shared games and saves and upload save versions. Traffic uses plain HTTP. Keep the port off the public internet and regenerate the configuration if your computer's LAN address changes.

## Choose a source on the Wii

| Home screen | Search by full title |
| --- | --- |
| ![Wii Store home with the two consoles in Roms Games Shop](assets/screenshots/shop-home.jpg) | ![Typing Wii Play with the Wii keyboard](assets/screenshots/shop-keyboard.jpg) |
| **Review a game** | **Browse Open Shop Channel** |
| ![Wii Play metadata and free space](assets/screenshots/shop-detail.jpg) | ![Homebrew with app icons and categories](assets/screenshots/shop-homebrew.jpg) |
| **Startup logo** | **Review free space** |
| ![Wii Store loading screen](assets/screenshots/shop-startup.jpg) | ![Checking remaining space on the virtual SD card](assets/screenshots/shop-storage.jpg) |
| **Write the converted WBFS** | **Finish installation** |
| ![WBFS transfer](assets/screenshots/play-transfer.jpg) | ![Install confirmation](assets/screenshots/play-success.jpg) |
| **Switch the shop to GameCube** | **Browse GameCube titles** |
| ![Console filter set to GameCube](assets/screenshots/shop-console.jpg) | ![GameCube catalog with covers](assets/screenshots/shop-gamecube.jpg) |
| **GameCube game details** | **Wii catalog in the same shop** |
| ![GameCube game details](assets/screenshots/shop-gamecube-details.jpg) | ![Wii catalog grid](assets/screenshots/shop-wii.jpg) |

### Roms Games Shop

On your computer, open **Roms Games Shop**, switch between **Wii** and **GameCube** and select **Download folder…**. The first shared folder is the default. Choose a cover to review the game and start a download. Restart sharing to index new files. Selecting a separate download folder does not share it with your Wii.

To browse from the Wii, open **Shared folders** and choose **Turn on** beside **Roms Games Shop** before starting sharing. Choose a drive and open **Games Shop → Roms Games Shop** on the Wii. Pair the computer when prompted. Keep it running to fetch and prepare the game. The Wii writes the result to the selected drive. For direct downloads without a computer, select **Games Shop → Online homebrew games**. You can leave the shared folder list empty. Only download titles you have permission to use.

| Action | Wii Remote |
| --- | --- |
| Switch console | Point at **Show GameCube** or **Show Wii**, or press **2**, change **Console** and press **+**. |
| Search by title | Press **1**. Point or use the D-pad and **A** to type. Use **Space** between words, **B** to delete, **−** to clear and **+** to search. |
| Narrow results | Press **2** to combine initial, genre, year and sort order. Press **+** to apply. |
| Browse | Press **+ / −** to move between pages of ten covers. Press **A** for details. |
| Install | Choose **Prepare download**. Review available space, remaining bytes and the 64 MiB reserve, then confirm. Press **B** to cancel. A partial archive can resume if the source supports it. |

Wii images use WBFS. GameCube images use `games/Title [ID6]/game.iso` for Nintendont. The computer expands GameCube NKit discs to ISO. Keep it running until the transfer finishes. **Manage installed** lists the largest items first. Back up your saves before removing games.

Catalog metadata is matched by title and platform using [VG Sales](https://github.com/saemaqazi/vgsales.csv). Some games lack a matching year, genre or publisher and will be absent from filters that require those fields.

### Homebrew and menu music

Open **Homebrew** on the desktop to save a ZIP, or **Open Shop Channel** on Wii to install an app on the selected drive. The Wii list supports **1** for search and **Left / Right** for categories. Launch ELF-only apps from the Homebrew Channel.

Moving between keys, selecting items and going back have distinct sound effects. Press **2** on the Wii home screen to toggle music for the current session. The [ACE Music V1 Flash](https://huggingface.co/spaces/ACE-Music/ACE-Music-V1-Flash) instrumental uses a 30.242-second loop with a one-second crossfade. It plays from memory without network access.

### Desktop conversion tools

Install [7-Zip](https://www.7-zip.org/) as `7z` and the [NKit CLI](https://github.com/Nanook/NKit/releases) as `nkit` on your computer for archived NKit images. The server checks the WiiStore application data folder’s `tools` directory and the system PATH. On macOS it also checks `/opt/homebrew/bin` and `/usr/local/bin`. Allow disk space for the archive, extracted image and conversion. Partial archives stay in the app’s `downloads` folder. Completed online games remain available in the server session until sharing stops. This integration depends on the third-party site’s page format and direct file availability.

## Play installed games

Choose the drive, **Manage installed**, a title and **Play**. With no configuration or network initialization, the app opens installed titles after drive selection. Homebrew needs a compatible libogc `boot.dol`. Only launch software you trust.

| Play from Wii Store | Homebrew running in Dolphin |
| --- | --- |
| ![Play action](assets/screenshots/play-play.jpg) | ![Wii-Tac-Toe title screen](assets/screenshots/play-started.jpg) |

If USB Loader GX or Nintendont is missing when you press **Play**, Wii Store offers to install it from Open Shop Channel and then starts the game, so you never have to open another app first. For disc games on a console, install [USB Loader GX](https://github.com/wiidev/usbloadergx) separately in `sd:/apps/usbloader_gx/boot.dol` or on the selected USB drive under the same path. Wii Store passes the game ID to GX, which boots the game straight away without showing its menu. GameCube games skip GX and boot directly in Nintendont. Configure GX and any required console components first, including Nintendont for GameCube. The standard folders remain accessible through GX itself.

**Manage installed → Controller, online & GX** shows the GX private server setting for a game or the global default. **Choose online server** switches that game to Wiimmfi, AltWFC, the DNS set on the console (no SSL) or off; **Same as USB Loader GX** goes back to the global preference. USB Loader GX applies the choice when the game starts, so the console's network settings stay untouched. **Choose controller** picks a Wii Remote or a [PS4 pad](docs/wii-guide.md#ps4-pads-experimental). **Open USB Loader GX** opens the loader for other settings. Multiplayer has not been tested on hardware. Compatibility depends on the game, GX configuration and service availability. Wii Store relies on GX for online play.

**Tested in Dolphin 2609b on macOS.** The full-title search for `WII PLAY` returned Wii Play and Wii Play: Motion. An 8 MiB synthetic GameCube image transferred from a shared folder to the virtual FAT32 SD as `games/GC Transfer Test [GZZE99]/game.iso` and matched the source byte for byte. This checks file handling only. Wii-Tac-Toe launched through Play. The Wii Play download resumed from a partial archive and NKit 3.2.4 converted it to a 96 MiB WBFS. The copy on the virtual FAT32 SD matched the computer’s SHA-256 digest and booted when opened directly in Dolphin. GX r1283 failed during initialization even when opened separately, so Wii Store skips GX in Dolphin. Physical USB storage and console quick boot remain unverified.

### Mods

![Mods for a game in the desktop app](assets/screenshots/desktop-mods.jpg)

Every Wii game has a **Mods** button, on the Wii and in the desktop app. Choose a mod, change its options if you like, and add it. The result is a second game in *My games*, started like any other: it works from an SD card or from a USB drive alone.

- **From the Wii**: connect the computer first. If the game is only on the Wii, Wii Store offers to send it to the computer once (turn on *Allow game backups from Wii* there); large games take a long time over Wi-Fi.
- **From the computer**: plug in the Wii's drive, or choose where to save with **Change…**. No sharing needed.
- **Your own mods**: **Add a ZIP…** takes any mod made for Riivolution, with its `riivolution` folder.

Each mod needs room for a full second copy of the game. Mods marked by their authors with separate saves keep them apart from the original's. A few mods change the game while it runs in ways a copy cannot hold; Wii Store says so instead of building a broken game. Some discs of other regions may not match a mod.

The list comes from the open [RiftWii mod index](https://github.com/riftwii/mods); every mod belongs to its author, whose page is linked beside it, and is downloaded from where they published it. Discs are read and written with [disc-riider](https://github.com/lepelog/disc-riider) (MIT).

### Discs in the drive

**My games** on the Wii also lists the disc in the drive, with a disc icon and its game ID. A GameCube disc starts in Nintendont (`apps/nintendont/boot.dol` on SD or USB) without visiting another menu. A Wii disc offers **Play disc (Wii Menu)**, which returns to the System Menu so the Disc Channel boots it, and **Online & USB Loader GX**, which opens GX for its disc launcher and Wiimmfi patching. Installed GameCube games also boot directly in Nintendont with memory card emulation and the USB flag set when the game lives on USB. Disc detection and the Nintendont hand-off are untested on hardware: Dolphin cannot run Nintendont, so Wii Store shows a notice there instead.

| GameCube disc in My games | Wii disc options |
| --- | --- |
| ![GameCube disc listed first in My games](assets/screenshots/wii-disc-gamecube.jpg) | ![Wii disc launch options](assets/screenshots/wii-disc-menu.jpg) |


Tested in Dolphin 2609b with a synthetic GameCube image and a Wii image set as the inserted disc: both were detected with their game IDs, and with no disc the list shows only installed items. 

## Play on your computer

**My games** on the desktop indexes the shared folders and shows the same 3D covers. Choose **Choose Dolphin…** once, then **Play in Dolphin** on any title, or **Open game…** for a file outside the library. The **Music** row plays the Wii Store loop, any MP3 or WAV you pick, or nothing.

![Desktop library with Play in Dolphin buttons](assets/screenshots/desktop-my-games.jpg)

### With your Wii's saves (Remote Play)

Open a game in **My games** and choose **Play with Wii saves**, or pick it in the **Remote Play** tab. Wii Store wakes the Wii from standby, gets its latest saves, starts Dolphin, and sends your progress back when you close it. The first time, Remote Play only asks for the address of your home server: games folders and Dolphin are the ones you already chose. Play time, ratings and "now playing" count as usual.

| Choose how to play | Remote Play library |
| --- | --- |
| ![Game page with Play in Dolphin and Play with Wii saves](assets/screenshots/desktop-game.jpg) | ![Remote Play tab connected to the home server](assets/screenshots/desktop-remote-play.jpg) |
| **Waking the Wii and getting the saves** | |
| ![Remote Play steps, from waking the Wii to sending the saves home](assets/screenshots/desktop-remote-session.jpg) | |

**Play in Dolphin** keeps using your usual Dolphin saves. Remote Play has its own Dolphin data folder, so the two never mix. The [Remote Play guide](remote-play/README.md) explains how to prepare the home server and the Wii.

## Friends and chat

**Friends everywhere** works across desktop and Wii. Choose it on both devices, create separate profiles with different nicknames, then exchange the 12-digit code. Use **Add friend** on desktop or **−** on Wii. Open a friend before sending an invitation to keep it out of the group. The service stores your profile, messages and game activity. Wii connections use plain HTTP. Keep sensitive information out of chat.

An invitation shares text, such as a game name and its in-game friend code. To play together, both players need compatible copies and the same online service configured in their respective games. The Wii's USB Loader GX setting does not configure Dolphin. Wii Store does not join a match automatically.

**Local room**

The computer that shares the library also hosts a small Friends room. Everyone talks to that computer directly over your network or Tailscale; no outside chat server is involved. There is a shared **Room** and a **private chat** with each friend, visible only to the two of you. On the desktop open **Friends**, choose a nickname (unique in the room), a short bio and one of six pixel avatars or a photo, then **Copy room invitation** and send it to friends; the invitation only opens the room and never grants access to the library. On the paired Wii choose **Friends → Room on my computer**. **1** switches between the Room and the friends list, **A** on a friend opens your private chat, **A** in a chat writes with the Wii keyboard, **+** sends a game invitation such as `MARIO KART 1234-5678-9000` (or toggles a favorite in the list), **2** edits your nickname, bio and picture. Members, online state, favorites and the last 40 messages are shared between Wii and desktop. Voice messages are not supported. To share a friend code during a game, press HOME, return to Wii Store, post the code and go back to the game.

| Desktop | Wii (Dolphin) |
| --- | --- |
| ![Room chat on the Mac with a game invitation](assets/screenshots/desktop-friends.jpg) | ![Room chat on the Wii](assets/screenshots/wii-chat.jpg) |
| ![Private chat on the Mac](assets/screenshots/desktop-dm.jpg) | ![Private chat on the Wii](assets/screenshots/wii-dm.jpg) |
| ![Profile with pixel avatars on the Mac](assets/screenshots/desktop-profile.jpg) | ![Friends list on the Wii](assets/screenshots/wii-friends.jpg) |
| | ![Choosing a picture on the Wii](assets/screenshots/wii-avatar.jpg) |

Tested in Dolphin 2609b with the Mac app hosting the room and three simulated friends: the Wii joined with a nickname typed on the Wii keyboard, read the Room and an invitation, opened a private chat, received a private message and answered it, and changed its picture; the desktop showed the same Room, private threads, unread counts and avatars. A third member never received the private messages.

## Use your computer from another network

The Wii talks to the computer over plain HTTP on port 8090, so never forward that port to the internet. The simplest safe option is [Tailscale](https://tailscale.com/):

1. Install Tailscale on the computer with your games and sign in.
2. On the Wii's network, keep a device running Tailscale as a [subnet router](https://tailscale.com/kb/1019/subnets) (a Raspberry Pi, an old PC or a NAS), and approve the route in the Tailscale admin console. The Wii cannot run Tailscale itself.
3. Enable the route on the computer with the games, then replace the LAN address in `apps/wii-store/config.ini` on the Wii with that computer's Tailscale address and keep the key, for example `server = http://100.101.102.103:8090/<your key>`.
4. Friends on other networks join the room the same way, by pasting your Tailscale invitation in the desktop app.

If both are on the same home network, nothing of this is needed: the LAN address works directly.

## 3D covers

Pause on a game to see its 3D box art beside the list or open the game details. The desktop app requests that game ID from [GameTDB](https://www.gametdb.com/) over HTTPS and caches the PNG. The Wii can still browse and install local games when artwork is unavailable.

Installation also saves the 3D PNG to `apps/usbloader_gx/images/ID6.png` on the selected drive. To replace an old cover, open **Manage installed**, select the game and choose **Update cover**. Keep the game shared on your computer. A failed lookup leaves the existing cover in place.

## Which files can I share?

| Source | Computer requirements | Destination on the selected drive |
| --- | --- | --- |
| Wii WBFS, including matching `.wbf1` and later parts | Desktop app only | `wbfs/Title [ID6]/ID6.wbfs` and split parts |
| GameCube ISO | Desktop app only | `games/Title [ID6]/game.iso` |
| Wii ISO | [Wiimms ISO Tools](https://wit.wiimm.de/) (`wit`) | WBFS |
| RVZ | [Dolphin](https://dolphin-emu.org/) (`dolphin-tool`), plus `wit` for Wii games | WBFS or GameCube ISO |

Install optional converters on the computer's PATH and restart the app. Conversions run on demand and need temporary disk space for the output and, for Wii RVZ, an intermediate ISO. Large WBFS files stream in FAT32-sized parts. The original image stays on the computer. Launch installed games with a compatible loader such as USB Loader GX or Nintendont.

Only selected folders and their subfolders are indexed. Directory names are visible even when empty. Individual files selected by an earlier release are ignored. The Wii receives folder numbers and names, never absolute computer paths. The app reads disc headers, skips unsupported images and lists one entry per six-character game ID. Keep split parts together with the same base name. Loose NKit images in shared folders, multi-disc selection and shared GameCube memory cards are outside the current desktop workflow.

## Back up a save, remove a game and play again

The desktop server identifies saves by game ID, even when the game is no longer shared. On the console, open **Manage installed → select a game → Games & save backups**.

### Copy a game to your computer

1. Before starting sharing, enable **Allow game backups from Wii and share the From Wii folder** on the computer. Only enable this on a trusted network. Anyone with the private link can read shared files and submit uploads.
2. Select **Copy game to computer** on Wii. The desktop checks available space, validates the disc header and verifies the transfer length and CRC32 before adding the game to **From Wii**. Existing backups are never overwritten.
3. **Keep local copy** is selected by default. Check the computer copy before removing the local installation. Removal deletes the game folder, so keep unrelated files outside it. You can reinstall through the shared library.

![Verified 18 MiB synthetic WBFS transfer in Dolphin](assets/screenshots/verified-backup.jpg)

### Save files

- **Wii games** — In Wii Data Management, copy a supported save from the console to SD first. Wii Store transfers [the exported file](https://wiibrew.org/wiki/SD:/private/wii/title) at `sd:/private/wii/title/ID4/data.bin`. It never writes directly to internal NAND. Copy-protected saves that cannot be exported are unsupported.
- **GameCube games** — Enable per-game memory card emulation in Nintendont. Wii Store uses `saves/ID4.raw` on the selected game drive. Physical cards and shared `ninmem.raw` cards are unsupported.

1. Open **Manage installed**, select the game and choose **Games & save backups → Back up save**. Wait for confirmation on the Wii and check the backup folder shown on the computer. Each upload creates a separate version, up to 64 MiB per file.
2. To free space, select the game again, choose **Delete from drive** and confirm **Delete entire folder**. This removes the entire selected installation folder. The standard save locations and desktop copies remain intact.
3. Reinstall the game from **Game library**. If the local save is still current, continue playing. To recover the latest computer backup, open **Manage installed**, select the game, choose **Games & save backups → Restore save** and confirm with **A**.
4. For Wii saves, finish by importing the SD copy through Wii Data Management. For GameCube saves, Nintendont reads the restored virtual card directly.

Restore downloads to a temporary file first. An existing local file is retained with a `.previous` suffix. Move that copy somewhere safe before another restore. The app checks transfer lengths but cannot validate the contents of a save. Keep an independent backup of important progress.

## Build from source

Use a current stable Rust toolchain for the desktop app and devkitPro's devkitPPC, libogc and libfat for the Wii.

```sh
cd desktop-rs
cargo test --locked --release
cargo build --locked --release --bin wii-store-pc
cd ../wii
make
```

The desktop binary is in `desktop-rs/target/release/`. Pair `wii/boot.dol` with `wii/meta.xml` and the generated configuration. See the [desktop workflow](.github/workflows/desktop.yml) for packaging and the [channel guide](channel/README.md) for the Wii Menu channel.

## Legacy server

The original Python server profile remains available for the remote queue and cheat codes. The native desktop app supports shared folders, online catalogs, homebrew, covers and save backups.

```sh
python3 server/library_server.py --library ~/wii/library --cache ~/wii/cache
python3 desktop/wii_store_pc.py --server http://192.168.1.10:8090
```

Replace the example address with the server's IP. Use `server = http://192.168.1.10:8090` in the Wii configuration for this profile. Run only one server on that address and port. The earlier Rust uploader is available in `desktop-rs` with `cargo run --bin remote`.

The Wii UI uses a prebuilt [Nunito font atlas](wii/assets/Nunito-OFL.txt). To regenerate it, run `python3 tools/font.py /path/to/Nunito.ttf` from `wii/` with freetype-py and the variable font installed.

Use your own backups. This repository includes no games or saves. [MIT license](LICENSE).

## Legal

Wii Store is an unofficial project and is not affiliated with or endorsed by Nintendo. Wii, GameCube and related names are trademarks of their owners. The app does not host, sell or distribute games; third-party catalogs are reached directly by your devices and remain the responsibility of their operators. Indexing or linking does not make a download lawful: only download and play games you own or are otherwise allowed to use, and follow the law of your country.

