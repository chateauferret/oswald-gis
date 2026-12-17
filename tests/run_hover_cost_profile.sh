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
    printf 'egl_vendor_override,%s\n' "${__EGL_VENDOR_LIBRARY_FILENAMES:-none}"
    printf 'load_start,'; uptime
    printf 'revision,'; git rev-parse --short HEAD
    printf 'worktree_status\n'; git --no-pager status --short
} > "$out/environment.txt"
for vertices in 100000 2000000; do
    for interval in 0 1; do
        name="$vertices-swap$interval"
        echo "Profiling $name, tooltip on/off" >&2
        "$exe" --vertices "$vertices" --hover-cost-suite --visible \
            --warmup 60 --frames 240 --repetitions 3 --swap-interval "$interval" \
            > "$out/$name.raw" 2> "$out/$name.stderr"
    done
done
{
    date -u '+end_utc,%Y-%m-%dT%H:%M:%SZ'
    printf 'load_end,'; uptime
} >> "$out/environment.txt"
