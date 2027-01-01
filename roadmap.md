### Project Roadmap: oswald-gis

#### Functional requirements

See [the architecture specification](./docs/oswald-gis-mvp-architecture.md) for component
boundaries, script format, and build/test details.

1. **Build System & Context Setup**. Configure CMake with FetchContent for GLFW, GLAD (OpenGL 4.5 Core), GLM, Dear ImGui, and nanoflann. Verify window creation and basic rendering loop.

2. **Model Implementation**. Implement seeded area-uniform Poisson-disk sampling on $S^2$, spherical Delaunay triangulation, and half-edge graph structures. Integrate the nanoflann 3D k-d tree adaptor.

3. **Render Viewport & Shaders**. Set up OpenGL DSA buffer lifecycle (`glCreateBuffers`, `glNamedBufferData`), compile the GLSL hypsometric elevation shader pair, and establish orthographic camera projection.

4. **Controller & UI Interactivity**. Implement pitch-clamped mouse drag rotation, scroll-wheel zoom, double-click raycast re-centering, and the Dear ImGui `File -> Settings...` dialog.

5. **Raster Ingestion & Verification**. Decode and resample equirectangular images via `File -> Open Raster...`, map luminosity to elevation range $[-32,767, +32,767]$, and upload sampled elevations to the model and GPU.

6. **Undo/Redo Architecture & Command Pattern**. Build a C++ `UndoStack` managing atomic command objects supporting `redo()` and `undo()`. Wrap brush strokes, selection changes, filter operations, and raster imports into reversible commands now or whenever they are implemented in the upcoming phases. Add `Edit -> Undo` / `Redo` options to the main menu bar with standard keyboard shortcuts (`Ctrl+Z`, `Ctrl+Y`).

7. **Interactive Brush & Sculpting Engine**. Implement a modular C++ `BrushTool` base class and tool manager, originally with separate native Elevation and Raise/Lower subclasses. These Tools menu entries now use TOML-defined `ScriptedBrushTool` instances (Phase 19.5); native implementations remain as reference implementations for behavior tests. Both utilize `nanoflann` k-d tree radius searches, geodesic distances (in km/miles), and shared falloff calculations. The parameter panel exposes operation, outer radius, and falloff (percentage). Elevation additionally has a value slider and no intensity control; Raise/Lower has an intensity slider and no value slider. The outer radius is the fixed brush boundary; the inner radius is the outer radius multiplied by one minus the falloff percentage. At 0% the profile is a cylinder with no taper; at 100% the inner radius is zero and the profile is a cone. Elevation operations are one-shot: each click or drag is evaluated against pre-stroke terrain, so holding or retracing does not build up the effect; each vertex keeps the strongest falloff-weighted result reached during the stroke. Raise/Lower accumulates while held, with intensity controlling its per-second speed. The default speed at 100% intensity is 8192 elevation units per second, configurable in File -> Settings; lower intensities scale it linearly. Results clamp to [-32767, +32767]. Changing only brush speed preserves terrain and undo history.

   Brush-dab calculation and Brush / Fill selection now run on a per-stroke CPU worker against immutable terrain/selection and copied settings/validity. Each dab captures its tool, script source/parameters, position and elapsed time; script compilation/evaluation and continuous accumulation or one-shot strongest-effect merging happen on the worker. Up to 64 dabs may wait behind the executing dab. If the queue fills, stop accepting input, visibly warn, finish every accepted dab in order, and require release before another stroke. Owner-thread previews merge changed vertices without mutating stored terrain; release drains accepted work and commits one undoable command. Conflicting edits/automation remain gated until completion, while navigation, brush controls, cursor rings and hover previews remain available. Discard drops queued dabs and discards the in-flight result after it finishes; shutdown joins/discards outstanding work. Stale document/mesh/target results and malformed dab output are rejected. An ordinary failed dab is skipped without losing earlier successful dabs. `background_brushes_ui` covers ordering, elapsed time, isolated settings, continuous/one-shot behavior, bounded overload, responsiveness, preview, discard, stale rejection, errors, no-op strokes, undo/redo and shutdown. Snapshot capture, preview publication/uploads and final history/model updates remain UI-thread work; selection painting, raster stamps and paste are separate paths and are not moved by this change.

   Live brush previews consume their initial state once and retain accumulated changes across frames. Elevation uploads use the merged batch's changed indices, with the renderer retaining its dense-update fallback. Framebuffer regressions cover successive dabs and idle frames before release for one-shot and continuous brushes, both on existing data and NoData, followed by one-command commit and undo/redo.

8. **Selection System & Per-Vertex Masking**. Add a per-vertex selection weight channel ($0.0$ to $1.0$) to the spherical vertex layout. Implement geodesic radius and polygon selection tools on $S^2$, along with selection clearing and inversion operations. Selection tool works the same way as the brushes, with two concentric circles and tapering / feathering, and the values are applied not to the data layers but to the selection channel. With a selection tool active, an unshifted left-click on empty viewport space clears the selection; ordinary menu and widget interactions and clicks outside the viewport leave it unchanged. Update GLSL fragment shaders to render a semi-transparent selection mask overlay, with opacity according to the selection value at each data point. Brush tools and filters are applied to the currently active layer only and, if there is a selection, their effect is multiplied by the selection value of each data point. The selection tools are accessed through a menu item under a new "Select" item on the main menu.

   Radius selection now uses an ordered CPU worker with immutable capture and per-dab settings, plus the same 64-pending-dab finish-and-warn policy as terrain brushes. CPU polygon classification/additive merging also run off-thread; GPU polygons retain their isolated worker context. Preview publication uploads float weights and changed contiguous ranges, avoiding full vertex-array reconstruction per dab. Release drains accepted dabs before one undoable owner-thread commit; conflicting edits/automation stay gated while rendering/navigation, selection controls, rings and hover remain available. Discard, failure and stale document/mesh/revision/target results add no history; shutdown joins/discards. `background_selection_ui` covers lifecycle, parity, previews, settings, queue bounds, release drain, gating, errors, no-op, undo/redo and shutdown, with sparse/full renderer parity and existing selection/dialog/profiler regressions. Capture, render-buffer work and final model/history publication remain UI-side; CPU selection menu commands, stamps and paste are separate paths.

9. **Selection-Weighted Global Filter & Plugin Framework**. Establish a C++ `Filter` plugin interface and registry for global and selection-bounded terrain processing. Implement the Fill filter with an operation dialog and a value range of [-32767, +32767]. Support Replace (blend toward the value), Raise (add the value), Lower (subtract the value), Minimum, and Maximum. With no active selection, apply to every vertex; otherwise blend each operation by its per-vertex selection weight. Clamp results to the elevation range and record each filter application as one undoable command.

   Manual filter calculation, including Glacial Preview, now runs asynchronously against an immutable snapshot, copied validity and cloned filter settings. CPU/Auto keep their CPU behavior; explicit GPU dispatch/readback uses an isolated context bound only on the worker, with GLFW window creation/destruction on the UI thread. Editing and automation admission pause until completion/discard while rendering and navigation remain available. Cancel discards the private result once calculation finishes; it does not interrupt an executing filter, and application shutdown joins outstanding work. Completion checks document/mesh revisions and active target before publishing a preview or one undoable edit; failed/cancelled/stale work adds no history. Existing selection/NoData behavior, backend selection, glacial preview Apply/Cancel and parameter errors are covered by UI regressions. `background_filters_ui` deterministically checks off-thread execution, copied settings, responsive frames/navigation, discard, stale rejection, errors, undo/redo and GPU context isolation. Capture copies, context creation, model publication and render-buffer uploads remain on the UI thread; this is not a claim that all grid-sized UI work has been moved.

   The remaining active GPU preparation paths (value/clear/invert and polygon selection, raster import, terrain/image/layer export) also run on isolated worker contexts. Selection/import completion checks document/mesh revisions and active target before one undoable commit; cancellation discards after calculation. Exports capture data/colourmaps, sample/encode/write on the worker, add no history, and finish non-cancellably. Errors remain visible; rendering/navigation remain available while conflicting edits/automation are gated. `background_gpu_ui` covers worker/context ownership, responsiveness, discard/staleness, selection parity, import undo/redo and output equivalence for TIFF precision/sidecars, image highlighting and layer colour/depth/validity. Render-context layer composition and memory telemetry remain rendering-side operations; the unused histogram API has no application invocation to migrate.

10. **Advanced GLSL Shading & Dynamic Color Legends**. Enhance GLSL shaders with an object-space antialiased latitude/longitude graticule pass (highlighting the Equator and Prime Meridian), atmospheric rim glow, and dynamic 1D Color Lookup Table (LUT) textures. Have the graticule density adapt to the zoom level so that the number of parallels and meridians displayed at any time remains approximately constant. Add runtime legend (colourmap) switching under `View -> Legend` for both selected and unselected data points.

11. **Viewport HUD, Live Tooltips & Navigation Extras** Add floating on-screen viewport action buttons (camera reset, auto-spin toggle, wireframe toggle, graticule toggle). Implement real-time cursor hover inspection displaying unprojected geographic coordinates ($\text{Lat}^\circ, \text{Lon}^\circ$) and interpolated elevation in physical units ($m$/$ft$) via `nanoflann` k-d tree lookups.

   `cursor_latency_profile --hover-cost-suite` compares the same moving-cursor workload with the entire hover readout enabled/disabled, alternating case order across repetitions. It reports nearest lookup, per-vertex layer composition, tooltip picking/formatting, total UI CPU time, GPU rendering, frame/swap time, and status-bar terrain-buffer queries separately; absent tooltip stages have zero samples, not zero-duration substitutes. GPU samples must cover every measured frame. This suite uses zero Lloyd-relaxation passes, with generation/upload excluded from measurement. `bash tests/run_hover_cost_profile.sh build/release/cursor_latency_profile NEW_OUTPUT_DIRECTORY` runs 100k and 2M sites, swap intervals 0/1, 60 warmup frames and 240 measured frames per case, three repetitions each, saving raw timings and renderer/platform metadata. Use a Release build, run benchmarks sequentially, and check the recorded renderer for software fallback before interpreting GPU timings. `cursor_profile_hover_cost_output` checks metric shapes/counts and both tooltip modes; normal application tooltip behavior is unchanged.

12. **Adaptive Regional Detail & Mesh Refinement** Implement undoable `Mesh -> Refine Selection` and `Mesh -> Coarsen Flat Selection` actions. Refinement inserts spherical face-centroid points in selected faces, skipping fac es less than half the selected area's area-weighted median face size so an already-dense seam is not over-refined. Tiny selections can seed incident faces. It uses incremental hull-cavity insertion for small batches and a single Delaunay rebuild for larger batches; elevation and selection weight are interpolated barycentrically. Coarsening first removes eligible refinement-created sites to reverse local refinement; otherwise it preserves the selected-region seam, replaces flat interior sites with approximately half as many area-weighted Poisson-spaced spherical samples from fully selected faces, interpolates attributes, and applies two constrained spherical Lloyd-relaxation passes. A 1.35-spacing boundary buffer avoids excess density near the seam. Both operations preserve closed manifold topology and immutable snapshots. Undoable `Mesh -> Optimise...` redistributes sites by terrain steepness at about constant site count: per-site maximum neighbour slope is smoothed over two rings, normalised by its 95th percentile, and mapped to a target density whose spacing varies linearly from 1 (flat) to 1/R (steepest), where R is the dialog's spacing ratio (1-16). Replacement sites are stratified importance samples refined by as many density-weighted spherical Lloyd passes as the grid's Planet-dialog relaxation setting (runs on a background thread with progress and cancel); elevation and selection weight are interpolated barycentrically and other layers by nearest site. With a selection, only interior selected sites are replaced and the seam and unselected sites stay fixed.

13. **Data layer architecture**. Implement an abstract `Layer` metadata interface and raster-layer value storage, with the grid-owned `ElevationLayer` providing the current Float32 raster and remaining synchronized with immutable mesh snapshots. Layers carry a name, description, type (Elevation; other raster and vector types reserved for later), blend mode, colourmap name, and datatype. The elevation layer is active by default. Selection remains a separate per-vertex channel and is not stored as a layer.

14. **Layer management UI**. Implement a Layers panel with independent Elevation raster values, active-layer switching, visibility, inline rename, drag-and-drop ordering, and confirmed deletion (the final layer is protected). New layers can be named and created with selected/unselected colourmaps and become active above the previous active layer. Per-layer properties include all six blend modes, editable descriptions, gradient previews and selectors for both legends, and a value-frequency histogram. Visible layers combine elevation values bottom-to-top before applying the topmost visible layer's colourmaps, rather than blending RGB colours. Subtract means lower minus upper, and each operation clamps to [-32767, 32767]. Edits target the active layer's raw values; activating a hidden layer makes it visible, and hiding the active layer deactivates it. The single hover readout shows location and the cumulative elevation through the active layer (including visible layers below it and brush previews, but excluding layers above it). Selection remains a separate shared channel.

15. **Save, Open and Export**

   15.1. Implement File -> Planet... with Geometry and Metadata tabs. Geometry holds the shared planet radius, grid point count, and Lloyd relaxation passes; changing point count or relaxation passes regenerates the grid while preserving terrain layers and selection. Metadata holds a multiline project description, author field, and read-only UTC last-saved date. Apply commits edits across both tabs; Cancel discards them. Successful saves update the date and persist metadata and geometry. Version 2 projects store radius; version 1 projects load with the default Earth radius.

   15.2. Implement a versioned, little-endian `.oswald` binary project format preserving exact point locations, triangle geometry, adaptive refinement provenance, selection, all raw layer values and properties, stack order, active layer (or none), and metadata. File -> Open (Ctrl+O), Save (Ctrl+S), and Save As... (Ctrl+Shift+S) use an in-app file browser with filename/folder entry, navigation, errors, and overwrite confirmation. Failed reads do not replace the current project; writes use a temporary sibling file and atomic rename. Open reconstructs topology/spatial indexing and clears old undo/tool/import state. File -> Export writes cumulative elevations through the active layer as north-up, equirectangular PNG/BMP/TGA/TIFF. PNG/BMP/TGA use 8-bit grayscale, mapping [-32767, 32767] to [0, 255]. TIFF offers user-selectable 8-bit grayscale, direct signed 16-bit elevations rounded to whole units, or direct Float32 elevations (default, preserving fractional values). TIFF embeds WGS 84 (EPSG:4326) GeoTIFF georeferencing and also includes a `.tfw` world file and a `.tif.aux.xml`/`.tiff.aux.xml` CRS sidecar for QGIS; overwrite checks include sidecars. Export defaults to 2048 x 1024 with selectable 2:1 resolution up to 8192 x 4096 and nearest-site sampling. Raster import remains available as Open Raster... (Ctrl+Shift+O), including unsigned integer TIFF imagery and stripped single-band Int16/Float32 TIFF elevations via libtiff, preserving numeric precision. Imports assume global equirectangular rasters, without regional reprojection or NoData masking. CPU round-trip/corrupt-file/export tests and GPU-backed dialog interaction tests cover both parts, including sample precision and sidecar overwrite handling.

   Export is now a File submenu with **Export data...** for numeric/grayscale output and **Export Image...** for colourmapped artwork through the active layer's colourmap. Both sample cumulative data through the active layer and support PNG/BMP/TGA/TIFF at the same global equirectangular resolutions. Image export offers optional selection highlighting using the layer's two colourmaps and selection weights, matching the globe; it omits lighting/graticules/UI overlays. Colour TIFF uses unsigned 8-bit RGB, adding an alpha channel for transparency or no-data, with the same GeoTIFF georeferencing and sidecars, independent of the numeric TIFF precision choice. Neither export mutates model data or selection.

16. **Phase 16: Additional Tools**. Originally implemented three one-shot native `BrushTool` subclasses; their menu entries now use TOML scripts and generated parameter controls (requirement 19.5). Each tool edits the active layer, respects the shared brush radius, falloff, and selection weight, and records the completed stroke as one undoable action:

   16.1. **Simplex noise.** Captures operation (Replace, Add, Subtract, Minimum, or Maximum), Between/And output range, unsigned 64-bit random seed, frequency, lacunarity, persistence, octave count, and billowed mode. The seed can be entered numerically or randomised from the panel. Deterministic fractal simplex noise is sampled in 3D using each spherical vertex position, normalized across octaves, and mapped into the ordered range values. Billowed mode takes the absolute noise and rescales it across the selected range.

   16.2. **Gaussian blur.** Captures a geodesic input range and sigma in kilometres or miles. Each affected vertex is blurred from the pre-stroke active-layer values using a normalized Gaussian-weighted neighborhood, avoiding order-dependent in-place smearing.
   
   16.3. **Clamp.** Captures minimum and maximum values in the active layer's Float32 datatype and clamps affected values to the ordered range.

17. **Projections**. Implement `View -> Projection` choices for Orthographic and Equirectangular views. Equirectangular mode renders the globe mesh as a flat longitude/latitude map, unwraps and duplicates seam-crossing faces and wire edges for horizontal wrapping, and leaves the poles vertically bounded. Mouse dragging pans with longitude wrapping and latitude clamping, scrolling scales the map, double-click recenters, and brush/selection/hover picking remains geographic in either projection.

18. **More Noises**. Implement three deterministic one-shot noise brushes. They share the Simplex operation/range controls, per-vertex selection weighting, falloff, undoable stroke handling, and optional fractal 3D domain warping with configurable frequency, strength, octaves, lacunarity, and persistence.

   18.1. **Value Noise.** Uses FastNoise2 Value with cubic Hermite interpolation and native fBm. Supports frequency, amplitude, lacunarity, persistence, octaves, and seed.

   18.2. **Ridge Noise.** Uses FastNoise2 FractalRidged with a Simplex source, with configurable frequency, octaves, lacunarity, persistence, and seed.

   18.3. **Power-Law Spectral Noise.** Generates a seeded 3D white-noise field, filters its Fourier coefficients by a power-law spectral exponent, and samples the inverse-transformed periodic field. Grid resolution, frequency, and spectral exponent are configurable; the expensive field is cached until its seed, resolution, or exponent changes.
   
19. **Scripted Brushes**. Integrate the exprtk expression library behind a `ScriptEngine` manager. The manager binds numeric/string variables, constants, and C++ functions into a shared symbol table, and compiles scripts with line and column diagnostics. It provides seeded `simplex`, `valuenoise`, `fbm`, `billow`, `valuefbm`, `ridged`, and `spectral` functions, and guards against runaway loops. `ScriptedBrushTool` additionally binds neighbourhood sampling through `gaussian`.

   19.1. **Custom Brush.** The Custom tool (formerly Scripted Brush) evaluates a user script for each affected vertex. Scripts can read the vertex's position, latitude/longitude, current elevation, weight, distance from the brush centre, brush radius, output range, elapsed seconds per dab (`elapsed`), and configured Raise/Lower speed (`rate`).

   In the default `application="noise"` mode, the result is either normalised, so [-1, 1] maps to the Between/And range, or treated as an elevation clamped to that range. Direct elevation and delta modes are described in requirement 19.5. Noise-mode brushes share operation, seed, range, and domain-warp controls; direct-mode brushes retain only the common radius/falloff/distance-unit controls plus their declared parameters. The dockable panel has a multiline script editor with Compile, Revert, and Default buttons, plus a script reference. Compile errors keep the previous script active. Runtime errors leave the layer unchanged and are reported in the panel.

   19.2. **Saved Brush Scripts.** Scripts are saved and loaded as TOML files with a name, description, optional output mode (`normalized` or `elevation`) and script, like `assets/brushes/fbm.toml`. The Custom brush panel lists the `assets/brushes/` library folder, showing each script's description. Save to library asks before replacing an existing file. Import... and Export... read and write script files anywhere through the file browser. Invalid library files are reported and skipped.

   19.3. **Script Parameters.** Optional `[[parameter]]` tables define named `float`, `integer`, and `choice` inputs. Loading a script replaces all custom controls and initializes them to the file's defaults; scripts without parameters clear them. Common radius/falloff/distance-unit controls remain available; seed, output range, operation, and warping are shown for noise-mode scripts. A parameter may be either: 

      (a) Numeric parameters, which require `control` (`slider`, `spin`, or `text`), `min`, `max`, and `default`. Bounds and defaults accept numeric strings or TOML numbers. Integers use 32-bit bounds; floats optionally specify `scale="linear"` (default) or `scale="log"` with strictly positive bounds. Float slider bounds must fit within half the maximum finite double magnitude, as required by the widget; or
      (b) Choice parameters, which require a nonempty, unique string `choices` array and a matching string `default`, and render as a dropdown. Scripts read the selected string by name, e.g. `mode == 'one'`.
   
   Names must be valid, unique script identifiers and cannot shadow built-in inputs, functions, constants, or reserved words. Invalid definitions/defaults are reported instead of partially loading. Define root keys, including `script`, **before** the first `[[parameter]]` table (see `assets/brushes/fbm.toml`). Under TOML rules, keys following a table header belong to that table. Parameter definitions are edited externally and reloaded with Load; the UI still edits and compiles the script. Save/export retains definitions and original defaults, not the current control values. Failed compilation preserves the previous compiled script and its parameters; Revert restores that active script and its controls.

   19.4. **FastNoise2 Backend.** CMake fetches FastNoise2 v1.1.1 (and its pinned FastSIMD dependency), with tools/tests disabled and strict floating point enabled for consistent SIMD results. `Noise.cpp` reuses thread-local native Simplex, Value, White, FractalFBm, and FractalRidged nodes. Native fractal sums are divided by total octave amplitude to retain the application's [-1, 1] output contract. Domain warping uses the new Simplex backend; the existing spectral FFT/filter now receives FastNoise2 White samples.
   
   This intentionally changes generated patterns for existing seeds. Both halves of the application's 64-bit seed are folded into FastNoise2's 32-bit seed (`low32 + high32 * 0x9e3779b9`, modulo 2^32); collisions are unavoidable. Existing terrain and saved projects are unchanged until noise is applied again.
   
   Value noise now always uses cubic interpolation; the interpolation selector is removed. Native ridge noise replaces the previous custom feedback algorithm; ridge-offset/gain-exponent controls are removed.
   
   Scripts use `ridged(x, y, z, frequency, lacunarity, persistence, octaves)`, matching `fbm`/`valuefbm`. Existing nine-argument ridge calls must drop their last two arguments; old calls produce compile diagnostics rather than silently ignoring them.
   
   Noise coordinates use float precision. Inputs must be finite; fractal frequency, lacunarity, and persistence must be nonnegative, with 1-16 octaves and float-representable lacunarity/persistence. Sample coordinates must stay within +/-1e8 at every octave, and total octave amplitude must fit within half the maximum finite float. Unsupported combinations report an error before a stroke changes elevations.

   19.5. **TOML-Driven Brushes.** All eight formerly built-in brushes are now shipped as scripts in `assets/brushes/`: Elevation, Raise/Lower, Simplex, Value, Ridge, Power-Law Spectral Noise, Gaussian Blur, and Clamp. The Brushes menu (formerly Tools) is built from valid, compilable files in that folder, alphabetically by their `name`, followed by Custom. Existing `fbm.toml` and `constant.toml` also appear as ordinary library tools. No brush is active until selected.

   TOML files can be added, edited or deleted externally, in which case the user will invoke Brushes -> Refresh brushes (or Refresh in Custom). Save to library also refreshes the menu. Refresh rebuilds library tools with their declared defaults, but preserves the Custom editor, its last compiled script, and its values. Library tools have independent controls, without the Custom script editor.

   Invalid TOML, invalid scripts, duplicate names, and the reserved name `Custom` are skipped with diagnostics under Brushes -> Brush errors and in the Custom library panel. A broken or empty library still leaves Custom usable. Refresh is disabled during an active stroke.
   
   Root `application` is optional: `"noise"` (default) retains shared operation, seed, output-range and domain-warp controls; `"elevation"` treats the script result as a height, clamps it to [-32767, 32767], and blends by falloff/selection; `"delta"` adds the script result multiplied by falloff/selection and then clamps. Direct modes ignore noise settings. `continuous=true` accumulates while held; omitted/false retains one-shot stroke semantics. These fields survive Custom load/save/export but are edited externally.
   
   Raise/Lower returns `(direction * rate * intensity / 100 * elapsed)` in continuous delta mode, preserving per-second speed and saturation at feathered edges. Do not multiply by `weight` again: application modes apply it.
   
   `gaussian(range, sigma, unit)` samples a Gaussian-weighted spherical neighbourhood of the current vertex from immutable pre-dab elevations; unit 0 means kilometres, 1 means miles. `spectral(x,y,z,frequency,exponent,resolution)` samples the existing cached FFT-filtered field with power-of-two resolution 8-128. Both report invalid inputs without partially changing a dab.
   
   Parameters may specify an optional display `label`. A numeric float parameter can specify `units="<choice parameter name>"`, referencing a choice with `["Kilometres", "Miles"]`; stored/script values and bounds remain kilometres while the UI converts display/input values. Gaussian Blur uses this to switch distance units without changing the physical blur range or sigma.
   
   Clamp accepts independently edited bounds in either order and orders them in its script. Elevation operation, Raise/Lower direction, billowed mode, and spectral resolution are choice parameters rather than hard-coded widgets.

   19.6. **Fill Selection.** Every scripted brush parameters panel, including Custom, has a **Fill selection** button. It applies the brush once using its current compiled script and parameter values over the selection, accounting for selection feathering exactly once and ignoring the brush footprint's radius/radial falloff. With no active selection it fills the entire active layer; an empty active selection changes nothing. Continuous brushes apply one second at their current speed/intensity. Scripts receive `distance=0`, the configured `radius`, and `elapsed=1`. Each changed fill is one undoable action, leaves selection and other layers untouched, and reports script failures without partial writes. The button is disabled without an active layer or during a brush stroke.

20. **Phase 20: Orthographic import and georeferencing**

   20.1. A brush tool which stamps a raster in orthographic projection onto the selected data layer. Parameters as follows:
   
      (a) the raster to be stamped: for now, a filename text box with a button which brings up a file selection dialog with a filter for supported raster filetypes;
      (b) blend mode: as for the noise brushes
      (c) feather mask source: file's alpha channel, separate file (in which case let it be selected in the same way as the stamp file), brush falloff percentage (as the noise brushes), none.
      (d) falloff percentage, enabled only if feather mask source is set to brush falloff.
      (e) the scale of the import file in km, miles, or degrees per pixel; and
      (f) the rotation of the import file around its centre (0 to 180 degrees clockwise or anticlockwise).

   20.2. **Stamp onto a geodesic grid data layer.** The raster stamp brush is represented on the globe by showing a preview of the raster stamp centred at the cursor location, of the size implied by the raster dimensions scaled according to the scale parameter, rotated according to the rotation parameter, and feathered according to the feather mask source and (if applicable) feather percentage. All transformations applied to the brush cursor are geodesic, i.e. in spherical geometry on the globe. Display this preview as the mouse moves over the globe.

   When the raster stamp brush is selected, the globe may be panned and zoomed using the middle button, as if a noise brush were selected. Alt+wheel rotates the stamp instead of zooming, wrapping at +/-180 degrees; equirectangular stamps do not rotate. The stamp is applied using the spherical geometry defined by the parameters once when the globe is clicked, but not when the mouse is dragged over it (whereas the noise brushes apply on both click and drag).

   **Implementation:** Brushes -> Raster Stamp supports orthographic, azimuthal equidistant, and equirectangular stamps. Equirectangular stamps use parallels and meridians and do not rotate. Degrees per pixel are converted to projected distance using the planet radius. Image luminance maps to the ordered Between/And range and uses the noise blend modes. Mask options are source alpha, a same-sized separate image's luminance, rectangular-edge falloff, or none. Selection weights multiply the mask once. The preview follows the pointer over the globe; each click commits one undoable edit. This is manual positioning, not automatic georeferencing from raster metadata.

   Raster-stamp terrain preparation, image decoding and preview-pixel generation now run on CPU workers. A click captures immutable terrain/selection, validity/settings/center and shared immutable source/mask images; searches, projection, sampling/blending, validity updates and no-op detection happen off-thread. The UI publishes one undoable command only after checking document/mesh/revision/active target. One application is in flight at a time (no queued/repeated drag stamps); editing/automation and stamp controls pause while rendering/navigation, hover and cursor preview continue. Discard ignores the result after computation; shutdown joins without publication. Failed/stale work adds no history and errors remain visible, including after closing the panel. Preview jobs coalesce setting changes and reject superseded pixels; GL uploads/drawing, capture and model/history publication remain UI-side. `background_stamps_ui` covers lifecycle/gating, captured inputs, exact projection/mask/blend parity, NoData, no-op, undo/redo, load errors, preview invalidation and shutdown. Raster-stamp UI and wheel regressions retain their assertions. Paste/transforms are not changed here.

21. **Phase 21: Cut, copy, paste and clear**

   21.1. An edit buffer is available for the storage of data cut or copied, and which can potentially be pasted later. The edit buffer stores the values of each vertex in the selection multiplied by the selection strngth at that vertex )i.e. including feathering). No interaction with the system clipboard is required. 

   21.2. **Cut**. A menu item Edit -> Cut is enabled whenever there is a selection. When invoked, it takes the values of the currently active layer and stores them in the edit buffer. It then clears the selected region to zero.

   21.3. **Copy**. A menu item Edit -> Copy is enabled whenever there is a selection. When invoked, it takes the values of the currently active layer and copies them to the edit buffer. It leaves the selected region unchanged.

   21.4. **Paste**. A menu item Edit -> Paste is enabled whenever there is data in the edit buffer that the currently selected layer can accept. When invoked, the current brush and parameters are cached; and the contents of the edit buffer are displayed similarly to the stamp brush described at 20. above, so that the user can move the buffer content over the globe and click to paste it to the selected layer where required. Scaling and rotation can be applied in the same way as the stamp brush. After the buffer is pasted the paste brush is dismissed and the previous brush (if any) reselected. The contents of the buffer remain there until another buffer is cut or copied instead, so that the same content may be pasted multiple times. It is permissible for the buffer to be pasted onto a layer other than the one it was cut or copied from (provided that the target layer accepts the data in question).

   21.5. **Clear**. Edit -> Clear is enabled when a layer is active and a selection exists. It blends the active layer's selected values toward zero by each vertex's selection weight, so feathered selections transition smoothly. The operation is one undoable action and leaves the selection and edit buffer unchanged.

   Clipboard capture, cut/clear calculations, paste resampling and transform placement now use asynchronous CPU preparation. Workers build the captured weighted center, projected samples/holes and spatial index, clear source weights, resample/blend destinations, update validity/selection and detect no-op ordinary pastes. Immutable shared edit buffers and captured values/validity/settings isolate jobs from live UI/model changes. One operation is in flight; editing/automation remain gated through owner-thread stale-checked clipboard/model/history publication while rendering/navigation/hover continue. Escape/Discard ignores calculation results after completion, restoring previous tools/clipboard for selection transforms; failures/stale results report errors and add no history. Releases during capture are recognized after preparation. Preview-pixel sampling is also off-thread, with superseded results rejected; picking, pointer math, projected preview drawing, GL uploads, capture copies and final model/history updates remain UI-side. `background_paste_ui` verifies worker/commit ownership, responsiveness/gates, clipboard/pixel parity, captured transform settings, move/copy masks, release, cancellation/staleness/failure, NoData/no-op, undo/redo and shutdown. Existing drag/affine tests preserve both-projection behavior and exact output assertions.

22. **Interactive affine transforms**

   22.1. **Simple move/copy**. Dragging a selected region moves its active-layer data, including selection feathering; hold Ctrl while starting the drag to copy it and leave the original intact. A normal drag clears the source toward zero by the selection weights. The cursor-following preview is placed at the drag destination. Escape cancels and restores the previously active brush. Allow repeated pastes, and record each committed terrain change as one undoable action.

   22.2. **Advanced transforms**. Add a menu item "Transform" to the Edit menu. Enable it only when there is a selection. Under it, add subitems "Move", "Rotate" and "Scale". These three subitems are checkable. If one of them is checked, uncheck the other two.

   22.3. When "Move" is checked, the mouse pointer when over the selected region or dragging it shows the "move" pointer. Dragging behaves as at 22.1 with the exception that the preview is not emplaced at the end of the drag.

   22.4. When "Rotate" is checked, the mouse pointer when over the selected region or dragging it shows the "rotate" pointer. Dragging shows a preview which rotates clockwise with the mouse moving up or to the right, anti-clockwise if down or to thhe left.

   22.5. When "Scale" the mouse pointer when over the selected region or dragging it shows the "scale" pointer. Dragging shows a preview which scales larger with the mouse moving up or to the right, smaller if down or to thhe left.

   22.6. The user can change transform type during the interaction by picking a different menu sub-item. Interaction is ended by a doiuble-click. When interaction is ended, the transformed preview is emplaced at that location and remains selected (including the feathering selection weights) instead of the source region.

   22.7 Under Edit -> Transform add further subitems "Flip longitudes" and "Flip latitudes". "Flip longitudes" flips the selection (taking account of the feathering selection weights) east to west and vice versa; "flip latitudes" flips the selection north to south and vice versa. 

23. **Density map overlay**. Render the mesh density as an optional overlay on the globe, using per-vertex spherical Voronoi cell areas to derive density values and the configured density colour map to visualize them. Add a View-menu toggle and an opacity control, and composite the overlay with the terrain and selection rendering without modifying terrain, selection, or mesh data. Keep the visualization current when the mesh changes and support both Orthographic and Equirectangular projections. 

24. **Layer operations**. Provide the following operations on the currently active layer or on a set of selected layers as indicated. Make them accessible (a) via a context-based menu brought up by a right click on a layer in the layers panel; and (b) via a sub-item on a "Layer" menu item on the main menu.

   24.1. **Duplicate layer**. When invoked, make a literal copy of the active layer and place it above the active layer in the Layers list.

   24.2. **Delete layer**. Obtain confirmation from the user and, if given, delete the selected layer(s).

   24.3. **Merge down**. Enabled if the active layer is of the same type as the layer below it in the Layers list; otherwise disabled. When invoked, cut the contents of the active layer and paste them at the same location. 

   24.4. **Export layer**. When invoked, bring up a File Save As... dialog and have the user select an existing or new image file (offering the choice of selected formats), and write the content of the active layer to the selected file in the selected format as an equirectangular image (same process as File -> Export, but only the active layer and ignore opacity and blend mode settings). Save the layer's validity mask in the alpha channel.

   24.5. **Properties**. Replace the existing Properties button (on the layer's panel itself) with this menu item. Move the editable Layer Name text field off the layer's panel into the Properties panel. Make the layer's name editable in the Layers list if it is double-clicked and commit any changes to the name when the field loses focus. Keep both displays in sync, including the draft while editing properties. Place a border around each layer's panel, using white for the active layer instead of an asterisk in its name.

   24.6. **Layer panel**. Place the following controls onto each layer's panel in the Layers list and on the layer's Properties panel. Opacity blends each layer's colourmapped result over the lower colours or background without altering elevations; 0% is visually transparent. Custom currently renders as Replace and its button has no action.

      (a) an opacity slider (0 - 100%) on the layer's panel in the Layers list. Render the layer with the selected opacity;
      (b) a combo box for selecting the layer's primary (i.e. selected region) colour map;
      (c) a combo box the layer's blend mode: replace, add, subtract, minimum, maximum, multiply, custom. Place a "..." button next to this combo box, enabled only if "custom" is selected. Don't attach any behaviour to the button for the moment. 

25. **Python automation: contracts and operations foundation**. Implement application orchestration, not a replacement for exprtk brushes. Follow [architecture section 11](./docs/oswald-gis-mvp-architecture.md#11-proposed-python-application-automation) and the [proposed Python API](./docs/oswald-gis-python-api.md). Requirement 25 provides the native foundation; requirements 26–31 remain an ordered implementation plan, not implemented functionality. Linux is the initial development and acceptance platform; Windows deployment is deferred to [the backlog](./docs/oswald-gis-backlog.md#windows-deployment-after-linux-automation). The backlog's vector items retain their historical numbering and are not active requirements 25–26.

   25.1. **Freeze the first contract**. Select the initial operations (project/layer queries, selection clear/by-value, Elevation brush fill, and one native filter). Fix API/protocol v1 names, supported Python range, strict settings schemas, full-range uint64 seed encoding, error categories, revision preconditions, writer ownership, and resource limits. Record unsupported capabilities explicitly; do not implement the entire proposed API at once.

   Contract recorded in [the v1 contract and regression inventory](./docs/oswald-gis-automation-v1-contract.md). The initial native filter is Fill; this slice uses explicit active targets and CPU processing. Runtime enforcement belongs to the later service/protocol/client stages.

   25.2. **Establish regression evidence**. Inventory the selected UI paths and their target-layer, selection, validity, backend, failure, renderer, and undo behavior. Add focused tests and capture existing behavior before extracting it. Audit current actions that clear history; do not silently change them or advertise transaction eligibility.

   The same document inventories the existing UI paths and all ten history-clear sites. `automation_baseline_ui` captures CPU behavior; `operations_service_ui` and the existing model, script, NoData, dialog and renderer suites validate the extracted paths.

   25.3. **Extract the operations service**. Move selected application logic out of private `UIManager` handlers into dedicated C++ modules. UI and automation must invoke the same validated service. Separate presentation from native preparation, commit, and renderer synchronization; do not expose unrestricted model mutations. Keep `oswald_model` and exprtk brushes independent of Python dependencies.

   25.4. **Introduce identity and revisions**. Provide document-scoped stable layer IDs, immutable query descriptions, document/mesh revisions, and stale-handle checks. Renaming/reordering preserves layer identity; deletion and document replacement invalidate handles. Define ID behavior through undo/redo and whether IDs persist across project saves, including any required file-version migration.

   25.5. **Acceptance gate**. Build and run focused CPU and UI/GPU tests after each extraction. Demonstrate unchanged UI behavior, atomic selected operations, correct explicit targets, and no changes to brush evaluation. Complete this gate before adding IPC.

   Native foundation validation and remaining protocol/client limitations are recorded in [the v1 contract](./docs/oswald-gis-automation-v1-contract.md#3-validation-record). No IPC, writer lease, or Python client is provided by requirement 25.

26. **Local automation protocol and execution ownership**.

   Complete for the initial Linux scope (acceptance verified 2026-12-15): an editor-side host coordinates a single explicitly started run, protected provisioning, bounded nonblocking connections, queries, and the first-slice selection/Elevation/Fill mutations. The application supplies the UI gate and configured budgets; mutations capture under the gate, prepare in a separate native process, and commit on the owning thread after lease/revision/history checks. The gate and preparation reservations survive cancellation until the child stops and its result is discarded. The host remains dormant until explicitly started: no UI or managed Python runner starts a run yet (requirement 27, not a requirement 26 blocker).

   Automation preparation and history limits are read at startup from the development-only [initialization file](./assets/oswald.toml). If absent, the application creates it with the agreed defaults; existing files are never rewritten. Cross-process accounting includes editor capture/commit estimates, anonymous transfer files, result copies and the worker's entire granted address space. The native worker installs `RLIMIT_AS` before reading operation data; allocation exhaustion retries immutable input in a fresh process with a growing allowance up to the configured maximum. This bounds worker virtual memory, not GPU memory or guaranteed physical RAM; editor accounting remains conservative estimates. Process and mutation tests cover native equivalence, growth, budget rejection, failure cleanup, history, cancellation and stale results.

   26.1. **Transport abstraction**. Define framed request/reply/event interfaces independent of sockets. Implement private Unix-domain sockets on Linux first. Keep endpoint setup, process control, and filesystem permissions behind platform adapters so Windows named pipes can be added later without changing public operations.

   26.2. **Handshake and authorization**. Negotiate protocol/API versions, capabilities, client identity, limits and run-scoped permissions. Use protected credential delivery, restrictive endpoint permissions, validated bounded JSON, and no pickle. Do not expose an unauthenticated network listener or log connection secrets.

   Handshake limit discovery includes the host's configured preparation/history byte ceilings and enforced queue, request-retention, identifier/result, session and execution limits. Configured byte ceilings use decimal strings; unconfigured standalone connections report null instead of assuming defaults.

   26.3. **Request lifecycle**. Implement IDs, structured errors, bounded queues, progress events, and mutation deduplication/status reconciliation. Define timeout and disconnect behavior before enabling mutations. A lost reply must not cause a client to blindly repeat a committed edit.

   Native preparation milestones, attempt numbers and worker memory grants now reach the submitting connection as bounded, best-effort progress events. Allocation retries explicitly reset attempt progress; preparation completion is distinct from commit. A fixed reporting ring and bounded nonblocking output prevent slow clients from blocking preparation or retaining its gate. Terminal outcomes remain authoritative through request status.

   Per-run host diagnostics retain a preallocated 1 MiB tail of complete records, with 512-byte record limits, visible truncation and eviction/truncation counters. Lifecycle, known request outcomes, native stage/attempt/grant and terminal mutation records exclude credentials and raw protocol/user data. Owner-thread inspection remains available after Stop; the next successful Start resets it. Handshakes advertise the enforced log ceiling (null for unattached standalone connections). Focused tests cover exact saturation, wrapped retention, sanitization, full-log request/cancellation handling, native outcomes, and run reset. Managed Python output capture remains requirement 27.

   26.4. **Writer lease and commit authority**. Initially permit one automation writer per document. Gate conflicting UI edits and lifecycle/history actions while its job runs, but retain navigation. CPU jobs prepare immutable results; commits and OpenGL work run on their owning thread. Reject stale prepared results and revoke commit authority on cancellation/disconnect.

   Integrated socket/host/native-worker tests use a test-only process wrapper with barriers before native initialization and after calculation but before process exit/host commit. They cover cancellation and disconnect at both boundaries, lease release/reacquisition, competing sessions and progress isolation, Stop/restart with fresh credentials, in-flight document replacement, mesh revision and late history-budget rejection, and reconciliation after an unobserved commit. Crash, truncated/NaN/invalid-validity output and startup failures leave no edits; tests verify child reaping, zero preparation reservations, exactly-once gate release, retained terminal statuses/deduplication, working undo/redo and subsequent successful work. Read-only and no-op paths are covered. The wrapper is built only for tests and introduces no production test hooks or wire changes.

   26.5. **Acceptance gate**. Use a small protocol test client to verify incompatible versions, malformed/oversized messages, unauthorized requests, queue limits, duplicate requests, and disconnect before/during/after commit. Confirm the UI does not block waiting for a client.

27. **Python client, managed runner, and first end-to-end macro**.

   27.1. **Typed client**. Create a pure-Python `oswald` package with connection/session management, immutable descriptions, layer references, strict keyword settings, typed errors, and capability discovery. Default calls wait in the Python process, not the UI thread. Ship typing information and version compatibility tests.

   27.2. **Runner lifecycle**. Launch a fresh Python process per macro using an explicitly selected interpreter, without shell-command construction. Supply credentials through a protected channel and capture bounded stdout/stderr/tracebacks. Initially support trusted scripts only; never execute code automatically when opening a project.

   27.3. **Macro UI**. Add explicit script selection and Run/Stop controls, progress and current-operation display, and readable source/operation errors. Keep runner and tool/brush settings separate. Prevent simultaneous macro writers and report interpreter/startup failures without losing the document.

   27.4. **First workflow**. Query a layer, select by raw elevation, apply the shipped Elevation brush over that selection, apply the selected native filter, and clear selection. Resolve stable brush/filter IDs and validate parameters without modifying pending UI drafts. Preserve selection feathering once, validity, full-range seeds, and native backend rules.

   27.5. **Acceptance gate**. Compare UI and Python results, selection and validity, unchanged other layers, and history entries. Test script errors, invalid settings, absent layers, runner crashes, repeated runs, and preserved exprtk brush behavior.

28. **Jobs, cancellation, and operation-level history**.

   28.1. **Job API**. Add optional nonblocking submission with status, wait, result, cancel, and progress. Use native asynchronous preparation or chunking for expensive work; moving Python to another process alone does not make a native UI operation responsive.

   28.2. **Stop and disconnect**. Revoke further submissions/commits, request native cancellation, discard uncommitted data, and terminate the managed runner after a defined grace period. Manage child-process cleanup. Establish measurable cancellation targets per algorithm; do not forcibly terminate native worker threads.

   28.3. **History**. Each changed operation records one undoable command; failure leaves the operation unchanged. Earlier successful macro operations remain undoable on later failure. Redo restores recorded results without rereading scripts/files or rerunning random generation. Budget prepared results and history separately.

   28.4. **Acceptance gate**. Test cancellation at preparation and commit boundaries, no late commits after revocation, active-layer changes and handle invalidation, history correctness, UI responsiveness, and resource/log limits. This is the Linux macro MVP gate, before scientific interchange expansion.

29. **API methods for user input capture**

   29.1. **Data value slider**. Brings up a dialog with a value slider which holds an elevation or data value in the range -32767 to +32767. Takes an optional boolean parameter which if TRUE presents a logarithmic instead of a linear scale. On OK returns that as an integer (it gets converted to float when sent to the GPU).

   29.2. **Float slider**. Similar to the data value control (29.1) but takes a minimum and a maximum value and brings up a value slider covering the given range, On OK returns the selected value as a float.

   29.3. **Integer slider**. Same as a float control (29.2), but captures and returns an integer.

   29.4. **Integer spin box**. Same as an integer slider (29.3), but uses a spin box control instead of a slider.

   29.5. **Choice selector**. Takes a list of string values and presents them as a list in a combo box. Takes an optional boolean parameter which if TRUE allows the selection of multiple items. Returns list of the selected string(s).

   29.6. **Layer selector**. Same as 29.5, but doesn't take a list of strings; instead, combo box is populated with the names of layers in the document, and the control returns a list of the layer IDs selected.

   29.7. **Geolocation selector**. An API call which returns the longitude and latitude of the geolocation at the centre of the globe.

30. **Value mapping**. Add a menu item "Map values..." to the Filter menu. When invoked, it brings up a value mapping dialog which defines a mapping of input values to output values, and on OK applies that mapping to the active layer.

   30.1. Onboard the ImCurve library (https://github.com/jsoulier/imcurve). Set input values on the horizontal, output values on the vertical access. Scale each access from -32767 to +32767.

   30.2. Expose the value mapper function to the Python API for use in automation scripts. Have a function "mapper" which returns a mapper object, allow the script to add points to the mapper by calling a function on it with input and output values and optionally Bezier characteristics, and one more function that returns an output value for a given input value.

31. **Hill shading**.

   31.1. Place a checkbox on the display options panel to enable or disable hill shading. Place a tab on the Preferences dialog for the hill shading parameters: direction of Sun (-180 to +180 degrees), elevation of Sun (0 to 90 degrees) and intensity of Sun (0.0 to 1.0, slider).

   31.2. When the hill shading enable checkbox is checked, apply hill shading to the globe using the parameters given. Take the direction and elevation of the Sun as relative to the centre of the globe view, and it doesn't change as the globe is oanned or zoomed. Implement hill shading as a cartographic effect rather than as a 3D scene.

32. **Colourmap editor**. Implement a colourmap editor using the ImGradientHDR library. Save and load colourmaps in the format of the flies in assets/colormaps. If an colormap in use is edited, update the globe display to use the changed colormap. If a colormap assigned to any layer is edited, update the colormap icos for that layer in the layer's panel in the layer list.

33. **Named extents**. On the Select menu, add an item "Save selection as extent" and an item "Select extent". Create a roster (key-value pair store) which holds extents (selections) mapped to their names. Persist and retrieve this roster with the project when saved and opened.

   33.1. When "Save as selection extent" is invoked, capture a name for the extent and add it to the extents roster.

   33.2. When "Select extent" is invoked. bring up a sub-menu listing the extents in the roster; when one is picked, replace any existing selection with that extent.

   33.3. Place a further item "Manage extents..." on the Select menu. When invoked, this brings up a dialog with a list of the extents in the roster by name, and allows them to be reordered (by dragging), renamed, or deleted (with confirmation).

34. **Splash screen**. When the application is launched, display a splash panel with a dialog offering options for the use case to begin.

   34.1. The splash panel has a background filled with the image held in assets/images/splash.png. If that image isn't found leave the background empty.

   34.2. On top of this panel display the initial options dialog. On it,list the options with a radio button for each (when one is selected the others are unselected) and an OK button. If any of the dialogs shown in the following steps are cancelled, return to the splash panel and start over. Give this dialog 75% opacity so that the background image is visible behind. Options available are:

      (a) New project. Starts with an empty project. If the dialog is submitted with this selected, display the Planet dialog (as for File -> Planet) and construct a uniform sea-level planet with the geometry selected when that dialog is submitted.

      (b) New project from map. Do (a) above then when the planet has been constructed do the File -> Open Raster ... action.

      (c) Open existing project. Do the File -> Open action.

      (d) Close Oswald. Simply closes the application. 

   34.3. Put an "About Oswald..." button on the initial options dialog. If this is invoked, hide the options panel and display an About panel instead. The About panel simply contains the text held in assets/help/about.txt, and an "OK" button. It also has 75% opacity, Invoking the OK button removes the About panel and puts the initial options panel back.

   34.4. Put a "Help" menu item on the main menu bar and under it an "About ..." item. When "About ..." is invoked display the splash panel with the About information as at 34.3. above, but in this case selecting "OK" closes the whole panel and returns to the application.

35. **Distance measurement**.

   35.1. Place on the View menu an checkable item "Distance measure". When checked, suspend any current brush, and activate the distance tool. When the distance tool is activated, show the mouse pointer as a crosshair cursor when over the globe.

   35.2. When a click is made on the globe with the distance tool active, the tool sets the geolocation under the pointer as an anchor point. After this, as the mouse moves over the globe draw a great-circle arc on the HUD from the anchor point to the geolocation at the current mouse location and near its centre place a label showing the distance in miles and in kilometres.

   35.3. A further click sets a new anchor point. If SHIFT is down when the mouse is clicked, freeze the previous arc in place; otherwise clear it. Arcs are then drawn from the new anchor point, and so on. A double-click clears all distance tool drawing, closes the distance tool and restores any previous brush.

36. **Graticule settings**.

   36.1. Add a tab "Graticule" to the Settings dialog. On it place the following controls:

      (a) Major graticule divisions: colour (with a colour swatch picker), weight (1 - 10), style (solid, double, dashed, dotted) and whether label enabled (checkbox).

      (b) Minor graticule divisions: the same as (a), plus a checkbox to enable or disable the minor divisions. If the checkbox is unchecked, disable the colour, weight and style controls.

      (c) A slider for the graticule density (see 36.2).

   36.2. When the settings dialog is submitted, redraw the graticule with the new graticule settings. The graticule consists of major and (if selected) minor lines of latitude and of longitude.

      (a) Graticule lines may be drawn every 15, 5, 2.5, 1 degrees, 30, 15, 5, 2.5 and 1 minute of arc.

      (b) Choose the interval at which major graticule lines are drawn as whichever of the intervals listed at (a) allows about 4-8 major divisions to be accommodated within the display. Draw minor graticule lines, if enabled, at one level below the major lines' interval. Update these graticule parameters whenever the zoom level changes.

   36.3. In the Planet dialog, provide a tab "Astronomical". On that tab place controls for the geometry of the planet's orbit, and store these as planet parameters.

      (a) Semi-major axis (astronomical units, kilometres or miles)

      (b) Eccentricity (ratio of apastron distance to periastron distance)

      (c) Obliquity (axial tilt) (degrees)

   Other metrics will be specified in a later requirement.
   
   36.4. Calculate the latitudes of the tropics and arctic/antarctic circles from the planet's obliquity given in the astronomical metrics panel. Place checkboxes on the graticule settings to enable or disable independently lines of latitude for (a) the tropics and (b) the arctic/antarctic circles.   
   
   Also for each provide the same controls as for the minor graticule lines (colour, weight, style and enable/disable).

37. **Deterrace algorithm**. Create an algorithm which smooths out terraces within the selected region, feathered as for other algorithms which operate over a selection. The idea is to make smooth 16-bit terrain from 8-bit imports, or to allow the user to draw or import a raster with discrete levels and turn its levels into slopes. Use distance field calculations to ascertain the new value of each point within a terrace, regarding the edges of the terrace as contour lines. Time is not of the essense; display a progress bar during the work. Expopse the algorithm in the brush API (it can then be scripted as a brush also).

38. **Different brush shapes**.
39. **Flood fill algorithm**.
40. **Normal map**. 
41. **Erosion byproduct maps**.
42. **Colourmap blending functions**.
43. **Azimuth map**.
44. **Slope map**.
45. **Duplicate layer (shallow copy)**.
46. **Drainage map**.
47. **Reselect**.
48. **Invert selection**.
49. **Magic wand selection**.
50. **Select by slope, azimuth and normal**.
51. **Expand and contract selection**.
52. **Flow restructure**.
53. **Basin depth**.
54. **Distance field**.
55. **Convolution kernel algorithm**.
56. **Unsharp mask algorithm**.
57. **Posterise algorithm**.
58. **Inset overview map**.
59. **Distance units**.