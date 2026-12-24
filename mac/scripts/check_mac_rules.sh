#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."

fail() { echo "Mac rules: $*" >&2; exit 1; }
reject() {
    local pattern=$1
    shift
    if grep -rnE "$pattern" "$@"; then fail "forbidden reference"
    else [[ $? == 1 ]] || fail "could not check $*"; fi
}

reject 'SwiftUI|NSHostingView|MicaProbes|Probes/' Mica
reject 'SwiftUI|NSHostingView|import[[:space:]]+Mica([^[:alnum:]_]|$)|Mica/' Probes
reject 'https?://|url[[:space:]]*:|unsafeFlags' Package.swift
while IFS= read -r -d '' file; do
    if [[ $(plutil -extract 'com\.apple\.security\.app-sandbox' raw "$file" 2>/dev/null) == true ]]; then
        fail "App Sandbox enabled in $file"
    fi
done < <(find Mica -name '*.entitlements' -print0)
manifest=$(swift package dump-package)
field() { plutil -extract "$1" raw - <<< "$manifest"; }
[[ $(field swiftLanguageVersions.0) == 5 ]] || fail "expected Swift 5"
[[ $(field platforms.0.version) == 14.0 ]] || fail "expected macOS 14"
[[ $(field dependencies) == 1 && $(field dependencies.0.fileSystem.0.path) == "$(cd .. && pwd -P)" ]] ||
    fail "only the root package is allowed"
[[ $(field targets) == 2 ]] || fail "expected two executable targets"
for index in 0 1; do
    target=targets.$index
    case "$(field "$target.name")/$(field "$target.path")" in
        Mica/Mica|MicaProbes/Probes) ;;
        *) fail "unexpected target or source path" ;;
    esac
    [[ $(field "$target.dependencies") == 1 && $(field "$target.dependencies.0.product.0") == MicaCore ]] ||
        fail "targets may only depend on MicaCore"
done
plist=Mica/Resources/Info.plist
[[ $(plutil -extract CFBundleIdentifier raw "$plist") == io.github.dark-hxx.Mica ]] || fail "bundle ID"
[[ $(plutil -extract LSUIElement raw -expect bool "$plist") == true ]] || fail "LSUIElement"
[[ $(plutil -extract LSMinimumSystemVersion raw "$plist") == 14.0 ]] || fail "minimum system version"
echo "Mac rules OK"
