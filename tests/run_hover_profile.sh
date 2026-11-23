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
{
    date -u '+start_utc,%Y-%m-%dT%H:%M:%SZ'
    printf 'uname,'; uname -srmo
    printf 'session_type,%s\n' "${XDG_SESSION_TYPE:-unavailable}"
    printf 'load_start,'; uptime
    printf 'cpu,'; awk -F: '/model name/ {sub(/^[ \t]+/, "", $2); print $2; exit}' /proc/cpuinfo
    printf 'revision,'; git rev-parse --short HEAD
    printf 'worktree_status\n'; git --no-pager status --short
} > "$out/environment.txt"
printf 'vertices,projection,scenario,motion,repetition,kind,metric,count,median,p95\n' > "$out/metrics.csv"
for caseName in globe-100000 globe-250000 map-10000; do
    projection=${caseName%-*}
    vertices=${caseName#*-}
    args=(--vertices "$vertices" --hover-suite --visible --warmup 20 --frames 120 --repetitions 3)
    if [[ "$projection" == map ]]; then args+=(--map-projection); fi
    echo "Profiling $caseName" >&2
    "$exe" "${args[@]}" > "$out/$caseName.raw" 2> "$out/$caseName.stderr"
    awk -v expectedVertices="$vertices" -v expectedProjection="$projection" \
        -v expectedVisible=1 -v expectedWarmup=20 -v frames=120 -v repetitions=3 \
        -f tests/check_hover_profile.awk "$out/$caseName.raw" >> "$out/metrics.csv"
done
{
    date -u '+end_utc,%Y-%m-%dT%H:%M:%SZ'
    printf 'load_end,'; uptime
} >> "$out/environment.txt"
