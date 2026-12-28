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
python3 ../tools/gen/gen_mac_strings.py --check
python3 - <<'PY'
import os
import re
import subprocess
import sys
from pathlib import Path

for root, dirs, files in os.walk(".."):
    dirs[:] = [d for d in dirs if d not in {".git", ".build", "build", ".workflow"}]
    for name in dirs + files:
        if name.lower().endswith((".lproj", ".icns", ".p12", ".pem")):
            sys.exit(f"Mac rules: forbidden source artifact: {root}/{name}")

features = ("Capture", "Overlay", "Annotate", "Pin", "Hotkeys", "Settings")
declaration = re.compile(r"\b(?:class|struct|enum|protocol|actor)\s+(\w+)|[{}]")
comments = re.compile(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\])*"', re.S)
types = {feature: set() for feature in features}
sources = {}
for feature in features:
    for path in Path("Mica", feature).rglob("*.swift"):
        source = comments.sub(" ", path.read_text(encoding="utf-8"))
        sources[path] = set(re.findall(r"\w+", source))
        depth = 0
        for match in declaration.finditer(source):
            if depth == 0 and match[1]:
                types[feature].add(match[1])
            depth += (match[0] == "{") - (match[0] == "}")
for path, identifiers in sources.items():
    for owner, names in types.items():
        if owner != path.parts[1] and identifiers & names:
            sys.exit(f"Mac rules: {path} references {owner}: {sorted(identifiers & names)}")

core = sorted(Path("Mica/Core").rglob("*.swift"))
for feature in features:
    feature_sources = sorted(path for path in sources if path.parts[1] == feature)
    subprocess.run(["swiftc", "-typecheck", "-swift-version", "5", "-target", "arm64-apple-macos14.0",
                    "-I", "../src/shared", *core, *feature_sources], check=True)
    print(f"Typecheck OK: Core + {feature}")
PY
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
