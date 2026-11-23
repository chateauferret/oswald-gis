#!/usr/bin/env bash
set -euo pipefail

if [[ ( $# != 2 && $# != 3 ) || ! -x "${1:-}" ||
      ( $# == 3 && "$3" != "--include-large" ) ]]; then
    echo "Usage: bash $0 PROFILE_EXECUTABLE NEW_OUTPUT_DIRECTORY [--include-large]" >&2
    exit 2
fi
exe=$1
out=$2
sizes=(100000)
if [[ $# == 3 ]]; then sizes+=(250000); fi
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
    printf 'revision,'; git rev-parse --short HEAD
    printf 'worktree_status\n'; git --no-pager status --short
} > "$out/environment.txt"
printf 'vertices,width,height,projection,graticule,wireframe,repetition,metric,count,median_ms,p95_ms\n' > "$out/metrics.csv"
for vertices in "${sizes[@]}"; do
    echo "Profiling $vertices vertices" >&2
    "$exe" --vertices "$vertices" --warmup 20 --frames 120 --repetitions 3 \
        > "$out/$vertices.raw" 2> "$out/$vertices.stderr"
    awk -F, -v expected="$vertices" '
        $1 == "case" {
            if (cases && metrics != 4) exit 1
            vertices=$3; width=$5; height=$7; projection=$9; graticule=$11
            wire=$13; repetition=$15
            if (vertices != expected || $17 != 20 || $19 != 120 ||
                !((width == 320 && height == 200) || (width == 1280 && height == 800)) ||
                (projection != "globe" && projection != "equirectangular") ||
                (graticule != 0 && graticule != 1) || (wire != 0 && wire != 1) ||
                (repetition < 1 || repetition > 3)) exit 1
            key=width SUBSEP projection SUBSEP graticule SUBSEP wire SUBSEP repetition
            if (seen[key]++) exit 1
            cases++; metrics=0; delete names; next
        }
        $1 == "cpu_submit" || $1 == "gpu_renderer" || $1 == "gpu_globe" ||
        $1 == "gpu_wireframe" {
            if (!cases || names[$1]++) exit 1
            if ($1 == "gpu_wireframe" && wire == 0) {
                if ($2 != 0 || $3 != "unavailable" || $4 != "unavailable") exit 1
            } else if ($2 != 120 || $3 !~ /^[0-9]+[.][0-9]+$/ ||
                       $4 !~ /^[0-9]+[.][0-9]+$/ || $3 + 0 > $4 + 0) exit 1
            printf "%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s\n",
                vertices,width,height,projection,graticule,wire,repetition,$1,$2,$3,$4
            metrics++; next
        }
        END {
            if (cases != 48 || metrics != 4) {
                print "Invalid renderer profile output: " cases " cases" > "/dev/stderr"
                exit 1
            }
        }
    ' "$out/$vertices.raw" >> "$out/metrics.csv"
done
{
    date -u '+end_utc,%Y-%m-%dT%H:%M:%SZ'
    printf 'load_end,'; uptime
} >> "$out/environment.txt"
