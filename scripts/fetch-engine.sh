#!/bin/bash
# Downloads the pinned transcribe.cpp build that Blood Hex links, and checks its SHA-256.
set -euo pipefail
cd "$(dirname "$0")/.."
URL=https://github.com/anomalyco/transcribe.cpp/releases/download/hex-prebuilt-20261226/transcribe-7547c1c-macos-arm64.tar.gz
SHA=fe8ca3da27a4ae2bf35d510fd5e190a46e21615a793d646954af4db0d497be82
[ "$(cat third_party/transcribe/.sha256 2>/dev/null)" = "$SHA" ] && exit 0
mkdir -p third_party
tmp=$(mktemp -d third_party/fetch.XXXXXX); trap 'rm -rf "$tmp"' EXIT
curl -fsSL -o "$tmp/engine.tgz" "$URL"
echo "$SHA  $tmp/engine.tgz" | shasum -a 256 -c - >/dev/null
tar xzf "$tmp/engine.tgz" -C "$tmp"
echo "$SHA" > "$tmp/transcribe/.sha256"
rm -rf third_party/transcribe && mv "$tmp/transcribe" third_party/transcribe
