#!/usr/bin/env bash
# Installs zuby-feed as a systemd user service on the always-on machine.
# Usage: scripts/install-feed-linux.sh [app-dir] [token-file]
#   app-dir    folder with zuby-feed, feed_sources.txt and bin/sing-box
#   token-file file holding the GitHub token (ZUBY_GITHUB_TOKEN also works)
set -euo pipefail

APP_DIR="${1:-$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)}"
TOKEN_FILE="${2:-$HOME/.config/zuby-feed/token}"
LOG_DIR="$HOME/.local/state/zuby-feed"

if [ ! -x "$APP_DIR/zuby-feed" ]; then
    echo "zuby-feed not found in $APP_DIR" >&2
    exit 1
fi
if [ ! -f "$APP_DIR/feed_sources.txt" ]; then
    echo "feed_sources.txt not found in $APP_DIR" >&2
    exit 1
fi

mkdir -p "$APP_DIR/feed" "$(dirname "$TOKEN_FILE")" "$LOG_DIR"
chmod 600 "$TOKEN_FILE" 2>/dev/null || true

UNIT_DIR="$HOME/.config/systemd/user"
mkdir -p "$UNIT_DIR"
cat > "$UNIT_DIR/zuby-feed.service" <<UNIT
[Unit]
Description=Zuby VPN live feed harvester
After=network-online.target
Wants=network-online.target

[Service]
Type=simple
WorkingDirectory=$APP_DIR
ExecStart=$APP_DIR/zuby-feed --sources $APP_DIR/feed_sources.txt --out $APP_DIR/feed/servers.txt --publish --token-file $TOKEN_FILE --interval 900 --concurrency 128 --timeout 3000 --max 400 --log $LOG_DIR/feed.log
Restart=on-failure
RestartSec=30
Nice=10

[Install]
WantedBy=default.target
UNIT

systemctl --user daemon-reload
systemctl --user enable --now zuby-feed.service
systemctl --user status --no-pager -n 8 zuby-feed.service || true
echo "log: $LOG_DIR/feed.log"
echo "feed: $APP_DIR/feed/servers.txt"
