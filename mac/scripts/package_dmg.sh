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
markers='SelfTests|AnnotationRegressionChecks|SELF_TEST_OK|DESKTOP_OK|--self-test|--measure-s[0-9]|measureEditing|checkS[1-8][A-Z]'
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
trap '"$lsregister" -u "$stage/Mica.app" >/dev/null 2>&1 || true; rm -rf "$stage"' EXIT
ditto "$app" "$stage/Mica.app"
ln -s /Applications "$stage/Applications"
/usr/bin/hdiutil create -volname Mica -srcfolder "$stage" -ov -format UDZO "$dmg"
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
