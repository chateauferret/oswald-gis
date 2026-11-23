# Repeated visible cursor profiling: 2026-11-22

These are synthetic, instrumented measurements on a shared machine, not
physical mouse-to-display latency. They extend the
[initial baseline](cursor-latency-baseline-2026-11-22.md) and inform the
[improvement plan](cursor-latency-improvement-plan.md). The
[CSV](cursor-latency-visible-2026-11-22.csv) contains all 192 cases, all
23 metrics, and the median, p95 and sample count for each repetition.

## Method and limitations

- AMD Ryzen 5 3500U with Radeon Vega 8, Mesa 26.0.8, OpenGL 4.6, Linux
  7.0.0-43 and Wayland. The primary monitor reported a nominal 120 Hz;
  each visible window had a 1280x800 framebuffer.
- GCC 15.2.0 Debug (`-g`) and Release (`-O3 -DNDEBUG`), commit `c6526ab`
  plus uncommitted profiling and build changes. Windows were visible but
  not forced to take focus.
- Each combination of build, 100k/250k vertices and requested swap interval
  1/0 ran three repetitions of eight scenarios: idle and brush hover with
  wireframe off/on, and CPU/GPU paint and radius selection with wireframe
  off. Each case used 20 warmup and 120 measured frames. Grid generation
  used five relaxation passes. The scripted continuous Raise/Lower brush
  and selection used 500 km radius; brush rate was 128 units/s.
- From 03:36 to 04:18 UTC the machine was shared with desktop applications;
  another application instance was also observed around the run. Starting load averages were
  7.70/7.47/5.23 and ending averages 5.81/5.95/6.05. Runs were sequential,
  not randomized or paired, and were not performed under controlled load.
  GTK repeatedly warned that `gtk_disable_setlocale()` must precede
  `gtk_init()`; profiling nevertheless completed all cases.
- Input was injected into ImGui. Input-to-UI excludes OS delivery, GPU
  execution, compositor and scanout. Tearing and actual presentation policy
  were not measured. Swap interval is a request, not proof of actual VSync.
- CPU sub-stages overlap parent stages and can include GPU synchronization.
  GPU stages overlap the overall GPU renderer timer and may execute
  asynchronously relative to CPU stages. Do not sum these measurements.
  Instrumentation and harness checks have overhead.

Reproduce using already-built Debug and Release profilers:

```sh
bash tests/run_cursor_latency_profile.sh \
    build/ninja/cursor_latency_profile \
    build/cursor-profile-release/cursor_latency_profile \
    /path/to/new-results-directory
```

All cases returned 120 frame, overall GPU and globe-draw samples. Wireframe
timings had 120 samples in the 48 wireframe cases and none otherwise; dirty
composition had 120 samples in the 48 painting cases and none otherwise.
Other conditional stages likewise report their sample counts; unavailable
stages are not zero-duration measurements. The CSV was checked for 4,416
rows, the expected combinations, distinct metrics, and finite ordered
percentiles for nonempty samples.

Both application configurations built successfully after instrumentation.
Debug profiler, brush and selection tests passed, as did the Release profiler
suite. The existing `globe_renderer` test failed in both configurations on a
GPU versus CPU Gaussian Blur comparison; the cause has not been established.
The profiling paint workload used Raise/Lower, not Gaussian Blur.

## Selected Release results

Each cell lists the three repetitions as **median/p95 ms**. Full Debug,
swap, input-to-UI and sub-stage values are in the CSV.

| Vertices | Scenario | Requested swap | Frame, repetitions 1; 2; 3 |
|---:|---|---:|---|
| 100k | Hover | 1 | 24.21/38.95; 24.47/41.51; 24.21/42.31 |
| 100k | Hover | 0 | 13.92/30.40; 13.90/30.08; 14.34/30.52 |
| 100k | Hover, wireframe | 1 | 27.89/51.51; 27.87/48.77; 26.96/49.53 |
| 100k | Paint, CPU | 1 | 23.82/42.91; 25.23/46.41; 25.15/49.47 |
| 100k | Paint, GPU | 1 | 32.92/51.09; 35.64/52.10; 33.80/52.41 |
| 100k | Selection, CPU | 1 | 21.45/49.85; 33.01/48.37; 29.07/48.21 |
| 100k | Selection, GPU | 1 | 32.91/55.19; 33.82/54.50; 34.54/56.32 |
| 250k | Hover | 1 | 33.08/34.30; 33.08/34.34; 33.18/34.17 |
| 250k | Hover | 0 | 19.48/33.18; 20.39/33.16; 19.23/32.90 |
| 250k | Hover, wireframe | 1 | 41.73/50.08; 41.67/50.10; 41.67/50.21 |
| 250k | Paint, CPU | 1 | 33.32/40.89; 33.29/41.13; 33.34/41.05 |
| 250k | Paint, GPU | 1 | 51.72/61.03; 53.79/62.32; 52.90/61.02 |
| 250k | Selection, CPU | 1 | 48.84/55.77; 48.83/53.88; 48.53/53.77 |
| 250k | Selection, GPU | 1 | 76.47/84.10; 78.51/85.95; 78.11/86.08 |

## Interpretation and next steps

1. **Shared rendering and pacing merit investigation.** For Release hover,
   requested interval 0 had lower median frame times than interval 1 in these
   runs. At 100k the respective swap medians were 13.10-13.53 and
   23.52-23.76 ms; at 250k they were 18.08-19.63 and 32.02-32.12 ms.
   The differences are not a controlled causal test of VSync, and interval 0
   is not evidence that tearing is acceptable. Keep the application default
   unchanged until a configurable option is evaluated.
2. **Rendering cost grows with grid size.** Release hover globe-draw medians
   at interval 1 were 7.28-7.50 ms at 100k and 19.00-19.36 ms at 250k.
   The separate wireframe pass was approximately 4.54 ms and 11.28 ms,
   respectively. Investigate globe and wireframe rendering first for a
   shared-path improvement, with visual-correctness checks and matched
   before/after visible runs.
3. **Selection has a separate bottleneck.** At 250k, Release interval-1 CPU
   selection UI medians were 45.67-46.88 ms, with 43.08-44.35 ms in the
   selection renderer-update scope. This CPU scope can include waiting for
   prior GPU work: investigate buffer update and synchronization before
   attributing the whole duration to upload bandwidth. GPU selection also
   spent 28.45-29.18 ms in the nested readback scope.
4. **GPU painting waits are significant in this workload.** At 250k,
   interval-1 Release GPU brush application medians were 48.88-50.98 ms.
   Nested error-flag readback was 31.51-31.95 ms, output readback
   11.85-12.08 ms, and terrain preparation 7.01-7.08 ms. Readbacks can wait
   for earlier GPU commands; these figures do not isolate transfer costs.
5. **Build mode matters.** At 250k with interval 1, Debug CPU selection UI
   medians were 318.26-319.09 ms versus 45.67-46.88 ms in Release. The
   sequential shared-load comparison is indicative rather than controlled.

Repeat key visible cases with competing workloads idle before treating the
differences as causal; compare the NVIDIA machine if useful. Physical
input-to-display measurement remains optional.
