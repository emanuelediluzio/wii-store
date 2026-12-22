# Wii Store channel for Dolphin

This experimental, unsigned standalone channel embeds a specific build of Wii Store. Rebuild and reinstall the WAD to update it. Keep the SD configuration in `apps/wii-store/config.ini`. Use a separate Dolphin user directory with your own Wii Menu and IOS58. Back up the directory first and check that title ID `0001000157535451` (WSTQ) is unused. Never install this test WAD on a physical Wii. For normal installations, use the Homebrew Channel ZIP.

## Build from source

Use Python 3.11 or newer, a C compiler, pkg-config, libpng, librsvg (rsvg-convert), and an isolated Python 2.7 interpreter for Alameda. Build the Wii executable as described in the [main guide](../README.md). Run from the repository root with PYTHON2 set to the interpreter's absolute path.

```sh
work=$(mktemp -d)
git clone https://github.com/fail0verflow/hbc "$work/hbc"
git -C "$work/hbc" checkout 13305cfbe5db47eebc5e62aeed14f7adfbb83a5a
python3 -m venv "$work/env"
"$work/env/bin/pip" install libWiiPy==0.6.0
python3 channel/build.py "$work/hbc" "$PYTHON2" "$work/media"
"$work/env/bin/python" channel/package.py "$work/media/opening.bnr" wii/boot.dol "$work/WiiStore.wad"
echo "$work/WiiStore.wad"
```

The build generates original four-tile artwork, animation tracks and a three-note chime. It uses [fail0verflow’s HBC tools](https://github.com/fail0verflow/hbc) (Alameda, png2tpl and mkbns) and [libWiiPy](https://github.com/NinjaCheetah/libWiiPy) as external build dependencies. No Wii backup is used in packaging.

## Test

Start Dolphin with `-u /path/to/isolated-profile`. In this profile only, use **Tools → Install WAD**, then **Tools → Load Wii System Menu**. Look on the next page if the first page is full. For a direct launch test, start Dolphin with the same profile and `-n 0001000157535451`. Keep your NAND, keys and personal saves private.
