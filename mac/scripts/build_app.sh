#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."

extra_apps=""
while IFS= read -r -d '' found; do
    [[ $found == ./build/mac/Mica.app ]] || extra_apps+=$'\n  '"$found"
done < <(find . \( -name '.git' -o -name '.build' -o -name '*.noindex' \) -prune -o -name '*.app' -print0 -prune)
if [[ -n $extra_apps ]]; then
    echo "Unexpected Spotlight-indexed .app bundle(s) outside *.noindex/:$extra_apps" >&2
    echo "Remove them or place temporary/probe bundles under a *.noindex/ directory." >&2
    exit 1
fi

swift build --package-path mac -c release --product Mica -Xswiftc -warnings-as-errors -Xlinker -dead_strip
swift build --package-path mac -c release --product MicaOCRService -Xswiftc -warnings-as-errors -Xlinker -dead_strip
bin=$(swift build --package-path mac -c release --show-bin-path)
app=build/mac/Mica.app
xpc="$app/Contents/XPCServices/io.github.dark-hxx.Mica.OCRService.xpc"
for product in Mica MicaOCRService; do
    [[ $(lipo -archs "$bin/$product") == arm64 ]] || { echo "Expected arm64: $product" >&2; exit 1; }
done
mkdir -p "$xpc/Contents/MacOS"
cp "$bin/MicaOCRService" "$xpc/Contents/MacOS/"
cp mac/OCRService/Resources/Info.plist "$xpc/Contents/"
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

report_size() {
    echo "$1: $(du -sk "$app" | cut -f1) KiB, $(find "$app" -type f -exec stat -f %z {} + | awk '{n+=$1} END{print n}') bytes"
    stat -f '%N: %z bytes' "$app/Contents/MacOS/Mica" "$xpc/Contents/MacOS/MicaOCRService"
}
report_size "Before strip"
strip -x "$xpc/Contents/MacOS/MicaOCRService" "$app/Contents/MacOS/Mica"
report_size "After strip"
codesign --force --sign "${MICA_SIGN_IDENTITY:--}" "$xpc"
codesign --force --sign "${MICA_SIGN_IDENTITY:--}" "$app"
codesign --verify --strict "$xpc"
codesign --verify --deep --strict "$app"
links=$(otool -L "$app/Contents/MacOS/Mica")
[[ $links != *Vision.framework* ]] || { echo "Mica links Vision" >&2; exit 1; }
echo "Mica + MicaOCRService: arm64, signatures OK, no Vision in Mica"
du -sk "$app"
