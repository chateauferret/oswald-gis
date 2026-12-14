# Automation v1: frozen initial contract and regression inventory

Status: requirements 25.1–25.2 baseline. These are implementation contracts, not
available Python operations. Service extraction, identities, IPC and the client
remain requirements 25.3 onward. The wider [API design](oswald-gis-python-api.md)
is a future surface; this narrower contract takes precedence for the first slice.

## 1. Initial surface (25.1)

Protocol version is `1.0`; public API version is `1.0`. The client supports
CPython 3.11–3.14, standard GIL-enabled releases, on Linux initially. Test the
minimum and maximum supported versions when the client is implemented. No Python
dependency is introduced into the editor by this contract.

| Wire operation | Python method | Required settings and result |
| --- | --- | --- |
| `project.info` | `session.project.info()` | No settings; document ID/revision, mesh revision, radius_km, metadata, active layer ID or null. |
| `layers.list` | `session.layers.list()` | No settings; ordered immutable layer descriptions with ID, name, description, visibility, opacity, blend and palette names, datatype and site count. Order is explicitly top-to-bottom. |
| `selection.clear` | `session.selection.clear(...)` | Mutation preconditions; zero all weights and set active=false, without changing layers. |
| `selection.by_value` | `session.selection.by_value(...)` | `layer`, `minimum_ft`, `maximum_ft`, `feather_percent`; raw target values only; replace selection. |
| `brushes.fill` | `session.brushes.fill(...)` | `layer`, `brush="elevation"`, `parameters={Operation, Elevation}`; document selection only. |
| `filters.apply` | `session.filters.apply(...)` | `layer`, `id="fill"`, `operation`, `value_ft`; document selection only. |

Query layer descriptions include validity counts but not bulk arrays. Client
`layers.find(name)` is a convenience over `layers.list`; absent names raise
`ValidationError`, not implicit active-layer selection. IDs are opaque strings,
document-scoped, distinct from names or pointers. Their allocation/persistence
implementation belongs to 25.4; this contract requires rename/reorder stability,
stale rejection after deletion/document replacement, and undo restoration of the
same identity within a document lifetime.

All mutation settings include `document_id`, `expected_revision`,
`expected_mesh_revision`, and `writer_lease_id` in their wire preconditions.
The client facade supplies them from an explicit session/target, never silently
rebases a failed request. Revalidate at commit. Queries do not mutate revisions.
Every successful state-changing commit, undo and redo advances the document
revision; geometry changes additionally advance mesh revision. Do not substitute
`UndoStack::Revision()` for a complete document revision counter.

Only the currently active layer may be targeted in this first slice; reject other
targets with `CapabilityError`, without switching layers or clearing history.
Explicit arbitrary-layer support is deferred until extraction/target handling is
proven. Queries work without an active layer; by-value and fills require one.

### Strict schemas and semantics

- Reject unknown fields, missing required fields, wrong types (including bool as
  a number), non-finite numbers, out-of-range settings, unknown operation IDs,
  and stale/foreign IDs before any mutation. No numeric-string coercion in settings.
- `minimum_ft` and `maximum_ft`: finite numbers in [-32767, 32767], lower <= upper;
  equal bounds select exact valid matches. Unlike the UI, the API does not swap
  reversed bounds. `feather_percent`: finite number in [0,100], required.
- Elevation parameters: exactly `Operation` in `Replace`, `Minimum`, `Maximum`,
  and finite `Elevation` in [-32767,32767], both required. Use a fresh tool/settings
  instance or equivalent isolated state, not the UI's Custom draft/control values.
- Fill operation: exactly `replace`, `raise`, `lower`, `minimum`, `maximum`;
  `value_ft` finite in [-32767,32767]. No hidden dialog defaults.
- No active selection means global fill; active all-zero selection means no edit.
  Preserve selection feathering once, native clamping and validity creation from
  zero baseline for selected NoData sites. Invalid sites are excluded by by-value.
- Brush fill ignores radial footprint and runs exprtk on CPU with existing fill
  inputs. Native Fill and by-value initially use CPU; expose no backend override
  in API v1's first slice. GPU/Auto UI behavior is recorded below, not changed.
- Full uint64 values, including future seeds and current revision counters, use
  canonical unsigned decimal strings on the wire: `0` or a nonzero digit followed
  by digits, no sign/leading zeros, <=18446744073709551615. Python exposes `int`.
  The Elevation/Fill slice has no seed setting; reject one rather than ignore it.
- One changed fill means one undo entry. Clear/by-value preserve current UI
  command creation, including repeated selections; a successful request reports
  `changed` separately from history effects. No transactions advertised.

### Errors, ownership and initial budgets

Stable error codes: `validation`, `capability`, `stale_handle`, `conflict`,
`operation`, `cancelled`, `connection`, mapped to the exception hierarchy in the
API design. Replies carry request ID, code, message and bounded structured details.
Conflicts include revision/lease mismatch; runtime expression/filter failures use
`operation`. Client timeouts are uncertain outcomes, not permission to retry edits.

One writer lease per document/run, no concurrent macro mutations. Deny conflicting
UI changes/history/lifecycle actions while a mutation is pending; navigation and
queries remain available. Disconnect/Stop revoke commit authority before requesting
native cancellation. Already committed edits remain undoable. No detached jobs.

Initial configurable hard ceilings: 1 MiB framed JSON payload (UTF-8 bytes),
64 pending requests per connection, one executing mutation per document,
10,000 layer descriptions per reply, 4 KiB error message, 64 KiB error details,
1 MiB retained run log, 256 MiB reserved per-operation preparation and 512 MiB
automation-created retained history. Account for full native buffers/snapshots,
not just wire data; refuse work before mutation if reservation cannot fit, without
evicting existing user history. Later define global interaction with manual history.
These conservative initial budgets require measurement before release; do not
claim current code enforces them. Connect/handshake timeout is 5 s; mutation wait
has no implicit deadline. Stop grace target is 2 s for runner shutdown, not a
promise that arbitrary native work can stop within 2 s.

Unsupported in the first slice: lifecycle mutations, layer mutations, other
brushes/filters, cumulative selection, scope overrides, GPU requests, raster
transfer, external pairing, transactions, bulk arrays, remote/headless execution,
Windows, free-threaded Python and hostile-code sandboxing. Capability discovery
must list only implemented operations; protocol envelope/auth implementation is 26.

## 2. Current behavior inventory (25.2)

| Path | Authoritative current behavior | Regression evidence |
| --- | --- | --- |
| Project/layer queries | `SphericalGrid::GetMetadata/GetLayers/GetSnapshot/HasActiveLayer`; layer metadata accessors. No API facade or stable IDs yet. Do not interpret querying as activation. | `project_file`, `layer`; read-only snapshot assertions in `selection_tool` and `automation_baseline_ui`. |
| Select / Clear Selection | UI computes CPU zero weights or GPU Clear, executes SelectionCommand with inactive flag; renderer selection update occurs on redo/undo. Does not edit elevation/validity. | `raster_file_dialog` menu clear/undo; `globe_renderer` compute coverage. |
| Select / By value | Dialog reads active snapshot elevations; CPU SelectByValue or GPU ByValue; masks invalid active-layer sites; executes SelectionCommand with active=true. Reversed bounds are swapped by UI. No API arbitrary-layer semantics exist yet. | `selection_tool` plateau/asymmetric/equal bounds and validation; `raster_file_dialog` dialog workflow; new backend parity baseline. |
| Brush / Fill selection | `UIManager::FillSelection` copies active values/validity, applies selected tool with selection coverage/elapsed=1, marks changed sites valid, then BrushStrokeCommand; errors are caught in brushError. Always exprtk/CPU regardless of preference. | `scripted_brush_tool`, `no_data_editing_ui`; new `automation_baseline_ui` weighting, active empty mask, unchanged other layer, non-finite failure and history checks. |
| Filter / Fill | `ApplyTerrainFilter` uses active snapshot, zero baseline for NoData, CPU unless preference is explicitly GPU, validity creation only where selected/global, BrushStrokeCommand on changed data. Dialog catches errors. | `filter` validation/clamping/weights; `no_data_editing_ui` validity undo/redo; new CPU/GPU UI execution baseline. |

`automation_baseline_ui` reuses the NoData suite as well as its new focused cases.
It requires a display/OpenGL 4.5 context. It tests existing private UI helpers via
the existing test friend, not a new service. Kernel parity does not by itself
prove renderer pixels or complete dialog parity; retain the existing full UI and
renderer suites for extraction acceptance. No new cancellation guarantee exists.

### Complete current history-clear audit

All ten `undoStack_.Clear()` sites are in `UIManager.cpp`. This inventory records
behavior, not a claim that each clear is necessary or desirable:

| Location/function | Trigger | Migration boundary |
| --- | --- | --- |
| InstallGeneratedGrid | Successful generated/resampled grid installation | Geometry lifecycle clears history even for preservation transfer. |
| RenderLayerPanel: duplicate button | Successful duplication | Non-undoable layer edit currently clears. |
| RenderLayerPanel: visibility | Hiding active layer | Deactivation clears; nonactive visibility is different. |
| RenderLayerPanel: activation | Selecting a different active layer | Context switch clears despite some commands already retaining targets. |
| RenderLayerPanel: duplicate context item | Successful duplication | Same as button, separate UI path. |
| RenderLayerPanel: export context item | Activating export target if different | Export initiation can clear due to activation, not file writing itself. |
| RenderLayerPanel: new-layer confirmation | Successful layer creation | Clears after creation. |
| RenderLayerPanel: deletion confirmation | Deleted set includes active layer | Nonactive deletion does not take this clear branch. |
| PerformProjectAction | Successful project open/install | Document replacement clears; save/export do not use this branch. |
| Render: Layer menu duplicate | Successful duplication | Third duplicate path clears. |

Preserve these paths during 25.2. Do not advertise layer changes, activation,
export-triggered switching or grid regeneration as transactional. Review each
before later exposure; do not retain references to deleted layers accidentally.
Brush commands already have target-retention tests across direct model activation
and rename/stack restoration; that is not evidence UI activation preserves history.

## 3. Validation record

Build `ui_manager_tests`, `selection_tool_tests`, `filter_tests`,
`scripted_brush_tool_tests`, `project_file_tests`, `layer_tests`, and
`globe_renderer_tests`. Run focused CTest entries `automation_baseline_ui`,
`selection_tool`, `filter`, `scripted_brush_tool`, `project_file`, `layer`,
`raster_file_dialog`, and `globe_renderer` before extraction. Report actual results
and display/driver limitations rather than declaring the inventory itself proof.