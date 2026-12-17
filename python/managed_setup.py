"""Check or install the client for the managed macro interpreter."""

import os
from pathlib import Path
import shutil
import subprocess
import sys
import sysconfig
import tempfile
import traceback


def writable_environment():
    prefix = Path(sys.prefix).resolve()
    base_prefix = Path(sys.base_prefix).resolve()
    conda_history = prefix / "conda-meta" / "history"
    conda_roots = [Path(p).resolve() for p in os.environ.get("CONDA_ENVS_PATH", "").split(os.pathsep) if p]
    named_conda = conda_history.is_file() and (
        prefix.parent.name == "envs" or prefix.parent in conda_roots
    )
    if prefix == base_prefix and not named_conda:
        raise RuntimeError("Select a virtual environment or named Conda environment; system and base Python installations are not supported.")
    if not os.access(prefix, os.W_OK | os.X_OK):
        raise RuntimeError("The selected Python environment is not writable: " + str(prefix))
    for kind in ("purelib", "platlib", "scripts", "data"):
        destination = Path(sysconfig.get_path(kind)).resolve()
        if not destination.is_relative_to(prefix):
            raise RuntimeError("A Python installation directory is outside the selected environment: " + str(destination))
        existing = destination
        while not existing.exists() and existing != prefix:
            existing = existing.parent
        if not existing.is_dir() or not os.access(existing, os.W_OK | os.X_OK):
            raise RuntimeError("A Python installation directory is not writable: " + str(destination))
    return prefix


def supported_python():
    if not ((3, 11) <= sys.version_info[:2] < (3, 15)):
        raise RuntimeError("Oswald requires Python 3.11 through 3.14; selected: " + sys.version)


def discover():
    home = Path.home()
    data = Path(os.environ.get("XDG_DATA_HOME", home / ".local" / "share"))
    roots = [
        data / "oswald-gis" / "environments", home / ".virtualenvs", home / ".venvs",
        home / ".local" / "share" / "virtualenvs", home / ".conda" / "envs",
        home / "anaconda3" / "envs", home / "miniconda3" / "envs",
    ]
    roots.extend(Path(p) for p in os.environ.get("CONDA_ENVS_PATH", "").split(os.pathsep) if p)
    candidates = [Path.cwd() / ".venv", Path.cwd() / "venv"]
    for variable in ("VIRTUAL_ENV", "CONDA_PREFIX"):
        if os.environ.get(variable):
            candidates.append(Path(os.environ[variable]))
    conda_list = home / ".conda" / "environments.txt"
    if conda_list.is_file():
        candidates.extend(Path(line) for line in conda_list.read_text(encoding="utf-8").splitlines() if line)
    for root in roots:
        if root.is_dir():
            candidates.extend(child for child in root.iterdir() if child.is_dir())
    seen = set()
    usable_environments = []
    for candidate in candidates:
        interpreter = candidate / "bin" / "python"
        if not interpreter.is_file():
            continue
        path = str(interpreter.absolute())
        if path in seen or "\n" in path or "\t" in path:
            continue
        seen.add(path)
        try:
            result = subprocess.run([path, __file__, "inspect"], capture_output=True, text=True, timeout=5)
        except (OSError, subprocess.TimeoutExpired) as error:
            print("Could not inspect " + path + ": " + str(error), file=sys.stderr)
            continue
        if result.returncode == 0:
            print("E\t" + path)
            usable_environments.append(path)
    interpreters = [sys.executable, *usable_environments]
    interpreters.extend(str(home / directory / "bin" / "python")
                        for directory in ("anaconda3", "miniconda3"))
    pyenv_versions = home / ".pyenv" / "versions"
    if pyenv_versions.is_dir():
        interpreters.extend(str(child / "bin" / "python")
                            for child in pyenv_versions.iterdir() if child.is_dir())
    for name in ("python3", "python3.11", "python3.12", "python3.13", "python3.14"):
        found = shutil.which(name)
        if found:
            interpreters.append(found)
    seen.clear()
    for interpreter in interpreters:
        path = str(Path(interpreter).absolute())
        if path in seen or "\n" in path or "\t" in path or not Path(path).is_file():
            continue
        seen.add(path)
        try:
            result = subprocess.run(
                [path, "-c", "import sys; sys.exit(not ((3,11) <= sys.version_info[:2] < (3,15)))"],
                capture_output=True, timeout=5,
            )
        except (OSError, subprocess.TimeoutExpired):
            continue
        if result.returncode == 0:
            print("P\t" + path)
    return 0


def main():
    action = sys.argv[1]
    if action == "discover":
        return discover()
    if action == "create":
        try:
            supported_python()
            target = Path(sys.argv[2]).absolute()
            if target.exists() or target.is_symlink():
                raise RuntimeError("Environment destination already exists: " + str(target))
            if not target.parent.is_dir() or not os.access(target.parent, os.W_OK | os.X_OK):
                raise RuntimeError("Environment parent directory is not writable: " + str(target.parent))
            target.mkdir(mode=0o700)
        except (OSError, RuntimeError) as error:
            print(error, file=sys.stderr)
            return 12
        os.execv(sys.executable, [sys.executable, "-m", "venv", str(target)])
    if action in ("install", "package"):
        try:
            supported_python()
            prefix = writable_environment()
        except RuntimeError as error:
            print(error, file=sys.stderr)
            return 12
        os.environ["PIP_CONFIG_FILE"] = os.devnull
        args = [sys.executable, "-I", "-m", "pip", "--isolated", "--disable-pip-version-check",
                "install", "--no-user", "--ignore-installed", "--prefix", str(prefix)]
        if action == "install":
            with tempfile.TemporaryDirectory(prefix="oswald-client-") as directory:
                source = Path(sys.argv[2])
                staged = Path(directory) / "python"
                staged.mkdir()
                for filename in ("pyproject.toml", "README.md"):
                    shutil.copy2(source / filename, staged / filename)
                shutil.copytree(source / "oswald", staged / "oswald",
                                ignore=shutil.ignore_patterns("__pycache__", "*.pyc"))
                return subprocess.run([*args, "--", str(staged)], check=False).returncode
        os.execv(sys.executable, [*args, "--", sys.argv[2]])

    try:
        supported_python()
        prefix = writable_environment()
    except RuntimeError as error:
        print(error, file=sys.stderr)
        return 12

    if action == "inspect":
        return 0

    import tomllib

    with open(os.path.join(os.path.dirname(__file__), "pyproject.toml"), "rb") as package_file:
        expected_version = tomllib.load(package_file)["project"]["version"]

    sys.path[0] = os.path.dirname(os.path.abspath(sys.argv[2]))
    try:
        import oswald
    except ModuleNotFoundError as error:
        if error.name != "oswald":
            traceback.print_exc()
            return 10
        print("The Oswald Python client is not installed.", file=sys.stderr)
        return 10
    except Exception:
        traceback.print_exc()
        return 10
    origin = getattr(oswald, "__file__", None)
    if origin and not Path(origin).resolve().is_relative_to(prefix):
        if Path(origin).resolve().is_relative_to(Path(sys.argv[2]).absolute().parent):
            print("A local oswald module shadows the environment's client: " + origin, file=sys.stderr)
            return 13
        print("The Oswald client is outside the selected environment: " + origin, file=sys.stderr)
        return 10
    if getattr(oswald, "__version__", None) != expected_version or not callable(getattr(oswald, "connect", None)):
        print("The Oswald Python client is incompatible; version " + expected_version + " is required.", file=sys.stderr)
        return 10
    print("Oswald Python client " + expected_version + " is available.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
