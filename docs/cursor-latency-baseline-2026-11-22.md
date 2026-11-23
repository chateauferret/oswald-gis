# Cursor latency baseline: 2026-11-22

This is a **provisional, shared-machine baseline**, not a measurement of
physical mouse-to-display latency. It provides a repeatable comparison for the
[improvement plan](cursor-latency-improvement-plan.md). The complete
per-metric results are in [the CSV](cursor-latency-baseline-2026-11-22.csv).

## Setup and method

- AMD Ryzen 5 3500U, 8 logical CPUs, 12 GiB RAM; AMD Radeon Vega 8 integrated
  graphics, Mesa 26.0.8, OpenGL 4.6; Linux 7.0.0-43 and Wayland.
- GCC 15.2.0: current Debug build (`-g`) and separate Release build
  (`-O3 -DNDEBUG`), based on commit `c6526ab` plus the uncommitted profiling
  and build-configuration changes.
- 1280x800 framebuffer, orthographic projection, default 5 grid-relaxation
  passes, 100,000 or 250,000 vertices. One run per case, 20 warmup frames and
  120 measured frames; all 36 cases returned 120 samples for every metric.
- Idle hover, brush-ring hover, continuous Raise/Lower scripted brush, and
  radius selection; both CPU and GPU compute for paint and selection.
  The brush and selection radii are 500 km; the brush rate is set to
  128 units/s to avoid saturating the terrain during measurement. Other
  settings use their defaults. The stroke moves with the injected cursor,
  remains active during measurement, and is verified to make changes.
- The main matrix uses hidden windows. A separate 100,000-vertex Release
  suite and Debug hover case use visible windows. VSync is requested with
  swap interval 1, but hidden and visible window swaps behave differently.
- GPU globe and ImGui draw timings use asynchronously polled timer queries.
  GPU globe time covers the renderer's draw, including wireframe and any layer
  composition; it excludes GPU work submitted during UI processing. CPU
  submission and GPU execution overlap, so their times must not be added.
  Query availability checks and harness validation add some CPU overhead.
- The injected-input-to-UI metric measures from an event injected into ImGui
  until the UI has generated the overlay. It excludes OS input delivery, GPU
  rendering, compositor and monitor presentation. It is not end-to-end cursor
  latency.

The machine was not dedicated to this measurement: another `oswald_gis`
process and desktop applications were running, and no CPU or GPU isolation
was configured. Log timestamps also show an extended gap between the hidden
and visible suites. Different cases are independent, not paired frame-by-frame,
and results can reflect different system load. Percentiles use the nearest-rank
method; p95 is based on six of the 120 samples. Repeat runs on an idle machine
and measure real input-to-display latency before drawing firm conclusions.

## Visible-window Release results: 100,000 vertices

Each cell is median / p95 in milliseconds. The frame includes swap and
instrumentation. The input-to-UI number ends before rendering or presentation.

| Scenario | Frame | Injected input to UI | GPU globe draw | Swap |
|---|---:|---:|---:|---:|
| Hover | 15.92 / 33.49 | 0.20 / 0.38 | 7.96 / 8.96 | 14.42 / 32.01 |
| Hover, wireframe | 17.36 / 29.44 | 0.18 / 0.29 | 11.28 / 13.74 | 16.76 / 28.52 |
| Brush hover | 12.93 / 22.29 | 0.35 / 0.52 | 6.79 / 8.48 | 12.03 / 21.10 |
| Paint, CPU | 13.86 / 23.37 | 0.66 / 0.89 | 6.79 / 8.23 | 12.70 / 21.64 |
| Paint, GPU | 17.00 / 28.04 | 8.36 / 12.80 | 6.86 / 8.60 | 10.71 / 13.96 |
| Selection, CPU | 19.76 / 29.62 | 10.14 / 17.67 | 7.40 / 9.29 | 2.80 / 14.44 |
| Selection, GPU | 18.75 / 29.14 | 16.65 / 20.14 | 7.32 / 8.37 | 0.67 / 10.84 |

For comparison, the separately run visible Debug hover case measured
12.60 / 21.31 ms per frame and 0.47 / 0.68 ms from injected input to UI.
The gap between suites and shared workload make this an uncontrolled
comparison, not evidence that Release presentation is slower.

## Hidden-window Release scaling

Each cell is median / p95 in milliseconds. Hidden-window frame and swap
times are not a substitute for visible presentation timing.

| Scenario | 100k frame | 100k UI | 100k GPU globe | 250k frame | 250k UI | 250k GPU globe |
|---|---:|---:|---:|---:|---:|---:|
| Hover | 6.83 / 7.17 | 0.11 / 0.14 | 6.73 / 6.89 | 16.66 / 17.24 | 0.14 / 0.19 | 16.62 / 17.04 |
| Hover, wireframe | 11.24 / 11.65 | 0.12 / 0.16 | 11.17 / 11.28 | 23.31 / 27.97 | 0.16 / 0.21 | 23.72 / 27.81 |
| Brush hover | 7.09 / 7.52 | 0.26 / 0.34 | 6.71 / 6.93 | 16.95 / 17.27 | 0.31 / 0.38 | 16.57 / 16.72 |
| Paint, CPU | 7.78 / 8.13 | 0.57 / 0.70 | 6.74 / 6.83 | 17.52 / 20.44 | 1.18 / 1.35 | 16.67 / 16.80 |
| Paint, GPU | 13.68 / 14.45 | 12.93 / 13.67 | 6.75 / 6.85 | 29.80 / 30.91 | 29.08 / 30.23 | 16.68 / 16.80 |
| Selection, CPU | 7.35 / 9.61 | 6.49 / 8.69 | 7.54 / 7.71 | 23.88 / 38.07 | 23.40 / 37.17 | 14.87 / 18.06 |
| Selection, GPU | 13.82 / 14.51 | 13.42 / 14.09 | 7.21 / 7.34 | 36.20 / 38.41 | 35.90 / 37.98 | 17.45 / 17.58 |

## Debug versus Release: 100,000 vertices, hidden

UI CPU time, median / p95 milliseconds. Both configurations use GPU rendering;
the CPU/GPU label selects the brush or selection compute backend.

| Scenario | Debug UI | Release UI |
|---|---:|---:|
| Hover | 0.35 / 0.44 | 0.11 / 0.14 |
| Brush hover | 1.52 / 1.73 | 0.26 / 0.34 |
| Paint, CPU | 2.62 / 2.91 | 0.57 / 0.70 |
| Paint, GPU | 32.85 / 36.14 | 12.93 / 13.67 |
| Selection, CPU | 35.86 / 52.70 | 6.49 / 8.69 |
| Selection, GPU | 48.62 / 55.45 | 13.42 / 14.09 |

## Initial observations and next measurements

1. The shared idle path is substantial: in the hidden Release run, GPU globe
   time rose from 6.73 ms at 100k to 16.62 ms at 250k, and wireframe increased
   it to 11.17 ms and 23.72 ms respectively. This supports investigating
   rendering cost first, but the result is specific to this GPU and workload.
2. Visible 100k hover had substantial swap time and a 33.49 ms frame p95.
   The profiler cannot distinguish VSync/compositor scheduling from other
   presentation delays, so test a configurable swap interval and real input
   on the target display before attributing the lag to VSync.
3. Stroke work is also significant but does not explain idle hover: for the
   tested brush and selection radius, GPU compute preference produced more UI
   CPU time than CPU preference. In particular, selection UI time increased
   with grid size in both backends. Full-grid updates and synchronous GPU
   readback are candidates to profile further, not proven individual causes.
4. Debug adds substantial UI cost, especially for strokes. Compare actual
   usage in Release before treating Debug measurements as product performance.

For the next phase, repeat visible tests under controlled load, add real
input-to-display measurements where feasible, and break down UI stroke work and
GPU/presentation stalls before changing behavior.
