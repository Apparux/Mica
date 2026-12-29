#!/bin/bash
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
dir="$root/build/s0-probes"
probe="$dir/apps.noindex/MicaProbes.app/Contents/MacOS/MicaProbes"
[[ -x $probe ]] || { echo "Run bash mac/scripts/build_probes_app.sh first" >&2; exit 1; }
if [[ $# == 2 && $1 == --image ]]; then shift; fi
[[ $# -le 1 && ${1-} != --image ]] || { echo "Usage: measure_p5.sh [--image] [image.png]" >&2; exit 1; }
args=(--probe p5 --rounds 20 --sample-ack)
if (($#)); then
    [[ -r $1 ]] || { echo "Cannot read $1" >&2; exit 1; }
    args+=(--image "$1")
fi

# The probe waits at each marker until both external samples have finished.
fifo=$(mktemp -d "$dir/.sampler.XXXXXX")
trap 'rm -f "$fifo/ack"; rmdir "$fifo"' EXIT
mkfifo "$fifo/ack"
summary="$dir/p5_summary.txt"
: > "$summary"
for run in 1 2 3; do
    base="$dir/p5_run$run"
    "$probe" "${args[@]}" < "$fifo/ack" 2>&1 | tee "${base}_phases.txt" |
    while read -r marker first second; do
        echo "$marker $first $second"
        case "$marker" in
            PHASE=BASELINE) pid=${first#pid=} ;;
            PHASE=PEAK|PHASE=IDLE_5S|PHASE=IDLE_30S|PHASE=IDLE_60S) ;;
            *) continue ;;
        esac
        sample="${base}_${marker#PHASE=}"
        /usr/bin/footprint "$pid" > "${sample}_footprint.txt"
        /usr/bin/vmmap --summary "$pid" > "${sample}_vmmap.txt"
        echo sampled >&3
    done 3>"$fifo/ack"
    awk '
        /PHASE=PEAK/ { split($2, a, "="); lines = a[2]+0 }
        $1 == "phys_footprint:" {
            if ($3 == "GB") mb = $2 * 1024
            else if ($3 == "MB") mb = $2
            else if ($3 == "KB") mb = $2 / 1024
            else if ($3 == "B") mb = $2 / 1048576
            else exit 1
            if (FILENAME ~ /_BASELINE_/) baseline = mb
            if (FILENAME ~ /_PEAK_/) peak = mb
            if (FILENAME ~ /_IDLE_30S_/) idle = mb
            count++
        }
        END {
            if (count != 5 || !baseline || !peak || !idle || lines < 20) exit 1
            printf "%.6f %.6f %.6f %.6f %d\n", baseline, peak, idle, idle-baseline, lines
        }
    ' "${base}_phases.txt" "${base}_"{BASELINE,PEAK,IDLE_5S,IDLE_30S,IDLE_60S}_footprint.txt | tee -a "$summary"
done
awk '
    function median(a,b,c) {
        if (a > b) return median(b,a,c)
        return c < a ? a : (c < b ? c : b)
    }
    { for (i=1;i<=4;i++) samples[NR,i]=$i; if (NR==1 || $5<min) min=$5 }
    END {
        if (NR != 3) exit 1
        for (i=1;i<=4;i++) m[i]=median(samples[1,i],samples[2,i],samples[3,i])
        printf "baseline_mb=%.3f peak_mb=%.3f idle30s_mb=%.3f delta_30s_mb=%.3f min_lines=%d <=5.0MB=%s\n",
               m[1],m[2],m[3],m[4],min,(m[4] <= 5 ? "PASS" : "FAIL")
        if (m[4] > 5) exit 1
    }
' "$summary"
