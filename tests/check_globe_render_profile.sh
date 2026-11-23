#!/usr/bin/env bash
set -euo pipefail

if [[ $# != 1 ]]; then
    echo "Usage: bash $0 PROFILE_EXECUTABLE" >&2
    exit 2
fi

"$1" --vertices 1000 --warmup 1 --frames 10 --repetitions 2 |
    awk -F, '
        $1 == "case" {
            if (cases && metrics != 4) exit 1
            width=$5; height=$7; projection=$9; graticule=$11; wire=$13; repetition=$15
            if ($3 != 1000 || $17 != 1 || $19 != 10 ||
                !((width == 320 && height == 200) || (width == 1280 && height == 800)) ||
                (projection != "globe" && projection != "equirectangular") ||
                (graticule != 0 && graticule != 1) || (wire != 0 && wire != 1) ||
                (repetition != 1 && repetition != 2)) exit 1
            key=width SUBSEP projection SUBSEP graticule SUBSEP wire SUBSEP repetition
            if (seen[key]++) exit 1
            cases++; metrics=0; delete names; next
        }
        $1 == "metric" { next }
        $1 == "cpu_submit" || $1 == "gpu_renderer" || $1 == "gpu_globe" ||
        $1 == "gpu_wireframe" {
            if (!cases || names[$1]++) exit 1
            if ($1 == "gpu_wireframe" && wire == 0) {
                if ($2 != 0 || $3 != "unavailable" || $4 != "unavailable") exit 1
            } else {
                if ($2 != 10 || $3 !~ /^[0-9]+[.][0-9]+$/ ||
                    $4 !~ /^[0-9]+[.][0-9]+$/ || $3 + 0 > $4 + 0) exit 1
            }
            metrics++; next
        }
        END {
            if (cases != 32 || metrics != 4) {
                print "Invalid renderer profile output: " cases " cases" > "/dev/stderr"
                exit 1
            }
        }
    '
