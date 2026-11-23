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
printf 'vertices,shader,repetition,metric,count,median_ms,p95_ms\n' > "$out/metrics.csv"
for vertices in 100000 250000; do
    echo "Profiling $vertices vertices" >&2
    "$exe" --vertices "$vertices" --compare-globe-shaders --visible --swap-interval 1 \
        --warmup 20 --frames 120 --repetitions 3 \
        > "$out/$vertices.raw" 2> "$out/$vertices.stderr"
    awk -F, -v expected="$vertices" '
        $1 == "metadata" {
            if (cases && metrics != 18) exit 1
            if ($3 != "hover" || $5 != expected || $7 != "cpu" || $9 != 0 ||
                $11 != 1 || $13 != 20 || $15 != 120 || $17 != 1 ||
                $19 < 1 || $19 > 3) exit 1
            repetition=$19; shader=""; cases++; metrics=0; delete names; next
        }
        $1 == "globe_shader" {
            shader=$2
            if (shader != "geometry" && shader != "vertex-only") exit 1
            key=repetition SUBSEP shader
            if (seen[key]++) exit 1
            next
        }
        $1 == "metric" { inMetrics=1; next }
        inMetrics && NF == 4 {
            if (shader == "" || names[$1]++) exit 1
            if ($2 == 0) {
                if ($3 != "unavailable" || $4 != "unavailable") exit 1
            } else if ($2 != 120 || $3 !~ /^[0-9]+[.][0-9]+$/ ||
                       $4 !~ /^[0-9]+[.][0-9]+$/ || $3 + 0 > $4 + 0) exit 1
            printf "%s,%s,%s,%s,%s,%s,%s\n", expected,shader,repetition,$1,$2,$3,$4
            metrics++
        }
        END {
            if (cases != 6 || metrics != 18) {
                print "Invalid shader profile output: " cases " cases" > "/dev/stderr"
                exit 1
            }
        }
    ' "$out/$vertices.raw" >> "$out/metrics.csv"
done
{
    date -u '+end_utc,%Y-%m-%dT%H:%M:%SZ'
    printf 'load_end,'; uptime
} >> "$out/environment.txt"
