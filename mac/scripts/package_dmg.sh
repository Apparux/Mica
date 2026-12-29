#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
bash mac/scripts/build_app.sh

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

rm -rf "$stage"
mkdir "$stage"
trap '"$lsregister" -u "$stage/Mica.app" >/dev/null 2>&1 || true; rm -rf "$stage"' EXIT
ditto "$app" "$stage/Mica.app"
ln -s /Applications "$stage/Applications"
/usr/bin/hdiutil create -volname Mica -srcfolder "$stage" -ov -format UDZO "$dmg"
if [[ $identity != - ]]; then
    codesign --force --sign "$identity" "$dmg"
    codesign --verify --strict "$dmg"
fi
echo "Mica-macOS-arm64.dmg: $(stat -f %z "$dmg") bytes"
shasum -a 256 "$dmg"
