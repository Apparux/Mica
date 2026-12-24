#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."

swift build --package-path mac -c release --product Mica
bin=$(swift build --package-path mac -c release --show-bin-path)
app=build/mac/Mica.app
[[ $(lipo -archs "$bin/Mica") == arm64 ]] || { echo "Expected arm64" >&2; exit 1; }
mkdir -p "$app/Contents/MacOS"
cp "$bin/Mica" "$app/Contents/MacOS/Mica"
cp mac/Mica/Resources/Info.plist "$app/Contents/Info.plist"
codesign --force --sign "${MICA_SIGN_IDENTITY:--}" "$app"
codesign --verify --strict "$app"
lipo -archs "$app/Contents/MacOS/Mica"
du -sh "$app"
