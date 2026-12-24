#!/bin/sh
# Starts the two servers now and at every boot (Linux with systemd, no root).
# usage: sh server/install-services.sh <16-digit Wii friend code>
set -e
CODE=$(printf %s "$1" | tr -d ' -')
case "$CODE" in *[!0-9]*|"") echo "usage: $0 <16-digit Wii friend code>"; exit 1;; esac
[ ${#CODE} = 16 ] || { echo "the friend code has 16 digits"; exit 1; }
REPO=$(cd "$(dirname "$0")/.." && pwd)
CONF="$HOME/.config/wii-remote-play"; UNITS="$HOME/.config/systemd/user"
mkdir -p "$CONF" "$UNITS" "$HOME/wii-remote-play-saves"
(umask 077; echo "FRIEND_CODE=$CODE" > "$CONF/env")

unit() { # name, description, command
  cat > "$UNITS/$1.service" <<UNIT
[Unit]
Description=Wii Remote Play: $2
[Service]
WorkingDirectory=$REPO
EnvironmentFile=$CONF/env
ExecStart=$3
Restart=always
RestartSec=5
[Install]
WantedBy=default.target
UNIT
}
PY=$(command -v python3)
unit wii-wake "wake server" "$PY -u server/wii_wake_server.py --friend-code \${FRIEND_CODE} --port 8080 --title-id 0001000857525053 --interval 5 --list-only"
unit wii-sync "save sync server" "$PY -u sync/sync_server.py --store %h/wii-remote-play-saves --port 8091 --wake-url http://127.0.0.1:8080"
systemctl --user daemon-reload
systemctl --user enable wii-wake wii-sync
systemctl --user restart wii-wake wii-sync
loginctl enable-linger || echo "Could not enable start at boot without login: run 'sudo loginctl enable-linger $USER'"
systemctl --user --no-pager status wii-wake wii-sync | grep -E "service|Active"
