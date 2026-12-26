# Wii Store on the Wii: user guide

This guide is for people who run Wii Store from the Homebrew Channel. Direct homebrew downloads work on the Wii alone. For the Wii and GameCube catalog or shared folders, [connect a computer](#connect-a-computer).

## What you need

- A Wii with the [Homebrew Channel](https://wii.hacks.guide/) installed.
- An SD card or a USB drive formatted as **FAT32**.
- An Internet connection set up in **Wii Settings → Internet** (for covers, Open Shop Channel and Friends everywhere).
- To play games stored on the drive: [USB Loader GX](https://oscwii.org/library/app/usbloader_gx) for Wii games and [Nintendont](https://oscwii.org/library/app/nintendont) for GameCube games. Wii Store offers to install them for you the first time you press **Play**.

## Install

1. Download `Wii-Store-Homebrew.zip` from the [latest release](https://github.com/emanuelediluzio/wii-store/releases/latest).
2. Extract it to the root of the SD card or USB drive. You should end up with `apps/wii-store/boot.dol`.
3. Put the card or drive in the Wii, open the Homebrew Channel and start **Wii Store**.

From 0.7.0 Wii Store updates itself: when a new release is out, the home screen shows **Update available**. Select it, press **A**, and Wii Store downloads the release, checks every file, replaces itself and restarts. If anything goes wrong on the way, the version you have stays untouched. Your profile, ratings, play history and covers are kept.

To update by hand instead, replace `apps/wii-store/boot.dol` and `meta.xml` and keep the other files in that folder.

Developers can also send a build over the network: in the Homebrew Channel wait until the network icon stops blinking, then run `wiiload boot.dol` from a computer on the same network.

## Controls

| Button | What it does |
| --- | --- |
| Pointer + **A** | Select what you point at |
| D-pad | Move between items |
| **B** | Back |
| **HOME** (house icon on screen) | Leave the current section |
| **+** / **−** | Next page, or the action shown at the bottom of the screen |
| **1** | Search |
| **2** | Your profile |

Every screen lists its buttons at the bottom.

## The home screen

After you choose the SD card or the USB drive you get the home screen:

- **Continue playing**: the game you played last, with its cover, play count and time. Select it and press **A** to start it straight away.
- The two large tiles open **Roms Games Shop** for Wii and GameCube downloads and **Open Shop Channel** for homebrew.
- Below them, **My games** opens your disc and installed titles. **Connect PC** becomes **Shared folders** after pairing. **Friends** opens chat and **Storage** lets you switch drives.
- Press **1** to change the music or sound effects.
- The **Friends** bar: how many friends are online and what they are playing (*Luigi is playing Mario Kart Wii*). When a message or a game invitation arrives it shows **New message** with the number of unread messages. Select the bar to open Friends.
- **Update available**, when there is a new Wii Store.
- **2** opens your profile.

Wii Store checks the Internet in the background, so the pointer keeps moving while it looks for friends and updates.

### Your profile

Your picture, nickname, a line about you and your friend code, on one page. Select a row and press **A** to change it. Nicknames are 2-16 letters or digits and unique: Friends tells you if yours is taken.

### The keyboard

Big keys in the QWERTY layout, digits on top, a wide space bar. **Shift** gives capitals (the first letter starts as a capital), **#+=** or **1** switches to symbols such as `@`, **B** deletes, **+** confirms, the house icon cancels.

### Roms Games Shop

**Roms Games Shop** opens the Wii and GameCube catalog. On the computer, enable **Roms Games Shop** under **Shared folders** and start sharing. Pair when prompted. Press **2** for filters, select a console and press **+** to apply. Keep the computer running while it prepares the download for your selected drive. Only install titles you have permission to use.

### My games

Your library as a 3D shelf of game boxes. The disc in the drive always comes first. Covers are downloaded once from [GameTDB](https://www.gametdb.com/) and kept in `apps/wii-store/covers`. Covers you already downloaded with USB Loader GX are reused.

Select a game to open its page:

- **Rate** it from one to five stars.
- See **progress**: how many times you played it, the total time and the last time.
- **Play** it:
  - Wii games on the drive start in USB Loader GX without showing its menu.
  - GameCube games start in Nintendont.
  - A Wii disc starts from the Wii Menu, or from USB Loader GX for online play.

How to copy your own discs to the drive is explained in the [USB Loader GX guide](https://wii.hacks.guide/usbloadergx).

### Playing online with a Dolphin user

1. On the Wii, select an installed Wii game in **My games**, press **2 More** and choose **Controller, online & GX → Choose online server**. Select the service supported by that title, for example Wiimmfi. This saves the setting in USB Loader GX for that game.
2. On the computer, prepare Dolphin and your own game for the same service. Wii Store launches Dolphin with its own settings. The Wii server choice stays on the Wii.
3. Exchange the game's friend codes in a private chat, start the game on both systems and join the same in-game room. A Wii Store friend code is only for chat.

Server selection was checked in Dolphin using a test image. A physical Wii and Dolphin match has not been verified.

### Open Shop Channel

All Open Shop Channel apps, with their icons. **Left / Right** change category, **1** searches, **A** installs. Everything downloads straight to the drive: no computer needed.

### Friends

Choose how to meet your friends:

- **Friends everywhere (friend code)**: works anywhere on the Internet.
  - Your **friend code** is shown at the top.
  - Press **−** and type a friend's code to add them; you both see each other from then on.
  - Nicknames are unique: if yours is taken, Wii Store asks for another one.
- **Room on my computer** connects to the paired desktop app. Choose **Local room** there. For Internet chat, choose **Friends everywhere** on both devices and exchange friend codes.
- **Host a room on this Wii**: a room for consoles on the same Wi-Fi. Friends join with the address and the 8-digit code shown on screen.
- **Join a friend's room**: type their address and room code, for example `192.168.1.20 48213377`.

In every room:

- **1** switches between the group chat and the friends list.
- **A** on a friend opens a private chat.
- **+** sends a game invitation.
- **2** opens your profile.
- When you start a game, your friends see a line such as *Ema started Mario Kart Wii*, and the friends list shows *Playing Mario Kart Wii* next to your name.

### Connect a computer

Optional. The Wii Store app for Windows, macOS or Linux shares the folders where you keep your own games and installs them on the Wii over the network.

1. Open the app on the computer and start sharing.
2. It shows a line such as `On the Wii open Connect PC and type 192.168.1.10 code 123456`.
3. On the Wii choose **Connect PC**, type the address and the code.

The Wii saves `apps/wii-store/config.ini` and finds the computer by itself from then on. After five wrong codes the computer picks a new code.

### Storage

Switch between the SD card and the USB drive, and see the free space.

## Wii Store as a channel

`Wii-Store-Channel.wad` puts Wii Store on the Wii Menu like any other channel, with its own banner, animation and sound. The channel is small: it starts `apps/wii-store/boot.dol` from the SD card or the USB drive, so Wii Store still updates itself and the channel never needs reinstalling. Keep the Homebrew Channel version installed: the channel needs it.

Installing a WAD writes to the Wii's internal memory. Do these steps in order and do not skip the backup.

1. **Back up the NAND with BootMii** and copy `nand.bin` and `keys.bin` from the SD card to a computer. That copy is what lets you undo anything.
2. Make sure **Priiloader** is installed. It lets you reach the Homebrew Channel even if the Wii Menu stops starting.
3. Get a WAD manager from Open Shop Channel. These steps use **YAWM ModMii Edition** (YAWMME).
4. Copy `Wii-Store-Channel.wad` to the `wad` folder at the root of the SD card.
5. Start YAWMME from the Homebrew Channel and choose the SD card. The `wad` folder opens by itself. Highlight `Wii-Store-Channel.wad`, press **A**, then **A** again to install. (Do not press **+**: that marks files for installing several at once.)
6. Go back to the Wii Menu: the Wii Store channel is on the first free spot.

The channel is title `00010001-WSTQ` ("WSTQ"), region free, and runs on IOS58 like the Homebrew Channel. To remove it, delete it in **Wii Settings → Data Management → Channels → Wii**, like any channel.

If the channel shows *Wii Store is not on the SD card or USB drive*, copy the `apps/wii-store` folder from the Homebrew ZIP back to the card.

### Back to Wii Store after a game

With the channel installed, the first time you start a Wii game Wii Store asks *Come back to Wii Store after the game?* If you answer yes, it sets USB Loader GX's **Return to** option to the Wii Store channel. When you leave a game, the Wii starts Wii Store again instead of the Wii Menu. Change it later in USB Loader GX under **Settings → Loader Settings → Return To**, or delete `apps/wii-store/return.txt` to be asked again.

## PS4 pads (experimental)

A DualShock 4 can stand in for the Wii Remote, by cable or over the Wii's own Bluetooth. This uses [fakemote](https://github.com/itskobold/fakemote), a module that lives inside a cIOS. It is new software and **has not been tested on a real Wii with Wii Store yet**. PS5 pads do not work in Wii games; by cable they work in GameCube games, through Nintendont.

The [Controllers workflow](https://github.com/emanuelediluzio/wii-store/actions/workflows/controllers.yml) builds the parts: `FAKEMOTE.app`, `ds4pair_wii` and a Nintendont that accepts Bluetooth pads.

1. Back up the Wii's NAND first (BootMii).
2. Add `FAKEMOTE.app` to a d2x cIOS with base 58, as [its instructions](https://github.com/itskobold/fakemote#installation) say, and install it in a **free slot between 201 and 255**. Do not replace the cIOS your games use now. Wii Store finds the slot by itself.
3. Copy `ds4pair_wii` to `apps/ds4pair_wii/boot.dol`.
4. On a Wii game press **2 (More) → Controller, online & GX → Choose controller → Pair a PS4 pad**. Connect the pad by cable and press A. Once is enough: afterwards press PS to connect it.
5. In the same menu choose **PS4: Remote + Nunchuk**, **PS4: Classic Controller** or **PS4: Remote only** for that game. **Wii Remote** puts the game's earlier USB Loader GX settings back.

While playing, the touchpad moves the pointer and L2+R2+L3+R3 switches between the three. GameCube games need the modified Nintendont and a separate IOS in slot 200, described in the same instructions.

## Troubleshooting

| Problem | What to do |
| --- | --- |
| The top or bottom of the screen is cut off | Update: since 0.6.0 the picture is kept inside the TV safe area. |
| "The Wii cannot look up …" | Wii Store already falls back to public DNS servers (1.1.1.1, 8.8.8.8). Check that the Wii's Internet connection test passes. |
| A room or computer does not answer | After 6 seconds Wii Store shows *Room unavailable* and goes back. Check the address and that the other side is open. |
| USB Loader GX shows "Waiting for USB devices" | Update to 0.6.0, which frees the USB port before starting the loader. |
| *Update available* never goes away, or an update failed | Nothing changed; try again later. To reinstall the latest release over a damaged copy, create an empty file `apps/wii-store/update.always` and select **Update available**. |
| The Friends bar says *Friends are unavailable right now* | Wii Store tries again every few seconds. Check the Wii's Internet connection test. |
| No covers | The first visit downloads them one by one; they appear instantly afterwards. |

## Your data

These files live in `apps/wii-store/` on the SD card or USB drive:

| File | Contents |
| --- | --- |
| `profile.txt` | Your nickname, picture and bio |
| `played.txt` | Your ratings and play history |
| `covers/` | Cached covers and icons |
| `config.ini` | Only if you connected a computer |
| `return.txt` | Your answer to *Come back to Wii Store after the game?* |

The Friends everywhere service keeps your nickname, picture, bio, friend list, the game you started last (for three hours) and the last few hundred messages. It also hands the Wii the latest Wii Store release over plain HTTP, because the Wii cannot open the HTTPS links of GitHub. Its code is in [`friends-worker/`](../friends-worker).
