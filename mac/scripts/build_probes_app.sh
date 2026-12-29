#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."

app=build/s0-probes/apps.noindex/MicaProbes.app
identifier=io.github.dark-hxx.Mica.probes
version=1
while (($#)); do
    value=${2-}
    case "$1" in
        --out) app=$value ;;
        --bundle-id) identifier=$value ;;
        --version) version=$value ;;
        *) echo "Unknown option: $1" >&2; exit 1 ;;
    esac
    [[ -n $value && $value != --* ]] || { echo "Missing value for $1" >&2; exit 1; }
    shift 2
done
[[ $version =~ ^[1-9][0-9]*$ && $identifier =~ ^[a-zA-Z0-9.-]+$ && $app == *.app ]] ||
    { echo "Expected a positive version, bundle ID and .app path" >&2; exit 1; }
[[ $app == *.noindex/* || $app == /tmp/* || $app == /private/tmp/* || ( -n ${TMPDIR:-} && $app == "${TMPDIR%/}"/* ) ]] ||
    { echo "Probe bundle must live under a *.noindex/ or system temp directory: $app" >&2; exit 1; }
[[ $identifier != io.github.dark-hxx.Mica ]] || { echo "Reserved Mica bundle ID" >&2; exit 1; }
plist="$app/Contents/Info.plist"
if [[ -e $app && ( ! -f $plist || $(plutil -extract CFBundleExecutable raw "$plist" 2>/dev/null) != MicaProbes ) ]]; then
    echo "Cannot verify MicaProbes in $plist. Refusing to overwrite $app" >&2
    exit 1
fi

swift build --package-path mac -c release --product MicaProbes
bin=$(swift build --package-path mac -c release --show-bin-path)
[[ $(lipo -archs "$bin/MicaProbes") == arm64 ]] || { echo "Expected arm64" >&2; exit 1; }
mkdir -p "$app/Contents/MacOS"
cp "$bin/MicaProbes" "$app/Contents/MacOS/MicaProbes"
plutil -create xml1 "$plist"
plutil -insert CFBundleIdentifier -string "$identifier" "$plist"
plutil -insert CFBundleName -string MicaProbes "$plist"
plutil -insert CFBundleExecutable -string MicaProbes "$plist"
plutil -insert CFBundlePackageType -string APPL "$plist"
plutil -insert CFBundleShortVersionString -string "0.0.$version" "$plist"
plutil -insert CFBundleVersion -string "$version" "$plist"
plutil -insert LSMinimumSystemVersion -string 14.0 "$plist"
plutil -insert LSUIElement -bool YES "$plist"
codesign --force --sign "${MICA_SIGN_IDENTITY:--}" "$app"
codesign --verify --strict "$app"
lipo -archs "$app/Contents/MacOS/MicaProbes"
du -sh "$app"
