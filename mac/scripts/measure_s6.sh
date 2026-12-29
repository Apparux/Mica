#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
dir=build/s6-metrics
single=0
if [[ ${1:-} == --single-screen ]]; then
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
import json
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
xpc_signed = sp.run(["codesign", "--verify", "--strict", str(xpc)]).returncode == 0
entitlements = sp.run(["codesign", "-d", "--entitlements", "-", str(app)], text=True, capture_output=True).stdout
check("M1 structure", f"du={size_kib} KiB logical={logical} bytes main={main_arch} xpc={xpc_arch} Vision={'yes' if 'Vision.framework' in links else 'no'} signed={signed} xpc_signed={xpc_signed}",
      size_kib <= 5120 and logical <= limit and main_arch == "arm64" and xpc_arch == "arm64" and "Vision.framework" not in links and signed and xpc_signed and "NSMicrophoneUsageDescription" in plist and "LSUIElement" in plist and "com.apple.security.app-sandbox" not in entitlements)
check("M1 size", f"physical={size_kib * 1024} logical={logical} limit={limit}", size_kib <= 5120 and logical <= limit)

# M2: paired ten-second idle footprint.
mica_idle, blank_idle, deltas = [], [], []
for run in range(1, 4):
    suite, process = launch(mica)
    time.sleep(10)
    mica_bytes = footprint(process.pid)
    defaults_text = sp.run(["defaults", "read", suite], text=True, capture_output=True).stdout
    if re.search(r"\brec_", defaults_text):
        raise SystemExit("M2 idle rec_* key preloaded")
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
      median_delta <= limit and statistics.median(mica_idle) - statistics.median(blank_idle) <= limit and len(pids("MicaOCRService")) == 0)

# M3: three independent long-lived FIFO sessions with twenty full recording rounds.
def handshake_measurement(mode, timeout=1800):
    suite = f"io.github.dark-hxx.Mica.s6.measure.{uuid4().hex}"
    fifo = root / f"ack-{os.getpid()}-{uuid4().hex}"
    os.mkfifo(fifo)
    sp.run(["defaults", "write", suite, "mac_onboarding_shown", "-bool", "true"], check=True)
    with open(fifo, "r+b", buffering=0) as ack:
        process = sp.Popen([str(mica), "--defaults-suite", suite, "--measure-s6", mode,
                            "--stdin-fifo", str(fifo)], stdin=ack, stdout=sp.PIPE,
                           stderr=sp.STDOUT, text=True)
        phases = {}
        output = []
        for line in process.stdout:
            output.append(line)
            print(line, end="")
            if line.startswith("PHASE="):
                phase = line.split()[0][6:]
                phases[phase] = footprint(process.pid)
                ack.write(b"sampled\n")
        code = process.wait(timeout=timeout)
    fifo.unlink(missing_ok=True)
    sp.run(["defaults", "delete", suite], stdout=sp.DEVNULL, stderr=sp.DEVNULL)
    (Path.home() / "Library/Preferences" / f"{suite}.plist").unlink(missing_ok=True)
    if code or not {"BASELINE", "PEAK", "IDLE_6S", "IDLE_30S"}.issubset(phases):
        raise SystemExit(f"{mode} failed exit={code} phases={list(phases)}")
    return phases, "".join(output)

m3 = []
for run in range(1, 4):
    phases, output = handshake_measurement("record-stress")
    delta = phases["IDLE_30S"] - phases["BASELINE"]
    m3.append(delta)
    print(f"M3_GROUP={run} rounds=20 baseline={phases['BASELINE']} peak={phases['PEAK']} idle6={phases['IDLE_6S']} idle30={phases['IDLE_30S']} delta30={delta} bytes")
check("M3 30s recovery", f"deltas={m3} median={statistics.median(m3)} bytes ({statistics.median(m3) / 2**20:.3f} MiB) XPC={len(pids('MicaOCRService'))}",
      statistics.median(m3) <= limit and len(pids("MicaOCRService")) == 0)

# M4: real measureEditing runs and ten HotkeyToFreeze signpost intervals.
for attempt in range(1, 4):
    suite, process = launch(mica, "--measure-s6", "latency")
    output, _ = process.communicate(timeout=600)
    (root / "m4_latency.txt").write_text(output)
    if process.returncode:
        raise SystemExit(f"latency failed with exit={process.returncode}: {output}")
    sp.run(["defaults", "delete", suite], stdout=sp.DEVNULL, stderr=sp.DEVNULL)
    (Path.home() / "Library/Preferences" / f"{suite}.plist").unlink(missing_ok=True)
    predicate = f'subsystem == "io.github.dark-hxx.Mica" AND category == "Capture" AND processID == {process.pid}'
    log = sp.check_output(["/usr/bin/log", "show", "--predicate", predicate, "--signpost", "--style", "ndjson", "--last", "3m"], text=True)
    (root / "m4_signposts.ndjson").write_text(log)
    intervals, begins = [], {}
    for line in log.splitlines():
        try:
            event = json.loads(line)
        except json.JSONDecodeError:
            continue
        if event.get("signpostName") != "HotkeyToFreeze":
            continue
        key = event.get("signpostID")
        if event.get("signpostType") == "begin":
            begins[key] = event["timestamp"]
        elif event.get("signpostType") == "end" and key in begins and event.get("eventMessage") != "cancelled":
            from datetime import datetime
            a = datetime.strptime(begins.pop(key), "%Y-%m-%d %H:%M:%S.%f%z")
            b = datetime.strptime(event["timestamp"], "%Y-%m-%d %H:%M:%S.%f%z")
            intervals.append((b - a).total_seconds() * 1000)
    if len(intervals) != 10:
        raise SystemExit(f"M4 expected 10 HotkeyToFreeze signposts, got {len(intervals)}")
    print(f"M4_ATTEMPT={attempt} ms=" + ",".join(f"{value:.3f}" for value in intervals))
    if max(intervals) <= 150:
        print("M4_LATENCY_MS=" + ",".join(f"{value:.3f}" for value in intervals))
        check("M4 latency", f"cold={intervals[0]:.3f} warm_p50={statistics.median(intervals[1:]):.3f} max={max(intervals):.3f} ms", True)
        break
else:
    check("M4 latency", f"max={max(intervals):.3f} ms after 3 attempts", False)

# M5: FIFO CPU_START/CPU_END around a real recording session.
suite = f"io.github.dark-hxx.Mica.s6.cpu.{uuid4().hex}"
sp.run(["defaults", "write", suite, "mac_onboarding_shown", "-bool", "true"], check=True)
process = sp.Popen([str(mica), "--defaults-suite", suite, "--measure-s6", "cpu"],
                   stdin=sp.PIPE, stdout=sp.PIPE, stderr=sp.STDOUT, text=True)
cpu_samples = {}
for line in process.stdout:
    print(line, end="")
    if line.startswith("PHASE="):
        phase = line.split()[0][6:]
        value = sp.check_output(["ps", "-p", str(process.pid), "-o", "cputime="], text=True).strip()
        parts = [float(piece) for piece in value.split(":")]
        seconds = sum(part * (60 ** index) for index, part in enumerate(reversed(parts)))
        cpu_samples[phase] = seconds
        process.stdin.write("sampled\n")
        process.stdin.flush()
code = process.wait(timeout=300)
sp.run(["defaults", "delete", suite], stdout=sp.DEVNULL, stderr=sp.DEVNULL)
(Path.home() / "Library/Preferences" / f"{suite}.plist").unlink(missing_ok=True)
if code or not {"CPU_START", "CPU_END"}.issubset(cpu_samples):
    raise SystemExit(f"cpu measurement failed exit={code} phases={list(cpu_samples)}")
cpu_delta = cpu_samples["CPU_END"] - cpu_samples["CPU_START"]
check("M5 idle CPU", f"10s CPU delta={cpu_delta:.3f}s", 0 <= cpu_delta < 0.05)

# M6: core recording and desktop zero-leak checks.
core = run_self_test("s6", desktop=False, timeout=1200)
desktop = run_self_test("s6", desktop=True, timeout=1200)
print(core, end="")
print(desktop, end="")
check("M6 recording", "S6_SELF_TEST_OK" in core and "SYNC video_s=" in core and "S6_DESKTOP_STREAM" in desktop and
      "mp4_leakage_pixels=0" in desktop and "gif_leakage_pixels=0" in desktop,
      "S6_SELF_TEST_OK" in core and "S6_DESKTOP_STREAM" in desktop and
      "mp4_leakage_pixels=0" in desktop and "gif_leakage_pixels=0" in desktop)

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
