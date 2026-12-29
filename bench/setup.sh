#!/bin/bash
# Makes the benchmark folder: both Hex releases, the corpus, and separate data for each app.
#
# It copies the speech model from an installed Hex with a copy-on-write clone, and it does not change
# the installed app or its data. Run `make` before this script. The script keeps a release
# that is already there, so use a new folder for a new release.
# Usage: setup.sh [DIR]     The default is $HEX_BENCH_ROOT, or /tmp/hexbench.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
root=${1:-${HEX_BENCH_ROOT:-/tmp/hexbench}}
models="$HOME/Library/Application Support/hex/models"
model=parakeet-unified-en-0.6b-Q8_0.gguf
[ -f "$models/$model" ] || { echo "Install Hex and download the model 'Parakeet Unified English' first." >&2; exit 1; }
mkdir -p "$root"/{rust,blood,home/{rust,rust-app,blood,blood-app,cex,cex-app}}
cd "$root"

fetch() {  # FILE URL SHA256
    [ -f "$1" ] || { curl -fsSL -m 280 -o "$1.part" "$2" && mv "$1.part" "$1"; }
    [ "$(shasum -a 256 "$1" | cut -d' ' -f1)" = "$3" ] || echo "note: $1 is not the release in docs/BENCHMARKS.md; the results can differ" >&2
}
fetch rust/app.zip https://github.com/anomalyco/hex/releases/download/v3.9.1/hex-3.9.1-macos-arm64.zip \
    5ff121c1438710d85830904ccf0c7100b607acbdca07272166e6235ff250e277 &
fetch blood/app.dmg https://anoma.ly/release/hex/desktop/beta/macos-arm64-dmg \
    9af716edc85ef3c4e624aa828b53ec59d41b164273c2fece2c9c0d90a10c87f8 &  # 4.0.0-beta.23
wait
[ -d rust/x ] || ditto -x -k rust/app.zip rust/x
if [ ! -d blood/x ]; then
    mkdir blood/x mount
    hdiutil attach -quiet -nobrowse -readonly -mountpoint "$root/mount" blood/app.dmg
    cp -R mount/*.app blood/x/
    hdiutil detach -quiet "$root/mount"
    rmdir mount
fi
# idle.py needs copies without the signature of the release, because it puts a library into each app.
for app in rust blood; do
    [ -d $app/idle ] || { ditto $app/x $app/idle && codesign --force --deep --sign - $app/idle/Hex.app; }
done

[ -f corpus/history.json ] || python3 "$here/make_corpus.py" corpus
for home in rust rust-app; do
    [ -f "home/$home/settings.json" ] && continue
    cat > "home/$home/settings.json" <<'JSON'
{"enable_on_launch":false,"history_retention":"forever","migrations":["scrawl-capture-settings","scrawl-routing-settings","anomaly-hex-identity"]}
JSON
    touch "home/$home/onboarding-complete"
done
[ -f home/cex-app/settings.json ] || echo '{"keep_mic_open":false,"first_launch_done":true}' > home/cex-app/settings.json
for setting in "keep_mic_open 0" "onboarding_done 1" "hotkey cmd-shift-2x"; do
    BLOOD_HEX_HOME="$PWD/home/blood-app" blood/x/Hex.app/Contents/MacOS/blood-hex --db "$PWD/home/blood-app/history.sqlite" --setting $setting > /dev/null
done
cp corpus/history.json home/rust/history.json
[ -d home/rust/models ] || cp -c -p -R "$models" home/rust/models
[ -f home/blood/history.sqlite ] || BLOOD_HEX_HOME="$PWD/home/blood" \
    blood/x/Hex.app/Contents/MacOS/blood-hex --import-hex "$PWD/home/rust" --db "$PWD/home/blood/history.sqlite"
[ -f home/cex/history.cexlog ] || CEX_HOME="$PWD/home/cex" \
    "$here/../build/Cex.app/Contents/MacOS/cex" import-hex "$PWD/home/rust"
echo "The benchmark folder is ready: $root"
