<p align="center"><img src="assets/logo.svg" width="104" alt="Wii Store"></p>

<h1 align="center">Wii Store</h1>
<p align="center">Keep your collection on your computer. Choose what to install from your Wii.</p>

Wii Store connects a homebrew Wii to a Rust desktop app on Windows, macOS or Linux. Choose the folders your Wii can browse in the native desktop folder picker. Open those folders and select games on your console. The computer prepares the files and the Wii writes them directly to a FAT32 USB drive or SD card. You can also send supported saves back to the computer before making room for another game.

## Download Wii Store

Get the [Wii Homebrew package](https://github.com/emanuelediluzio/wii-store/releases/download/v0.1.0/Wii-Store-Homebrew.zip) and the desktop app for your computer.

| [macOS · Apple silicon](https://github.com/emanuelediluzio/wii-store/releases/download/v0.1.0/Wii-Store-macOS-arm64.dmg) | [Windows · x64](https://github.com/emanuelediluzio/wii-store/releases/download/v0.1.0/Wii-Store-Windows-x86_64.exe) | [Linux · x64](https://github.com/emanuelediluzio/wii-store/releases/download/v0.1.0/Wii-Store-Linux-x86_64.tar.gz) |
| --- | --- | --- |
| Open the DMG and copy Wii Store to Applications. | Run the EXE. | Extract the archive and run `./wii-store-pc`. |

[Release notes and checksums](https://github.com/emanuelediluzio/wii-store/releases/tag/v0.1.0) · These builds lack a publisher certificate. The Mac app is ad hoc signed and has not been notarized.

## From your computer to your Wii

| Choose folders on macOS | Check the indexed games |
| --- | --- |
| ![Wii Store on macOS with the Games folder selected](assets/screenshots/mac-folders.jpg) | ![Library section of the desktop window showing six sample entries](assets/screenshots/mac-library.jpg) |

<details>
<summary>Inside the macOS disk image</summary>

![The mounted DMG with Wii Store and the Applications shortcut](assets/screenshots/mac-installer.jpg)

</details>

| Open a platform folder | Browse its subfolders |
| --- | --- |
| ![Games folder with Wii highlighted below GameCube](assets/screenshots/platforms.jpg) | ![Adventure and Racing inside the Wii folder](assets/screenshots/wii-folders.jpg) |
| **Preview a Wii game** | **Preview a GameCube game** |
| ![The Adventure folder showing Super Mario Galaxy with 3D cover art](assets/screenshots/wii-games.jpg) | ![Mario Kart Double Dash selected in the GameCube list](assets/screenshots/gamecube.jpg) |

<details>
<summary>Game details before installation</summary>

![The Wind Waker details with the install and back controls](assets/screenshots/game-details.jpg)

</details>

These captures show the installed macOS app and the release `boot.dol` running in Dolphin 2609b. The test library used synthetic disc headers, so the detail screen shows 0.00 GiB. The desktop and emulator ran on the same Mac. **On a physical Wii, use the computer’s LAN address instead of 127.0.0.1.**

## Get started

1. **Open the desktop app** using the package for your operating system. No Python installation is required.
2. **Extract the Wii ZIP** on your computer. Keep its `apps/wii-store` folder together.
3. **Choose what to share.** Click **Choose folders…** and select one or more library folders in Finder, File Explorer or your Linux file manager. Select your computer's LAN address, then choose **Start sharing**. Check the game list and keep the app open. Stop and restart sharing to rescan. The app remembers your selections and starts offline.
4. **Prepare the SD card.** Copy the Wii package's `apps` folder to the card root. In the desktop app, choose **Save config.ini** and save it alongside `boot.dol` in `sd:/apps/wii-store/`. Keep a copy of any existing configuration before replacing it.
5. **Install from the Wii.** Open Wii Store in the Homebrew Channel, select USB or SD, then open **Games Library**. Use **A** to open a shared folder and **B** to go up one level. Press **1** to search or **Left/Right** to filter by Wii or GameCube within the current folder and its subfolders. **B** clears the filter first. Press **A** to inspect a game and **A** again to install. **B** cancels a download. Select the same game again to resume it.

The computer and Wii must be able to reach each other on the same trusted network. Allow inbound TCP port 8090 on your private network. The configuration contains a private access key. Anyone with the full address can read shared games and saves and upload save versions. Traffic uses plain HTTP. Keep the port off the public internet and regenerate the configuration if your computer's LAN address changes.

## 3D covers

Pause on a game to see its 3D box art beside the list or open the game details. The desktop app requests that game ID from [GameTDB](https://www.gametdb.com/) over HTTPS and caches the PNG. The Wii can still browse and install local games when artwork is unavailable.

Installation also saves the 3D PNG to `apps/usbloader_gx/images/ID6.png` on the selected drive. To replace an old cover, open **Manage Installed**, select the game and press **1**. Keep the game shared on your computer. A failed lookup leaves the existing cover in place.

## Which files can I share?

| Source | Computer requirements | Destination on the selected drive |
| --- | --- | --- |
| Wii WBFS, including matching `.wbf1` and later parts | Desktop app only | `wbfs/Title [ID6]/ID6.wbfs` and split parts |
| GameCube ISO | Desktop app only | `games/Title [ID6]/game.iso` |
| Wii ISO | [Wiimms ISO Tools](https://wit.wiimm.de/) (`wit`) | WBFS |
| RVZ | [Dolphin](https://dolphin-emu.org/) (`dolphin-tool`), plus `wit` for Wii games | WBFS or GameCube ISO |

Install optional converters on the computer's PATH and restart the app. Conversions run on demand and need temporary disk space for the output and, for Wii RVZ, an intermediate ISO. Large WBFS files stream in FAT32-sized parts. The original image stays on the computer. Launch installed games with a compatible loader such as USB Loader GX or Nintendont.

Only selected folders and their subfolders are indexed. Directory names are visible even when empty. Individual files selected by an earlier release are ignored. The Wii receives folder numbers and names, never absolute computer paths. The app reads disc headers, skips unsupported images and lists one entry per six-character game ID. Keep split parts together with the same base name. NKit images, multi-disc selection and shared GameCube memory cards are outside the current desktop workflow.

## Back up a save, remove a game and play again

Keep the original game shared on the computer. The Wii uses its game ID to find the corresponding backups.

- **Wii games** — In Wii Data Management, copy a supported save from the console to SD first. Wii Store transfers [the exported file](https://wiibrew.org/wiki/SD:/private/wii/title) at `sd:/private/wii/title/ID4/data.bin`. It never writes directly to internal NAND. Copy-protected saves that cannot be exported are unsupported.
- **GameCube games** — Enable per-game memory card emulation in Nintendont. Wii Store uses `saves/ID4.raw` on the selected game drive. Physical cards and shared `ninmem.raw` cards are unsupported.

1. Open **Manage Installed**, select the game and press **Left**. Wait for confirmation on the Wii and check the backup folder shown on the computer. Each upload creates a separate version, up to 64 MiB per file.
2. To free space, select the game again, press **Minus** and confirm with **A**. This removes the entire selected installation folder. The standard save locations and desktop copies remain intact.
3. Reinstall the game from **Games Library**. If the local save is still current, continue playing. To recover the latest computer backup, open **Manage Installed**, select the game, press **Right** and confirm with **A**.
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

The desktop binary is in `desktop-rs/target/release/`. Pair `wii/boot.dol` with `wii/meta.xml` and the generated configuration. See the [desktop workflow](.github/workflows/desktop.yml) for packaging and the [forwarder guide](docs/forwarder.md) for a Wii Menu shortcut.

## Legacy server

The original Python setup remains available for the remote queue, Open Shop Channel, covers and cheat codes. These features use a separate server profile. The native desktop profile provides game sharing and save backups.

```sh
python3 server/library_server.py --library ~/wii/library --cache ~/wii/cache
python3 desktop/wii_store_pc.py --server http://192.168.1.10:8090
```

Replace the example address with the server's IP. Use `server = http://192.168.1.10:8090` in the Wii configuration for this profile. Run only one server on that address and port. The earlier Rust uploader is available in `desktop-rs` with `cargo run --bin remote`.

Use your own backups. This repository includes no games or saves. [MIT license](LICENSE).
