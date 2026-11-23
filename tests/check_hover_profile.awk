BEGIN {
    FS = ","
    split("hover_pick brush_pick selection_pick hover_nearest ring_outer ring_inner hover_format", stages, " ")
    for (i = 1; i <= 7; i++) valid[stages[i]] = 1
}
function finishCase(    i, name, wanted) {
    if (!cases) return
    if (metrics != 18 || timings != 7 || calls != 7 || config != 1) exit 1
    for (i = 1; i <= 7; i++) {
        name = stages[i]
        wanted = (name == "hover_pick" || name == "hover_nearest" || name == "hover_format" ||
                 (name == "brush_pick" && scenario == "brush-hover") ||
                 (name == "selection_pick" && scenario == "selection-hover") ||
                 ((name == "ring_outer" || name == "ring_inner") && scenario != "hover"))
        if (callMedian[name] != wanted || callP95[name] != wanted ||
            timingCount[name] != (wanted ? frames : 0)) exit 1
    }
}
$1 == "metadata" {
    finishCase()
    scenario = $3; vertices = $5; repetition = $19
    if ((scenario != "hover" && scenario != "brush-hover" && scenario != "selection-hover") ||
        vertices != expectedVertices || $7 != "cpu" || $9 != 0 ||
        $11 != expectedVisible || $13 != expectedWarmup || $15 != frames ||
        $17 != 1 || repetition < 1 || repetition > repetitions) exit 1
    cases++; metrics = 0; timings = 0; calls = 0; config = 0
    delete names; delete callMedian; delete callP95; delete timingCount
    next
}
$1 == "hover_config" {
    projection = $2; motion = $3
    if (projection != expectedProjection || (motion != "moving" && motion != "stationary")) exit 1
    key = scenario SUBSEP motion SUBSEP repetition
    if (seen[key]++) exit 1
    config++; next
}
$1 == "metric" || ($1 == "hover_timing" && $2 == "count") ||
    ($1 == "hover_calls" && $2 == "count") { next }
$1 == "hover_timing" || $1 == "hover_calls" {
    kind = $1; name = $2; count = $3; median = $4; p95 = $5
    if (!config || !valid[name] || names[kind SUBSEP name]++) exit 1
    if (count == 0) {
        if (median != "unavailable" || p95 != "unavailable") exit 1
    } else if (count != frames || median !~ /^[0-9]+[.][0-9]+$/ ||
               p95 !~ /^[0-9]+[.][0-9]+$/ || median + 0 > p95 + 0) exit 1
    if (kind == "hover_timing") { timings++; timingCount[name] = count }
    else { calls++; callMedian[name] = median + 0; callP95[name] = p95 + 0 }
    printf "%s,%s,%s,%s,%s,%s,%s,%s,%s,%s\n",
        vertices,projection,scenario,motion,repetition,kind,name,count,median,p95
    next
}
NF == 4 && cases && $1 != "framebuffer" {
    if (names["metric" SUBSEP $1]++) exit 1
    metrics++
    if ($1 == "frame" || $1 == "ui" || $1 == "injected_input_to_ui" ||
        $1 == "gpu_globe_draw" || $1 == "swap") {
        if ($2 != frames || $3 !~ /^[0-9]+[.][0-9]+$/ ||
            $4 !~ /^[0-9]+[.][0-9]+$/ || $3 + 0 > $4 + 0) exit 1
        printf "%s,%s,%s,%s,%s,metric,%s,%s,%s,%s\n",
            vertices,projection,scenario,motion,repetition,$1,$2,$3,$4
    }
}
END {
    finishCase()
    if (cases != 6 * repetitions) {
        print "Unexpected hover profile cases: " cases > "/dev/stderr"
        exit 1
    }
}
