#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
dir=build/s7-metrics
[[ $# == 0 ]] || { echo "Usage: $0" >&2; exit 1; }
rm -rf "$dir"
lsregister=/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister
blank_dir="$dir/app.noindex"
blank="$blank_dir/BlankMenuApp.app/Contents"
cleanup_blank() {
    "$lsregister" -u "$blank_dir/BlankMenuApp.app" >/dev/null 2>&1 || true
    rm -rf "$blank_dir"
}
trap cleanup_blank EXIT
mkdir -p "$blank/MacOS"
cat > "$blank_dir/BlankMenuApp.swift" <<'SWIFT'
import AppKit
@MainActor final class Delegate: NSObject, NSApplicationDelegate {
    private let item = NSStatusBar.system.statusItem(withLength: NSStatusItem.squareLength)
    func applicationDidFinishLaunching(_ notification: Notification) {
        let icon = NSImage(systemSymbolName: "camera.viewfinder", accessibilityDescription: "Blank")
        icon?.isTemplate = true
        item.button?.image = icon
    }
}
MainActor.assumeIsolated {
    let app = NSApplication.shared
    app.setActivationPolicy(.accessory)
    let delegate = Delegate()
    app.delegate = delegate
    withExtendedLifetime(delegate) { app.run() }
}
SWIFT
cat > "$blank/Info.plist" <<'PLIST'
<plist version="1.0"><dict>
<key>CFBundleExecutable</key><string>BlankMenuApp</string>
<key>CFBundleIdentifier</key><string>io.github.dark-hxx.Mica.BlankMenuApp</string>
<key>CFBundlePackageType</key><string>APPL</string>
<key>LSUIElement</key><true/>
</dict></plist>
PLIST
swiftc -O -swift-version 5 -target arm64-apple-macos14.0 "$blank_dir/BlankMenuApp.swift" -o "$blank/MacOS/BlankMenuApp"
codesign --force --sign - "$blank_dir/BlankMenuApp.app"
python3 -u - "$dir" <<'PY' | tee "$dir/summary.txt"
import json
import os
import plistlib
import re
import statistics
import subprocess as sp
import sys
import time
from contextlib import contextmanager
from datetime import datetime
from pathlib import Path
from uuid import uuid4
root = Path(sys.argv[1])
app = Path("build/mac/Mica.app")
mica = app / "Contents/MacOS/Mica"
blank = root / "app.noindex/BlankMenuApp.app/Contents/MacOS/BlankMenuApp"
limit = 5 * 1024 * 1024
failed = []
def check(name, value, ok):
    print(f"{name}: {value} {'PASS' if ok else 'FAIL'}")
    if not ok:
        failed.append(name)
def pids(name):
    result = sp.run(["pgrep", "-x", name], text=True, capture_output=True)
    if result.returncode not in (0, 1):
        result.check_returncode()
    return [int(v) for v in result.stdout.split()]
def footprint(pid, tag=None):
    data = sp.check_output(["/usr/bin/footprint", "--format", "bytes", str(pid)], text=True)
    if tag:
        (root / f"{tag}_footprint.txt").write_text(data)
    match = re.search(r"phys_footprint:\s+(\d+) B", data)
    if match is None:
        raise SystemExit(f"cannot parse footprint: {data}")
    return int(match.group(1))
bindings = ()
if pids("Mica"):
    bindings = ("-hotkey", "Ctrl+Alt+Shift+7", "-pin_hotkey", "Ctrl+Alt+Shift+9")
    print("Mica already running, isolated capture/pin bindings:", *bindings)
@contextmanager
def launch(executable=mica, *args, stdin=None):
    suite = f"io.github.dark-hxx.Mica.s7.{uuid4().hex}"
    command = [str(executable), "--defaults-suite", suite, *args]
    if executable == mica and "--self-test" not in args:
        command.extend(bindings)
        sp.run(["defaults", "write", suite, "mac_onboarding_shown", "-bool", "true"], check=True)
    try:
        with sp.Popen(command, stdin=stdin, stdout=sp.PIPE, stderr=sp.STDOUT, text=True) as process:
            try:
                yield suite, process
            finally:
                if process.poll() is None:
                    process.terminate()
                    process.wait(timeout=20)
    finally:
        sp.run(["defaults", "delete", suite], stdout=sp.DEVNULL, stderr=sp.DEVNULL)
        (Path.home() / "Library/Preferences" / f"{suite}.plist").unlink(missing_ok=True)
    if pids("MicaOCRService"):
        raise SystemExit(f"OCR service still running after {args}")
@contextmanager
def handshake(mode):
    fifo = root / f"ack-{os.getpid()}-{uuid4().hex}"
    os.mkfifo(fifo)
    try:
        measurement = {"record-stress": "m3", "record-only-stress": "m3-record", "cpu": "m5"}[mode]
        with fifo.open("r+b", buffering=0) as ack, launch(mica, "--measure-s7", measurement, stdin=ack) as (_, process):
            yield process, ack
            if process.wait(timeout=180):
                raise SystemExit(f"S7 {mode} process exited {process.returncode}")
    finally:
        fifo.unlink(missing_ok=True)
def run_self_test(test, desktop=False, timeout=1200):
    args = ["--self-test", test] + (["--desktop"] if desktop else [])
    with launch(mica, *args) as (_, process):
        output, _ = process.communicate(timeout=timeout)
    (root / f"selftest-{test}{'-desktop' if desktop else ''}.txt").write_text(output)
    marker = f"{test.upper()}_{'DESKTOP' if desktop else 'SELF_TEST'}_OK"
    if process.returncode or output.splitlines().count(marker) != 1:
        print(output, end="")
        raise SystemExit(f"{test} failed with exit={process.returncode}")
    return output
print("S7 measurement mode=zero-preheat")
size_kib = int(sp.check_output(["du", "-sk", str(app)]).split()[0])
logical = sum(p.stat().st_size for p in app.rglob("*") if p.is_file())
main_arch = sp.check_output(["lipo", "-archs", str(mica)], text=True).strip()
xpc = app / "Contents/XPCServices/io.github.dark-hxx.Mica.OCRService.xpc"
xpc_arch = sp.check_output(["lipo", "-archs", str(xpc / "Contents/MacOS/MicaOCRService")], text=True).strip()
links = sp.check_output(["otool", "-L", str(mica)], text=True)
plist = plistlib.loads((app / "Contents/Info.plist").read_bytes())
signed = sp.run(["codesign", "--verify", "--deep", "--strict", str(app)]).returncode == 0
xpc_signed = sp.run(["codesign", "--verify", "--strict", str(xpc)]).returncode == 0
entitlements = [sp.check_output(["codesign", "-d", "--entitlements", "-", path], stderr=sp.DEVNULL) for path in (app, xpc)]
sandbox = any(b"com.apple.security.app-sandbox" in data for data in entitlements)
probes = list(app.rglob("*Probe*"))
check("M1 structure", f"main={main_arch} xpc={xpc_arch} Vision={'Vision.framework' in links} signed={signed} xpc_signed={xpc_signed} sandbox={sandbox} probes={probes}",
      main_arch == xpc_arch == "arm64" and "Vision.framework" not in links and signed and xpc_signed and not sandbox and not probes
      and plist.get("NSMicrophoneUsageDescription") and plist.get("LSUIElement") is True and plist["CFBundleIdentifier"] == "io.github.dark-hxx.Mica")
check("M1 size", f"physical={size_kib * 1024} logical={logical} limit={limit}", size_kib <= 5120 and logical <= limit)
version_match = re.search(r'#define MICA_VERSION L"([^"]+)"', Path("src/core/common.h").read_text())
version = version_match.group(1) if version_match else ""
xpc_plist = plistlib.loads((xpc / "Contents/Info.plist").read_bytes())
version_ok = bool(version) and all(p.get(key) == version for p in (plist, xpc_plist)
                                   for key in ("CFBundleShortVersionString", "CFBundleVersion"))
check("M1 versions", f"main={plist.get('CFBundleShortVersionString')} XPC={xpc_plist.get('CFBundleShortVersionString')} MICA_VERSION={version}", version_ok)
dmg = Path("build/mac/Mica-macOS-arm64.dmg")
dmg_verify = sp.run(["/usr/bin/hdiutil", "verify", str(dmg)], text=True, capture_output=True)
dmg_sha = sp.check_output(["shasum", "-a", "256", str(dmg)], text=True).split()[0]
check("M1 DMG", f"bytes={dmg.stat().st_size} sha256={dmg_sha} verify_exit={dmg_verify.returncode}",
      dmg.stat().st_size > 0 and dmg_verify.returncode == 0)
mica_idle, blank_idle, deltas = [], [], []
config_key_count = 0
for run in range(1, 4):
    with launch(mica, "--measure-s7", "m2") as (suite, process):
        time.sleep(10)
        mica_bytes = footprint(process.pid, f"m2_mica_{run}")
        defaults_text = sp.check_output(["defaults", "read", suite], text=True)
        config_key_count += len(re.findall(r"\b(?:rec_[A-Za-z0-9_]*|auto_update|skip_update)\b", defaults_text))
        if config_key_count or pids("MicaOCRService"):
            raise SystemExit("M2 unexpected rec_*/update config key or OCR service during idle")
    with launch(blank) as (_, process):
        time.sleep(10)
        blank_bytes = footprint(process.pid, f"m2_blank_{run}")
    mica_idle.append(mica_bytes)
    blank_idle.append(blank_bytes)
    deltas.append(mica_bytes - blank_bytes)
    print(f"M2_PAIR={run} mica={mica_bytes} blank={blank_bytes} delta={deltas[-1]} bytes")
median_delta = statistics.median(deltas)
difference = statistics.median(mica_idle) - statistics.median(blank_idle)
check("M2 idle memory", f"mica_median={statistics.median(mica_idle)} blank_median={statistics.median(blank_idle)} difference={difference} paired_delta_median={median_delta} bytes ({median_delta / 2**20:.3f} MiB) rec_auto_skip_keys={config_key_count} XPC={len(pids('MicaOCRService'))}",
      median_delta <= limit and difference <= limit and config_key_count == 0 and not pids("MicaOCRService"))
def record_stress(mode, run):
    include_settings = mode == "record-stress"
    phases = {}
    markers = []
    with handshake(mode) as (process, ack), (root / f"m3_run{run}.log").open("w") as trace:
        for line in process.stdout:
            trace.write(line)
            trace.flush()
            print(line, end="")
            if line.startswith(("PHASE=", "ROUND=", "S6_RECORD_STRESS_", "M3_UPDATE_CHECK_OK ")):
                markers.append(line.strip())
            if line.startswith("PHASE="):
                phase = line.split()[0][6:]
                tag = f"m3_run{run}_{phase}"
                phases[phase] = footprint(process.pid, tag)
                if phase in ("BASELINE", "IDLE_30S"):
                    with (root / f"{tag}_vmmap.txt").open("w") as out:
                        sp.run(["/usr/bin/vmmap", "--summary", str(process.pid)], stdout=out, check=True)
                if pids("MicaOCRService"):
                    raise SystemExit(f"M3 run {run} unexpected OCR service at {phase}")
                ack.write(b"sampled\n")
    expected = [f"PHASE=BASELINE pid={process.pid}"]
    for n in range(1, 21):
        if include_settings and n == 1:
            expected.append("M3_UPDATE_CHECK_OK URLSession_released=YES")
        expected.append(f"ROUND={n} mp4=15/30/60 audio=48k pause=PASS ripple=PASS gif=10/15 settings={'PASS' if include_settings else 'SKIP'}")
        if include_settings and n == 1:
            expected.append(f"PHASE=ROUND1 pid={process.pid}")
    expected.extend(f"PHASE={phase} pid={process.pid}" for phase in ("PEAK", "IDLE_6S", "IDLE_30S"))
    expected.append("S6_RECORD_STRESS_OK")
    if markers != expected:
        raise SystemExit(f"M3 run {run} incomplete or out of order: {markers}")
    update_released = markers.count("M3_UPDATE_CHECK_OK URLSession_released=YES")
    xpc_count = len(pids("MicaOCRService"))
    print(f"M3_GROUP={run} pid={process.pid} mode={mode} rounds=20 baseline={phases['BASELINE']} round1={phases.get('ROUND1', '-')} peak={phases['PEAK']} idle6={phases['IDLE_6S']} idle30={phases['IDLE_30S']} bytes XPC={xpc_count} URLSession_released={update_released}")
    return phases
combined = [record_stress("record-stress", run) for run in range(1, 4)]
recording = record_stress("record-only-stress", "only")
cold = [p["IDLE_30S"] - p["BASELINE"] for p in combined]
steady = [p["IDLE_30S"] - p["ROUND1"] for p in combined]
only = recording["IDLE_30S"] - recording["BASELINE"]
for name, values, ceiling in (("combined cold", cold, 6_815_744), ("steady", steady, 1_048_576)):
    delta = statistics.median(values)
    check(f"M3 {name}", f"deltas={values} median={delta} bytes ({delta / 2**20:.3f} MiB) limit={ceiling}",
          delta <= ceiling)
check("M3 record-only cold", f"delta={only} bytes ({only / 2**20:.3f} MiB) limit={limit}", only <= limit)
with launch(mica, "--measure-s7", "m4") as (_, process):
    output, _ = process.communicate(timeout=600)
(root / "m4_latency.txt").write_text(output)
if process.returncode:
    raise SystemExit(f"latency failed with exit={process.returncode}: {output}")
predicate = f'subsystem == "io.github.dark-hxx.Mica" AND category == "Capture" AND processID == {process.pid}'
log = sp.check_output(["/usr/bin/log", "show", "--predicate", predicate, "--signpost", "--style", "ndjson", "--last", "3m"], text=True)
(root / "m4_signposts.ndjson").write_text(log)
samples = {name: [] for name in ("HotkeyToFreeze", "Enumerate", "CursorCapture", "Present")}
begins = {}
for line in log.splitlines():
    event = json.loads(line)
    name = event.get("signpostName")
    if name not in samples:
        continue
    key = (name, event["signpostID"])
    stamp = datetime.strptime(event["timestamp"], "%Y-%m-%d %H:%M:%S.%f%z")
    if event["signpostType"] == "begin" and key not in begins:
        if name != "HotkeyToFreeze" and ("HotkeyToFreeze", key[1]) not in begins:
            raise SystemExit(f"M4 {name} outside capture interval")
        begins[key] = stamp
        continue
    if event["signpostType"] != "end" or key not in begins or event["eventMessage"] == "cancelled":
        raise SystemExit(f"M4 invalid signpost interval {name}")
    samples[name].append((stamp - begins.pop(key)).total_seconds() * 1000)
    if name == "HotkeyToFreeze" and (begins or len(set(map(len, samples.values()))) != 1):
        raise SystemExit("M4 incomplete capture interval")
if begins or any(len(values) != 10 for values in samples.values()):
    raise SystemExit("M4 expected 10 complete cold/warm signpost sets")
intervals = samples["HotkeyToFreeze"]
for name, values in samples.items():
    print(f"M4_{name}_MS=" + ",".join(f"{value:.3f}" for value in values))
check("M4 latency", f"cold={intervals[0]:.3f} warm_p50={statistics.median(intervals[1:]):.3f} max={max(intervals):.3f} ms",
      min(intervals) >= 0 and max(intervals) <= 150)
cpu_samples = []
with handshake("cpu") as (process, ack), (root / "m5_cpu.log").open("w") as trace:
    for line in process.stdout:
        trace.write(line)
        print(line, end="")
        if line.startswith("PHASE="):
            phase = "CPU_START" if not cpu_samples else "CPU_END"
            if line.strip() != f"PHASE={phase} pid={process.pid}":
                raise SystemExit(f"M5 invalid phase: {line}")
            value = sp.check_output(["ps", "-p", str(process.pid), "-o", "cputime="], text=True).strip()
            seconds = sum(float(part) * 60**i for i, part in enumerate(reversed(value.split(":"))))
            cpu_samples.append((time.monotonic(), round(seconds * 100)))
            print(f"M5_{phase} cputime={value}")
            ack.write(b"sampled\n")
if len(cpu_samples) != 2:
    raise SystemExit(f"M5 incomplete CPU handshake: {cpu_samples}")
elapsed = cpu_samples[1][0] - cpu_samples[0][0]
cpu_delta = cpu_samples[1][1] - cpu_samples[0][1]
check("M5 idle CPU", f"pid={process.pid} elapsed={elapsed:.3f}s CPU delta={cpu_delta / 100:.2f}s", elapsed >= 10 and 0 <= cpu_delta < 5)
core = run_self_test("s7")
print(core, end="")
desktop = run_self_test("s7", desktop=True)
print(desktop, end="")
check("M6 S7", "s7a + s7b + s7c + desktop", "S7_SELF_TEST_OK" in core.splitlines() and "S7_DESKTOP_OK" in desktop.splitlines())
for mode in ("release", "debug"):
    actual = sp.check_output(["swift", "run", "-c", mode, "check_shared"])
    golden = Path("tools/checks/shared/shared_golden.txt").read_bytes()
    check(f"M7 shared {mode}", f"{len(actual.splitlines())}/{len(golden.splitlines())} lines", len(actual.splitlines()) == 57 and len(golden.splitlines()) == 57 and actual == golden)
rules = sp.run(["bash", "mac/scripts/check_mac_rules.sh"], text=True, capture_output=True)
(root / "m7_mac_rules.txt").write_text(rules.stdout + rules.stderr)
print(rules.stdout, end="")
check("M7 mac rules", f"exit={rules.returncode}", rules.returncode == 0)
history = ("s1a", "s1b", "s1c", "s2a", "s2b", "s2c", "s2d", "s3a", "s3b", "s3c", "s4a", "s4b", "s4c", "s4d", "s5a", "s5b", "s5c", "s5", "s6a", "s6b", "s6c", "s6")
for test in history:
    run_self_test(test, timeout=600)
for test in ("s4d", "s5", "s6"):
    run_self_test(test, desktop=True)
check("M7 history", f"{len(history)}/22 plus 3 historical desktop, XPC={len(pids('MicaOCRService'))}", len(history) == 22 and not pids("MicaOCRService"))
apps = sp.check_output(["find", ".", "-name", "*.noindex", "-prune", "-o", "-name", "*.app", "-print"], text=True).splitlines()
check("M7 Spotlight isolation", f"indexable_apps={apps}", apps == ["./build/mac/Mica.app"])
if failed:
    print("S7 failed: " + ", ".join(failed))
    raise SystemExit(1)
print("S7 PASS")
PY
