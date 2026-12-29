#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
dir=build/s6-metrics
single=0
if [[ \${1:-} == --single-screen ]]; then
    dir=build/s6-metrics-single
    single=1
    shift
fi
[[ $# == 0 ]] || { echo "Usage: $0 [--single-screen]" >&2; exit 1; }
rm -rf "$dir"
mkdir -p "$dir/app.noindex"
lsregister=/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister
blank_dir="$dir/app.noindex"
blank="$blank_dir/BlankMenuApp.app/Contents"
trap '"$lsregister" -u "$blank_dir/BlankMenuApp.app" >/dev/null 2>&1 || true; rm -rf "$blank_dir"' EXIT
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

python3 -u - "$dir" "$single" <<'PY' | tee "$dir/summary.txt"
import os
import re
import statistics
import subprocess as sp
import sys
import time
from pathlib import Path
from uuid import uuid4

root = Path(sys.argv[1])
single = bool(int(sys.argv[2]))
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

def footprint(pid):
    data = sp.check_output(["/usr/bin/footprint", "--format", "bytes", str(pid)], text=True)
    match = re.search(r"phys_footprint:\s+(\d+) B", data)
    if match is None:
        raise SystemExit(f"cannot parse footprint: {data}")
    return int(match.group(1))

def launch(executable=mica, *args):
    suite = f"io.github.dark-hxx.Mica.s6.{uuid4().hex}"
    if executable == mica and "--self-test" not in args:
        sp.run(["defaults", "write", suite, "mac_onboarding_shown", "-bool", "true"], check=True)
    command = [str(executable), "--defaults-suite", suite, *args]
    process = sp.Popen(command, stdout=sp.PIPE, stderr=sp.STDOUT, text=True)
    return suite, process

def finish(suite, process, timeout=300, terminate=False):
    if terminate and process.poll() is None:
        process.terminate()
    output, _ = process.communicate(timeout=timeout)
    sp.run(["defaults", "delete", suite], stdout=sp.DEVNULL, stderr=sp.DEVNULL)
    (Path.home() / "Library/Preferences" / f"{suite}.plist").unlink(missing_ok=True)
    return process.returncode, output

def run_self_test(test, desktop=False, timeout=900):
    args = ["--self-test", test]
    if desktop:
        args.append("--desktop")
    suite, process = launch(mica, *args)
    code, output = finish(suite, process, timeout)
    (root / f"selftest-{test}{'-desktop' if desktop else ''}.txt").write_text(output)
    marker = "S6_SELF_TEST_OK" if test == "s6" else f"{test.upper()}_SELF_TEST_OK"
    if code or (marker not in output and not (test == "s6" and "S6_DESKTOP_STREAM" in output)):
        print(output, end="")
        raise SystemExit(f"{test} failed with exit={code}")
    return output

print(f"S6 measurement mode={'single-screen' if single else 'dual-screen'}")
# M1: signed structure and both size measures.
size_kib = int(sp.check_output(["du", "-sk", str(app)]).split()[0])
logical = sum(p.stat().st_size for p in app.rglob("*") if p.is_file())
main_arch = sp.check_output(["lipo", "-archs", str(mica)], text=True).strip()
xpc = app / "Contents/XPCServices/io.github.dark-hxx.Mica.OCRService.xpc/Contents/MacOS/MicaOCRService"
xpc_arch = sp.check_output(["lipo", "-archs", str(xpc)], text=True).strip()
links = sp.check_output(["otool", "-L", str(mica)], text=True)
plist = sp.check_output(["plutil", "-p", str(app / "Contents/Info.plist")], text=True)
signed = sp.run(["codesign", "--verify", "--deep", "--strict", str(app)]).returncode == 0
check("M1 structure", f"du={size_kib} KiB logical={logical} bytes main={main_arch} xpc={xpc_arch} Vision={'yes' if 'Vision.framework' in links else 'no'} signed={signed}",
      size_kib <= 5120 and logical <= limit and main_arch == "arm64" and xpc_arch == "arm64" and "Vision.framework" not in links and signed and "NSMicrophoneUsageDescription" in plist and "com.apple.security.app-sandbox" not in plist)
check("M1 size", f"physical={size_kib * 1024} logical={logical} limit={limit}", size_kib <= 5120 and logical <= limit)

# M2: paired ten-second idle footprint.
mica_idle, blank_idle, deltas = [], [], []
for run in range(1, 4):
    suite, process = launch(mica)
    time.sleep(10)
    mica_bytes = footprint(process.pid)
    code, _ = finish(suite, process, terminate=True)
    if code not in (0, -15):
        raise SystemExit(f"Mica idle exited {code}")
    suite, process = launch(blank)
    time.sleep(10)
    blank_bytes = footprint(process.pid)
    code, _ = finish(suite, process, terminate=True)
    if code not in (0, -15):
        raise SystemExit(f"Blank idle exited {code}")
    mica_idle.append(mica_bytes)
    blank_idle.append(blank_bytes)
    deltas.append(mica_bytes - blank_bytes)
    print(f"M2_PAIR={run} mica={mica_bytes} blank={blank_bytes} delta={deltas[-1]} bytes")
median_delta = statistics.median(deltas)
check("M2 idle memory", f"mica_median={statistics.median(mica_idle)} blank_median={statistics.median(blank_idle)} paired_delta_median={median_delta} bytes ({median_delta / 2**20:.3f} MiB) XPC={len(pids('MicaOCRService'))}",
      median_delta <= limit and len(pids("MicaOCRService")) == 0)

# M3: three independent groups of twenty recording sessions with footprint samples.
m3 = []
for run in range(1, 4):
    idle_suite, idle_process = launch(mica)
    time.sleep(1)
    baseline = footprint(idle_process.pid)
    for round in range(1, 21):
        output = run_self_test("s6b", timeout=600)
        if "S6B_SELF_TEST_OK" not in output:
            raise SystemExit(f"M3 run {run} round {round} failed")
        print(f"M3_RUN={run} ROUND={round} PASS")
    idle6 = footprint(idle_process.pid)
    time.sleep(24)
    idle30 = footprint(idle_process.pid)
    idle_process.terminate()
    idle_process.wait(timeout=20)
    sp.run(["defaults", "delete", idle_suite], stdout=sp.DEVNULL, stderr=sp.DEVNULL)
    (Path.home() / "Library/Preferences" / f"{idle_suite}.plist").unlink(missing_ok=True)
    m3.append(idle30 - baseline)
    print(f"M3_GROUP={run} rounds=20 baseline={baseline} idle6={idle6} idle30={idle30} delta30={idle30-baseline} bytes")
check("M3 30s recovery", f"deltas={m3} median={statistics.median(m3)} bytes ({statistics.median(m3) / 2**20:.3f} MiB) XPC={len(pids('MicaOCRService'))}",
      statistics.median(m3) <= limit and len(pids("MicaOCRService")) == 0)

# M4: ten latency samples from the isolated measurement entry point.
latencies = []
for _ in range(10):
    suite, process = launch(mica, "--measure-s6", "latency")
    code, output = finish(suite, process, timeout=120)
    if code:
        raise SystemExit(f"latency failed with exit={code}")
    match = re.search(r"S6_LATENCY_MS=([0-9.]+)", output)
    if not match:
        raise SystemExit("latency output missing")
    latencies.append(float(match.group(1)))
print("M4_LATENCY_MS=" + ",".join(f"{v:.3f}" for v in latencies))
check("M4 latency", f"cold={latencies[0]:.3f} warm_p50={statistics.median(latencies[1:]):.3f} max={max(latencies):.3f} ms",
      max(latencies) <= 150)

# M5: isolated idle CPU measurement entry point.
suite, process = launch(mica, "--measure-s6", "cpu")
code, output = finish(suite, process, timeout=120)
print(output, end="")
match = re.search(r"S6_CPU_IDLE=([0-9.]+)s", output)
check("M5 idle CPU", match[0] if match else "missing", bool(match) and float(match.group(1)) < 0.05)

# M6: core recording and desktop zero-leak checks.
core = run_self_test("s6", desktop=False, timeout=1200)
desktop = run_self_test("s6", desktop=True, timeout=1200)
print(core, end="")
print(desktop, end="")
check("M6 recording", "S6_SELF_TEST_OK" in core and "SYNC video_s=" in core and "S6_DESKTOP_STREAM" in desktop and "leakage_pixels=0" in desktop,
      "S6_SELF_TEST_OK" in core and "S6_DESKTOP_STREAM" in desktop and "leakage_pixels=0" in desktop)

# M7: shared golden, rules and historical self-tests.
for mode in ("release", "debug"):
    actual = sp.check_output(["swift", "run", "-c", mode, "check_shared"])
    golden = Path("tools/checks/shared/shared_golden.txt").read_bytes()
    check(f"M7 shared {mode}", f"{len(actual.splitlines())}/{len(golden.splitlines())} lines", actual == golden)
rules = sp.run(["bash", "mac/scripts/check_mac_rules.sh"], text=True, capture_output=True)
(root / "m7_mac_rules.txt").write_text(rules.stdout + rules.stderr)
print(rules.stdout, end="")
check("M7 mac rules", f"exit={rules.returncode}", rules.returncode == 0)
history = ("s1a", "s1b", "s1c", "s2a", "s2b", "s2c", "s2d", "s3a", "s3b", "s3c", "s4a", "s4b", "s4c", "s4d", "s5a", "s5b", "s5c", "s5")
for test in history:
    run_self_test(test, timeout=600)
check("M7 history", f"{len(history)}/{len(history)} PASS", len(history) == 18 and len(pids("MicaOCRService")) == 0)

if failed:
    print("S6 failed: " + ", ".join(failed))
    raise SystemExit(1)
print("S6 PASS")
PY

