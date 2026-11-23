#!/usr/bin/env bash
set -euo pipefail

if [[ $# != 3 ]]; then
    echo "Usage: bash $0 DEBUG_PROFILER RELEASE_PROFILER NEW_OUTPUT_DIRECTORY" >&2
    exit 2
fi

debug=$1
release=$2
out=$3
if [[ ! -x "$debug" || ! -x "$release" ]]; then
    echo "Both profiler executables must exist and be executable." >&2
    exit 2
fi
if [[ -e "$out" ]]; then
    echo "Output path already exists: $out" >&2
    exit 2
fi
mkdir -p "$out"

{
    date -u '+start_utc,%Y-%m-%dT%H:%M:%SZ'
    printf 'uname,'
    uname -srmo
    printf 'session_type,%s\n' "${XDG_SESSION_TYPE:-unavailable}"
    printf 'load_start,'
    uptime
    printf 'compiler,'
    c++ --version | head -n 1
    printf 'cpu,'
    awk -F: '/model name/ {sub(/^[ \t]+/, "", $2); print $2; exit}' /proc/cpuinfo
    printf 'memory,'
    awk '/MemTotal/ {print $2 " " $3; exit}' /proc/meminfo
    printf 'revision,'
    git rev-parse --short HEAD
    printf 'worktree_status\n'
    git --no-pager status --short
} > "$out/environment.txt"

printf 'build,vertices,scenario,backend,wireframe,visible,swap_interval,repetition,metric,count,median_ms,p95_ms\n' > "$out/metrics.csv"
for build in Debug Release; do
    if [[ "$build" == Debug ]]; then exe=$debug; else exe=$release; fi
    for vertices in 100000 250000; do
        for interval in 1 0; do
            name="${build}-${vertices}-swap${interval}"
            echo "Profiling $name" >&2
            "$exe" --vertices "$vertices" --suite --visible --warmup 20 --frames 120 \
                --repetitions 3 --swap-interval "$interval" \
                > "$out/$name.raw" 2> "$out/$name.stderr"
            awk -F, -v build="$build" '
                $1 == "metadata" {
                    scenario=$3; vertices=$5; backend=$7; wire=$9; visible=$11;
                    interval=$17; repetition=$19; cases++; next
                }
                $1 == "metric" { inMetrics=1; next }
                inMetrics && NF == 4 {
                    printf "%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s\n",
                        build, vertices, scenario, backend, wire, visible,
                        interval, repetition, $1, $2, $3, $4
                    metrics++
                }
                END {
                    if (cases != 18 || metrics != 18 * 18) {
                        print "Unexpected profile output: " cases " cases, " metrics " metrics" > "/dev/stderr"
                        exit 1
                    }
                }
            ' "$out/$name.raw" >> "$out/metrics.csv"
        done
    done
done
{
    date -u '+end_utc,%Y-%m-%dT%H:%M:%SZ'
    printf 'load_end,'
    uptime
} >> "$out/environment.txt"
