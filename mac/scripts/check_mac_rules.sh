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

reject 'SwiftUI|NSHostingView|MicaProbes|Probes/' Mica OCRProtocol OCRService
reject 'import[[:space:]]+Vision' Mica OCRProtocol
reject 'import[[:space:]]+(AppKit|MicaCore)' OCRService OCRProtocol
reject 'SwiftUI|NSHostingView|import[[:space:]]+Mica([^[:alnum:]_]|$)|Mica/' Probes
reject 'https?://|url[[:space:]]*:|unsafeFlags' Package.swift
python3 ../tools/gen/gen_mac_strings.py --check
python3 - <<'PY'
import json
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

for root, dirs, files in os.walk(".."):
    dirs[:] = [d for d in dirs if d not in {".git", ".build", "build", ".workflow"}]
    for name in dirs + files:
        if name.lower().endswith((".lproj", ".icns", ".p12", ".pem")):
            sys.exit(f"Mac rules: forbidden source artifact: {root}/{name}")

for root, dirs, files in os.walk(".."):
    kept = []
    for name in dirs:
        if name in {".git", ".build", ".workflow"} or name.endswith(".noindex"):
            continue
        rel = Path(root, name).relative_to("..")
        if name.endswith(".app"):
            if rel != Path("build/mac/Mica.app"):
                sys.exit(
                    f"Mac rules: unexpected Spotlight-indexed app bundle: {rel} "
                    "(remove it or place temporary/probe bundles under a *.noindex/ directory)"
                )
            continue
        kept.append(name)
    for name in files:
        if name.endswith(".app"):
            rel = Path(root, name).relative_to("..")
            sys.exit(
                f"Mac rules: unexpected Spotlight-indexed app bundle: {rel} "
                "(remove it or place temporary/probe bundles under a *.noindex/ directory)"
            )
    dirs[:] = kept

features = ("Capture", "Overlay", "Annotate", "Pin", "OCR", "Scroll", "Record", "Hotkeys", "Settings")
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

package = json.loads(subprocess.check_output(["swift", "package", "dump-package"]))
if package["swiftLanguageVersions"] != ["5"] or package["platforms"][0]["version"] != "14.0":
    sys.exit("Mac rules: expected Swift 5, macOS 14")
deps = package["dependencies"]
if len(deps) != 1 or deps[0]["fileSystem"][0]["path"] != str(Path("..").resolve()):
    sys.exit("Mac rules: only the root package is allowed")
targets = {
    "Mica": ("Mica", "executable", ["MicaCore", "MicaOCRProtocol"]),
    "MicaProbes": ("Probes", "executable", ["MicaCore"]),
    "MicaOCRService": ("OCRService", "executable", ["MicaOCRProtocol"]),
    "MicaOCRProtocol": ("OCRProtocol", "regular", []),
}
for target in package["targets"]:
    name = target["name"]
    dependencies = [next(iter(d.values()))[0] for d in target["dependencies"]]
    if targets.pop(name, None) != (target["path"], target["type"], dependencies):
        sys.exit(f"Mac rules: unexpected target, path or dependencies for {name}")
    settings = json.dumps(target["settings"])
    if name in {"Mica", "MicaOCRProtocol"} and "Vision" in settings:
        sys.exit(f"Mac rules: {name} links Vision")
    if name.startswith("MicaOCR") and "AppKit" in settings:
        sys.exit(f"Mac rules: {name} links AppKit")
if targets:
    sys.exit(f"Mac rules: missing targets {list(targets)}")

core = sorted(Path("Mica/Core").rglob("*.swift"))
flags = ["-swift-version", "5", "-target", "arm64-apple-macos14.0"]
with tempfile.TemporaryDirectory() as tmp:
    subprocess.run(["swiftc", "-emit-module", "-module-name", "MicaOCRProtocol", *flags,
                    *Path("OCRProtocol").glob("*.swift"), "-emit-module-path",
                    Path(tmp, "MicaOCRProtocol.swiftmodule")], check=True)
    for feature in features:
        feature_sources = sorted(path for path in sources if path.parts[1] == feature)
        if not feature_sources:
            sys.exit(f"Mac rules: no sources for {feature}")
        subprocess.run(["swiftc", "-typecheck", *flags, "-I", tmp, "-I", "../src/shared",
                        *core, *feature_sources], check=True)
        print(f"Typecheck OK: Core + {feature}")
PY
while IFS= read -r -d '' file; do
    if [[ $(plutil -extract 'com\.apple\.security\.app-sandbox' raw "$file" 2>/dev/null) == true ]]; then
        fail "App Sandbox enabled in $file"
    fi
done < <(find Mica OCRProtocol OCRService -name '*.entitlements' -print0)
plist=Mica/Resources/Info.plist
[[ $(plutil -extract CFBundleIdentifier raw "$plist") == io.github.dark-hxx.Mica ]] || fail "bundle ID"
[[ $(plutil -extract LSUIElement raw -expect bool "$plist") == true ]] || fail "LSUIElement"
[[ $(plutil -extract LSMinimumSystemVersion raw "$plist") == 14.0 ]] || fail "minimum system version"
[[ -n $(plutil -extract NSMicrophoneUsageDescription raw -expect string "$plist") ]] || fail "microphone usage description"
plist=OCRService/Resources/Info.plist
[[ $(plutil -extract CFBundleIdentifier raw "$plist") == io.github.dark-hxx.Mica.OCRService ]] || fail "XPC ID"
[[ $(plutil -extract CFBundleExecutable raw "$plist") == MicaOCRService ]] || fail "XPC executable"
[[ $(plutil -extract CFBundlePackageType raw "$plist") == 'XPC!' ]] || fail "XPC package type"
[[ $(plutil -extract XPCService.ServiceType raw "$plist") == Application ]] || fail "XPC service type"
[[ $(plutil -extract LSMinimumSystemVersion raw "$plist") == 14.0 ]] || fail "XPC minimum system version"
echo "Mac rules OK"
