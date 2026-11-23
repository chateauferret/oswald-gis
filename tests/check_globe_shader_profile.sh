#!/usr/bin/env bash
set -euo pipefail

if [[ $# != 1 ]]; then
    echo "Usage: bash $0 PROFILE_EXECUTABLE" >&2
    exit 2
fi
"$1" --vertices 1000 --compare-globe-shaders --warmup 4 --frames 10 --repetitions 2 |
    awk -F, '
        $1 == "metadata" {
            if (cases && metrics != 18) exit 1
            repetition=$19
            if ($3 != "hover" || $5 != 1000 || $9 != 0 ||
                $13 != 4 || $15 != 10 || repetition < 1 || repetition > 2) exit 1
            cases++; metrics=0; shader=""; delete names; next
        }
        $1 == "globe_shader" {
            shader=$2
            if (shader != "geometry" && shader != "vertex-only") exit 1
            if (seen[repetition SUBSEP shader]++) exit 1
            next
        }
        $1 == "metric" { inMetrics=1; next }
        inMetrics && NF == 4 {
            if (shader == "" || names[$1]++) exit 1
            if ($2 == 0) {
                if ($3 != "unavailable" || $4 != "unavailable") exit 1
            } else if ($2 != 10 || $3 !~ /^[0-9]+[.][0-9]+$/ ||
                       $4 !~ /^[0-9]+[.][0-9]+$/ || $3 + 0 > $4 + 0) exit 1
            metrics++
        }
        END {
            if (cases != 4 || metrics != 18) {
                print "Invalid shader comparison output: " cases " cases" > "/dev/stderr"
                exit 1
            }
        }
    '
