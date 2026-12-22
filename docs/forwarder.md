# Wii Menu Forwarder Channel

The [experimental Wii Store channel](../channel/README.md) for Dolphin embeds its executable. This document describes a separate forwarder approach. Never install the experimental Dolphin WAD on a console.

To show **wii-store** directly on the Wii System Menu (alongside normal Wii channels, without opening the Homebrew Channel first), install a **Forwarder Channel** (`.wad`).

A forwarder channel does **not** embed `boot.dol` inside the NAND: it only contains a tiny stub that loads `boot.dol` from SD or USB. That means updating `wii-store` on your SD/USB automatically updates what the channel launches.

## Paths to Forward

Configure your forwarder DOL (for example using **ModMii**'s Forwarder DOL Builder or **CustomizeMii**) to check these paths in order:

1. `sd:/apps/wii-store/boot.dol`
2. `usb:/apps/wii-store/boot.dol`

## Recommended Channel Settings

- **Title ID**: pick an unused 4-character ID (e.g. `WIST`)
- **IOS**: IOS58 (recommended for USB 2.0 + AHBPROT access)
- **AHBPROT**: enabled (`1`) so USB storage mounts reliably

## Installing the `.wad`

> Always have **BootMii** and **Priiloader** installed with a NAND backup before installing any `.wad`!

1. Copy your generated `wii-store-forwarder.wad` to `sd:/wad/`.
2. Launch **YAWM ModMii Edition** (or Wii Mod Lite) from the Homebrew Channel.
3. Install `wii-store-forwarder.wad` from `sd:/wad/`.
4. Return to the Wii Menu — the **wii-store** channel will now appear as a regular channel.
