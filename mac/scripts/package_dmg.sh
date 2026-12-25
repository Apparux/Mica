#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
bash mac/scripts/build_app.sh

app=build/mac/Mica.app
stage=build/mac/dmg-stage
dmg=build/mac/Mica-macOS-arm64.dmg
identity=${MICA_SIGN_IDENTITY:--}
size=$(du -sk "$app" | cut -f1)
echo "Mica.app: $size KiB"
((size <= 5120)) || { echo "Mica.app exceeds 5 MiB" >&2; exit 1; }
[[ $(lipo -archs "$app/Contents/MacOS/Mica") == arm64 ]]
codesign --verify --strict "$app"

rm -rf "$stage"
mkdir "$stage"
trap 'rm -rf "$stage"' EXIT
ditto "$app" "$stage/Mica.app"
ln -s /Applications "$stage/Applications"
/usr/bin/hdiutil create -volname Mica -srcfolder "$stage" -ov -format UDZO "$dmg"
if [[ $identity != - ]]; then
    codesign --force --sign "$identity" "$dmg"
    codesign --verify --strict "$dmg"
fi
echo "Mica-macOS-arm64.dmg: $(stat -f %z "$dmg") bytes"
shasum -a 256 "$dmg"
