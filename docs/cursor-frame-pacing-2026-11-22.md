# Cursor frame-pacing profile: 2026-11-22

This investigates the shared frame path in the
[latency plan](cursor-latency-improvement-plan.md), with wireframe disabled.
The [per-frame CSV](cursor-frame-pacing-2026-11-22.csv) contains all 5,760
measured frames. The [metrics CSV](cursor-frame-pacing-metrics-2026-11-22.csv)
contains the existing CPU and GPU aggregate metrics for all 24 cases.

## Method

- Release build (`-O3 -DNDEBUG`), commit `c6526ab` plus uncommitted changes;
  Ryzen 5 3500U/Radeon Vega 8, Mesa 26.0.8, OpenGL 4.6, Linux
  7.0.0-43, Wayland. Visible 1280x800 windows; GLFW reported a nominal
  primary-monitor refresh of 120 Hz, not necessarily the window's actual
  presentation rate. Windows were not forced to take focus.
- Orthographic globe, fixed camera, optimized globe shader, flat terrain,
  wireframe off; 100k and 250k vertices. Idle hover and brush hover use a
  moving synthetic cursor; no mouse button is pressed. Cursor position, hover
  readout, projection and mouse capture are checked. This does not measure
  painting or selection strokes.
- Compare requested swap intervals 1 and 0, with 40 warmup and 240 measured
  frames for each case. Each vertex count has three repetitions; the second
  reverses the order of the four cases. Cases create separate windows and
  reuse the same immutable grid. The 100k cases ran before the 250k cases.
- CPU frame time runs from the beginning of a loop iteration through
  `glfwSwapBuffers` returning. Swap time is the CPU duration of that call.
  The CSV's `start_ms` and `end_ms` are relative to the first measured frame
  start in each case. Differences between successive starts or successive
  ends give start-to-start or swap-return-to-swap-return intervals. Time
  between one end and the next start includes measurement bookkeeping.
  Values are recorded in memory and written after each timed case.
- GPU timer queries are collected asynchronously; both total-globe and
  globe-draw queries returned all 240 samples in each case. These GPU
  aggregates are not paired with the individual CPU rows. GPU work overlaps
  CPU stages, and the total-globe and globe-draw timings overlap each other;
  do not sum them.
- Shared machine: load averages were 6.56/4.94/4.26 at start and
  4.78/4.93/4.36 at end. Repeated GTK `gtk_disable_setlocale()` warnings
  appeared; no other profiler stderr messages or AMDGPU timeout/reset entries
  appeared during the run. There was no active profiling process afterwards.

The output validator checks case order and combinations, sample counts,
nonnegative finite decimal values, timestamp ordering, and agreement between
raw CPU percentiles and aggregate values. Percentiles use nearest rank.

## Results

Each cell is **median/p95 ms** in repetitions 1; 2; 3.

| Vertices | Scenario | Requested interval | CPU frame median/p95 |
|---|---|---:|---|
| 100k | Idle hover | 1 | 8.48/16.42; 8.47/16.30; 8.48/16.36 |
| 100k | Idle hover | 0 | 6.87/9.79; 5.96/9.37; 6.74/9.99 |
| 100k | Brush hover | 1 | 8.55/16.37; 8.50/16.45; 8.59/16.37 |
| 100k | Brush hover | 0 | 6.88/9.41; 7.05/10.22; 7.01/10.40 |
| 250k | Idle hover | 1 | 16.58/17.13; 16.59/17.24; 16.61/17.41 |
| 250k | Idle hover | 0 | 13.29/16.56; 14.29/17.35; 13.21/16.22 |
| 250k | Brush hover | 1 | 16.62/23.94; 16.64/23.49; 16.65/24.61 |
| 250k | Brush hover | 0 | 13.44/16.85; 15.06/18.98; 14.25/16.96 |

Across each set of three repetitions, median swap-call durations were
7.69–7.90 ms at 100k with interval 1, versus 5.35–6.26 ms with interval 0.
At 250k they were 15.53–15.78 ms with interval 1, versus 12.56–13.56 ms
with interval 0. Swap occupied more than half the frame in 5,747 of 5,760
measured frames. This is a wall-clock observation, not an attribution of the
wait to any one component.

To show the distribution rather than just percentiles, the table counts
frames across the three repetitions (720 per row) in **non-overlapping**
bins centered on 8.33, 16.67 and 25 ms, each with a ±1 ms half-width. The
final column independently counts frames over 25 ms and therefore overlaps
the 25 ms bin. These centers correspond approximately to one, two and three
periods at the reported nominal 120 Hz; proximity does not prove display
presentation at that cadence.

| Vertices | Scenario | Interval | 8.33 ± 1 ms | 16.67 ± 1 ms | 25 ± 1 ms | >25 ms |
|---|---|---:|---:|---:|---:|---:|
| 100k | Idle | 1 | 556 | 120 | 1 | 0 |
| 100k | Idle | 0 | 229 | 0 | 0 | 0 |
| 100k | Brush | 1 | 520 | 135 | 1 | 0 |
| 100k | Brush | 0 | 189 | 0 | 0 | 0 |
| 250k | Idle | 1 | 64 | 624 | 13 | 6 |
| 250k | Idle | 0 | 0 | 130 | 0 | 0 |
| 250k | Brush | 1 | 35 | 592 | 30 | 18 |
| 250k | Brush | 0 | 0 | 273 | 0 | 0 |

Median GPU globe-draw times ranged from 4.15–4.21 ms at 100k and
10.36–10.40 ms at 250k across scenarios and requests. The latter exceeds one
nominal 120 Hz period, so reducing globe GPU work further remains a plausible
way to improve headroom at that size, independent of the swap-request
comparison. This is not a measurement of actual scanout or GPU queue depth.

## Interpretation and next step

Requesting interval 0 consistently produced lower CPU frame medians in these
runs and lower p95 in most cases; the largest p95 differences are in the
100k cases and 250k brush hover. The frame distributions also change
substantially. This supports investigating an **opt-in, user-configurable
swap-interval request**, rather than changing the default: compare real
interactive feel, tearing and GPU load with both settings and, if useful,
repeat on the NVIDIA machine. Preserve interval 1 as the default until those
trade-offs are understood.

These are not physical mouse-to-display measurements. Synthetic
input-to-UI excludes OS delivery, rendering, compositor and scanout. A swap
interval is a request; compositor behavior, occlusion, actual presentation,
tearing, GPU utilization and queue depth were not measured. Swap duration can
include driver/GPU synchronization, compositor pacing, or scheduling.
The shared load, sequential windows and instrumentation make causal claims
premature. Do not equate shorter CPU frame times with a measured reduction in
displayed cursor latency. Wireframe optimization is not a priority for this
investigation because users can disable it.

## Reproduction

On a safely idle machine, with an already configured Release build:

```sh
cmake --build build/cursor-profile-release --target cursor_latency_profile
bash tests/run_pacing_profile.sh \
    build/cursor-profile-release/cursor_latency_profile \
    /path/to/new-results-directory
```

The runner refuses to overwrite a directory and may leave partial output on
failure. It creates bounded sequential windows, and stops if a pacing window
is closed or minimized. The `cursor_profile_pacing_output` CTest exercises
both requested intervals, both scenarios and reversed repetition order on a
1k grid. Raw profiler output, stderr and environment information are also
retained in the runner's output directory.
