#!/usr/bin/env bash
# Profiles CPU (exprtk) costs of noise brushes at the 500 km cap.
set -euo pipefail
if [[ $# != 2 || ! -x "${1:-}" ]]; then
    echo "Usage: bash $0 PROFILE_EXECUTABLE NEW_OUTPUT_DIRECTORY" >&2
    exit 2
fi
exe=$1
out=$2
if [[ -e "$out" ]]; then
    echo "Output path already exists: $out" >&2
    exit 2
fi
mkdir -p "$out"
script_dir=$(cd "$(dirname "$0")" && pwd)
{
    date -u '+start_utc,%Y-%m-%dT%H:%M:%SZ'
    printf 'uname,'; uname -srmo
    printf 'session_type,%s\n' "${XDG_SESSION_TYPE:-unavailable}"
    printf 'load_start,'; uptime
    printf 'cpu,'; awk -F: '/model name/ {sub(/^[ \t]+/, "", $2); print $2; exit}' /proc/cpuinfo
    printf 'revision,'; git rev-parse --short HEAD
    printf 'worktree_status\n'; git --no-pager status --short
} > "$out/environment.txt"
printf 'vertices,brush,params,backend,repetition,metric,count,median,p95\n' > "$out/metrics.csv"
# Each entry is BRUSH|PARAMETER=VALUE: bundled defaults and the most expensive settings.
cases=("fbm|octaves=6" "fbm|octaves=16" "Ridge Noise|Octaves=4" "Ridge Noise|Octaves=16"
       "Power-Law Spectral Noise|Resolution=32" "Power-Law Spectral Noise|Resolution=128")
index=0
for vertices in 100000 250000 1000000; do
    for entry in "${cases[@]}"; do
        brush=${entry%%|*}
        param=${entry#*|}
        index=$((index + 1))
        echo "Profiling $vertices vertices, $brush ($param)" >&2
        name="$vertices-$index"
        "$exe" --vertices "$vertices" --scenario paint --brush "$brush" --brush-param "$param" \
            --radius-km 500 --visible --warmup 20 --frames 60 --repetitions 3 \
            > "$out/$name.raw" 2> "$out/$name.stderr"
        awk -v expectedVertices="$vertices" -v expectedVisible=1 -v expectedWarmup=20 \
            -v expectedFrames=60 -v repetitions=3 -v expectedBrush="$brush" \
            -v expectedRadius=500 -v outputFile="$out/metrics.csv" \
            -f "$script_dir/check_brush_profile.awk" "$out/$name.raw"
    done
done
printf 'load_end,' >> "$out/environment.txt"; uptime >> "$out/environment.txt"
