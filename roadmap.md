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

8. **Selection System & Per-Vertex Masking**. Add a per-vertex selection weight channel ($0.0$ to $1.0$) to the spherical vertex layout. Implement geodesic radius and polygon selection tools on $S^2$, along with selection clearing and inversion operations. Selection tool works the same way as the brushes, with two concentric circles and tapering / feathering, and the values are applied not to the data layers but to the selection channel. With a selection tool active, an unshifted left-click on empty viewport space clears the selection; ordinary menu and widget interactions and clicks outside the viewport leave it unchanged. Update GLSL fragment shaders to render a semi-transparent selection mask overlay, with opacity according to the selection value at each data point. Brush tools and filters are applied to the currently active layer only and, if there is a selection, their effect is multiplied by the selection value of each data point. The selection tools are accessed through a menu item under a new "Select" item on the main menu.

9. **Selection-Weighted Global Filter & Plugin Framework**. Establish a C++ `Filter` plugin interface and registry for global and selection-bounded terrain processing. Implement the Fill filter with an operation dialog and a value range of [-32767, +32767]. Support Replace (blend toward the value), Raise (add the value), Lower (subtract the value), Minimum, and Maximum. With no active selection, apply to every vertex; otherwise blend each operation by its per-vertex selection weight. Clamp results to the elevation range and record each filter application as one undoable command.

10. **Advanced GLSL Shading & Dynamic Color Legends**. Enhance GLSL shaders with an object-space antialiased latitude/longitude graticule pass (highlighting the Equator and Prime Meridian), atmospheric rim glow, and dynamic 1D Color Lookup Table (LUT) textures. Have the graticule density adapt to the zoom level so that the number of parallels and meridians displayed at any time remains approximately constant. Add runtime legend (colourmap) switching under `View -> Legend` for both selected and unselected data points. 

11. **Viewport HUD, Live Tooltips & Navigation Extras** Add floating on-screen viewport action buttons (camera reset, auto-spin toggle, wireframe toggle, graticule toggle). Implement real-time cursor hover inspection displaying unprojected geographic coordinates ($\text{Lat}^\circ, \text{Lon}^\circ$) and interpolated elevation in physical units ($m$/$ft$) via `nanoflann` k-d tree lookups.

12. **Adaptive Regional Detail & Mesh Refinement** Implement undoable `Mesh -> Refine Selection` and `Mesh -> Coarsen Flat Selection` actions. Refinement inserts spherical face-centroid points in selected faces, skipping fac es less than half the selected area's area-weighted median face size so an already-dense seam is not over-refined. Tiny selections can seed incident faces. It uses incremental hull-cavity insertion for small batches and a single Delaunay rebuild for larger batches; elevation and selection weight are interpolated barycentrically. Coarsening first removes eligible refinement-created sites to reverse local refinement; otherwise it preserves the selected-region seam, replaces flat interior sites with approximately half as many area-weighted Poisson-spaced spherical samples from fully selected faces, interpolates attributes, and applies two constrained spherical Lloyd-relaxation passes. A 1.35-spacing boundary buffer avoids excess density near the seam. Both operations preserve closed manifold topology and immutable snapshots. Undoable `Mesh -> Optimise...` redistributes sites by terrain steepness at about constant site count: per-site maximum neighbour slope is smoothed over two rings, normalised by its 95th percentile, and mapped to a target density whose spacing varies linearly from 1 (flat) to 1/R (steepest), where R is the dialog's spacing ratio (1-16). Replacement sites are stratified importance samples refined by as many density-weighted spherical Lloyd passes as the grid's Planet-dialog relaxation setting (runs on a background thread with progress and cancel); elevation and selection weight are interpolated barycentrically and other layers by nearest site. With a selection, only interior selected sites are replaced and the seam and unselected sites stay fixed.

13. **Data layer architecture**. Implement an abstract `Layer` metadata interface and raster-layer value storage, with the grid-owned `ElevationLayer` providing the current Float32 raster and remaining synchronized with immutable mesh snapshots. Layers carry a name, description, type (Elevation; other raster and vector types reserved for later), blend mode, colourmap name, and datatype. The elevation layer is active by default. Selection remains a separate per-vertex channel and is not stored as a layer.

14. **Layer management UI**. Implement a Layers panel with independent Elevation raster values, active-layer switching, visibility, inline rename, drag-and-drop ordering, and confirmed deletion (the final layer is protected). New layers can be named and created with selected/unselected colourmaps and become active above the previous active layer. Per-layer properties include all six blend modes, editable descriptions, gradient previews and selectors for both legends, and a value-frequency histogram. Visible layers combine elevation values bottom-to-top before applying the topmost visible layer's colourmaps, rather than blending RGB colours. Subtract means lower minus upper, and each operation clamps to [-32767, 32767]. Edits target the active layer's raw values; activating a hidden layer makes it visible, and hiding the active layer deactivates it. The single hover readout shows location and the cumulative elevation through the active layer (including visible layers below it and brush previews, but excluding layers above it). Selection remains a separate shared channel.

15. **Save, Open and Export**

   15.1. Implement File -> Planet... with Geometry and Metadata tabs. Geometry holds the shared planet radius, grid point count, and Lloyd relaxation passes; changing point count or relaxation passes regenerates the grid while preserving terrain layers and selection. Metadata holds a multiline project description, author field, and read-only UTC last-saved date. Apply commits edits across both tabs; Cancel discards them. Successful saves update the date and persist metadata and geometry. Version 2 projects store radius; version 1 projects load with the default Earth radius.

   15.2. Implement a versioned, little-endian `.oswald` binary project format preserving exact point locations, triangle geometry, adaptive refinement provenance, selection, all raw layer values and properties, stack order, active layer (or none), and metadata. File -> Open (Ctrl+O), Save (Ctrl+S), and Save As... (Ctrl+Shift+S) use an in-app file browser with filename/folder entry, navigation, errors, and overwrite confirmation. Failed reads do not replace the current project; writes use a temporary sibling file and atomic rename. Open reconstructs topology/spatial indexing and clears old undo/tool/import state. File -> Export writes cumulative elevations through the active layer as north-up, equirectangular PNG/BMP/TGA/TIFF. PNG/BMP/TGA use 8-bit grayscale, mapping [-32767, 32767] to [0, 255]. TIFF offers user-selectable 8-bit grayscale, direct signed 16-bit elevations rounded to whole units, or direct Float32 elevations (default, preserving fractional values). TIFF embeds WGS 84 (EPSG:4326) GeoTIFF georeferencing and also includes a `.tfw` world file and a `.tif.aux.xml`/`.tiff.aux.xml` CRS sidecar for QGIS; overwrite checks include sidecars. Export defaults to 2048 x 1024 with selectable 2:1 resolution up to 8192 x 4096 and nearest-site sampling. Raster import remains available as Open Raster... (Ctrl+Shift+O), including unsigned integer TIFF imagery and stripped single-band Int16/Float32 TIFF elevations via libtiff, preserving numeric precision. Imports assume global equirectangular rasters, without regional reprojection or NoData masking. CPU round-trip/corrupt-file/export tests and GPU-backed dialog interaction tests cover both parts, including sample precision and sidecar overwrite handling.

   Export is now a File submenu with **Export data...** for numeric/grayscale output and **Export Image...** for RGB artwork through the active layer's colourmap. Both sample cumulative data through the active layer and support PNG/BMP/TGA/TIFF at the same global equirectangular resolutions. Image export offers optional selection highlighting using the layer's two colourmaps and selection weights, matching the globe; it omits lighting/graticules/UI overlays. RGB TIFF always uses three unsigned 8-bit channels with the same GeoTIFF georeferencing and sidecars, independent of the numeric TIFF precision choice. Neither export mutates model data or selection.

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

21. **Phase 21: Cut, copy, paste and clear**

   21.1. An edit buffer is available for the storage of data cut or copied, and which can potentially be pasted later. The edit buffer stores the values of each vertex in the selection multiplied by the selection strngth at that vertex )i.e. including feathering). No interaction with the system clipboard is required. 

   21.2. **Cut**. A menu item Edit -> Cut is enabled whenever there is a selection. When invoked, it takes the values of the currently active layer and stores them in the edit buffer. It then clears the selected region to zero.

   21.3. **Copy**. A menu item Edit -> Copy is enabled whenever there is a selection. When invoked, it takes the values of the currently active layer and copies them to the edit buffer. It leaves the selected region unchanged.

   21.4. **Paste**. A menu item Edit -> Paste is enabled whenever there is data in the edit buffer that the currently selected layer can accept. When invoked, the current brush and parameters are cached; and the contents of the edit buffer are displayed similarly to the stamp brush described at 20. above, so that the user can move the buffer content over the globe and click to paste it to the selected layer where required. Scaling and rotation can be applied in the same way as the stamp brush. After the buffer is pasted the paste brush is dismissed and the previous brush (if any) reselected. The contents of the buffer remain there until another buffer is cut or copied instead, so that the same content may be pasted multiple times. It is permissible for the buffer to be pasted onto a layer other than the one it was cut or copied from (provided that the target layer accepts the data in question).

   21.5. **Clear**. Edit -> Clear is enabled when a layer is active and a selection exists. It blends the active layer's selected values toward zero by each vertex's selection weight, so feathered selections transition smoothly. The operation is one undoable action and leaves the selection and edit buffer unchanged.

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

25. **Python automation: contracts and operations foundation**. Implement application orchestration, not a replacement for exprtk brushes. Follow [architecture section 11](./docs/oswald-gis-mvp-architecture.md#11-proposed-python-application-automation) and the [proposed Python API](./docs/oswald-gis-python-api.md). Requirements 25–31 are an ordered implementation plan, not implemented functionality. Linux is the initial development and acceptance platform; Windows deployment is deferred to [the backlog](./docs/oswald-gis-backlog.md#windows-deployment-after-linux-automation). The backlog's vector items retain their historical numbering and are not active requirements 25–26.

   25.1. **Freeze the first contract**. Select the initial operations (project/layer queries, selection clear/by-value, Elevation brush fill, and one native filter). Fix API/protocol v1 names, supported Python range, strict settings schemas, full-range uint64 seed encoding, error categories, revision preconditions, writer ownership, and resource limits. Record unsupported capabilities explicitly; do not implement the entire proposed API at once.

   Contract recorded in [the v1 contract and regression inventory](./docs/oswald-gis-automation-v1-contract.md). The initial native filter is Fill; this slice uses explicit active targets and CPU processing. Runtime enforcement belongs to the later service/protocol/client stages.

   25.2. **Establish regression evidence**. Inventory the selected UI paths and their target-layer, selection, validity, backend, failure, renderer, and undo behavior. Add focused tests and capture existing behavior before extracting it. Audit current actions that clear history; do not silently change them or advertise transaction eligibility.

   The same document inventories the existing UI paths and all ten history-clear sites. `automation_baseline_ui` adds focused backend/selection/failure/history regressions alongside existing model, script, NoData, dialog and renderer suites; no service extraction is part of this stage.

   25.3. **Extract the operations service**. Move selected application logic out of private `UIManager` handlers into dedicated C++ modules. UI and automation must invoke the same validated service. Separate presentation from native preparation, commit, and renderer synchronization; do not expose unrestricted model mutations. Keep `oswald_model` and exprtk brushes independent of Python dependencies.

   25.4. **Introduce identity and revisions**. Provide document-scoped stable layer IDs, immutable query descriptions, document/mesh revisions, and stale-handle checks. Renaming/reordering preserves layer identity; deletion and document replacement invalidate handles. Define ID behavior through undo/redo and whether IDs persist across project saves, including any required file-version migration.

   25.5. **Acceptance gate**. Build and run focused CPU and UI/GPU tests after each extraction. Demonstrate unchanged UI behavior, atomic selected operations, correct explicit targets, and no changes to brush evaluation. Complete this gate before adding IPC.

26. **Local automation protocol and execution ownership**.

   26.1. **Transport abstraction**. Define framed request/reply/event interfaces independent of sockets. Implement private Unix-domain sockets on Linux first. Keep endpoint setup, process control, and filesystem permissions behind platform adapters so Windows named pipes can be added later without changing public operations.

   26.2. **Handshake and authorization**. Negotiate protocol/API versions, capabilities, client identity, limits and run-scoped permissions. Use protected credential delivery, restrictive endpoint permissions, validated bounded JSON, and no pickle. Do not expose an unauthenticated network listener or log connection secrets.

   26.3. **Request lifecycle**. Implement IDs, structured errors, bounded queues, progress events, and mutation deduplication/status reconciliation. Define timeout and disconnect behavior before enabling mutations. A lost reply must not cause a client to blindly repeat a committed edit.

   26.4. **Writer lease and commit authority**. Initially permit one automation writer per document. Gate conflicting UI edits and lifecycle/history actions while its job runs, but retain navigation. CPU jobs prepare immutable results; commits and OpenGL work run on their owning thread. Reject stale prepared results and revoke commit authority on cancellation/disconnect.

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

29. **Precision-preserving scientific terrain interchange**.

   29.1. **Freeze geography and units**. Define global equirectangular bounds, longitude-first axes, north-up orientation, pixel edges/centres, affine transforms, sampling, explicit metre/foot conversion, planet radius, CRS policy and NoData/validity. Verify known geographic sites in both views. Do not silently assign Earth/WGS 84 semantics to fictional planets.

   29.2. **Immutable artifacts**. Implement a numeric Float32 interchange path distinct from existing artwork/layer export limits. Include raw/cumulative source choice, manifests, hashes, document/layer identities and revisions, and optional independent selection weights. Begin with files, not large JSON arrays or writable shared buffers.

   29.3. **Validated import**. Prefer a new target layer. Validate dimensions, geography, physical units, validity, finite values, range policy, coverage, selection application and expected revisions before an atomic undoable commit. Reject unsupported reprojection/regional transforms explicitly.

   29.4. **Publication and cleanup**. Define authorized paths, explicit overwrite behavior, size limits, staging, artifact retention and partial-publication reporting. Save/export stay outside document transactions and are not undone; a raster/manifest/sidecar set is not automatically an atomic filesystem batch.

   29.5. **Acceptance gate**. Test fractional heights, valid zero versus NoData, unit conversion, polar/antimeridian orientation, corrupt artifacts, stale outputs, failure safety, and round-trip resampling tolerances. Confirm neither export nor failed import changes terrain or selection.

30. **External QGIS/notebook clients and AI terrain workflows**.

   30.1. **Explicit external connection**. Add user-approved pairing and revocable connection profiles for the same pure-Python client/protocol. Test within QGIS's interpreter and notebooks without requiring their Python ABI or packages in the editor. Preserve one-writer ownership and enforce server-side permissions.

   30.2. **QGIS round trip**. Provide an example exporting numeric terrain, loading/processing it externally, and importing the result. QGIS/GDAL/PROJ handle external reprojection; validate returned geography. Respect PyQGIS GUI threading rules. Verify Earth/custom spherical/unassigned CRS policies and document spherical versus ellipsoidal measurement differences.

   30.3. **AI workflow example**. Export immutable conditioning terrain/masks, run an explicitly selected external model environment, invert normalization into physical elevations, and import a validated new layer. Record available model/weight identity, input/output hashes, settings, seeds, transforms, units, device/framework versions and source revisions. Do not hold a document transaction during inference or download weights implicitly.

   30.4. **Stale and regional results**. Reject stale imports rather than silently rebasing. Initially require global equirectangular exchange. Agree crop projection, bounds, seam handling, padding, masks and merge semantics before adding regional AI patches. External CUDA/OpenGL resource contention remains an explicit operational concern.

   30.5. **Acceptance gate**. Demonstrate a QGIS and a notebook round trip on Linux, then a model-result import without embedding model frameworks. Reopening/redo must use stored terrain without requiring external packages or inference. Identical seeds are not a cross-device reproducibility guarantee.

31. **Bounded transactions, expanded operations, and Linux release gate**.

   31.1. **Transactions**. Only after operation-level history is reliable, implement bounded staging or proven rollback for an explicit eligible set. Initially prohibit nesting; reject unsupported operations before execution. Roll back on failure/disconnect, including selection, validity, identities and metadata as applicable. Command grouping alone is insufficient.

   31.2. **Incremental coverage**. Expand layer operations, project metadata/lifecycle, filters and mesh jobs one at a time through the shared service, with descriptors and focused tests. Keep open/new and external file/model effects outside transactions. Address history-clearing actions explicitly before exposing them as reversible operations.

   31.3. **Packaging**. Define relocatable application resources, writable user libraries/data, an optional managed Python environment, supported Python versions and pinned optional package sets. No system Python mutation or mandatory QGIS/AI dependency. Document user-environment compatibility limits and trusted-script privileges.

   31.4. **Linux acceptance**. Run a clean-install workflow with no source checkout, verify protocol/client compatibility, permissions, limits, cancellation/disconnect, history, persistence, scientific interchange and selected external examples. Record performance/memory limits and known unsupported capabilities. Each independent stage requires build/test evidence; documentation must distinguish shipped and proposed features.

   31.5. **Deferred work**. Address Windows only after the Linux release gate, using the backlog checklist. Bulk arrays/shared memory, persistent consoles, vector automation, hostile-code sandboxing, remote access and headless execution require separately agreed scope; they are not implicit obligations of API v1.

