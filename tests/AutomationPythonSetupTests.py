import os
import ast
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


HELPER = Path(__file__).resolve().parents[1] / "python" / "managed_setup.py"


class ManagedSetupTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.directory = Path(self.temporary.name)
        self.script = self.directory / "macro.py"
        self.script.touch()
        self.env = os.environ.copy()
        self.env.pop("PYTHONPATH", None)
        self.env["PYTHONDONTWRITEBYTECODE"] = "1"
        self.venv = self.directory / "environment"
        subprocess.run(
            [sys.executable, "-m", "venv", "--without-pip", str(self.venv)],
            env=self.env, check=True, capture_output=True,
        )
        self.python = self.venv / "bin" / "python"
        self.site = Path(subprocess.check_output(
            [str(self.python), "-c", "import sysconfig; print(sysconfig.get_path('purelib'))"],
            env=self.env, text=True,
        ).strip())

    def check(self):
        return subprocess.run(
            [str(self.python), str(HELPER), "check", str(self.script)],
            env=self.env, capture_output=True, text=True, check=False,
        )

    def client(self, code):
        (self.site / "oswald.py").write_text(code, encoding="utf-8")

    def test_missing_client(self):
        result = self.check()
        self.assertEqual(result.returncode, 10)
        self.assertIn("not installed", result.stderr)

    def test_compatible_client_in_environment(self):
        self.client("__version__ = '1.0.0'\ndef connect(): pass\n")
        self.assertEqual(self.check().returncode, 0)

    def test_client_shadowed_by_macro_directory(self):
        self.client("__version__ = '1.0.0'\ndef connect(): pass\n")
        (self.directory / "oswald.py").write_text("__version__ = '1.0.0'\ndef connect(): pass\n", encoding="utf-8")
        result = self.check()
        self.assertEqual(result.returncode, 13)
        self.assertIn("shadows", result.stderr)

    def test_incompatible_client(self):
        self.client("__version__ = '0.1.0'\ndef connect(): pass\n")
        result = self.check()
        self.assertEqual(result.returncode, 10)
        self.assertIn("incompatible", result.stderr)

    def test_broken_client_shows_exception(self):
        self.client("import missing_oswald_dependency\n")
        result = self.check()
        self.assertEqual(result.returncode, 10)
        self.assertIn("missing_oswald_dependency", result.stderr)

    def test_unsupported_python(self):
        code = (
            "import runpy, sys; sys.version_info = (3, 10, 0); "
            "sys.argv = [sys.argv[1], 'check', sys.argv[2]]; "
            "runpy.run_path(sys.argv[0], run_name='__main__')"
        )
        result = subprocess.run(
            [sys.executable, "-S", "-c", code, str(HELPER), str(self.script)],
            env=self.env, capture_output=True, text=True, check=False,
        )
        self.assertEqual(result.returncode, 12)
        self.assertIn("Python 3.11 through 3.14", result.stderr)

    def test_install_invokes_selected_python_pip_with_package_path(self):
        site = subprocess.check_output(
            [str(self.python), "-c", "import sysconfig; print(sysconfig.get_path('purelib'))"],
            env=self.env, text=True,
        ).strip()
        pip = Path(site) / "pip"
        pip.mkdir(parents=True)
        (pip / "__init__.py").touch()
        (pip / "__main__.py").write_text(
            "import sys; print(repr(sys.argv[1:]))\n", encoding="utf-8"
        )
        package = self.directory / "package with ' quote"
        package.mkdir()
        (package / "pyproject.toml").write_text("", encoding="utf-8")
        (package / "README.md").write_text("", encoding="utf-8")
        (package / "oswald").mkdir()
        result = subprocess.run(
            [str(self.python), str(HELPER), "install", str(package)],
            env=self.env, capture_output=True, text=True, check=False,
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        args = ast.literal_eval(result.stdout.strip())
        self.assertEqual(args[:-1], [
            "--isolated", "--disable-pip-version-check", "install", "--no-user",
            "--ignore-installed", "--prefix", str(self.venv), "--"
        ])
        self.assertFalse(Path(args[-1]).exists(), "Temporary client copy was not cleaned up")

    def test_read_only_site_is_rejected(self):
        if os.geteuid() == 0:
            self.skipTest("root can write through ordinary directory permissions")
        self.site.chmod(0o555)
        try:
            result = self.check()
            self.assertEqual(result.returncode, 12)
            self.assertIn("not writable", result.stderr)
        finally:
            self.site.chmod(0o755)

    def test_base_python_cannot_install(self):
        result = subprocess.run(
            [sys.executable, str(HELPER), "install", "example"],
            env=self.env, capture_output=True, text=True, check=False,
        )
        if sys.prefix == sys.base_prefix:
            self.assertEqual(result.returncode, 12)
            self.assertIn("system and base Python", result.stderr)

    def test_existing_environment_not_overwritten(self):
        result = subprocess.run(
            [sys.executable, str(HELPER), "create", str(self.venv)],
            env=self.env, capture_output=True, text=True, check=False,
        )
        self.assertEqual(result.returncode, 12)
        self.assertIn("already exists", result.stderr)

    def test_discovers_writable_environment_and_supported_interpreter(self):
        root = self.directory / "home"
        environment = root / ".virtualenvs" / "example"
        environment.parent.mkdir(parents=True)
        self.venv.rename(environment)
        self.env["HOME"] = str(root)
        self.env["XDG_DATA_HOME"] = str(root / "data")
        self.env.pop("VIRTUAL_ENV", None)
        self.env.pop("CONDA_PREFIX", None)
        self.env.pop("CONDA_ENVS_PATH", None)
        result = subprocess.run(
            [sys.executable, str(HELPER), "discover"],
            env=self.env, capture_output=True, text=True, check=False,
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("E\t" + str(environment / "bin/python"), result.stdout.splitlines())
        self.assertTrue(any(line.startswith("P\t") for line in result.stdout.splitlines()))


if __name__ == "__main__":
    unittest.main()
