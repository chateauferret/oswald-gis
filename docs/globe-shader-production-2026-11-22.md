# Specialized globe shader: production verification

The renderer now uses a vertex/fragment pipeline for the orthographic globe
and retains the original vertex/geometry/fragment pipeline for the
equirectangular map. The geometry reference remains available to the
profiling tools. This follows the earlier
[shader experiment](globe-shader-profile-2026-11-22.md).

## Visible A/B

On 2026-11-22, a Release build ran three alternating repetitions of visible
idle hover at 100k and 250k vertices, with 20 warmup and 120 measured frames,
wireframe off and requested swap interval 1. The machine was the same
Ryzen 5 3500U/Radeon Vega 8 and Mesa 26.0.8 Wayland setup as the earlier
experiment. The 1280x800 window reported a nominal primary refresh of
120 Hz. Starting load averages were 10.13/9.67/7.90; ending averages were
6.61/8.45/7.67. The machine was shared and measurements were not controlled.

Each cell is median/p95 milliseconds in repetition order:

| Vertices | Pipeline | GPU globe draw | Frame |
|---:|---|---|---|
| 100k | Geometry reference | 7.76/8.33; 7.72/8.25; 7.63/8.32 | 24.26/25.27; 24.39/25.41; 24.47/25.33 |
| 100k | Production globe | 4.65/5.03; 4.51/4.91; 4.48/4.89 | 16.78/25.10; 16.67/25.11; 16.70/24.98 |
| 250k | Geometry reference | 19.40/21.16; 19.53/20.90; 19.07/20.12 | 33.25/34.25; 33.22/34.18; 33.12/34.11 |
| 250k | Production globe | 11.42/12.75; 11.37/12.74; 11.68/12.78 | 24.94/33.06; 24.90/32.51; 24.87/32.98 |

The [complete A/B CSV](globe-shader-production-2026-11-22.csv) contains
all 23 metrics and sample counts for each run. Each reported frame and GPU
draw has 120 samples. A separate single-repetition visible suite exercised
idle and brush hover with wireframe off/on, CPU/GPU paint, and CPU/GPU
selection at both sizes; its [CSV](globe-shader-production-suites-2026-11-22.csv)
records all metrics. The suite validates that strokes start and modify data,
but a single run under shared load is not a controlled before/after comparison.

These are synthetic-input timings, not physical input-to-display latency.
Requested swap interval does not establish actual presentation behavior.
GPU timings measure complete draws, not geometry-stage time alone. No AMDGPU
timeout or reset was observed in the kernel log during these runs.

## Correctness and limitations

The GPU image test compares the production renderer against the geometry
reference for 48 combinations of rotation, zoom, graticule, selection and
wireframe, with non-flat elevation and selection data. It also checks
globe/map/globe switching, a visibly changed layer preview, and layer
composition across projection changes. Debug and Release application builds,
profiling smoke tests and shader equivalence tests passed. The existing
`globe_renderer` test still fails at its previously observed GPU/CPU Gaussian
Blur comparison before reaching its renderer checks; this failure predates
the production shader change and its cause remains undetermined.

Further visual validation on another GPU and quieter repeated tests are
advisable. The prior 250k off-screen equirectangular stress test caused
AMDGPU resets on this machine; it was not repeated here.
