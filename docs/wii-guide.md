# Wii Store on the Wii: user guide

This guide is for people who run Wii Store from the Homebrew Channel. You do not need a computer for anything here except the optional [Connect a computer](#connect-a-computer) section.

## What you need

- A Wii with the [Homebrew Channel](https://wii.hacks.guide/) installed.
- An SD card or a USB drive formatted as **FAT32**.
- An Internet connection set up in **Wii Settings → Internet** (for covers, Open Shop Channel and Friends everywhere).
- To play games stored on the drive: [USB Loader GX](https://oscwii.org/library/app/usbloader_gx) for Wii games and [Nintendont](https://oscwii.org/library/app/nintendont) for GameCube games. Wii Store offers to install them for you the first time you press **Play**.

## Install

1. Download `Wii-Store-Homebrew.zip` from the [latest release](https://github.com/emanuelediluzio/wii-store/releases/latest).
2. Extract it to the root of the SD card or USB drive. You should end up with `apps/wii-store/boot.dol`.
3. Put the card or drive in the Wii, open the Homebrew Channel and start **Wii Store**.

To update, replace `apps/wii-store/boot.dol` and `meta.xml`. Keep the other files in that folder: they hold your profile, ratings, play history and cached covers.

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
| **2** | Your profile (in Friends) |

Every screen lists its buttons at the bottom.

## The main menu

After you choose the SD card or the USB drive, Wii Store shows these sections.

### Games Shop

- **Your games**: the disc in the drive and the games on your drive, with box covers. Select one to rate it, see how long you have played it and start it.
- **New homebrew games** and **Worth a try**: free games from [Open Shop Channel](https://oscwii.org/), such as SuperTux, Cave Story, VVVVVV, Neverball and OpenTTD. Press **A** to see the details, **A** again to install, then choose **Play now**.
- **+** opens every homebrew game A–Z, **1** searches.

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

### Open Shop Channel

All Open Shop Channel apps, with their icons. **Left / Right** change category, **1** searches, **A** installs. Everything downloads straight to the drive: no computer needed.

### Friends

Choose how to meet your friends:

- **Friends everywhere (friend code)**: works anywhere on the Internet.
  - Your **friend code** is shown at the top.
  - Press **−** and type a friend's code to add them; you both see each other from then on.
  - Nicknames are unique: if yours is taken, Wii Store asks for another one.
- **Host a room on this Wii**: a room for consoles on the same Wi-Fi. Friends join with the address and the 8-digit code shown on screen.
- **Join a friend's room**: type their address and room code, for example `192.168.1.20 48213377`.

In every room:

- **1** switches between the group chat and the friends list.
- **A** on a friend opens a private chat.
- **+** sends a game invitation.
- **2** changes your nickname, your bio and your picture.
- When you start a game, your friends see a line such as *Ema started Mario Kart Wii*.

### Connect a computer

Optional. The Wii Store app for Windows, macOS or Linux shares the folders where you keep your own games and installs them on the Wii over the network.

1. Open the app on the computer and start sharing.
2. It shows a line such as `On the Wii open Games Shop and type 192.168.1.10 code 123456`.
3. On the Wii choose **Connect a computer**, type the address and the code.

The Wii saves `apps/wii-store/config.ini` and finds the computer by itself from then on. After five wrong codes the computer picks a new code.

### Storage

Switch between the SD card and the USB drive, and see the free space.

## Wii Store as a channel

A Wii Menu channel with the Wii Store banner, animation and sound is in testing on real consoles. Until it is released, start Wii Store from the Homebrew Channel. Do not install the Dolphin test WAD from older releases on a console.

## Troubleshooting

| Problem | What to do |
| --- | --- |
| The top or bottom of the screen is cut off | Update: since 0.6.0 the picture is kept inside the TV safe area. |
| "The Wii cannot look up …" | Wii Store already falls back to public DNS servers (1.1.1.1, 8.8.8.8). Check that the Wii's Internet connection test passes. |
| A room or computer does not answer | After 6 seconds Wii Store shows *Room unavailable* and goes back. Check the address and that the other side is open. |
| USB Loader GX shows "Waiting for USB devices" | Update to 0.6.0, which frees the USB port before starting the loader. |
| No covers | The first visit downloads them one by one; they appear instantly afterwards. |

## Your data

These files live in `apps/wii-store/` on the SD card or USB drive:

| File | Contents |
| --- | --- |
| `profile.txt` | Your nickname, picture and bio |
| `played.txt` | Your ratings and play history |
| `covers/` | Cached covers and icons |
| `config.ini` | Only if you connected a computer |

The Friends everywhere service keeps your nickname, picture, bio, friend list and the last few hundred messages. Its code is in [`friends-worker/`](../friends-worker).
