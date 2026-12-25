# Wii Store channel

`Wii-Store-Channel.wad` is a Wii Menu channel (title `00010001-WSTQ`, region free, IOS58, AHB access like the Homebrew Channel) with the Wii Store banner, animation and chime. Its program is the small forwarder in [`forwarder/`](forwarder): it starts `apps/wii-store/boot.dol` from the SD card, or else from the USB drive, and passes that path as `argv[0]`. Wii Store keeps updating itself as a Homebrew Channel app; the channel never needs to change.

How to install it on a console, and the backup to make first, is in the [user guide](../docs/wii-guide.md#wii-store-as-a-channel).

The WAD is fakesigned: zero signatures, with the ticket and TMD bodies adjusted so their SHA-1 starts with `00`, which WAD managers on a patched IOS accept. It carries Nintendo's public certificate chain (CA, CP and XS certificates) so that ES can install it. No console keys and no Nintendo content are used.

## Build

The forwarder is built by the `Wii` GitHub Actions workflow (artifact `Wii-Store-Channel-Forwarder`, which also holds `forwarder-debug.dol`, a variant that prints each step on screen and to Dolphin's log). Locally, with devkitPPC: `make -C channel/forwarder`.

The banner is built once with [fail0verflow's HBC tools](https://github.com/fail0verflow/hbc) (Alameda, png2tpl, mkbns) and an isolated Python 2.7 for Alameda. Rebuild it only to change the artwork:

```sh
work=$(mktemp -d)
git clone https://github.com/fail0verflow/hbc "$work/hbc"
git -C "$work/hbc" checkout 13305cfbe5db47eebc5e62aeed14f7adfbb83a5a
python3 channel/build.py "$work/hbc" "$PYTHON2" "$work/media"   # writes opening.bnr
```

Package with Python 3.11+ and [libWiiPy](https://github.com/NinjaCheetah/libWiiPy) 0.6.0:

```sh
python3 -m venv env && env/bin/pip install libWiiPy==0.6.0
cd channel
../env/bin/python package.py --fetch-certs certs.bin          # once: public certificate chain from the NUS, SHA-1 checked
../env/bin/python package.py opening.bnr forwarder.dol Wii-Store-Channel.wad --certs certs.bin
```

## Test in Dolphin

Use a separate Dolphin user directory (`-u /path/to/profile`) with IOS58 in its NAND and an SD card image that holds `apps/wii-store/boot.dol`. Install the WAD with **Tools → Install WAD** in that profile only, then start it from the Wii Menu, or directly with `-n 0001000157535451`.
