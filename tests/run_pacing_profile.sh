#!/usr/bin/env bash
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
printf 'vertices,scenario,swap_interval,repetition,frame_index,start_ms,end_ms,frame_ms,pre_swap_ms,swap_ms,input_to_ui_ms,ui_ms,globe_submit_ms,imgui_submit_ms\n' > "$out/frames.csv"
printf 'vertices,scenario,swap_interval,repetition,metric,count,median_ms,p95_ms\n' > "$out/metrics.csv"
for vertices in 100000 250000; do
    echo "Profiling $vertices vertices" >&2
    "$exe" --vertices "$vertices" --pacing-suite --visible --warmup 40 --frames 240 \
        --repetitions 3 > "$out/$vertices.raw" 2> "$out/$vertices.stderr"
    awk -v expectedVertices="$vertices" -v expectedVisible=1 -v expectedWarmup=40 \
        -v expectedFrames=240 -v repetitions=3 -v frameFile="$out/frames.csv" \
        -v metricFile="$out/metrics.csv" -f "$script_dir/check_pacing_profile.awk" \
        "$out/$vertices.raw"
done
{
    date -u '+end_utc,%Y-%m-%dT%H:%M:%SZ'
    printf 'load_end,'; uptime
} >> "$out/environment.txt"
