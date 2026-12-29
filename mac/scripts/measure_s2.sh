#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
dir=build/s2-metrics
if [[ ${1:-} == --single-screen ]]; then
    dir=build/s2-metrics-single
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
single = root.name == "s2-metrics-single"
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
    suite = "io.github.dark-hxx.Mica.s2d." + uuid4().hex
    if single and "--measure-s2" in args:
        args = (*args, "--single-screen")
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

# M1: App size <= 5 MiB
size = int(sp.check_output(["du", "-sk", app]).split()[0])
logical = sum(path.stat().st_size for path in app.rglob("*") if path.is_file())
check("M1 Size", f"{size} KiB ({size * 1024} bytes allocated, {logical} bytes in files)", max(size * 1024, logical) <= limit)

# M4: HotkeyToFreeze latency (10 captures: cold + 9 warm) <= 150 ms
with launch(mica, "--measure-s2", "latency") as process:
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

# M6: 5K (5120x2880) 120-step pen + 120-step marker incremental rasterization P95 <= 4.0 ms & 0 background redraws
with launch(mica, "--measure-s2", "brush5k", stdout=sp.PIPE, text=True) as process:
    brush_out = process.stdout.read()
    if process.wait(timeout=60) != 0:
        raise SystemExit("5K brush benchmark failed:\n" + brush_out)
(root / "brush5k.txt").write_text(brush_out)
m6_line = next((l for l in brush_out.splitlines() if l.startswith("BRUSH5K ")), "")
if not m6_line:
    raise SystemExit("Missing BRUSH5K summary line")
kv = dict(item.split("=", 1) for item in m6_line.split()[1:])
pen_p95 = float(kv["pen_p95"])
marker_p95 = float(kv["marker_p95"])
all_p50 = float(kv["all_p50"])
all_p95 = float(kv["all_p95"])
all_max = float(kv["all_max"])
dirty_pct = float(kv["max_dirty_pct"])
bg_redraws = int(kv["bg_redraws"])
check("M6 Brush5K",
      f"{kv['canvas']} writes={kv['writes']} commits={kv['commits']} pen_P95={pen_p95:.3f}ms marker_P95={marker_p95:.3f}ms "
      f"all_P50={all_p50:.3f}ms all_P95={all_p95:.3f}ms all_Max={all_max:.3f}ms "
      f"max_dirty={dirty_pct:.4f}% bg_redraws={bg_redraws}",
      kv["canvas"] == "5120x2880" and kv["writes"] == "120+120" and kv["commits"] == "2" and
      pen_p95 <= 4.0 and marker_p95 <= 4.0 and all_p95 <= 4.0 and 0 < dirty_pct < 5.0 and bg_redraws == 0)

# M7 & M8: Cross-platform C11 golden + FNV-1a pixel parity + Preview/Clipboard/PNG/JPEG/Negative-origin parity
golden = Path("tools/checks/shared/shared_golden.txt").read_text(encoding="utf-8")
shared_out = sp.check_output(["swift", "run", "-c", "release", "check_shared"], text=True)
(root / "check_shared.txt").write_text(shared_out)
shared_lines = len(shared_out.splitlines())
shared_ok = (shared_out == golden)

with launch(mica, "--self-test", "s2d", stdout=sp.PIPE, text=True) as process:
    s2d_out = process.stdout.read()
    if process.wait(timeout=90) != 0 or "S2D_SELF_TEST_OK" not in s2d_out:
        raise SystemExit("s2d self-test failed:\n" + s2d_out)
(root / "self_test_s2d.txt").write_text(s2d_out)

with launch(mica, "--measure-s2", "verify", stdout=sp.PIPE, text=True) as process:
    verify_out = process.stdout.read()
    if process.wait(timeout=90) != 0:
        raise SystemExit("M7/M8 verify failed:\n" + verify_out)
(root / "verify_m7_m8.txt").write_text(verify_out)
m7_line = next((l for l in s2d_out.splitlines() if l.startswith("VERIFY_M7 ")), "")
alpha_line = next((l for l in s2d_out.splitlines() if l.startswith("VERIFY_ALPHA ")), "")
m8_line = next((l for l in verify_out.splitlines() if l.startswith("VERIFY_M8 ")), "")
if not m7_line or not alpha_line or not m8_line:
    raise SystemExit("Missing VERIFY_M7 or VERIFY_M8 output")
m7_kv = dict(item.split("=", 1) for item in m7_line.split()[1:])
m8_kv = dict(item.split("=", 1) for item in m8_line.split()[1:])
m8_kv.update(item.split("=", 1) for item in alpha_line.split()[1:])
check("M7 PixelParity",
      f"check_shared={shared_lines if shared_ok else 'mismatch'}/{len(golden.splitlines())} FNV-1a({m7_kv['cases']} items) "
      f"1x={m7_kv['hash1x']} 2x={m7_kv['hash2x']} isPictureMode={m7_kv['picture_mode']}",
      shared_ok and shared_lines == len(golden.splitlines()) and m7_kv["picture_mode"] == "PASS")
check("M8 ExportParity",
      f"compared={m8_kv['compared']} preview_export_diff={m8_kv['preview_export_diff']} icc={m8_kv['icc']} "
      f"samples={m8_kv['samples']} transparent_alpha_halo={m8_kv['transparent_alpha_halo']} jpeg_corners={m8_kv['jpeg_corners']} "
      f"neg_origin={m8_kv['neg_origin']}",
      int(m8_kv["compared"]) == 320 * 200 and m8_kv["preview_export_diff"] == "0" and m8_kv["icc"] == "DisplayP3" and
      int(m8_kv["samples"]) > 0 and m8_kv["transparent_alpha_halo"] == "0" and
      m8_kv["jpeg_corners"] == "FFFFFF" and m8_kv["neg_origin"] == "PASS")

# M2, M3 & M5: 3 independent runs x (Idle footprint vs BlankMenuApp + 20-round full 11-tool+Undo/Redo+Beautify+Settings 30s recovery + 10s idle CPU)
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
            mica, "--measure-s2", "stress", stdin=ack, stdout=sp.PIPE, text=True
        ) as process, (root / f"run{run}_phases.txt").open("w") as trace:
            for line in process.stdout:
                trace.write(line)
                if line.startswith("ROUND="):
                    number = len(rounds) + 1
                    result = "beautify-png" if number % 2 else "cancel"
                    expected = f"ROUND={number} screens={screens} tools=11 result={result}"
                    if line.strip() != expected:
                        raise SystemExit(f"Run {run} expected {expected}, got {line.strip()}")
                    rounds.append(number)
                if not line.startswith("PHASE="):
                    continue
                phase = line.split()[0][6:]
                readings[phase] = sample(process.pid, f"run{run}_{phase}")
                ack.write(b"sampled\n")
                if phase == "IDLE_5S":
                    start = cpu(process.pid, f"run{run}_start")
                    time.sleep(10)
                    times.append(cpu(process.pid, f"run{run}_end") - start)
            if process.wait() or list(readings) != phases or len(rounds) != 20:
                raise SystemExit(f"Incomplete stress run {run}")
    finally:
        fifo.unlink()
    baselines.append(readings["BASELINE"])
    recovery.append(readings["IDLE_30S"] - readings["BASELINE"])
    print(f"Run {run} screens={screens} rounds={len(rounds)} (bytes) Blank={idle[-1]}", *(f"{k}={v}" for k, v in readings.items()),
          f"delta={recovery[-1]} CPU/10s={times[-1]/100:.2f}s")
delta = int(median(baselines) - median(idle))
med_rec = int(median(recovery))
check("M2 Idle", f"Mica={int(median(baselines))} Blank={int(median(idle))} delta={delta} bytes ({delta/2**20:.3f} MiB)", delta <= limit)
check("M3 Recovery", f"median delta={med_rec} bytes ({med_rec/2**20:.3f} MiB) runs={recovery}", med_rec <= limit)
check("M5 CPU", f"max 10s delta={max(times)/100:.2f}s (<0.05s) runs={[round(t/100, 2) for t in times]}", all(0 <= t < 5 for t in times))

if failed:
    raise SystemExit("S2 failed: " + ", ".join(failed))
print("S2 SINGLE-SCREEN PASS" if single else "S2 PASS")
PY
