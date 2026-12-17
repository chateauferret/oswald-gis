#!/usr/bin/env bash
set -euo pipefail
if [[ $# != 1 ]]; then
    echo "Usage: bash $0 PROFILE_EXECUTABLE" >&2
    exit 2
fi
"$1" --vertices 1000 --hover-cost-suite --warmup 4 --frames 10 --repetitions 2 |
    awk -F, '
    function finish() {
        if (!cases) return
        if (rows != 23) exit 1
        for (name in wanted) {
            if (!(name in seen)) exit 1
            expected = (name ~ /^hover_/ && !tooltip) ? 0 : 10
            if (count[name] != expected) exit 1
        }
    }
    BEGIN {
        split("frame ui swap gpu_globe globe_submit imgui_status_submit hover_pick hover_nearest hover_composite hover_format terrain_buffer_queries", names, " ")
        for (i in names) wanted[names[i]] = 1
    }
    $1 == "metadata" {
        finish()
        if ($5 != 1000 || $13 != 4 || $15 != 10) exit 1
        cases++; rows = 0
        delete seen; delete count
    }
    $1 == "hover_cost_config" {
        tooltip = $3
        if ($2 != "tooltip" || (tooltip != 0 && tooltip != 1) ||
            $4 != "relaxation_iterations" || $5 != 0) exit 1
        modes[tooltip]++
    }
    NF == 4 && $1 != "metric" {
        rows++
        if (seen[$1]++) exit 1
        count[$1] = $2
        if ($2 == 0) {
            if ($3 != "unavailable" || $4 != "unavailable") exit 1
        } else if ($2 != 10 || $3 !~ /^[0-9]+[.][0-9]+$/ ||
                   $4 !~ /^[0-9]+[.][0-9]+$/ || $3 + 0 > $4 + 0) exit 1
    }
    END {
        finish()
        if (cases != 4 || modes[0] != 2 || modes[1] != 2) exit 1
    }'
