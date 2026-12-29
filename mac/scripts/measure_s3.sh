#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
dir=build/s3-metrics
if [[ ${1:-} == --single-screen ]]; then
    dir=build/s3-metrics-single
    shift
fi
[[ $# == 0 ]] || { echo "Usage: $0 [--single-screen]" >&2; exit 1; }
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
from contextlib import contextmanager
from datetime import datetime
import json
import os
from pathlib import Path
import re
from statistics import median
import subprocess as sp
import sys
import time
from uuid import uuid4

root = Path(sys.argv[1])
single = root.name == "s3-metrics-single"
screens = 1 if single else 2
print(f"Expected frozen displays per round: {screens}")
blank = root / "app.noindex/BlankMenuApp.app/Contents/MacOS/BlankMenuApp"
app = Path("build/mac/Mica.app")
mica = app / "Contents/MacOS/Mica"
limit = 5 * 1024 * 1024
failed = []

def check(name, value, ok):
    print(f"{name}: {value} {'PASS' if ok else 'FAIL'}")
    if not ok:
        failed.append(name)

@contextmanager
def launch(executable, *args, **pipes):
    suite = "io.github.dark-hxx.Mica.s3." + uuid4().hex
    if single and "--measure-s3" in args:
        args = (*args, "--single-screen")
    process = sp.Popen([executable, "--defaults-suite", suite, *args], **pipes)
    try:
        yield process
    finally:
        if process.poll() is None:
            process.terminate()
            process.wait()
        sp.run(["defaults", "delete", suite], stderr=sp.DEVNULL)
        (Path.home() / "Library/Preferences" / f"{suite}.plist").unlink(missing_ok=True)

def sample(pid, tag):
    data = sp.check_output(["/usr/bin/footprint", "--format", "bytes", str(pid)], text=True)
    (root / f"{tag}_footprint.txt").write_text(data)
    with (root / f"{tag}_vmmap.txt").open("w") as out:
        sp.run(["/usr/bin/vmmap", "--summary", str(pid)], stdout=out, check=True)
    return int(re.search(r"phys_footprint:\s+(\d+) B", data)[1])

def cpu(pid, tag):
    data = sp.check_output(["ps", "-p", str(pid), "-o", "cputime=,pcpu="], text=True)
    (root / f"{tag}_cpu.txt").write_text(data)
    parts = data.split()[0].split(":")
    return round(sum(float(v) * 60**i for i, v in enumerate(reversed(parts))) * 100)

# M1: App size <= 5 MiB
size = int(sp.check_output(["du", "-sk", app]).split()[0])
logical = sum(path.stat().st_size for path in app.rglob("*") if path.is_file())
check("M1 Size", f"{size} KiB ({size * 1024} bytes allocated, {logical} bytes in files)", max(size * 1024, logical) <= limit)

# M4: HotkeyToFreeze latency (10 captures: cold + 9 warm) <= 150 ms
with launch(mica, "--measure-s3", "latency") as process:
    if process.wait(timeout=80) != 0:
        raise SystemExit("Latency run failed")
predicate = f'subsystem == "io.github.dark-hxx.Mica" AND category == "Capture" AND processID == {process.pid}'
log = sp.check_output(["/usr/bin/log", "show", "--predicate", predicate, "--signpost",
                       "--style", "ndjson", "--last", "2m"], text=True)
(root / "signposts.ndjson").write_text(log)
names = ["HotkeyToFreeze", "Enumerate", "CursorCapture", "Present"]
intervals = {name: [] for name in names}
begin = {}
for line in log.splitlines():
    event = json.loads(line)
    name = event.get("signpostName")
    if name not in intervals:
        continue
    key = (name, event["signpostID"])
    stamp = datetime.strptime(event["timestamp"], "%Y-%m-%d %H:%M:%S.%f%z")
    if event["signpostType"] == "begin" and key not in begin:
        begin[key] = stamp
        continue
    if event["signpostType"] != "end" or event["eventMessage"] == "cancelled":
        raise SystemExit(f"Invalid interval: {name}")
    intervals[name].append((stamp - begin.pop(key)).total_seconds() * 1000)
if begin or any(len(times) != 10 for times in intervals.values()):
    raise SystemExit("Expected 10 complete sets of capture signposts")
print("ms  " + " ".join(names))
for i, times in enumerate(zip(*intervals.values()), 1):
    print(f"{i:2}  " + " ".join(f"{v:10.3f}" for v in times))
cold, *warm = intervals["HotkeyToFreeze"]
check("M4 Latency", f"cold={cold:.3f} warm P50={median(warm):.3f} P95={max(warm):.3f} Max={max(warm):.3f} ms",
      max(cold, *warm) <= 150)

def benchmark(mode):
    with launch(mica, "--measure-s3", mode, stdout=sp.PIPE, text=True) as process:
        output, _ = process.communicate(timeout=90)
        (root / f"{mode}.txt").write_text(output)
        if process.returncode:
            raise SystemExit(f"{mode} failed:\n{output}")
    for line in output.splitlines():
        print(line)
        if line.startswith("VERIFY_"):
            return dict(field.split("=", 1) for field in line.split()[1:])
    raise SystemExit(f"Missing measurement for {mode}")

zoom = benchmark("zoom")
check("M6 Zoom", f"2560x1600 steps={zoom['steps']} P50={zoom['p50']} P95={zoom['p95']} Max={zoom['max']} ms "
      f"drift={zoom['drift']} pt", int(zoom["steps"]) == 120 and float(zoom["p95"]) <= 8 and float(zoom["drift"]) == 0)
golden = Path("tools/checks/shared/shared_golden.txt").read_bytes()
shared = sp.check_output(["swift", "run", "-c", "release", "check_shared"])
(root / "check_shared.txt").write_bytes(shared)
check("M7 Lossless", f"4 rotations + 2 flips memcmp={zoom['memcmp']} shared={len(shared.splitlines())}/{len(golden.splitlines())}",
      shared == golden and len(shared.splitlines()) == len(golden.splitlines()) and zoom["memcmp"] == "0")
verify = benchmark("verify")
hashes = verify["hashes"].split(",")
check("M8 Pixels", f"{verify['icc']} {verify['pixels']} px diff={verify['diff']} "
      f"FNV-1a {verify['zoom']}%={verify['hashes']}", verify["icc"] == "DisplayP3" and verify["diff"] == "0"
      and len(hashes) == 3 and len(set(hashes)) == 1 and int(verify["pixels"]) == 680 * 440)

@contextmanager
def handshake(mode):
    fifo = root / f"ack-{os.getpid()}"
    os.mkfifo(fifo)
    try:
        with open(fifo, "r+b", buffering=0) as ack, launch(
            mica, "--measure-s3", mode, stdin=ack, stdout=sp.PIPE, text=True
        ) as process:
            yield process, ack
            if process.wait(timeout=30):
                raise SystemExit(f"Incomplete {mode} run")
    finally:
        fifo.unlink()

times = {}
with handshake("cpu") as (process, ack):
    for phase in ("PINS_3", "CLOSED"):
        line = process.stdout.readline()
        if not line.startswith(f"PHASE={phase} "):
            raise SystemExit(f"Expected CPU phase {phase}, got {line}")
        start = cpu(process.pid, f"{phase}_start")
        time.sleep(10)
        times[phase] = cpu(process.pid, f"{phase}_end") - start
        ack.write(b"sampled\n")
check("M5 CPU", f"3 pins={times['PINS_3']/100:.2f}s/10s closed={times['CLOSED']/100:.2f}s/10s",
      all(0 <= t < 5 for t in times.values()))

idle = []
baselines = []
recovery = []
phases = ["BASELINE", "PEAK", "IDLE_5S", "IDLE_30S"]
for run in range(1, 4):
    with launch(blank) as process:
        time.sleep(10)
        idle.append(sample(process.pid, f"blank{run}"))
    readings = {}
    rounds = 0
    with handshake("stress") as (process, ack), (root / f"run{run}_phases.txt").open("w") as trace:
        for line in process.stdout:
            trace.write(line)
            trace.flush()
            if line.startswith("ROUND="):
                rounds += 1
                expected = f"ROUND={rounds} screens={screens} pins=2 zoom=150 tools=11 undo=5 redo=3"
                if line.strip() != expected:
                    raise SystemExit(f"Run {run} expected {expected}, got {line.strip()}")
            if line.startswith("PHASE="):
                phase = line.split()[0][6:]
                readings[phase] = sample(process.pid, f"run{run}_{phase}")
                ack.write(b"sampled\n")
        if list(readings) != phases or rounds != 20:
            raise SystemExit(f"Incomplete stress run {run}")
    baselines.append(readings["BASELINE"])
    recovery.append(readings["IDLE_30S"] - readings["BASELINE"])
    print(f"Run {run} screens={screens} rounds={rounds} (bytes) Blank={idle[-1]}",
          *(f"{k}={v}" for k, v in readings.items()), f"delta={recovery[-1]}")
delta = median([a - b for a, b in zip(baselines, idle)])
med_rec = median(recovery)
check("M2 Idle", f"Mica={median(baselines)} Blank={median(idle)} paired median delta={delta} bytes ({delta/2**20:.3f} MiB)",
      delta <= limit)
check("M3 Recovery", f"median delta={med_rec} bytes ({med_rec/2**20:.3f} MiB) runs={recovery}", med_rec <= limit)

if failed:
    raise SystemExit("S3 failed: " + ", ".join(failed))
print("S3 SINGLE-SCREEN PASS" if single else "S3 PASS")
PY
