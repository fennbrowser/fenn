"""The verification runner must not turn missing or failed checks into success."""
import contextlib
import importlib.util
import io
from pathlib import Path
import runpy
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

spec = importlib.util.spec_from_file_location("dev_checks", Path(__file__).resolve().parents[1] / "scripts/DevChecks.py")
dev = importlib.util.module_from_spec(spec)
spec.loader.exec_module(dev)

spec = importlib.util.spec_from_file_location("python_fast", Path(__file__).resolve().parents[1] / "scripts/Run-PythonFastTests.py")
python_fast = importlib.util.module_from_spec(spec)
spec.loader.exec_module(python_fast)


class DevChecksTests(unittest.TestCase):
    def test_focused_shell_core_runs_only_the_locked_cargo_suite(self):
        tools = {"cargo": "prepared-cargo", "cbindgen": None}
        for cargo_exit, expected in [(0, 0), (101, 1)]:
            with self.subTest(exit=cargo_exit), patch.object(dev, "resolve", return_value=tools), \
                    patch.object(dev.subprocess, "run", return_value=subprocess.CompletedProcess([], cargo_exit, "")) as run, \
                    contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(dev.run_checks("shell-core"), expected)
                run.assert_called_once()
                self.assertEqual(run.call_args.args[0], [
                    "prepared-cargo", "test", "--workspace", "--offline", "--locked", "--manifest-path", "native/ShellCore/Cargo.toml"])
                self.assertEqual(run.call_args.kwargs["env"]["CARGO_NET_OFFLINE"], "true")

    def test_bootstrap_stops_at_failed_phase_and_prints_tool_only_retry(self):
        root = Path(__file__).resolve().parents[1]
        bootstrap = runpy.run_path(str(root / "fenn.py"))["bootstrap_windows"]
        reference = Path("local Firefox")
        for source_exit, tool_exit in [(17, None), (0, 23), (0, 0)]:
            results = [subprocess.CompletedProcess([], source_exit)]
            if tool_exit is not None:
                results.append(subprocess.CompletedProcess([], tool_exit))
            with self.subTest(source=source_exit, tools=tool_exit), patch("subprocess.run", side_effect=results) as run:
                stderr = io.StringIO()
                with contextlib.redirect_stderr(stderr):
                    self.assertEqual(bootstrap(root, reference), source_exit or tool_exit)
                expected = [unittest.mock.call([sys.executable, str(root / "scripts/Bootstrap-Firefox.py"),
                                                "prepare", "--reference", str(reference.absolute())], cwd=root)]
                mach = [r".\scripts\Invoke-Mach.ps1", "--no-interactive", "bootstrap", "--application-choice", "browser"]
                if tool_exit is not None:
                    expected.append(unittest.mock.call(["powershell.exe", "-NoProfile", "-File", *mach], cwd=root))
                self.assertEqual(run.call_args_list, expected)
                self.assertEqual(" ".join(mach) in stderr.getvalue(), bool(tool_exit))

    def test_windows_browser_commands_delegate_from_checkout_root(self):
        root = Path(__file__).resolve().parents[1]
        cli = root / "fenn.py"
        for args, script, options in [
            (["build"], "Build-FennDev.ps1", []),
            (["build", "--jobs", "4"], "Build-FennDev.ps1", ["-Jobs", "4"]),
            (["build", "--frontend", "--jobs", "2"], "Build-FennDev.ps1", ["-Frontend", "-Jobs", "2"]),
            (["run"], "Start-FennPane.ps1", []),
            (["package"], "Package-Fenn.ps1", ["-Unsigned"]),
            (["package", "--update"], "Package-Fenn.ps1", ["-CurrentUpdate"]),
        ]:
            with self.subTest(args=args), patch.object(sys, "argv", [str(cli), *args]), \
                    patch.object(sys, "path", sys.path.copy()), patch.object(sys, "dont_write_bytecode"), \
                    patch.object(sys, "platform", "win32"), patch("subprocess.run") as run:
                run.return_value.returncode = 23
                self.assertEqual(runpy.run_path(str(cli))["main"](), 23)
                run.assert_called_once_with(
                    ["powershell.exe", "-NoProfile", "-File", str(root / "scripts" / script), *options], cwd=root)

    def test_unsupported_hosts_and_job_limits_fail_before_launch(self):
        cli = Path(__file__).resolve().parents[1] / "fenn.py"
        for host, args in [("darwin", ["run"]), ("linux", ["build"]), ("linux", ["bootstrap"]),
                           ("linux", ["package"]), ("darwin", ["package"]), ("win32", ["package", "--release"]),
                           ("win32", ["build", "--jobs", "0"])]:
            with self.subTest(host=host, args=args), patch.object(sys, "argv", [str(cli), *args]), \
                    patch.object(sys, "path", sys.path.copy()), patch.object(sys, "dont_write_bytecode"), \
                    patch.object(sys, "platform", host), patch("subprocess.run") as run, \
                    contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as error:
                runpy.run_path(str(cli))["main"]()
            self.assertEqual(error.exception.code, 2)
            run.assert_not_called()

    def test_contributor_commands_forward_options_and_exit_status(self):
        cli = Path(__file__).resolve().parents[1] / "fenn.py"
        cases = [
            (["doctor"], ("doctor",)),
            (["test", "shell-core"], ("shell-core",)),
            (["check", "fast", "--python-workers", "1", "--python-profile", "profile.json"],
             ("fast", 1, Path("profile.json"))),
        ]
        for argv, expected in cases:
            with self.subTest(argv=argv), patch.object(sys, "argv", [str(cli), *argv]), \
                    patch.object(sys, "path", sys.path.copy()), patch.object(sys, "dont_write_bytecode"), \
                    patch.dict(sys.modules, DevChecks=dev), patch.object(dev, "run_checks", return_value=7) as run:
                with self.assertRaises(SystemExit) as result:
                    runpy.run_path(str(cli), run_name="__main__")
                self.assertEqual(result.exception.code, 7)
                run.assert_called_once_with(*expected)

    def test_missing_and_failing_checks_do_not_stop_independent_checks(self):
        checks = dev.Checks(Path.cwd(), {})
        responses = [subprocess.CompletedProcess([], 2, "failure\n"),
                     subprocess.CompletedProcess([], 0, "success\n")]
        with contextlib.redirect_stdout(io.StringIO()), patch.object(dev.subprocess, "run", side_effect=responses) as run:
            checks.run("missing", [None], missing="install tool")
            checks.run("failed", ["tool"])
            checks.run("independent", ["tool"])
            self.assertEqual(checks.finish(), 1)
        self.assertEqual(run.call_count, 2)
        self.assertEqual(checks.results, [("missing", "BLOCKED"), ("failed", "FAIL"), ("independent", "PASS")])

    def test_successful_command_with_wrong_revision_fails(self):
        checks = dev.Checks(Path.cwd(), {})
        with contextlib.redirect_stdout(io.StringIO()), patch.object(dev.subprocess, "run", return_value=subprocess.CompletedProcess([], 0, "wrong\n")):
            checks.run("base", ["git"], expected="pinned")
            self.assertEqual(checks.finish(), 1)

    def test_source_requires_all_patch_targets_and_accepts_git_worktree_file(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            firefox = root / "upstream/firefox"
            firefox.mkdir(parents=True)
            (firefox / ".git").write_text("gitdir: elsewhere")
            (root / "patches").mkdir()
            (root / "patches/test.patch").write_text("+++ b/adapter.js\n")
            self.assertIn("adapter.js", dev.source_problem(root))
            (firefox / "adapter.js").write_text("// adapter")
            self.assertIsNone(dev.source_problem(root))

    def test_environment_does_not_create_missing_shared_cache(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            shared = root / "missing shared cache"
            with patch.dict(dev.os.environ, {"FENN_SHARED_CACHE": str(shared)}):
                env, resolved = dev.environment(root)
            self.assertEqual(resolved, shared)
            self.assertEqual(env["CARGO_HOME"], str(shared / "cargo"))
            self.assertFalse(shared.exists())


class PythonFastTests(unittest.TestCase):
    def test_selective_discovery_does_not_import_other_test_modules(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            tests = root / "tests"
            tests.mkdir()
            (tests / "test_selected_fixture.py").write_text(
                "import unittest\nclass Selected(unittest.TestCase):\n    def test_example(self): pass\n")
            (tests / "test_unselected_fixture.py").write_text("raise AssertionError('unexpected import')\n")
            result = subprocess.run(
                [sys.executable, "-B", python_fast.__file__, "test_selected_fixture"],
                cwd=root, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("1 discovered, 1 reported", result.stdout)
            result = subprocess.run(
                [sys.executable, "-B", python_fast.__file__, "test_missing_fixture"],
                cwd=root, capture_output=True, text=True)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("Missing Python test modules", result.stderr)

    def test_coverage_rejects_missing_duplicate_and_failed_reports(self):
        expected = {"module": ["one", "two"]}
        outcomes = [["one", [["passed"]]], ["two", [["skipped", "fixture"]]]]
        self.assertTrue(python_fast.verify(expected, {"module": {"passed": True, "outcomes": outcomes}}))
        for reported, passed in ((outcomes[:1], True), (outcomes + outcomes[:1], True),
                                 (outcomes, False)):
            with self.subTest(reported=reported, passed=passed), contextlib.redirect_stdout(io.StringIO()):
                self.assertFalse(python_fast.verify(expected, {"module": {"passed": passed, "outcomes": reported}}))

    def test_worker_exit_without_results_fails(self):
        with tempfile.TemporaryDirectory() as directory, contextlib.redirect_stdout(io.StringIO()):
            worker = Path(directory) / "exit.py"
            worker.write_text("import os\nos._exit(42)\n", encoding="utf-8", newline="\n")
            reports = {}
            with patch.object(python_fast, "__file__", str(worker)):
                self.assertFalse(python_fast.run_workers(directory, [("module",)], 1, reports))
            self.assertEqual(reports, {})

    def test_worker_deadline_terminates_the_process(self):
        with tempfile.TemporaryDirectory() as directory, contextlib.redirect_stdout(io.StringIO()) as output:
            worker = Path(directory) / "sleep.py"
            worker.write_text("import time\ntime.sleep(30)\n", encoding="utf-8", newline="\n")
            with patch.object(python_fast, "__file__", str(worker)), patch.object(python_fast, "WORKER_TIMEOUT", 0):
                self.assertFalse(python_fast.run_workers(directory, [("module",)], 1, {}))
            self.assertIn("Worker timed out", output.getvalue())

    def test_interrupt_terminates_active_worker(self):
        with tempfile.TemporaryDirectory() as directory:
            worker = Path(directory) / "sleep.py"
            worker.write_text("import time\ntime.sleep(30)\n", encoding="utf-8", newline="\n")
            with patch.object(python_fast, "__file__", str(worker)), \
                    patch.object(python_fast.time, "sleep", side_effect=KeyboardInterrupt), \
                    patch.object(python_fast, "terminate", wraps=python_fast.terminate) as terminate:
                with self.assertRaises(KeyboardInterrupt):
                    python_fast.run_workers(directory, [("module",)], 1, {})
                terminate.assert_called_once()
                self.assertIsNotNone(terminate.call_args.args[0].returncode)

    def test_class_setup_skip_accounts_for_every_case(self):
        class Skipped(unittest.TestCase):
            @classmethod
            def setUpClass(cls):
                raise unittest.SkipTest("fixture")

            def test_first(self):
                self.fail()

            def test_second(self):
                self.fail()

        suite = unittest.defaultTestLoader.loadTestsFromTestCase(Skipped)
        tests = list(suite)
        result = unittest.TextTestRunner(stream=io.StringIO(), resultclass=python_fast.Outcomes).run(suite)
        self.assertTrue(result.wasSuccessful())
        self.assertEqual(result.outcomes(__name__, tests),
                         [[test.id(), [["skipped", "fixture"]]] for test in tests])


if __name__ == "__main__":
    unittest.main()
