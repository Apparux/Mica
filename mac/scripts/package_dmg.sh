#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
MICA_SELFTEST_BUNDLE=0 bash mac/scripts/build_app.sh

app=build/mac/Mica.app
xpc="$app/Contents/XPCServices/io.github.dark-hxx.Mica.OCRService.xpc"
service="$xpc/Contents/MacOS/MicaOCRService"
stage=build/mac/dmg-stage.noindex
dmg=build/mac/Mica-macOS-arm64.dmg
lsregister=/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister
identity=${MICA_SIGN_IDENTITY:--}
size=$(du -sk "$app" | cut -f1)
echo "Mica.app: $size KiB"
((size <= 5120)) || { echo "Mica.app exceeds 5 MiB" >&2; exit 1; }
[[ $(lipo -archs "$app/Contents/MacOS/Mica") == arm64 ]]
[[ -x "$service" ]]
[[ $(lipo -archs "$service") == arm64 ]]
links=$(otool -L "$app/Contents/MacOS/Mica")
[[ $links != *Vision.framework* ]] || { echo "Mica links Vision" >&2; exit 1; }
logical=$(python3 - "$app" <<'PY'
from pathlib import Path
import sys

print(sum(path.stat().st_size for path in Path(sys.argv[1]).rglob("*") if path.is_file()))
PY
)
echo "Mica.app logical files: $logical bytes"
((logical <= 5242880)) || { echo "Mica.app files exceed 5 MiB" >&2; exit 1; }
codesign --verify --strict "$xpc"
codesign --verify --deep --strict "$app"

binary="$app/Contents/MacOS/Mica"
symbols=$(nm "$binary")
literals=$(strings -a "$binary")
markers='SelfTests|AnnotationRegressionChecks|SELF_TEST_OK|DESKTOP_OK|--self-test|--measure-s[0-9]|measureEditing|checkS[1-9][A-Z]'
if [[ $symbols =~ $markers || $literals =~ $markers ]]; then
    echo "Self-test marker in production executable: ${BASH_REMATCH[0]}" >&2
    exit 1
fi
unset symbols literals
result=0
message=$("$binary" --self-test s1a 2>&1) || result=$?
[[ $result == 64 && $message == "Unsupported option" ]] || {
    echo "Expected rejection of --self-test s1a, got $result $message" >&2
    exit 1
}
echo "Release: nm + strings clean, --self-test s1a rejected (exit $result)"

rm -rf "$stage"
mkdir "$stage"
work="$PWD/build/mac/dmg-$$.noindex"
mkdir "$work"
mount="$work/volume"
detach() {
    "$lsregister" -u "$mount/Mica.app" >/dev/null 2>&1 || true
    hdiutil detach "$mount" -quiet || hdiutil detach "$mount" -force -quiet
}
cleanup() {
    if [[ -d $mount/Mica.app ]]; then detach; fi
    "$lsregister" -u "$stage/Mica.app" >/dev/null 2>&1 || true
    rm -rf "$work" "$stage"
}
trap cleanup EXIT
ditto "$app" "$stage/Mica.app"
ln -s /Applications "$stage/Applications"
mkdir "$stage/.background"
swift - "$stage/.background/install.tiff" <<'SWIFT'
import AppKit
let rep = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: 1120, pixelsHigh: 640,
    bitsPerSample: 8, samplesPerPixel: 4, hasAlpha: true, isPlanar: false,
    colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 32)!
let ctx = NSGraphicsContext(bitmapImageRep: rep)!.cgContext
ctx.scaleBy(x: 2, y: 2)
let colors = [NSColor(red: 0.92, green: 0.96, blue: 1, alpha: 1).cgColor, NSColor.white.cgColor]
let gradient = CGGradient(colorsSpace: CGColorSpaceCreateDeviceRGB(), colors: colors as CFArray, locations: nil)!
ctx.drawLinearGradient(gradient, start: .zero, end: CGPoint(x: 560, y: 320), options: [])
ctx.setLineCap(.round)
ctx.setLineJoin(.round)
ctx.setLineWidth(7)
ctx.setStrokeColor(NSColor(red: 0.18, green: 0.46, blue: 0.87, alpha: 1).cgColor)
ctx.addLines(between: [CGPoint(x: 238, y: 176), CGPoint(x: 322, y: 176)])
ctx.addLines(between: [CGPoint(x: 304, y: 194), CGPoint(x: 322, y: 176), CGPoint(x: 304, y: 158)])
ctx.strokePath()
rep.size = NSSize(width: 560, height: 320)
try rep.tiffRepresentation!.write(to: URL(fileURLWithPath: CommandLine.arguments[1]))
SWIFT

layout() {
    hdiutil create -quiet -volname Mica -srcfolder "$stage" -fs HFS+ -format UDRW "$work/rw.dmg" || return 1
    hdiutil attach -quiet -nobrowse -mountpoint "$mount" "$work/rw.dmg" || return 1
    python3 - "$mount" <<'PY' || return 1
import subprocess
import sys

script = "\n".join([
    'on run argv',
    '    set volumeAlias to (POSIX file (item 1 of argv)) as alias',
    '    set installBackground to (POSIX file ((item 1 of argv) & "/.background/install.tiff")) as alias',
    '    tell application "Finder"',
    '        set installWindow to make new Finder window to volumeAlias',
    '        set root to target of installWindow',
    '        tell installWindow',
    '            set current view to icon view',
    '            set toolbar visible to false',
    '            set statusbar visible to false',
    '            set bounds to {160, 160, 720, 480}',
    '            set opts to the icon view options of installWindow',
    '            set arrangement of opts to not arranged',
    '            set icon size of opts to 104',
    '            set background picture of opts to installBackground',
    '        end tell',
    '        set position of item "Mica.app" of root to {138, 144}',
    '        set position of item "Applications" of root to {422, 144}',
    '        update root without registering applications',
    '        delay 1',
    '        close installWindow',
    '    end tell',
    'end run',
])
subprocess.run(["/usr/bin/osascript", "-", sys.argv[1]], input=script, text=True, timeout=12, check=True)
PY
    [[ -f $mount/.DS_Store ]] || return 1
    detach || return 1
    hdiutil convert "$work/rw.dmg" -format UDZO -ov -o "$dmg" -quiet
}
if [[ ${MICA_DMG_HEADLESS:-0} != 1 ]] && pgrep -xu "$UID" Finder >/dev/null && layout 2>"$work/layout.log"; then
    echo "DMG layout: Finder"
else
    if [[ -d $mount/Mica.app ]]; then detach; fi
    hdiutil create -volname Mica -srcfolder "$stage" -ov -format UDZO "$dmg"
fi
if [[ $identity != - ]]; then
    dmg_sign=(--force --sign "$identity")
    if [[ $identity == "Developer ID Application:"* || ${MICA_NOTARIZE:-0} == 1 ]]; then
        dmg_sign+=(--timestamp)
    fi
    codesign "${dmg_sign[@]}" "$dmg"
    codesign --verify --strict "$dmg"
fi
if [[ ${MICA_NOTARIZE:-0} == 1 ]]; then
    if [[ -n ${MICA_NOTARY_PROFILE:-} ]]; then
        xcrun notarytool submit "$dmg" --keychain-profile "$MICA_NOTARY_PROFILE" --wait
    elif [[ -n ${APPLE_ID:-} && -n ${APPLE_TEAM_ID:-} && -n ${APPLE_APP_PASSWORD:-} ]]; then
        xcrun notarytool submit "$dmg" --apple-id "$APPLE_ID" --team-id "$APPLE_TEAM_ID" \
            --password "$APPLE_APP_PASSWORD" --wait
    else
        echo "MICA_NOTARIZE=1 requires MICA_NOTARY_PROFILE or APPLE_ID, APPLE_TEAM_ID and APPLE_APP_PASSWORD" >&2
        exit 1
    fi
    xcrun stapler staple "$dmg"
    xcrun stapler validate "$dmg"
    spctl -a -vv -t open --context context:primary-signature "$dmg"
else
    echo "Notarization skipped. Set MICA_NOTARIZE=1 and provide notary credentials to enable it."
fi
/usr/bin/hdiutil verify "$dmg"
echo "Mica-macOS-arm64.dmg: $(stat -f %z "$dmg") bytes"
shasum -a 256 "$dmg"
