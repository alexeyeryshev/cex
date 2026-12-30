#!/bin/bash
# Makes the disk image of a release: OUT/Cex-VERSION.dmg.
#
# Usage: make dmg SIGN="Developer ID Application: ..." [NOTARY=PROFILE]
# With PROFILE, Apple checks the image. Then macOS opens the app of a download without a warning. Save the login one time:
#   xcrun notarytool store-credentials PROFILE --apple-id NAME --team-id TEAM
set -euo pipefail
out=$1 certificate=$2 profile=${3:-}
app=$out/Cex.app
[[ $(codesign -dv "$app" 2>&1) == *"(runtime)"* ]] || { echo 'A release needs a certificate: make dmg SIGN="Developer ID Application: ..."' >&2; exit 1; }
codesign --verify --deep --strict "$app"
version=$(plutil -extract CFBundleShortVersionString raw "$app/Contents/Info.plist")
image=$out/Cex-$version.dmg

mkdir -p "$out/dmg"
rsync -a --delete "$app" "$out/dmg/"
ln -sfn /Applications "$out/dmg/Applications"
hdiutil create -quiet -ov -fs APFS -format ULMO -volname "Cex $version" -srcfolder "$out/dmg" "$image"
codesign --sign "$certificate" --timestamp "$image"

if [ -n "$profile" ]; then
    xcrun notarytool submit "$image" --keychain-profile "$profile" --wait
    xcrun stapler staple -q "$image"
    spctl --assess --type open --context context:primary-signature "$image"
else
    echo "Apple did not check this image, so macOS shows a warning for a download. See the first lines of $0." >&2
fi
echo "$image: $(stat -f %z "$image") bytes, SHA-256 $(shasum -a 256 "$image" | cut -d' ' -f1)"
