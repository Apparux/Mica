#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."

release=build/mac/Mica.app
app=$release
selftest=${MICA_SELFTEST_BUNDLE:-0}
case "$*" in
    --selftest) selftest=1 ;;
    "") ;;
    *) echo "Usage: $0 [--selftest]" >&2; exit 64 ;;
esac
package=(--package-path mac -c release)
compile=(-Xswiftc -warnings-as-errors -Xlinker -dead_strip)
if [[ $selftest == 1 ]]; then
    app=build/mac/selftest.noindex/Mica.app
    package+=(--scratch-path "$PWD/build/mac/selftest-swift")
    compile+=(-Xswiftc -DMICA_SELF_TEST)
fi
rights=""
cleanup() {
    local result=$?
    if [[ -n $rights ]]; then rm -f "$rights"; fi
    # On success the invoking test runner owns the bundle until its EXIT trap.
    if [[ $selftest == 1 && $result != 0 ]]; then
        /System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister -u "$app" >/dev/null 2>&1 || true
        rm -rf build/mac/selftest.noindex
    fi
}
trap cleanup EXIT

extra_apps=""
while IFS= read -r -d '' found; do
    [[ $found == ./build/mac/Mica.app ]] || extra_apps+=$'\n  '"$found"
done < <(find . \( -name '.git' -o -name '.build' -o -name '*.noindex' \) -prune -o -name '*.app' -print0 -prune)
if [[ -n $extra_apps ]]; then
    echo "Unexpected Spotlight-indexed .app bundle(s) outside *.noindex/:$extra_apps" >&2
    echo "Remove them or place temporary/probe bundles under a *.noindex/ directory." >&2
    exit 1
fi

swift build "${package[@]}" --product Mica "${compile[@]}"
swift build "${package[@]}" --product MicaOCRService "${compile[@]}"
bin=$(swift build "${package[@]}" --show-bin-path)
xpc="$app/Contents/XPCServices/io.github.dark-hxx.Mica.OCRService.xpc"
for product in Mica MicaOCRService; do
    [[ $(lipo -archs "$bin/$product") == arm64 ]] || { echo "Expected arm64: $product" >&2; exit 1; }
done
rm -rf "$app/Contents/_CodeSignature" "$xpc/Contents/_CodeSignature"
mkdir -p "$xpc/Contents/MacOS"
cp "$bin/MicaOCRService" "$xpc/Contents/MacOS/"
cp mac/OCRService/Resources/Info.plist "$xpc/Contents/"
mkdir -p "$app/Contents/MacOS"
cp "$bin/Mica" "$app/Contents/MacOS/Mica"
cp mac/Mica/Resources/Info.plist "$app/Contents/Info.plist"
python3 tools/gen/gen_mac_strings.py --out "$app/Contents/Resources"
cp skills/mica/SKILL.md "$app/Contents/Resources/SKILL.md"

iconset=build/mac/AppIcon.iconset
mkdir -p "$iconset"
for size in 16 32 128 256; do
    /usr/bin/sips -z "$size" "$size" pics/icon.png --out "$iconset/icon_${size}x${size}.png" >/dev/null
    /usr/bin/sips -z "$((size * 2))" "$((size * 2))" pics/icon.png --out "$iconset/icon_${size}x${size}@2x.png" >/dev/null
done
/usr/bin/iconutil -c icns "$iconset" -o "$app/Contents/Resources/AppIcon.icns"

report_size() {
    local bundle=${2:-$app}
    echo "$1: $(du -sk "$bundle" | cut -f1) KiB, $(find "$bundle" -type f -exec stat -f %z {} + | awk '{n+=$1} END{print n}') bytes"
    stat -f '%N: %z bytes' "$bundle/Contents/MacOS/Mica" "$bundle"/Contents/XPCServices/*.xpc/Contents/MacOS/MicaOCRService
}
report_size "Before strip"
strip -x "$xpc/Contents/MacOS/MicaOCRService" "$app/Contents/MacOS/Mica"
report_size "After strip"
identity=${MICA_SIGN_IDENTITY:--}
hardened=${MICA_HARDENED_RUNTIME:-0}
if [[ $identity == "Developer ID Application:"* ]]; then hardened=1; fi
if [[ ${MICA_NOTARIZE:-0} == 1 ]]; then
    [[ $identity == "Developer ID Application:"* ]] || {
        echo "MICA_NOTARIZE=1 requires MICA_SIGN_IDENTITY to be a Developer ID Application identity" >&2
        exit 1
    }
    hardened=1
fi
sign_flags=(--force --sign "$identity")
if [[ $hardened == 1 ]]; then sign_flags+=(--options runtime --timestamp); fi
codesign "${sign_flags[@]}" "$xpc"
if [[ $hardened == 1 ]]; then
    rights=$(mktemp)
    plutil -create xml1 "$rights"
    plutil -insert 'com\.apple\.security\.device\.audio-input' -bool true "$rights"
    sign_flags+=(--entitlements "$rights")
fi
codesign "${sign_flags[@]}" "$app"
codesign --verify --strict "$xpc"
codesign --verify --deep --strict "$app"
for bundle in "$xpc" "$app"; do
    entitlements=$(codesign -d --entitlements - "$bundle" 2>/dev/null)
    [[ $entitlements != *com.apple.security.app-sandbox* ]] || { echo "Sandbox in $bundle" >&2; exit 1; }
done
[[ -z $(find "$app" -iname '*probe*' -print -quit) ]] || { echo "Probe in $app" >&2; exit 1; }
links=$(otool -L "$app/Contents/MacOS/Mica")
[[ $links != *Vision.framework* ]] || { echo "Mica links Vision" >&2; exit 1; }
echo "Mica + MicaOCRService: arm64, signatures OK, no Sandbox or probes, no Vision in Mica"
echo "Hardened Runtime: $([[ $hardened == 1 ]] && echo enabled || echo disabled)"
if [[ -x $release/Contents/MacOS/Mica ]]; then report_size "Release signed" "$release"; fi
if [[ $selftest == 1 ]]; then report_size "Self-test signed"; fi
