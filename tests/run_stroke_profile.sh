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
printf 'vertices,scenario,backend,radius_km,profile_sync,repetition,metric,count,median,p95\n' \
    > "$out/metrics.csv"
# The normal run measures actual behavior; the forced-sync run drains the GPU at
# stroke boundaries to separate waiting from work and is not representative timing.
for sync in 0 1; do
    flag=()
    [[ $sync == 1 ]] && flag=(--profile-sync)
    for vertices in 100000 250000; do
        echo "Profiling $vertices vertices, profile sync $sync" >&2
        name="$vertices-sync$sync"
        "$exe" --vertices "$vertices" --stroke-suite "${flag[@]}" --visible \
            --warmup 20 --frames 120 --repetitions 3 \
            > "$out/$name.raw" 2> "$out/$name.stderr"
        awk -v expectedVertices="$vertices" -v expectedVisible=1 -v expectedWarmup=20 \
            -v expectedFrames=120 -v repetitions=3 -v expectedSync="$sync" \
            -v outputFile="$out/metrics.csv" \
            -f "$script_dir/check_stroke_profile.awk" "$out/$name.raw"
    done
done
{
    date -u '+end_utc,%Y-%m-%dT%H:%M:%SZ'
    printf 'load_end,'; uptime
} >> "$out/environment.txt"
