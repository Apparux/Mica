#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
dir=build/s4-metrics
if [[ ${1:-} == --single-screen ]]; then
    dir=build/s4-metrics-single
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
single = root.name == "s4-metrics-single"
app = Path("build/mac/Mica.app")
mica = app / "Contents/MacOS/Mica"
blank = root / "app.noindex/BlankMenuApp.app/Contents/MacOS/BlankMenuApp"
limit = 5 * 1024 * 1024
failed = []
print(f"S4 measurement mode={'single-screen' if single else 'dual-screen'}")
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
    suite = "io.github.dark-hxx.Mica.s4." + uuid4().hex
    extra = ("--single-screen",) if single and "--measure-s4" in args else ()
    if executable == mica and "--self-test" not in args:
        extra += bindings
    process = sp.Popen([str(executable), "--defaults-suite", suite, *args, *extra],
                       stdin=stdin, stdout=stdout, stderr=sp.STDOUT if "--self-test" in args else None,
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
        with open(fifo, "r+b", buffering=0) as ack, launch("--measure-s4", mode, stdin=ack, stdout=sp.PIPE) as process:
            yield process, ack
            if process.wait(timeout=180):
                raise SystemExit(f"S4 {mode} process exited {process.returncode}")
    finally:
        fifo.unlink(missing_ok=True)

def run_self_test(test, extra=()):
    with launch("--self-test", test, *extra, stdout=sp.PIPE) as process:
        output, _ = process.communicate(timeout=240)
        (root / f"selftest-{test}.txt").write_text(output)
        print(output, end="")
        if process.returncode or f"{test.upper()}_SELF_TEST_OK" not in output:
            raise SystemExit(f"{test} failed with {process.returncode}")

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

# M3. Three independent runs, twenty full XPC/IOSurface OCR rounds each.
recovery, peak_xpc = [], []
for run in range(1, 4):
    readings = {}
    rounds = 0
    with handshake("ocr-stress") as (process, ack), (root / f"m3_run{run}.log").open("w") as trace:
        for line in process.stdout:
            trace.write(line)
            trace.flush()
            if line.startswith("ROUND="):
                rounds += 1
                if line.strip() != f"ROUND={rounds} xpc=PASS pin_text=PASS table=PASS qr_barcode=PASS privacy=PASS settings=PASS":
                    raise SystemExit(f"M3 round {run} failed: {line.strip()}")
            if line.startswith("PHASE="):
                phase = line.split()[0][6:]
                readings[phase] = sample(process.pid, f"m3_run{run}_{phase}")
                if phase == "PEAK":
                    pids = service_pids()
                    if len(pids) != 1:
                        raise SystemExit(f"M3 peak expected one OCR service, found {pids}")
                    peak_xpc.append(sample(pids[0], f"m3_run{run}_PEAK_xpc"))
                if phase in ("IDLE_6S", "IDLE_30S") and service_pids():
                    raise SystemExit(f"M3 service remained after {phase}: {service_pids()}")
                ack.write(b"sampled\n")
    if rounds != 20 or list(readings) != ["BASELINE", "PEAK", "IDLE_6S", "IDLE_30S"]:
        raise SystemExit(f"M3 incomplete run {run}: rounds={rounds} phases={list(readings)}")
    recovery.append(readings["IDLE_30S"] - readings["BASELINE"])
    print(f"M3_RUN={run} rounds={rounds} baseline={readings['BASELINE']} peak_main={readings['PEAK']} peak_xpc={peak_xpc[-1]} idle6={readings['IDLE_6S']} idle30={readings['IDLE_30S']} delta30={recovery[-1]} bytes")
recovery_median = median(recovery)
check("M3 30s recovery", f"delta median={recovery_median} bytes ({recovery_median / 2**20:.3f} MiB) S0_P5=+23.344 MiB XPC peak samples={peak_xpc} XPC after 6s/30s=0",
      recovery_median <= limit and not service_pids())

# M4. Ten capture signpost sets, cold plus nine warm starts.
with launch("--measure-s4", "latency", stdout=sp.PIPE) as process:
    output, _ = process.communicate(timeout=120)
    (root / "m4_latency.txt").write_text(output)
    print(output, end="")
    if process.returncode:
        raise SystemExit("M4 latency run failed")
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

# M5. Idle CPU after a real OCR and PinText selection/copy path.
with handshake("cpu") as (process, ack):
    phases = {}
    for expected in ("CPU_START", "CPU_END"):
        line = process.stdout.readline()
        if not line.startswith(f"PHASE={expected} "):
            raise SystemExit(f"M5 expected {expected}, got {line!r}")
        phases[expected] = cpu(process.pid, f"m5_{expected}")
        ack.write(b"sampled\n")
    elapsed = (phases["CPU_END"] - phases["CPU_START"]) / 100
check("M5 idle CPU", f"10s CPU delta={elapsed:.2f}s ({elapsed / 10 * 100:.1f}%)", elapsed < 0.05)

# M6. Ten timed multilingual OCR + character lookup, word range, copy, TSV and Markdown checks.
with launch("--measure-s4", "accuracy", stdout=sp.PIPE) as process:
    output, _ = process.communicate(timeout=240)
    (root / "m6_accuracy.txt").write_text(output)
    print(output, end="")
    if process.returncode:
        raise SystemExit("M6 accuracy run failed")
match = re.search(r"M6 p50_ms=([0-9.]+) p95_ms=([0-9.]+) max_ms=([0-9.]+) accuracy=100%", output)
if match is None:
    raise SystemExit("M6 missing latency summary")
check("M6 accuracy", f"P50={match[1]} P95={match[2]} Max={match[3]} ms; 10/10 multilingual + pin_text locate/word/copy + TSV/Markdown",
      "M6_SAMPLE=10" in output and "accuracy=100%" in output)

# M7. Shared golden output, smart marker pixel tests, QR/barcode, privacy masks and eight-language layout.
shared = sp.check_output(["swift", "run", "-c", "release", "check_shared"])
(root / "m7_check_shared.txt").write_bytes(shared)
golden = Path("tools/checks/shared/shared_golden.txt").read_bytes()
check("M7 shared", f"check_shared={len(shared.splitlines())}/{len(golden.splitlines())}", shared == golden and len(shared.splitlines()) == len(golden.splitlines()))
for test in ("s4b", "s4c", "s4d"):
    extra = ("--privacy-samples", "build/s4c/sample-wx0.png", "build/s4c/sample-wx2.png", "build/s4c/sample-wx3.png",
             "build/s4c/sample-wx-dark.png", "build/s4c/sample-qq1.png", "build/s4c/sample-qq3.png") if test == "s4c" else ()
    if extra and not all(Path(path).is_file() for path in extra[1:]):
        print("M7 supplemental Mac WeChat/QQ samples unavailable in build/s4c, running built-in privacy tests only")
        extra = ()
    run_self_test(test, extra)
check("M7 OCR feature matrix", "s4b MARKER_TEXT pixel/word tests + s4c QR/barcode/privacy/batch undo + s4d 7 tabs x 8 languages",
      not service_pids())

if failed:
    raise SystemExit("S4 failed: " + ", ".join(failed))
print("S4 SINGLE-SCREEN PASS" if single else "S4 PASS")
PY
