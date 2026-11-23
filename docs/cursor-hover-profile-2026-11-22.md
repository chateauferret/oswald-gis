# Hover and cursor-overlay profiling: 2026-11-22

The measurements inform section 3 of the
[cursor latency plan](cursor-latency-improvement-plan.md). The complete
[CSV](cursor-hover-profile-2026-11-22.csv) contains all 54 cases, three
repetitions per combination, and per-case stage timings and call counts.

## Method and limitations

- Release build (`-O3 -DNDEBUG`), commit `c6526ab` plus uncommitted changes,
  AMD Ryzen 5 3500U/Radeon Vega 8, Mesa 26.0.8, OpenGL 4.6, Linux 7.0.0-43,
  Wayland. Visible 1280x800 window, nominal primary refresh 120 Hz, requested
  swap interval 1, wireframe off, fixed camera, default flat terrain and
  500 km brush/selection radius.
- Orthographic globe: 100k and 250k vertices. Equirectangular map: **10k**
  vertices only, because a previous 250k off-screen map stress test caused
  AMDGPU resets. The 10k map results are not a matched grid-size comparison.
  No new AMDGPU timeout/reset appeared in the kernel log during these runs.
- Idle hover, active brush hover, and radius-selection hover; moving and
  stationary synthetic cursor; three repetitions, with 20 warmup and 120
  measured frames each. Moving input crosses 180 horizontal pixels over the
  whole 140-frame case and is quantized to ImGui pixels. Each case creates
  a fresh window; repetition order reverses in the middle repetition.
  No button is pressed, so these are **not stroke timings**.
- The cursor position, hover readout and projection were checked during the
  run. The runner validates six cases per repetition, stage sample counts and
  the median/p95 calls per frame: one hover pick and nearest lookup in all
  cases, plus one tool pick and each of the two ring calls in brush or
  selection hover. Unexecuted stages report unavailable rather than zero
  time. The call-count percentiles do not by themselves prove every frame
  has the same count.
- Times are CPU wall-clock scopes, including timer overhead and potential
  preemption. The instrumented UI time includes other UI work. Stage
  percentiles are calculated independently and must not be added as if they
  described the same frame. The readout-format scope measures string
  construction, not the whole readout window or nearest lookup.
- This was a shared machine, not isolated from background work; starting load
  averages were 4.36/3.36/3.18 and ending averages 6.35/4.33/3.56.
  Windows generated repeated GTK `gtk_disable_setlocale()` warnings.
  Synthetic input-to-UI excludes OS delivery, GPU rendering, compositor and
  display scanout. Frame and swap times do not establish presentation policy.

## Selected results

Every cell lists **median/p95 ms** for repetitions 1; 2; 3. Complete
stationary, map, frame and input-to-UI data are in the CSV.

| Case | Hover pick | Tool pick | Nearest lookup | Outer ring | Inner ring |
|---|---|---|---|---|---|
| 100k globe, brush moving | .0010/.0022; .0010/.0027; .0009/.0021 | .0026/.0065; .0027/.0065; .0025/.0057 | .0062/.0110; .0067/.0159; .0062/.0119 | .0444/.0587; .0455/.0690; .0440/.0535 | .0411/.0530; .0423/.0720; .0402/.0452 |
| 250k globe, brush moving | .0021/.0031; .0019/.0030; .0025/.0040 | .0048/.0079; .0037/.0075; .0062/.0100 | .0110/.0215; .0103/.0183; .0145/.0236 | .0490/.0623; .0478/.0583; .0538/.0931 | .0412/.0526; .0405/.0619; .0441/.0821 |
| 250k globe, selection moving | .0019/.0031; .0019/.0031; .0025/.0041 | .0049/.0083; .0032/.0074; .0051/.0090 | .0096/.0219; .0107/.0213; .0131/.0224 | .0485/.0596; .0485/.0627; .0502/.0689 | .0423/.0545; .0412/.0517; .0416/.0642 |
| 10k map, brush moving | .0020/.0029; .0022/.0041; .0020/.0030 | .0026/.0040; .0030/.0069; .0026/.0054 | .0055/.0077; .0065/.0120; .0055/.0089 | .0600/.0765; .0631/.1344; .0606/.0816 | .0531/.0741; .0555/.0946; .0536/.0714 |

For comparison, 250k globe moving brush-hover UI medians were
0.362–0.458 ms, with frame medians 16.59–17.15 ms. Stationary brush-hover UI
medians were 0.352–0.414 ms, with frame medians 16.58–16.69 ms. These are
independent runs, not paired frames; similar timings do not demonstrate a
cache speedup. Idle hover UI medians at 250k were 0.178–0.277 ms moving and
0.174–0.194 ms stationary. Readout string-format medians for that moving
idle case were 0.0199–0.0295 ms.

## What this justifies

1. **Do not prioritize cross-frame caching for latency yet.** The measured
   pick and nearest-lookup scopes are small compared with the frame. A cache
   has to invalidate correctly for motion, camera, projection, grid and live
   previews, and a stationary-cursor benchmark alone does not demonstrate
   that it improves responsiveness while moving.
2. **Sharing a pick within a frame is a low-risk cleanup candidate, not a
   proven perceptible optimization.** Brush/selection hover performs its own
   pick as well as the readout pick; the tool pick medians measured roughly
   0.0025–0.0062 ms in the moving globe cases. Any actual saving must be
   measured and must preserve capture and selection semantics.
3. **Ring work is the largest measured overlay sub-stage**, roughly
   0.04–0.054 ms per ring median for the tested globe cases, and 0.053–0.063
   ms in the 10k map brush case. It is still much smaller than the observed
   frame duration. Avoid trading visible fidelity for an unproven benefit;
   investigate non-visual simplifications only if a later profile or user
   workload shows this cost is material.
4. **Readout formatting is not a priority** in these cases. No measured
   hover sub-stage establishes the cause of the perceived cursor delay;
   visible frame pacing and wireframe rendering remain stronger candidates
   for further investigation.

Reproduce on a safely idle machine, with an already configured Release build:

```sh
cmake --build build/cursor-profile-release --target cursor_latency_profile
bash tests/run_hover_profile.sh \
    build/cursor-profile-release/cursor_latency_profile \
    /path/to/new-results-directory
```

The runner refuses to overwrite an existing output directory and can leave
partial files on failure. It creates many successive visible profiler windows;
they are separate bounded test cases, not an app restart loop. The
`cursor_profile_hover_detail_globe` and `cursor_profile_hover_detail_map`
CTest smoke tests verify the output and expected call-count shapes on 1k grids.
