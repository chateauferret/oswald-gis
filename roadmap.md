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

25. **Vector layers: minimum viable product**. Import, display, identify, digitize, save, and export points, lines, and polygons independently of terrain mesh topology. The detailed requirements and open behavioural decisions are in the [vector-layer specification](./docs/oswald-gis-vector-layer-requirements.md). Implement in the following order. Complete the applicable `B-*` decision placeholders in section 6 of that document before implementing each affected step; these are not permission to choose silent defaults.

   25.1. **Coordinate, geometry, and scope contracts**

      (a) Use GeoJSON coordinate order `[longitude, latitude]` in degrees. Use shared geographic conversion helpers consistent with the existing Z-polar raster convention: for angles in radians, unit position is $(\cos\phi\cos\lambda,\cos\phi\sin\lambda,\sin\phi)$. Resolve the existing map-display longitude-origin difference explicitly rather than introducing a vector-specific rotation. Test known locations across import, display, hover, and export in both projections.
      (b) Support Point, MultiPoint, LineString, MultiLineString, Polygon, and MultiPolygon, including polygon holes. Define mixed collections, null/invalid geometry, external IDs, extra coordinates, and attribute policies before implementation (B-01, B-02).
      (c) Define imported/exported edge semantics, coincident/antipodal endpoints, ring orientation, and the supported spherical polygon domain (B-03, B-04). One gnomonic plane is valid only for a suitable region within an open hemisphere. Either split unsupported extents into valid patches or reject them explicitly under the agreed MVP limits.
      (d) Define measurable geometry, rendering, and interaction acceptance criteria and fixtures, including antimeridian and polar cases (B-13).

   25.2. **Vector model, mixed-layer integration, persistence, and undo**

      (a) Store authoritative geometry in double precision with explicit multipart/ring structure, stable internal feature IDs, and a typed, nullable attribute table. Keep geometry independent of terrain refinement. Store derived tessellation, spatial indexes, and OpenGL resources in disposable caches, not as authoritative model data.
      (b) Generalize layer ownership and shared metadata without applying raster-only tools, elevation blending, resampling, or colour maps to vectors. Reuse the current Layers list, Properties panel, naming, visibility, active-border, and menu conventions; do not replace them with a separate tree UI.
      (c) Define vector duplication, deletion, merge, export, reorder, selection, and active-tool capabilities, including their relationship to requirement 24 (B-06, B-07). Vector opacity is visual alpha, not elevation-result interpolation. Render vectors above composited terrain, ordered within the vector overlay passes; complete alpha/order details in B-05.
      (d) Extend project persistence to geometry, attributes, and styles, preserving existing projects. Integrate changes with undo/redo transactions. Complete save-state, compatibility, undo, and import/cache lifecycle decisions before implementation (B-09 to B-11).

   25.3. **GeoJSON import/export and attribute validation**

      (a) Use `nlohmann/json` to read/write FeatureCollections with all six supported geometry types and the agreed typed-property and source-ID policies. Report malformed, unsupported, or out-of-domain data explicitly; apply the limits and failure/partial-import policy in B-01, B-02, and B-11.
      (b) GeoJSON geographic mapping is not general CRS transformation. Define interoperability and fictional-planet semantics, including great-circle export approximation if applicable, in B-03 and B-12. Defer GDAL/OGR and PROJ until additional formats or actual CRS transformations are required.
      (c) Test geometry/attribute round trips, validation errors, and external GeoJSON interoperability before connecting asynchronous or cached rendering paths.

   25.4. **Direct rendering: points, lines, then polygon patches**

      (a) Render points with screen-sized symbols and lines with tessellated triangle ribbons or equivalent portable expansion. Provide basic per-layer point size, stroke colour, pixel width, fill colour/opacity, and layer opacity. Define joins, caps, antialiasing, units, and ranges in B-05. Attribute-driven widths belong to requirement 26, not basic adjustable width.
      (b) Subdivide spherical arcs with explicit coincident/antipodal handling. Project validated polygon patches to a suitable local plane and triangulate with `mapbox/earcut.hpp`, retaining holes and shared boundaries. Subdivide fill interiors as well as edges so chords do not disappear into the globe, within B-13 tolerances.
      (c) Support Orthographic and Equirectangular projections, including seams, depth, and transparent overlay ordering. Use projection-appropriate bias and depth testing; polygon offset alone does not solve line/point depth conflicts. The current globe is not elevation-displaced; future high-relief draping is outside this MVP.
      (d) Do not reject an entire horizon-crossing feature because some vertices are on the far side. Use conservative visibility tests and correct clipping/depth behaviour; do not apply globe-horizon rejection in Equirectangular mode. FBO texture overlays are optional future derived caches, not a second mandatory polygon pipeline.

   25.5. **Style controls and feature identification**

      (a) Expose the basic styles from 25.4 in the existing Layers/Properties UI, keeping both views synchronized.
      (b) Identify the nearest eligible feature geometry in screen space, not merely its nearest vertex or centroid. Highlight it and show its typed attributes. Complete selection, visibility, hit tolerance, and overlap rules in B-07.
      (c) Keep attribute-driven styles, full attribute tables, and labels in requirement 26.

   25.6. **Spatial acceleration, snapping, and digitizing**

      (a) Retain the terrain nanoflann index and use independent point indexes for vector vertices. Use conservative 3D R-tree or BVH bounds for extended features/segments/patches, followed by exact geometry tests. Bounds must include curved extents and polygon interiors. A point k-d tree is not a substitute for feature-extent indexing.
      (b) Convert viewport queries to conservative candidate searches, then project candidates and test the actual pixel threshold and visibility. Define snapping targets, threshold, tie-breaking, and hidden-side eligibility in B-08.
      (c) Place nodes by projection-appropriate viewport-to-sphere mapping, with live arc/polygon previews. Implement point, line, and polygon creation using the agreed finish/cancel, vertex-editing, validation, and undo behaviours (B-04, B-09, B-14). Editing and index/cache updates must remain consistent.

   25.7. **Correctness, performance, and acceptance**

      (a) Test both projections, seam/horizon crossings, poles, holes, multipart geometry, degenerate/antipodal segments, and explicit handling of unsupported global polygons.
      (b) Verify feature IDs, typed/null attributes, source-ID policy, project persistence/backward compatibility, GeoJSON round trips, and complete undo/redo.
      (c) Verify mixed-layer commands/tool gating, synchronized controls, feature selection versus raster masks, opacity/order, finish/cancel, and snapping at the exact pixel threshold and tie boundaries.
      (d) Verify terrain refinement leaves authoritative vectors unchanged; editing, import, and undo invalidate only the relevant derived caches.
      (e) Establish visual-error, depth-artifact, picking, memory, and frame-time thresholds in B-13, then measure against representative datasets. Add batching, conservative culling, and cached simplification without changing source geometry. Do not promise zero flicker at every possible camera setting.

26. **Vector styling, labeling, tables, and terrain conversion: post-MVP**. This replaces the vector specification's former "Phase 14" references. Basic single-symbol styling, adjustable pixel width, identification, and layer controls remain in requirement 25; do not reimplement them here. The detailed deferred capabilities and decision placeholders are in sections 3 and 6 of the [vector-layer specification](./docs/oswald-gis-vector-layer-requirements.md).

   26.1. **Categorized symbology**. Style features by discrete attribute values using configurable category-to-symbol mappings. Complete B-15 before implementation.

   26.2. **Graduated symbology and data-driven widths**. Map numeric attributes to colour ramps, classes, and optionally feature-specific line widths. Retain the basic pixel-width renderer from 25.4. Complete B-15 for classification, missing values, legends, and width rules.

   26.3. **Feature labels**. Display attribute-driven labels anchored to features, with projection-appropriate visibility, horizon/seam handling, scale rules, and collision handling. Label visibility is part of this requirement, not a separate MVP label requirement. Complete B-16. Curved path labels remain a separately scoped extension under B-16.

   26.4. **Attribute table**. Add a sortable/filterable table linked to feature selection, using the existing typed attributes and inspector. Complete read/edit, filtering, and selection behaviour in B-17.

   26.5. **Vector-to-elevation rasterization**. Burn vector points, paths, or polygons into an elevation layer through an explicit undoable conversion; never mutate authoritative vectors as a side effect of display. Complete value, width, coverage, selection, blend, and target-layer semantics in B-18.
