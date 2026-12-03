"""Exercise source reconstruction using tiny real Git repositories, without network."""
import contextlib
import importlib.util
import io
import json
from pathlib import Path
import tempfile
import unittest
import unittest.mock

spec = importlib.util.spec_from_file_location("bootstrap", Path(__file__).resolve().parents[1] / "scripts/Bootstrap-Firefox.py")
bootstrap = importlib.util.module_from_spec(spec)
spec.loader.exec_module(bootstrap)


class BootstrapFixture:
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix="bootstrap test ")
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.source = self.root / "source"
        self.source.mkdir()
        bootstrap.git(self.source, "init")
        bootstrap.git(self.source, "config", "core.autocrlf", "false")
        (self.source / "sample.txt").write_bytes(b"base\n")
        bootstrap.git(self.source, "add", ".")
        self.commit(self.source)
        self.base = bootstrap.git(self.source, "rev-parse", "HEAD")
        self.project = self.root / "project"
        (self.project / "configs").mkdir(parents=True)
        (self.project / "patches").mkdir()
        (self.project / "configs/toolchain-baseline.json").write_text(json.dumps({"firefox": {
            "commit": self.base, "repository": self.source.as_uri()}}))
        (self.project / "patches" / bootstrap.PATCHES[0]).write_bytes(
            b"diff --git a/sample.txt b/sample.txt\n--- a/sample.txt\n+++ b/sample.txt\n@@ -1 +1 @@\n-base\n+second\n")
        (self.project / "patches" / bootstrap.PATCHES[1]).write_bytes(
            b"diff --git a/browser.txt b/browser.txt\nnew file mode 100644\n"
            b"--- /dev/null\n+++ b/browser.txt\n@@ -0,0 +1 @@\n+browser\n")
        self.output = contextlib.redirect_stdout(io.StringIO())
        self.output.__enter__()
        self.addCleanup(self.output.__exit__, None, None, None)

    def commit(self, repo):
        bootstrap.git(repo, "-c", "user.name=Bootstrap Test", "-c", "user.email=test@example.invalid",
                      "-c", "commit.gpgsign=false", "commit", "-m", "fixture")


class BootstrapTests(BootstrapFixture, unittest.TestCase):
    def test_sparse_checkout_includes_shell_core_vendored_crates(self):
        manifest = self.project / "native/ShellCore/Cargo.toml"
        manifest.parent.mkdir(parents=True)
        manifest.write_text(
            "[dependencies]\n"
            'serde_json = { path = "../../upstream/firefox/third_party/rust/serde_json" }\n'
            "[patch.crates-io]\n"
            'itoa = { path = "../../upstream/firefox/third_party/rust/itoa" }\n'
            'local = { path = "../elsewhere" }\n',
            encoding="utf-8",
        )
        directories = bootstrap.sparse_directories([], self.project)
        self.assertIn("third_party/rust/serde_json", directories)
        self.assertIn("third_party/rust/itoa", directories)
        self.assertNotIn("../elsewhere", directories)
        self.assertEqual(bootstrap.vendored_crates(self.root / "missing"), set())

    def test_reference_clone_uses_objects_not_modified_worktree(self):
        (self.source / "sample.txt").write_bytes(b"uncommitted developer edit\n")
        status = bootstrap.git(self.source, "status", "--porcelain")
        report = bootstrap.prepare(self.project, self.source)
        target = self.project / "upstream/firefox"
        self.assertEqual((target / "sample.txt").read_bytes(), b"second\n")
        self.assertEqual(bootstrap.git(target, "rev-parse", "HEAD"), self.base)
        self.assertEqual(bootstrap.git(self.source, "status", "--porcelain"), status)
        self.assertFalse((target / ".git/objects/info/alternates").exists())
        self.assertEqual(report["status"], "passed")
        self.assertEqual(tuple(report["patch_sha256"]), bootstrap.PATCHES)
        self.assertEqual((target / "browser.txt").read_bytes(), b"browser\n")

    def test_borrowed_reference_objects_become_independent(self):
        borrowed = self.root / "borrowed"
        bootstrap.git(self.root, "clone", "--shared", self.source, borrowed)
        self.assertTrue((borrowed / ".git/objects/info/alternates").exists())
        bootstrap.prepare(self.project, borrowed)
        target = self.project / "upstream/firefox"
        self.assertFalse((target / ".git/objects/info/alternates").exists())
        self.assertEqual(bootstrap.git(target, "show", f"{self.base}:sample.txt"), "base")

    def test_configured_remote_transport(self):
        bootstrap.prepare(self.project)
        self.assertEqual((self.project / "upstream/firefox/sample.txt").read_bytes(), b"second\n")

    def test_git_env_drops_inherited_redirects_and_lazy_fetch_block(self):
        with unittest.mock.patch.dict(bootstrap.os.environ, {"GIT_DIR": "elsewhere", "GIT_NO_LAZY_FETCH": "1"}):
            env = bootstrap.git_env()
        self.assertNotIn("GIT_DIR", env)
        self.assertNotIn("GIT_NO_LAZY_FETCH", env)
        self.assertEqual(env["GIT_TERMINAL_PROMPT"], "0")

    def test_sparse_checkout_holds_checked_areas_and_patch_targets(self):
        for name in ("browser/kept.txt", "nested/target/patched.txt", "outside/skipped.txt"):
            (self.source / name).parent.mkdir(parents=True, exist_ok=True)
            (self.source / name).write_bytes(b"base\n")
        bootstrap.git(self.source, "add", ".")
        self.commit(self.source)
        bootstrap.git(self.source, "config", "uploadpack.allowFilter", "true")
        config = self.project / "configs/toolchain-baseline.json"
        data = json.loads(config.read_text())
        data["firefox"]["commit"] = bootstrap.git(self.source, "rev-parse", "HEAD")
        config.write_text(json.dumps(data))
        (self.project / "patches" / bootstrap.PATCHES[0]).write_bytes(
            b"diff --git a/nested/target/patched.txt b/nested/target/patched.txt\n"
            b"--- a/nested/target/patched.txt\n+++ b/nested/target/patched.txt\n@@ -1 +1 @@\n-base\n+second\n")
        full = self.root / "full"
        (full / "configs").mkdir(parents=True)
        (full / "configs/toolchain-baseline.json").write_bytes(config.read_bytes())
        (full / "patches").mkdir()
        for name in bootstrap.PATCHES:
            (full / "patches" / name).write_bytes((self.project / "patches" / name).read_bytes())
        report = bootstrap.prepare(self.project, sparse=True)
        target = self.project / "upstream/firefox"
        self.assertEqual((target / "nested/target/patched.txt").read_bytes(), b"second\n")
        self.assertEqual((target / "browser/kept.txt").read_bytes(), b"base\n")
        self.assertTrue((target / "sample.txt").exists())
        self.assertFalse((target / "outside").exists())
        self.assertIn("nested/target", report["sparse_directories"])
        # The patched tree still covers the whole pinned revision.
        self.assertEqual(report["patched_tree"], bootstrap.prepare(full)["patched_tree"])

    def test_existing_checkout_is_never_overwritten(self):
        target = self.project / "upstream/firefox"
        target.mkdir(parents=True)
        marker = target / "keep.txt"
        marker.write_bytes(b"precious")
        with self.assertRaisesRegex(RuntimeError, "Refusing existing"):
            bootstrap.prepare(self.project, self.source)
        self.assertEqual(marker.read_bytes(), b"precious")
        self.assertEqual(list(target.iterdir()), [marker])

    def test_patch_failure_retains_checkout_and_refuses_retry(self):
        (self.project / "patches" / bootstrap.PATCHES[0]).write_text("broken patch")
        with self.assertRaisesRegex(RuntimeError, "Partial checkout retained"):
            bootstrap.prepare(self.project, self.source)
        self.assertEqual((self.project / "upstream/firefox/sample.txt").read_bytes(), b"base\n")
        with self.assertRaisesRegex(RuntimeError, "Refusing existing"):
            bootstrap.prepare(self.project, self.source)

    def test_missing_reference_pin_does_not_create_target(self):
        config = self.project / "configs/toolchain-baseline.json"
        data = json.loads(config.read_text())
        data["firefox"]["commit"] = "0" * 40
        config.write_text(json.dumps(data))
        with self.assertRaises(RuntimeError):
            bootstrap.prepare(self.project, self.source)
        self.assertFalse((self.project / "upstream/firefox").exists())

    def test_verification_uses_committed_patches_and_isolated_outputs(self):
        (self.project / "fenn.py").write_text(
            "import json, os, sys\nfrom pathlib import Path\n"
            "assert sys.argv[1:] == ['check', 'fast']\n"
            "Path('artifacts/test-env.json').write_text(json.dumps({k: os.environ[k] "
            "for k in ('CARGO_TARGET_DIR', 'TEMP')}))\n")
        bootstrap.git(self.project, "init")
        bootstrap.git(self.project, "add", ".")
        self.commit(self.project)
        # Verification must ignore a dirty patch in the invoking checkout.
        (self.project / "patches" / bootstrap.PATCHES[0]).write_text("uncommitted invalid patch")
        destination = self.root / "verification"
        report = bootstrap.verify(self.project, destination, self.source)
        self.assertEqual(report["status"], "passed")
        env = json.loads((destination / "artifacts/test-env.json").read_text())
        for path in env.values():
            self.assertTrue(Path(path).is_relative_to(destination))
        self.assertEqual((destination / "upstream/firefox/sample.txt").read_bytes(), b"second\n")
        with self.assertRaisesRegex(RuntimeError, "Refusing existing"):
            bootstrap.verify(self.project, destination, self.source)


    def test_failed_fast_checks_leave_failure_report_and_source(self):
        custom = Path("scripts/selected-checks.py")
        (self.project / custom.parent).mkdir()
        (self.project / custom).write_text("import sys\nassert sys.argv[1:] == ['fast']\nraise SystemExit(7)\n")
        bootstrap.git(self.project, "init")
        bootstrap.git(self.project, "add", ".")
        self.commit(self.project)
        destination = self.root / "failed verification"
        with self.assertRaisesRegex(RuntimeError, "fast checks failed"):
            bootstrap.verify(self.project, destination, self.source, fast_check_script=custom)
        report = json.loads((destination / "artifacts/reconstruction.json").read_text())
        self.assertEqual(report["status"], "failed")
        self.assertEqual(report["fast_exit_code"], 7)
        self.assertEqual((destination / "upstream/firefox/sample.txt").read_bytes(), b"second\n")


if __name__ == "__main__":
    unittest.main()
