#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
dir=build/s1-metrics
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

python3 -u - <<'PY' | tee "$dir/summary.txt"
from contextlib import contextmanager
from datetime import datetime
import json
import os
from pathlib import Path
import re
from statistics import median
import subprocess as sp
import time
from uuid import uuid4

root = Path("build/s1-metrics")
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
    suite = "io.github.dark-hxx.Mica.s1d." + uuid4().hex
    process = sp.Popen([executable, "--defaults-suite", suite, *args], **pipes)
    try:
        yield process
    finally:
        if process.poll() is None:
            process.terminate()
            process.wait()
        sp.run(["defaults", "delete", suite], stderr=sp.DEVNULL)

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

size = int(sp.check_output(["du", "-sk", app]).split()[0])
logical = sum(path.stat().st_size for path in app.rglob("*") if path.is_file())
check("Size", f"{size} KiB ({size * 1024} bytes allocated, {logical} bytes in files)", max(size * 1024, logical) <= limit)

with launch(mica, "--measure-s1", "latency") as process:
    if process.wait(timeout=70) != 0:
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
# Nearest rank, ceil(0.95 * 9) = 9.
check("Latency", f"cold={cold:.3f} warm P50={median(warm):.3f} P95={max(warm):.3f} Max={max(warm):.3f} ms",
      max(cold, *warm) <= 150)

idle = []
baselines = []
recovery = []
times = []
phases = ["BASELINE", "PEAK", "IDLE_5S", "IDLE_30S"]
for run in range(1, 4):
    with launch(blank) as process:
        time.sleep(10)
        idle.append(sample(process.pid, f"blank{run}"))
    fifo = root / f"ack-{os.getpid()}"
    os.mkfifo(fifo)
    readings = {}
    rounds = []
    try:
        with open(fifo, "r+b", buffering=0) as ack, launch(
            mica, "--measure-s1", "stress", stdin=ack, stdout=sp.PIPE, text=True
        ) as process, (root / f"run{run}_phases.txt").open("w") as trace:
            for line in process.stdout:
                trace.write(line)
                if line.startswith("ROUND="):
                    rounds.append(line.split()[0])
                if not line.startswith("PHASE="):
                    continue
                phase = line.split()[0][6:]
                readings[phase] = sample(process.pid, f"run{run}_{phase}")
                ack.write(b"sampled\n")
                if phase == "IDLE_5S":
                    start = cpu(process.pid, f"run{run}_start")
                    time.sleep(10)
                    times.append(cpu(process.pid, f"run{run}_end") - start)
            if process.wait() or list(readings) != phases or rounds != [f"ROUND={i}" for i in range(1, 21)]:
                raise SystemExit(f"Incomplete stress run {run}")
    finally:
        fifo.unlink()
    baselines.append(readings["BASELINE"])
    recovery.append(readings["IDLE_30S"] - readings["BASELINE"])
    print(f"Run {run} (bytes) Blank={idle[-1]}", *(f"{k}={v}" for k, v in readings.items()),
          f"delta={recovery[-1]} CPU/10s={times[-1]/100:.2f}s")
delta = median(baselines) - median(idle)
check("Idle", f"Mica={median(baselines)} Blank={median(idle)} delta={delta} bytes ({delta/2**20:.3f} MiB)", delta <= limit)
check("Recovery", f"median delta={median(recovery)} bytes ({median(recovery)/2**20:.3f} MiB)", median(recovery) <= limit)
check("CPU", f"max 10s delta={max(times)/100:.2f}s (<0.05s)", all(0 <= t < 5 for t in times))
if failed:
    raise SystemExit("S1 failed: " + ", ".join(failed))
print("S1 PASS")
PY
