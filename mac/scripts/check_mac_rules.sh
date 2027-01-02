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
import plistlib
import re
import subprocess
import sys
import tempfile
from pathlib import Path
from urllib.parse import urlsplit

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

tests = ("LegacySelfTests", "AnnotationRegressionChecks", "PinSelfTests", "OcrSelfTests",
         "ScrollSelfTests", "RecordSelfTests", "QualitySelfTests", "S8ASelfTests", "S8BSelfTests",
         "S8CSelfTests", "S9ASelfTests", "S9BSelfTests", "S9CSelfTests")
for name in tests:
    path = Path("Mica/App", name + ".swift")
    lines = path.read_text().strip().splitlines()
    if lines[0] != "#if MICA_SELF_TEST" or lines[-1] != "#endif":
        sys.exit(f"Mac rules: unguarded test source: {path}")
for path in (Path("Mica/App/AppDelegate.swift"), Path("Mica/App/main.swift")):
    guarded = False
    for line in path.read_text().splitlines():
        if line.strip() == "#if MICA_SELF_TEST":
            guarded = True
        if line.strip() in {"#else", "#endif"}:
            guarded = False
        if not guarded and re.search(r"--measure-s|--self-test|runSelfTests\(", line):
            sys.exit(f"Mac rules: test dispatch outside MICA_SELF_TEST: {path}: {line}")
build = Path("scripts/build_app.sh").read_text()
if not re.search(r'if \[\[ \$selftest == 1 \]\]; then\s+app=build/mac/selftest\.noindex/Mica\.app\s+[^\n]*\s+compile\+=\(-Xswiftc -DMICA_SELF_TEST\)', build):
    sys.exit("Mac rules: self-test build must be isolated under selftest.noindex")
if build.count("-DMICA_SELF_TEST") != 1:
    sys.exit("Mac rules: unexpected self-test define")
print(f"Self-test isolation OK: {len(tests)} files, release + selftest.noindex")

features = ("Capture", "Overlay", "Annotate", "Pin", "OCR", "Scroll", "Record", "Hotkeys", "Settings", "Ruler", "Shelf", "Translate", "CLI")
folders = {p.name for p in Path("Mica").iterdir() if p.is_dir()}
if folders != set(features) | {"App", "Core", "Resources"}:
    sys.exit(f"Mac rules: unexpected Mica folders: {sorted(folders)}")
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
        if feature in {"Ruler", "Shelf", "Hotkeys"}:
            for path in feature_sources:
                if sources[path] & {"Timer", "DispatchSourceTimer", "makeTimerSource", "NSTimer"}:
                    sys.exit(f"Mac rules: polling timer in event-driven {feature}: {path}")
        subprocess.run(["swiftc", "-typecheck", *flags, "-I", tmp, "-I", "../src/shared",
                        *core, *feature_sources], check=True)
        print(f"Typecheck OK: Core + {feature}")
print(f"Feature isolation OK: {len(features)} independent directories, no peer references")

translation = {p.name: comments.sub(" ", p.read_text()) for p in Path("Mica/Translate").rglob("*.swift")}
contracts = comments.sub(" ", Path("Mica/Core/TranslateContracts.swift").read_text())
settings = comments.sub(" ", Path("Mica/Settings/TranslateSettingsView.swift").read_text())
store = translation["TranslateStore.swift"]
client = translation["TranslateClient.swift"]
code = "\n".join([*translation.values(), contracts, settings])
if re.search(r"\bUserDefaults\b|\bdefaults\s*\.|\b(?:print|NSLog|os_log|Logger)\s*\(", code):
    sys.exit("Mac rules: no UserDefaults or logging in translation code")
for name, allowed in {
    "TranslateService": {"id", "kind", "name", "endpoint", "model", "account", "authHeader", "optionsJSON", "timeout"},
    "TranslatePreferences": {"defaultServiceID", "sourceLanguage", "targetLanguage", "services"},
}.items():
    body = re.search(rf"struct {name}: Codable[^{{]*\{{(.*?)^\}}", contracts, re.M | re.S)
    if not body or set(re.findall(r"\b(?:var|let)\s+(\w+)[^{}\n]*$", body[1], re.M)) != allowed:
        sys.exit(f"Mac rules: unexpected persisted fields in {name}")
if (len(re.findall(r"\bJSONEncoder\b", code)) != 2 or len(re.findall(r"\bJSONSerialization\b", code)) != 2
        or not re.search(r"let data\s*=\s*try JSONEncoder\(\)\.encode\(updated\)", store)
        or not re.search(r"try data\.write\(to: fileURL, options: \.atomic\)", store)
        or len(re.findall(r"\.write\s*\(", code)) != 1
        or re.search(r"\b(?:secret|password|apiKey|testKey)\b[^{}\n]*:.*\bCodable\b|func encode\s*\(", code)
        or not re.search(r"JSONEncoder\(\)\.encode\(raw\)", client)
        or "JSONSerialization.data(withJSONObject: payload)" not in client
        or "JSONSerialization.data(withJSONObject: texts.map" not in client
        or re.search(r"(?:payload|httpBody|optionsJSON)[^\n]*=\s*(?:key|secret|testKey)\b", code)):
    sys.exit("Mac rules: translation JSON or file write outside the approved non-secret schema")
print("Translation storage OK: Keychain only, no defaults/logging, allowlisted JSON fields and atomic write")

compact = re.sub(r"\s+", "", client)
required = (
    "letconfiguration=URLSessionConfiguration.ephemeral", "configuration.urlCache=nil",
    "configuration.requestCachePolicy=.reloadIgnoringLocalCacheData", "configuration.httpCookieStorage=nil",
    "configuration.httpShouldSetCookies=false", "configuration.urlCredentialStorage=nil",
    "letredirect=TranslateNoRedirect()", "classTranslateNoRedirect:NSObject,URLSessionDataDelegate",
    "willPerformHTTPRedirection", "completionHandler(nil)",
    "letsession=URLSession(configuration:configuration,delegate:redirect,delegateQueue:nil)",
    "defer{session.finishTasksAndInvalidate()}", "session.dataTask(with:request)",
    "(200..<300).contains(response.statusCode)", "response.expectedContentLength<=Self.responseLimit",
    "data.count<=Self.responseLimit-body.count", "dataTask.cancel()", "responseLimit=2*1024*1024",
)
if (any(part not in compact for part in required)
        or len(re.findall(r"\bURLSession\s*(?:\(|\.(?!ResponseDisposition\b))", code)) != 1
        or len(re.findall(r"\b(?:dataTask|downloadTask|uploadTask|webSocketTask)\s*\(", code)) != 1
        or not re.search(r"willPerformHTTPRedirection[^{]+\{[^}]*completionHandler\(nil\)\s*\}", client)):
    sys.exit("Mac rules: translation requests require one ephemeral session, NoRedirect and a bounded response")
print("Translation transport OK: ephemeral, no cache/cookie/credentials, NoRedirect, bounded bytes, invalidation")

info = plistlib.loads(Path("Mica/Resources/Info.plist").read_bytes())
ats = info.get("NSAppTransportSecurity", {})
if (info.get("NSLocalNetworkUsageDescription") !=
        "Mica connects to the translation service you configured on your local network."
        or ats.get("NSAllowsArbitraryLoads") is not True):
    sys.exit("Mac rules: custom HTTP and local translation need a privacy message and ATS configuration")
domains = info["NSAppTransportSecurity"]["NSExceptionDomains"]
if any(domains.get(host, {"unexpected": True}) != {} for host in (
    "index-translate.bilibili.com", "translate.googleapis.com", "openapi.youdao.com",
    "fanyi-api.baidu.com", "api.cognitive.microsofttranslator.com", "api.openai.com", "example.com"
)) or any(domains.get(host) != {"NSIncludesSubdomains": True} for host in (
    "github.com", "githubusercontent.com"
)):
    sys.exit("Mac rules: exception domains must keep default ATS for all fixed HTTPS hosts")
for path in Path("Mica").rglob("*.swift"):
    if path.stem in tests:
        continue
    for url in re.findall(r'"(https?://[^"]+)"', path.read_text()):
        host = urlsplit(url).hostname
        if not url.startswith("https://") or not any(
            (name == host and not policy) or
            (policy == {"NSIncludesSubdomains": True} and (host == name or host.endswith("." + name)))
            for name, policy in domains.items()
        ):
            sys.exit(f"Mac rules: fixed URL missing default ATS protection: {path} {host}")
print("Translation hosts OK: privacy usage string present, fixed service/update hosts retain default ATS")
PY
while IFS= read -r -d '' file; do
    if [[ $(plutil -extract 'com\.apple\.security\.app-sandbox' raw "$file" 2>/dev/null) == true ]]; then
        fail "App Sandbox enabled in $file"
    fi
done < <(find Mica OCRProtocol OCRService -name '*.entitlements' -print0)
python3 - <<'PY'
import plistlib
import re
import shlex
from pathlib import Path

source = Path("../src/core/common.h").read_text(encoding="utf-8")
match = re.search(r'^#define MICA_VERSION L"([^"]+)"', source, re.M)
if not match:
    raise SystemExit("Mac rules: MICA_VERSION missing from common.h")
expected = match.group(1)
for label, path in (("main", Path("Mica/Resources/Info.plist")),
                    ("XPC", Path("OCRService/Resources/Info.plist"))):
    with path.open("rb") as stream:
        values = plistlib.load(stream)
    for key in ("CFBundleShortVersionString", "CFBundleVersion"):
        if values.get(key) != expected:
            raise SystemExit(f"Mac rules: {label} {key}={values.get(key)!r}, expected {expected}")
print(f"Mac version OK: main + XPC {expected}")
flags = {"--apple-id": "APPLE_ID", "--team-id": "APPLE_TEAM_ID", "--password": "APPLE_APP_PASSWORD",
         "--keychain-profile": "MICA_NOTARY_PROFILE", "--sign": "identity", "-s": "identity"}
for path in (Path("scripts/build_app.sh"), Path("scripts/package_dmg.sh")):
    text = path.read_text(encoding="utf-8").replace("\\\n", " ")
    if re.search(r"\b(?:[0-9A-Fa-f]{40}|[0-9A-Fa-f]{64})\b|-----BEGIN .*PRIVATE KEY-----", text):
        raise SystemExit(f"Mac rules: key or certificate fingerprint in {path}")
    for line in text.splitlines():
        tokens = shlex.split(line, comments=True)
        for index, token in enumerate(tokens):
            key, equal, value = token.partition("=")
            if key in flags and (key != "-s" or "codesign" in tokens):
                value = (value if equal else tokens[index + 1]).rstrip(")")
                if value in ("$" + flags[key], "${" + flags[key] + "}"):
                    continue
            elif key == "identity" and value == "${MICA_SIGN_IDENTITY:--}":
                continue
            elif not equal or (key not in flags.values() and key != "MICA_SIGN_IDENTITY"):
                continue
            raise SystemExit(f"Mac rules: hard-coded signing or notarization argument {key} in {path}")
print("Mac signing OK: credentials from environment only")
PY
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
