#!/usr/bin/env bash
# Downloads the sing-box core that zuby-vpn runs as its engine.
# Usage: scripts/fetch-singbox.sh [version]
set -euo pipefail

VERSION="${1:-1.14.12}"
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

case "$(uname -s)" in
    Linux)  OS="linux" ;;
    Darwin) OS="darwin" ;;
    *) echo "unsupported OS: $(uname -s)" >&2; exit 1 ;;
esac

case "$(uname -m)" in
    x86_64|amd64) ARCH="amd64" ;;
    aarch64|arm64) ARCH="arm64" ;;
    *) echo "unsupported arch: $(uname -m)" >&2; exit 1 ;;
esac

NAME="sing-box-${VERSION}-${OS}-${ARCH}"
URL="https://github.com/SagerNet/sing-box/releases/download/v${VERSION}/${NAME}.tar.gz"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

echo "fetching ${URL}"
curl -fsSL "$URL" -o "$TMP/${NAME}.tar.gz"
tar -xzf "$TMP/${NAME}.tar.gz" -C "$TMP"

mkdir -p "${ROOT}/bin"
install -m 0755 "${TMP}/${NAME}/sing-box" "${ROOT}/bin/sing-box"
"${ROOT}/bin/sing-box" version | head -1
