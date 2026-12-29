#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
dir=build/s5-metrics
if [[ ${1:-} == --single-screen ]]; then
    dir=build/s5-metrics-single
    shift
fi
[[ $# == 0 ]] || { echo "Usage: $0 [--single-screen]" >&2; exit 1; }
mkdir -p "$dir"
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

python3 -u - "$dir" <<'PY' | tee "$dir/summary.txt"
import json
import os
from pathlib import Path
import re
from statistics import median
import subprocess as sp
import sys
import time
from uuid import uuid4
from contextlib import contextmanager
from datetime import datetime

root = Path(sys.argv[1])
single = root.name == "s5-metrics-single"
app = Path("build/mac/Mica.app")
mica = app / "Contents/MacOS/Mica"
blank = root / "app.noindex/BlankMenuApp.app/Contents/MacOS/BlankMenuApp"
limit = 5 * 1024 * 1024
failed = []
blocked = []
print(f"S5 measurement mode={'single-screen' if single else 'dual-screen'}")
bindings = ()
if sp.run(["pgrep", "-x", "Mica"], stdout=sp.DEVNULL).returncode == 0:
    bindings = ("-hotkey", "Ctrl+Alt+Shift+7", "-pin_hotkey", "Ctrl+Alt+Shift+9")
    print("Mica already running, isolated capture/pin bindings:", *bindings)

def check(name, value, ok):
    print(f"{name}: {value} {'PASS' if ok else 'FAIL'}")
    if not ok:
        failed.append(name)

def service_pids():
    result = sp.run(["pgrep", "-x", "MicaOCRService"], text=True, capture_output=True)
    if result.returncode not in (0, 1):
        result.check_returncode()
    return [int(value) for value in result.stdout.split()]

def sample(pid, tag, details=False):
    data = sp.check_output(["/usr/bin/footprint", "--format", "bytes", str(pid)], text=True)
    (root / f"{tag}_footprint.txt").write_text(data)
    match = re.search(r"phys_footprint:\s+(\d+) B", data)
    if match is None:
        raise SystemExit(f"Cannot parse footprint for pid {pid}: {data}")
    if details:
        with (root / f"{tag}_vmmap.txt").open("w") as out:
            sp.run(["/usr/bin/vmmap", "--summary", str(pid)], stdout=out, check=True)
    return int(match[1])

def cpu(pid, tag):
    data = sp.check_output(["ps", "-p", str(pid), "-o", "cputime=,pcpu="], text=True)
    (root / f"{tag}_cpu.txt").write_text(data)
    parts = data.split()[0].split(":")
    return round(sum(float(value) * 60**index for index, value in enumerate(reversed(parts))) * 100)

@contextmanager
def launch(*args, executable=mica, stdin=None, stdout=None):
    suite = "io.github.dark-hxx.Mica.s5." + uuid4().hex
    extra = ("--single-screen",) if single and "--measure-s5" in args else ()
    if executable == mica and "--self-test" not in args:
        extra += bindings
        sp.run(["defaults", "write", suite, "mac_onboarding_shown", "-bool", "true"], check=True)
    process = sp.Popen([str(executable), "--defaults-suite", suite, *args, *extra],
                       stdin=stdin, stdout=stdout, stderr=sp.STDOUT if stdout == sp.PIPE else None,
                       text=stdout == sp.PIPE)
    try:
        yield process
    finally:
        if process.poll() is None:
            process.terminate()
            process.wait(timeout=20)
        sp.run(["defaults", "delete", suite], stderr=sp.DEVNULL)
        (Path.home() / "Library/Preferences" / f"{suite}.plist").unlink(missing_ok=True)
        if service_pids():
            raise SystemExit(f"OCR service still running after {args}")

@contextmanager
def handshake(mode):
    fifo = root / f"ack-{os.getpid()}-{uuid4().hex}"
    os.mkfifo(fifo)
    try:
        with open(fifo, "r+b", buffering=0) as ack, launch("--measure-s5", mode, stdin=ack, stdout=sp.PIPE) as process:
            yield process, ack
            if process.wait(timeout=180):
                raise SystemExit(f"S5 {mode} process exited {process.returncode}")
    finally:
        fifo.unlink(missing_ok=True)

def run_self_test(test):
    with launch("--self-test", test, stdout=sp.PIPE) as process:
        output, _ = process.communicate(timeout=240)
        (root / f"selftest-{test}.txt").write_text(output)
        if process.returncode or f"{test.upper()}_SELF_TEST_OK" not in output:
            print(output, end="")
            raise SystemExit(f"{test} failed with {process.returncode}")
        return output

# M1. Signed app structure and both size measures.
size_kib = int(sp.check_output(["du", "-sk", app]).split()[0])
logical = sum(path.stat().st_size for path in app.rglob("*") if path.is_file())
xpc = app / "Contents/XPCServices/io.github.dark-hxx.Mica.OCRService.xpc"
service = xpc / "Contents/MacOS/MicaOCRService"
main_arch = sp.check_output(["lipo", "-archs", str(mica)], text=True).strip()
xpc_arch = sp.check_output(["lipo", "-archs", str(service)], text=True).strip()
vision = sp.run(["otool", "-L", str(mica)], text=True, capture_output=True, check=True).stdout
codesign = sp.run(["codesign", "--verify", "--deep", "--strict", str(app)], text=True, capture_output=True)
check("M1 structure", f"main={main_arch} xpc={xpc_arch} main_Vision={'Vision.framework' in vision} codesign={codesign.returncode}",
      main_arch == "arm64" and xpc_arch == "arm64" and "Vision.framework" not in vision and codesign.returncode == 0 and service.is_file())
check("M1 size", f"du={size_kib} KiB logical={logical} bytes", size_kib <= 5120 and logical <= limit)

# M2. Three paired, ten-second idle samples.
mica_idle, blank_idle, paired = [], [], []
for run in range(1, 4):
    with launch() as process:
        time.sleep(10)
        mica_bytes = sample(process.pid, f"m2_mica_{run}", details=True)
        if service_pids():
            raise SystemExit("MicaOCRService started during idle M2 sample")
    with launch(executable=blank) as process:
        time.sleep(10)
        blank_bytes = sample(process.pid, f"m2_blank_{run}", details=True)
    mica_idle.append(mica_bytes)
    blank_idle.append(blank_bytes)
    paired.append(mica_bytes - blank_bytes)
    print(f"M2_PAIR={run} mica={mica_bytes} blank={blank_bytes} delta={paired[-1]} bytes")
median_difference = median(mica_idle) - median(blank_idle)
paired_median = median(paired)
check("M2 idle memory", f"Mica median={median(mica_idle)} Blank median={median(blank_idle)} median difference={median_difference} bytes ({median_difference / 2**20:.3f} MiB) paired-delta median={paired_median} bytes ({paired_median / 2**20:.3f} MiB) XPC=0",
      median_difference <= limit and paired_median <= limit and not service_pids())

# M3. Each process drives the real stitcher and editor on two deterministic ten-screen documents.
recovery = []
for run in range(1, 4):
    readings = {}
    rounds = 0
    with handshake("scroll-stress") as (process, ack), (root / f"m3_run{run}.log").open("w") as trace:
        for line in process.stdout:
            trace.write(line)
            trace.flush()
            if line.startswith("ROUND="):
                rounds += 1
                if line.strip() != f"ROUND={rounds} vertical=10 horizontal=10 thumb=PASS crop=PASS brush=PASS export=PASS panels=PASS":
                    raise SystemExit(f"M3 run {run} failed: {line.strip()}")
            if line.startswith("PHASE="):
                phase = line.split()[0][6:]
                readings[phase] = sample(process.pid, f"m3_run{run}_{phase}", details=phase in ("BASELINE", "IDLE_30S"))
                if service_pids():
                    raise SystemExit(f"M3 unexpected service at {phase}: {service_pids()}")
                ack.write(b"sampled\n")
    if rounds != 20 or list(readings) != ["BASELINE", "PEAK", "IDLE_6S", "IDLE_30S"]:
        raise SystemExit(f"M3 incomplete run {run}: rounds={rounds} phases={list(readings)}")
    recovery.append(readings["IDLE_30S"] - readings["BASELINE"])
    print(f"M3_RUN={run} rounds={rounds} baseline={readings['BASELINE']} peak={readings['PEAK']} idle6={readings['IDLE_6S']} idle30={readings['IDLE_30S']} delta30={recovery[-1]} bytes")
recovery_median = median(recovery)
check("M3 30s recovery", f"delta median={recovery_median} bytes ({recovery_median / 2**20:.3f} MiB) XPC=0",
      recovery_median <= limit and not service_pids())

# M4. Ten capture signpost sets, cold plus nine warm starts.
def measure_latency():
    with launch("--measure-s5", "latency", stdout=sp.PIPE) as process:
        output, _ = process.communicate(timeout=120)
        (root / "m4_latency.txt").write_text(output)
        print(output, end="")
        if process.returncode:
            if "Measurement needs an isolated suite and screen recording access." in output:
                blocked.append("M4 latency needs Screen Recording permission")
                print("M4 latency: UNVERIFIED, Screen Recording permission is not granted")
                return
            check("M4 latency", f"measurement process exit={process.returncode}", False)
            return
    predicate = f'subsystem == "io.github.dark-hxx.Mica" AND category == "Capture" AND processID == {process.pid}'
    log = sp.check_output(["/usr/bin/log", "show", "--predicate", predicate, "--signpost", "--style", "ndjson", "--last", "3m"], text=True)
    (root / "m4_signposts.ndjson").write_text(log)
    intervals = {name: [] for name in ("HotkeyToFreeze", "Enumerate", "CursorCapture", "Present")}
    begins = {}
    for line in log.splitlines():
        event = json.loads(line)
        name = event.get("signpostName")
        if name not in intervals:
            continue
        key = (name, event["signpostID"])
        stamp = datetime.strptime(event["timestamp"], "%Y-%m-%d %H:%M:%S.%f%z")
        if event["signpostType"] == "begin" and key not in begins:
            begins[key] = stamp
            continue
        if event["signpostType"] != "end" or event["eventMessage"] == "cancelled":
            raise SystemExit(f"M4 invalid signpost interval {name}")
        intervals[name].append((stamp - begins.pop(key)).total_seconds() * 1000)
    if begins or any(len(values) != 10 for values in intervals.values()):
        raise SystemExit("M4 expected 10 complete cold/warm signpost sets")
    latency = intervals["HotkeyToFreeze"]
    print("M4_HOTKEY_TO_FREEZE_MS=" + ",".join(f"{value:.3f}" for value in latency))
    check("M4 latency", f"cold={latency[0]:.3f} warm_p50={median(latency[1:]):.3f} p95={max(latency):.3f} max={max(latency):.3f} ms",
          max(latency) <= 150)

measure_latency()

# M5. Exercise the wheel state machine with a controlled event sink before settling.
with handshake("cpu") as (process, ack), (root / "m5_cpu.log").open("w") as trace:
    phases = {}
    auto = False
    for line in process.stdout:
        trace.write(line)
        if line.startswith("PASS ScrollAuto "):
            auto = True
        if line.startswith("PHASE="):
            phase = line.split()[0][6:]
            phases[phase] = cpu(process.pid, f"m5_{phase}")
            ack.write(b"sampled\n")
    if list(phases) != ["CPU_START", "CPU_END"] or not auto:
        raise SystemExit("M5 missing CPU handshake or ScrollAuto exercise")
    elapsed = (phases["CPU_END"] - phases["CPU_START"]) / 100
check("M5 idle CPU", f"10s CPU delta={elapsed:.2f}s ({elapsed * 10:.1f}%)", 0 <= elapsed < 0.05)

# M6. Match both the per-case byte comparisons and the closing ownership checks.
output = run_self_test("s5")
print(output, end="")
cases = re.findall(r"^PASS (\w+) \d+x\d+ FNV-1a=[a-f0-9]+ diff=0$", output, re.M)
check("M6 pixels", " ".join(cases), cases == ["vertical", "horizontal", "inertia", "fixed", "small", "rollback"])
check("M6 auto/editor", "ScrollAuto, no AX, 10 tools, crop, mosaics, Display P3, release",
      "S5B cases=6 diff=0 auto=PASS manual=PASS release=PASS" in output and
      "S5C tools=10 IME=PASS viewport=PASS mosaic=PASS brush=PASS" in output and
      "history=PASS wide=PASS P3=PASS diff=0 release=PASS" in output)

# M7. Verify the current golden file, query timing, language layout and all historical tests.
shared = sp.check_output(["swift", "run", "-c", "release", "check_shared"])
(root / "m7_check_shared.txt").write_bytes(shared)
golden = Path("tools/checks/shared/shared_golden.txt").read_bytes()
check("M7 shared", f"check_shared={len(shared.splitlines())}/{len(golden.splitlines())}",
      shared == golden and len(shared.splitlines()) == len(golden.splitlines()))
snap = re.search(r"S5A panels=(\d+) cuts=PASS lock=PASS noAX=PASS queries=200 P95=([0-9.]+)ms tabs=8x8", output)
check("M7 controls", snap[0] if snap else "missing S5A summary", snap is not None and float(snap[2]) < 1)
history = ("s1a", "s1b", "s1c", "s2a", "s2b", "s2c", "s2d", "s3a", "s3b", "s3c", "s4a", "s4b", "s4c", "s4d")
for test in history:
    run_self_test(test)
check("M7 history", f"{len(history)}/14 " + " ".join(history), len(history) == 14 and not service_pids())

if failed:
    print("S5 failed: " + ", ".join(failed))
    raise SystemExit(1)
if blocked:
    print("S5 BLOCKED: " + "; ".join(blocked))
    raise SystemExit(2)
print("S5 SINGLE-SCREEN PASS" if single else "S5 PASS")
PY
