# Oswald Python client

Pure-Python automation client for Oswald GIS protocol 1.0.

For a complete walkthrough and API reference, see the
[Python scripting guide](../docs/python-scripting-guide.md).

## Setup

The client requires Python 3.11 through 3.14. From the repository root, install
it into the same Python environment that will run your automation scripts:

```sh
/path/to/python -m pip install -e ./python
/path/to/python -c "import oswald; print(oswald.__file__)"
```

Replace `/path/to/python` with an interpreter in a writable virtual environment.
Running
`python/examples/first_workflow.py` directly does not automatically add the
adjacent `python/oswald` package to Python's import path.

In **Settings → Python**, find writable environments in common virtualenv and
Conda locations, or enter an environment interpreter path directly. You can
create a virtual environment using a discovered Python interpreter and a new
path whose parent directory is writable. Save the selected interpreter in
Settings to use it in later sessions. The app does not install packages into
system Python or a Conda base environment.
Use the `...` buttons to browse for the interpreter, macro script, or new
environment location. In the folder picker, enter a new folder name if the
environment directory does not exist yet; the picker does not create it.

Use **Edit** beside the macro script to open the Python editor. Its File menu
opens and saves scripts, and its Edit menu provides clipboard operations. Run
saves the current edits before starting the managed macro. Closing the editor
also saves changes; an untitled script prompts for a path. If a script has
changed on disk, use Save As to avoid overwriting the external changes. Save As
asks for confirmation before replacing another existing file.

The editor uses [ImGuiColorTextEdit](https://github.com/BalazsJako/ImGuiColorTextEdit),
copyright 2017 BalazsJako, distributed under the MIT license; the dependency's
license is included in the build resources under `licenses/ImGuiColorTextEdit.txt`.

The **Python environment...** button in the managed macro dialog opens the
Python settings tab. That tab also configures the editor's colour scheme,
typeface, and font size. The managed macro dialog checks the selected
interpreter before each run. If the client is missing or incompatible, it
offers to install the bundled client or copy an equivalent command to the
clipboard. You can also install other packages using the package requirement
field in Settings. Installations only start when requested, without elevation.
They may fail if pip or required build tools are unavailable; inspect the
captured output and retry after resolving the reported problem. The app ignores
pip configuration and user site settings when installing to prevent redirects
outside the environment. Package installation can download and run third-party
build code, so use only packages you trust.

## Connecting

The managed runner provides connection information to its child process.
When running a script independently, `oswald.connect()` needs a running Oswald
automation endpoint and credential, supplied either through `OSWALD_ENDPOINT`
and `OSWALD_CREDENTIAL` or as explicit arguments:

```python
import oswald

with oswald.connect(endpoint="/tmp/endpoint", credential="64-character-hex-credential") as session:
    project = session.project.info()
```

The [source-tree example](./examples/first_workflow.py) expects a layer named
`Terrain`; the [bundled example](../assets/automation/first_workflow.py)
expects `Elevation`.
