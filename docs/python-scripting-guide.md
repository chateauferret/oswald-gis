# Python scripting guide

Oswald GIS scripts are ordinary Python programs that connect to the running
application through the `oswald` client. This guide describes the implemented
Python API version 1.0, not every feature proposed in the
[API design](./oswald-gis-python-api.md).

**Run only scripts and install packages you trust.** A script runs with your
user account's permissions: it can access your files, network and installed
packages. The automation connection is not a security sandbox. Scripts can
change the open document, so save your project before trying a new script.

## Set up an environment

The client supports standard, GIL-enabled CPython 3.11 through 3.14 on Linux.
In Oswald GIS:

1. Open **Settings → Python**. Select **Find Python environments** and choose
   a writable environment, or enter its Python interpreter path. The list
   covers common virtualenv and Conda locations, not every directory on your
   computer.
2. To create a virtual environment instead, select a Python interpreter under
   **Python for new environment**, enter a new environment path whose parent
   exists and is writable, and choose **Create environment**. The interpreter
   used to create it is not itself modified. A working `venv`/`ensurepip`
   installation is required.
3. Choose **Save Python setting** to validate and remember the environment.
   The app does not install into system Python or a Conda base environment.
4. Open **Automation → Managed Python Macro...**, select an existing script,
   and choose **Run macro** to check the client. If the client is missing or
   incompatible, use **Install Oswald client** or copy its command into a
   terminal. Inspect the captured output if installation fails. Pip and its
   build requirements must be available to the selected environment.

You can install other trusted packages with **Package requirement** and
**Install package** on the **Settings → Python** tab. The tab also controls the
Python editor's colour scheme, typeface, and font size. Packages are installed
only when requested. Pip may need network access and can execute package build
code.

## Create, edit and run a script

1. Open or create a project and select the layer you intend to change in the
   Layers panel. The current API can query any layer, but edits that name a
   layer require the **active** layer.
2. In **Automation → Managed Python Macro...**, use **...** next to **Macro
   script** to choose an existing `.py` file. The bundled
   [first workflow](../assets/automation/first_workflow.py) looks for a layer
   named `Elevation`; change the name to match your active layer if necessary.
   It makes substantial changes: its `maximum` filter uses 32767 feet, so it
   raises selected values toward that maximum, subject to selection feathering.
3. Choose **Edit** to open the Python editor. Its File menu opens and saves
   scripts; its Edit menu offers undo, redo, cut, copy, paste and select all.
   To create a script, leave the path empty, edit the new document, then use
   **Save As...** or choose a path when prompted.
4. Choose **Run** in the editor or **Run macro** in the automation panel. The
   editor saves its changes before running. It also saves changed scripts when
   closed. If saving fails, the editor stays open. If the file changed on disk,
   use **Save As...** to preserve your edits rather than overwriting them.
5. Read **Captured stdout/stderr** and the exit status in the automation panel.
   `print()` output and Python tracebacks appear there. **Stop** requests that
   the managed process stop; it may be forcibly terminated if it does not exit.

The managed runner supplies the connection details to the script for that run.
It starts a fresh, run-scoped endpoint and credential; scripts do not need to
put either in their source code. The run is not automatically started when a
project is opened.

## Your first script

Start with a read-only script:

```python
import oswald

with oswald.connect() as session:
    project = session.project.info()
    print("Document:", project.document_id)
    print("Active layer ID:", project.active_layer_id)
    for layer in session.layers.list():
        print(layer.name, layer.id, "valid sites:", layer.validity_count)
```

The context manager closes the connection when the block ends, even if an
exception occurs. Layer names are case-sensitive. `layers.find(name)` requires
exactly one matching name; an absent or ambiguous name raises
`oswald.ValidationError`. This method accepts only nonempty printable ASCII
names without spaces, at most 128 characters. For other or ambiguous names,
inspect `layers.list()` and use a layer's `.ref` or ID.

This example modifies selected elevations. Replace `Elevation` with the name
of the **active** layer in your project:

```python
import oswald

with oswald.connect() as session:
    layer = session.layers.find("Elevation")
    session.selection.by_value(
        layer=layer,
        minimum_ft=-500,
        maximum_ft=500,
        feather_percent=25,
    )
    result = session.filters.apply(
        layer=layer,
        operation="replace",
        value_ft=250,
    )
    print("Changed:", result.changed)
    session.selection.clear()
```

`by_value` **replaces** the current selection. The filter uses that selection,
including its feathering. `selection.clear()` clears it; it does not restore a
previous selection. If no selection is active, a fill applies **globally**, so
check your selection before applying edits. An active selection with zero
coverage produces no fill edit. The operations above are separate commits, not
an atomic transaction: if one fails, earlier changes remain.

## API reference

Unless stated otherwise, methods operate through an active `Session`. Read-only
queries return snapshots; changing a returned description does not edit the
project.

### Connection and capabilities

| Call or property | Result |
| --- | --- |
| `oswald.connect(endpoint=None, credential=None, *, client="oswald-python", profile=None, timeout=5.0)` | Open a session. In the managed runner, call `oswald.connect()` without arguments. |
| `session.close()` | Close the connection and release its writer lease if held. Prefer `with`. |
| `session.api_version` | API version string, such as `"1.0"`. |
| `session.capabilities()` | Tuple of supported wire operation names. |
| `session.handshake` | `Handshake` with `protocol_version`, `api_version`, `permission`, `capabilities`, and `limits`. |

For an independently provisioned connection, pass `endpoint` and `credential`,
set `OSWALD_ENDPOINT` and `OSWALD_CREDENTIAL`, or pass an
`oswald.ConnectionProfile(endpoint, credential, client=...)` as `profile`.
Do not combine a profile with explicit endpoint or credential arguments.
The credential is a 64-character hexadecimal string. The application must
already have started and provisioned an authorized endpoint: running the
example directly in a terminal does not start one. Keep credentials private,
out of source files and logs.

### Project and layers

| Call | Result |
| --- | --- |
| `session.project.info()` | `ProjectInfo`: `document_id`, `revision`, `mesh_revision`, `radius_km`, `metadata`, and `active_layer_id` (or `None`). |
| `session.layers.list()` | Tuple of `LayerDescription` objects, ordered top to bottom. |
| `session.layers.find(name)` | `LayerRef` for a uniquely named layer. |
| `session.layers.describe(layer)` | Description for a `LayerRef` or layer ID string; raises `StaleHandleError` if absent. |

Layer descriptions have `id`, `name`, `description`, `visible`, `opacity`,
`blend_mode`, `color_map`, `selection_color_map`, `data_type`, `site_count`
and `validity_count`. Their `.ref` property provides a `LayerRef`. IDs are
opaque and document-scoped: reacquire handles after a document is replaced or
reloaded. The API does not expose bulk elevation arrays in this version.

### Selection

| Call | Effect or result |
| --- | --- |
| `session.selection.info()` | `SelectionInfo(active, coverage)`, where coverage is between 0 and 1. |
| `session.selection.by_value(*, layer, minimum_ft, maximum_ft, feather_percent, wait=True)` | Replace the selection using valid values from the active layer. |
| `session.selection.clear(*, wait=True)` | Clear the selection. |

Bounds are finite numbers in feet from -32767 to 32767, inclusive, with
`minimum_ft <= maximum_ft`. Equal bounds select exact matches. Feathering is a
finite percentage from 0 to 100. Unlike the UI, the API rejects reversed
bounds rather than swapping them. Invalid/NoData sites are excluded.

### Brushes and filters

| Call | Effect or result |
| --- | --- |
| `session.brushes.list()` | Tuple of `BrushDescription(id, name, description, application)`. |
| `session.brushes.describe(brush)` | Description for a brush ID. |
| `session.brushes.fill(*, layer, brush="elevation", parameters=None, wait=True, **keywords)` | Apply the Elevation brush over the document selection. |
| `session.filters.list()` | Tuple of `FilterDescription(id, name, description, operations)`. |
| `session.filters.describe(id)` | Description for a filter ID. |
| `session.filters.apply(*, layer, id="fill", operation, value_ft, wait=True)` | Apply the Fill filter over the document selection. |

The currently supported brush ID is `"elevation"`. Supply exactly
`"Operation"` (`"Replace"`, `"Minimum"`, or `"Maximum"`) and `"Elevation"`
(a finite number in feet from -32767 to 32767). Names and values are
case-sensitive:

```python
session.brushes.fill(
    layer=layer,
    brush="elevation",
    parameters={"Operation": "Minimum", "Elevation": 250},
)
```

Alternatively, pass `Operation="Minimum", Elevation=250` directly instead of
`parameters`; do not combine the two forms. This is a fill, not a radial dab.

The supported filter ID is `"fill"`, with lowercase operations `"replace"`,
`"raise"`, `"lower"`, `"minimum"`, and `"maximum"`. `value_ft` must be finite
and in [-32767, 32767]. Before selection weighting and clamping, these set the
target to the supplied value, add it, subtract it, take the smaller of the
current and supplied values, and take the larger, respectively. Brush
`"Minimum"` and `"Maximum"` similarly choose the smaller and larger values.
Both brush and filter fills require the target to be the active layer. No
active selection means global fill. A changed fill creates an undo entry; the
API does not expose transaction or undo methods.

### Results, jobs and cancellation

Mutations (`selection.by_value`, `selection.clear`, `brushes.fill` and
`filters.apply`) wait by default and return `MutationResult(changed: bool)`.
Use `wait=False` for a `Job`, then wait or inspect it:

```python
job = session.filters.apply(
    layer=layer, operation="raise", value_ft=10, wait=False
)
print("Request:", job.request_id)
result = job.wait(
    timeout=60,
    progress_callback=lambda event: print(event.phase, event.fraction),
)
print("Changed:", result.changed)
```

Keep the session open while using the job. `job.status()` returns a
`RequestStatus` with `state` and `result`; `job.cancel()` requests cancellation
and returns a status (`session.cancel(job)` is equivalent). Cancellation is
a request, not a guarantee that an
already committed edit is undone. `job.wait(timeout=None, *,
poll_interval=0.05, progress_callback=None)` returns the mutation result or
raises on failure; a `TimeoutError` does not itself cancel the job. Progress
callbacks receive `ProgressEvent` objects. `job.progress()` and `job.events()`
return progress events already received by the client; `job.progress(callback)`
also calls the callback for those events. `job.result()` waits without a timeout.

### Errors and recovery

All client-specific errors derive from `oswald.OswaldError`, which has
`message`, `request_id`, and `details` attributes. Catch the specific error
when you can take a meaningful action:

```python
try:
    layer = session.layers.find("Elevation")
except oswald.ValidationError as error:
    print("Check the layer name:", error)
```

* `ValidationError`: invalid or missing input, or an absent/ambiguous name.
* `CapabilityError`: operation is unavailable or target is unsupported.
* `StaleHandleError`: a layer handle is no longer valid.
* `ConflictError`: a conflicting edit, lease, revision, or resource condition.
* `OperationError`: preparation or execution failed.
* `CancelledError`: the operation was cancelled.
* `ConnectionError`: connection, authorization, or protocol failure.

The client automatically obtains a writer lease for mutations and checks
document and mesh revisions. It does not silently rebase a failed edit.
After a conflict or stale handle, inspect the current project and reacquire
the layer; decide whether it is safe to retry. Do not blindly replay a
potentially committed operation after a connection loss or indeterminate
result. The server retains request status only for the run, subject to its
limits.

## Troubleshooting

* **`No module named oswald`**: install the client into the exact interpreter
  selected in the automation panel, not just another Python environment.
* **No endpoint or credential**: run through the managed macro panel, or obtain
  separately provisioned connection details as described above.
* **Unsupported or unwritable environment**: select a writable virtualenv or
  named Conda environment. No superuser access is required or requested.
* **Layer not found / non-active target**: check spelling and capitalization,
  then activate that layer in the Layers panel before editing.
* **Unexpected global edit**: check `session.selection.info().active` before
  filling; a cleared or inactive selection means global fill.
* **Installation failure**: inspect captured pip output. A missing `pip`,
  unavailable build requirement, permission problem, or network failure must
  be resolved in the selected environment before retrying.

For protocol details and resource limits, see the
[automation v1 contract](./oswald-gis-automation-v1-contract.md).
