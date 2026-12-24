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
python3 tools/gen/gen_mac_strings.py --out "$app/Contents/Resources"

iconset=build/mac/AppIcon.iconset
mkdir -p "$iconset"
for size in 16 32 128 256; do
    /usr/bin/sips -z "$size" "$size" pics/icon.png --out "$iconset/icon_${size}x${size}.png" >/dev/null
    /usr/bin/sips -z "$((size * 2))" "$((size * 2))" pics/icon.png --out "$iconset/icon_${size}x${size}@2x.png" >/dev/null
done
/usr/bin/iconutil -c icns "$iconset" -o "$app/Contents/Resources/AppIcon.icns"

codesign --force --sign "${MICA_SIGN_IDENTITY:--}" "$app"
codesign --verify --strict "$app"
lipo -archs "$app/Contents/MacOS/Mica"
du -sh "$app"
