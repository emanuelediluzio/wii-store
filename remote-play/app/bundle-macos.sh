#!/bin/sh
# Makes "dist/Wii Remote Play.app" from one or more builds of the program.
# usage: sh bundle-macos.sh target/release/wii-remote-play [other-arch-build]
set -e
APP="dist/Wii Remote Play.app"
VERSION=$(sed -n 's/^version = "\(.*\)"/\1/p' Cargo.toml | head -1)
rm -rf "$APP" && mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"
lipo -create "$@" -output "$APP/Contents/MacOS/wii-remote-play"
SET=$(mktemp -d)/icon.iconset && mkdir "$SET"
for s in 16 32 128 256; do
  sips -z $s $s assets/logo.png --out "$SET/icon_${s}x${s}.png" >/dev/null
  sips -z $((s * 2)) $((s * 2)) assets/logo.png --out "$SET/icon_${s}x${s}@2x.png" >/dev/null
done
iconutil -c icns "$SET" -o "$APP/Contents/Resources/icon.icns"
cat > "$APP/Contents/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
  <key>CFBundleName</key><string>Wii Remote Play</string>
  <key>CFBundleIdentifier</key><string>io.github.emanuelediluzio.wii-remote-play</string>
  <key>CFBundleExecutable</key><string>wii-remote-play</string>
  <key>CFBundleIconFile</key><string>icon</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleShortVersionString</key><string>$VERSION</string>
  <key>NSHighResolutionCapable</key><true/>
  <key>NSLocalNetworkUsageDescription</key><string>To reach your home server, which wakes and syncs the Wii.</string>
</dict></plist>
PLIST
codesign --force --sign - "$APP"
