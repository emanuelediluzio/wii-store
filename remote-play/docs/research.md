# Technical notes

What the community has documented (mostly WiiBrew, a wiki anyone can edit), followed by our own checks. **Sections 1 to 6 are what we read; section 11 is what we saw on a real Wii.**

## 1. What runs in standby (yellow light)

- `STM_IdleMode` (`/dev/stm/immediate`, ioctl `0x2004`) puts the Wii in yellow standby and leaves IOS running to serve WC24 events.
- The **Broadway (PowerPC) CPU is off**; **Starlet (ARM) with IOS stays on**.
- In standby the **KD** module (`/dev/net/kd`) downloads over HTTP(S), sends and receives mail, and runs scripts.
- KD **does not appear to listen** for incoming connections: it polls the servers.

Sources: [/dev/stm/immediate](https://wiibrew.org/wiki//dev/stm/immediate), [/dev/net/kd](https://wiibrew.org/wiki//dev/net/kd), [WiiConnect24](https://wiibrew.org/wiki/WiiConnect24)

## 2. `/dev/stm/immediate` ioctls

| Ioctl | Name | Effect |
|---|---|---|
| `0x2001` | STM_HotReset | reset |
| `0x2003` | STM_Shutdown | power off (red LED) |
| `0x2004` | STM_IdleMode | standby (yellow LED), IOS stays on |
| `0x2005` | **STM_Wakeup** | turns back on what idle turned off, then hot reset |
| `0x3001` | STM_GetState | tells whether it is idle |
| `0x6001` | STM_LEDFlash | LED flash (used by KD for mail) |
| `0x6002` | STM_LEDMode | slot light |

## 3. WC24 title booting

A feature Nintendo never used, documented on WiiBrew.

- Works **only with WC24 HTTP(S) mail**, not normal e-mail (KD ignores `X-Wii-Cmd`/`X-Wii-AppID` in direct e-mail).
- Needs the **`wakeup` flag ≠ 0** in `nwc24msg.cfg`.
- The `NANDBOOTINFO` attachment is written to NAND **only in standby**. If the Wii is on, the mail stays and KD retries until it goes idle.
- Once the boot mail is processed, it is deleted and KD calls **`STM_Wakeup` right away**.
- The system menu starts the given title. **NAND titles only, not discs.** If the title does not exist, the Wii powers off.
- Gate: on receiving a boot mail, KD moves a timestamp in `misc.bin` (offset `0x38`) 24 h forward and compares it with UTC time during `KD_Download`/`KD_CheckMail`. The system menu resets it when it uses title booting.

### Required headers

```
X-Wii-Cmd: 00020002
X-Wii-AppID: 1-AF1BF516-4842
```

- `X-Wii-Cmd`: must have bit `0x20000` and `(value & 0xFFFFFF) - 0x20001 <= 1`, so `00020001` or `00020002`.
- `X-Wii-AppID`: `parameter-low title ID-group ID`. The wiki says the system menu ignores the mail if the first field is `1`, yet its example uses `1`.

### NANDBOOTINFO

- The title to boot is given as in normal system menu title booting: `argv[0]` = title ID in ASCII hex.
- `NANDBOOTINFO.titletype` must be `8`.
- Binary layout: see section 8 and `tools/nandbootinfo.py`.

## 4. `/shared2/wc24/nwc24msg.cfg`

| Offset | Size | Field |
|---|---|---|
| `0x000` | 4 | magic `WcCf` (`0x57634366`) |
| `0x004` | 4 | version (8 in release IOSes) |
| `0x008` | 8 | friend code / NWC24 ID |
| `0x010` | 4 | ID generation counter |
| `0x014` | 4 | 1 = not registered, 2 = registered |
| `0x018` | 0x40 | e-mail domain (with `@`) |
| `0x058` | 0x20 | passwd |
| `0x078` | 0x24 | mlchkid (check.cgi only) |
| `0x09C` | 0x280 | 5 URLs of 0x80 bytes (account, check, receive, delete, send) |
| `0x31C` | 0xDC | reserved |
| `0x3F8` | 4 | **wakeup flag** (≠0 enables title booting) |
| `0x3FC` | 4 | **checksum** |

**Checksum**: sum of all the 4-byte big-endian words in the first 1020 bytes, `& 0xFFFFFFFF`.

Neither KD nor the system menu ever changes the `wakeup` flag, so it has to be set by hand.

Source: [nwc24msg.cfg](https://wiibrew.org/wiki//shared2/wc24/nwc24msg.cfg)

## 5. Mail polling protocol

### check.cgi (POST)

```
mlchkid=<ID>&chlng=<CHALLENGE>
```

Answer:

```
cd=100
msg=Success
res=<HMAC-SHA1, see sections 8 and 10>
mail.flag=<FLAG>
interval=5
```

- `mail.flag != 0` → the Wii goes on to `receive.cgi`.
- `interval` is the polling interval (unit not documented, probably minutes).

### receive.cgi (POST)

```
mlid=w<friendcode>&passwd=<PASSWORD>&maxsize=<MAX>
```

The answer is not documented on WiiBrew: see section 8.

### Useful KD ioctls (`/dev/net/kd/request`)

| Ioctl | Name | Notes |
|---|---|---|
| `4` / `5` | KD_Get/SetTimeTriggers | minutes of the hour when downloads and mail checks start |
| `0xA` | NWC24iCheckMailNow | forces a mail check |
| `0xC` | NWC24iReceiveMailNow | forces a mail download |
| `0x21` | **KD_SetNextWakeup** | seconds until the next `STM_Wakeup` |
| `0x28` | NWC24iRequestShutdown | shutdown flag |

`KD_SetNextWakeup` is interesting: a homebrew could schedule a power-on before putting the Wii in standby.

## 6. Open source implementations

- [RiiConnect24/Mail-Go](https://github.com/RiiConnect24/Mail-Go): mail server (Go)
- [RiiConnect24/Kaitai-Files](https://github.com/RiiConnect24/Kaitai-Files): binary formats, including `nwc24msg.ksy`
- [RiiConnect24/Flowcharts](https://github.com/RiiConnect24/Flowcharts): check/send/receive/delete flows
- [RiiConnect24/Mail-Patcher-old](https://github.com/RiiConnect24/Mail-Patcher-old): `nwc24msg.cfg` patcher (C)

## 7. Checks on a real dump (December 2026)

Done with `tools/nand_extract.py` on a BootMii dump (`nand.bin` with ECC + `keys.bin`):

- **`nwc24msg.cfg` layout confirmed**: magic `WcCf`, version 8, URLs in the order account/check/receive/delete/send.
- **Checksum confirmed**: the stored value matches the computed one.
- `wakeup` flag = `0`, as expected.
- There is a **`nwc24msg.cbk`**, an identical copy of `nwc24msg.cfg`, probably a backup KD uses if the `.cfg` is damaged: **change both**.
- **`misc.bin` offset `0x38` = 0**: a boot mail had never been used.
- The mail URLs were still Nintendo's. `check.cgi` is **plain HTTP**, `receive.cgi` is HTTPS.
- The **Homebrew Channel** is installed as `00010001-4C554C5A` (`LULZ`).

## 8. From RiiConnect24's and yellows8's code

- **Mail-Go (RiiConnect24)**: its `nwc24msg.cfg` patcher already sets `TitleBooting = 1` and uses **plain HTTP** URLs. The `check.cgi` answer has `res = HMAC-SHA1(fixed key, chlng + "\n" + mlid + "\n" + mail.flag + "\n" + interval)`, with the key public in their code. `mail.flag` is 33 zeros when there is no mail, something else otherwise. `receive.cgi` returns a multipart with `cd`, `msg`, `mailnum`, `mailsize`, `allnum`, then the mails.
- **NANDBOOTINFO**: layout and argument packing from `libogc/wiilaunch.c`. Checksum = sum of the big-endian words after the first, verified on a real file.
- **libwc24/wc24app (yellows8)**: the boot mail was delivered as a **msgboard entry in the WC24 download list** (`WC24_TYPE_MSGBOARD`, flag `RSA_VERIFY_DISABLE`, as often as every minute), a URL that KD fetches by itself, in standby too. wc24app can also set the `wakeup` flag and reset the timestamp in `misc.bin`. **wc24boottitle** (`00010008-WCBT`) is a hidden title made to be started by title booting.
- yellows8's original server scripts (`wc24testboot.php` and others) are no longer online or archived: we rebuilt the mail format.

## 9. Open questions

1. Why did the system menu ignore the boot order on our console?
2. When does KD set the 24 h gate in `misc.bin`? We always read zero.
3. How often does KD really poll the download list? We ask for 2 minutes and saw up to about 12.

## 10. Tests in Dolphin 2609b (December 2026)

Setup: the backup's NAND extracted to a separate user folder (`Dolphin -u <dir>`), `keys.bin` copied to `Wii/keys.bin`, `nwc24msg.cfg` and `.cbk` edited with `tools/nwc24msg.py` (wakeup = 1, check/receive/delete → `http://127.0.0.1:8080`), server running and armed, Wii Menu started with `-n 0000000100000002`.

Results:
- The Wii Menu opens `/dev/net/kd` and Dolphin's scheduler calls `check.cgi` **once a minute** (`m_mail_span` = 1 by default).
- Our server's answer **passes the HMAC check**. Dolphin's code (`NetKDRequest.cpp`, `KDCheckMail`) says a real Wii does the same: `HMAC-SHA1(key, "<chlng>\nw<id:016>\n<mail.flag>\n<interval>")`, lowercase hex, compared with `strncmp`.
- `mail.flag` is compared with the first 22 characters of the flag stored in the send list: "there is mail" means a flag different from the stored one.

What Dolphin cannot test:
- `IOCTL_NWC24_SAVE_MAIL_NOW` is not implemented: Dolphin never calls `receive.cgi`.
- `STM_IDLE` ends the emulation and `STM_WAKEUP` does nothing: no standby.

## 11. Tests on a real Wii (22-23 December 2026)

- **Normal mail:** downloaded and confirmed (`delete.cgi`), but `wc24recv.mbx` does not change and the console does not turn on. Several senders and formats tried.
- **Download list:** a type 2 (message board) entry in `nwc24dl.bin` shows a message on the board and, with `X-Wii-Cmd: 00020002` and the `NANDBOOTINFO` attachment, **turns the console on**. Orders picked up after 2.5 to 8 minutes.
- **NANDBOOTINFO** on the NAND after power-on is identical to the one sent. The Wii Menu ignores it with `apptype` 0x81 and 0x80; the reason is unknown.
- **24-hour timer** (`misc.bin`, 0x38): zero after the first wake.
- **Priiloader** with `wii-bootpick` as "Installed File": order recognised → sync channel; normal power-on → Wii Menu.
- **Whole round with nobody touching it:** power-on, 21 saves checked, 0 errors, back to standby (yellow light).
- **Order while the Wii is on:** one order was picked up but not carried out. It was still in `wc24recv.mbx` an hour later and the 24-hour timer was zero, which fits WiiBrew's note that KD keeps the mail while the console is on. The next order, sent in standby, worked.
- **From the desktop app:** pressing Play woke the Wii, synced its saves, put it back to standby and opened the game in Dolphin with those saves, in a little over 3 minutes.
