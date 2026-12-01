"""Development packaging failure paths; no browser build or Windows install needed."""
import argparse
import dataclasses
import hashlib
import importlib.util
import json
import os
from contextlib import ExitStack
from pathlib import Path
import subprocess
import sys
import tempfile
import types
import unittest
from unittest.mock import patch
from urllib.parse import unquote
from uuid import uuid4
import xml.etree.ElementTree as ET
import zipfile

ROOT = Path(__file__).resolve().parents[1]


def load(name):
    spec = importlib.util.spec_from_file_location(name, ROOT / "scripts" / f"{name}.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


package = load("Package-FennDev")
staging = load("Stage-WinUIPane")
prune = load("Prune-FennDevPackages")


def fake_repackager(staging_dir, pack=True):
    """Mimics upstream's makeappx probe and pack calls, plus an unrelated subprocess."""
    module = types.ModuleType("fake_msix")
    module.subprocess = subprocess

    def repackage_msix(makeappx, output, **_):
        staging_dir.mkdir(parents=True, exist_ok=True)
        (staging_dir / "AppxManifest.xml").write_text("<Package/>")
        module.calls.append(module.subprocess.run([sys.executable, "-c", "print(1)"],
                                                  capture_output=True, text=True).stdout.strip())
        stdout = module.subprocess.run([makeappx], check=False, capture_output=True, text=True).stdout
        if pack and "MakeAppx Tool" in stdout:
            module.subprocess.check_output([makeappx, "pack", "/d", str(staging_dir), "/p", output,
                                            "/overwrite"], universal_newlines=True)
        return output

    module.calls = []
    module.repackage_msix = repackage_msix
    return module
RUNTIME = ["Microsoft.UI.Xaml.dll", "resources.pri"]


class DevPackageTests(unittest.TestCase):
    def test_update_requires_matching_registered_feed(self):
        with tempfile.TemporaryDirectory() as temp, patch.object(package, "FEED_DIR", Path(temp)):
            feed = Path(temp) / "Fenn.Dev.appinstaller"
            feed.write_bytes(package.appinstaller_xml(feed.as_uri(), "file:///package.msix", package.DEV, "161.0.4.0"))
            for location in ("", str(feed.with_name("other.appinstaller")), str(feed)):
                with self.subTest(location=location), patch("subprocess.run") as run:
                    run.return_value.stdout = location
                    if location == str(feed):
                        self.assertEqual(package.registered_feed_version(), "161.0.4.0")
                    else:
                        with self.assertRaisesRegex(ValueError, "registered"):
                            package.registered_feed_version()

    def test_update_requires_a_known_clean_matching_build(self):
        source = {"fennDirty": False, "fennRevision": "abcd", "firefoxTree": "tree"}
        for changes in ({}, {"fennDirty": True}, {"fennRevision": "unknown"}, {"firefoxTree": "other"}):
            with self.subTest(changes=changes):
                current = {**source, **changes}
                recorded = current if "firefoxTree" not in changes else source
                provenance = types.SimpleNamespace(BUILD="stamp", source=lambda _: current,
                                                   read=lambda _: {"source": recorded})
                if changes:
                    with self.assertRaisesRegex(ValueError, "matching full"):
                        package.current_update_source(provenance)
                else:
                    self.assertEqual(package.current_update_source(provenance), source)

    def test_certificate_query_uses_windows_module_paths_and_reports_the_provider_error(self):
        reason = "Get-ChildItem : Cannot find drive. A drive with the name 'Cert' does not exist."
        failure = subprocess.CalledProcessError(1, ["powershell.exe"], stderr=reason + "\nAt line:1 char:1")
        with patch.dict(os.environ, PSModulePath="PowerShell7Modules"), patch("subprocess.run", side_effect=failure) as run:
            with self.assertRaisesRegex(RuntimeError, "Could not read Windows certificate stores") as caught:
                package.signing_certificate(package.DEV.publisher)
            self.assertIn(reason, str(caught.exception))
            self.assertFalse(any(k.upper() == "PSMODULEPATH" for k in run.call_args.kwargs["env"]))
            self.assertEqual(os.environ["PSModulePath"], "PowerShell7Modules")

    def test_preflight_cli_reports_the_failed_prerequisite(self):
        with patch.object(sys, "argv", ["packager", "--check-update"]), patch.object(
                package, "main", side_effect=FileNotFoundError("Missing build prerequisite: makepri.exe")):
            with self.assertRaises(SystemExit) as exit_info:
                package.cli()
            self.assertEqual(exit_info.exception.code,
                             "Development update preflight failed: Missing build prerequisite: makepri.exe")

    def test_update_preflight_stops_before_packaging(self):
        with tempfile.TemporaryDirectory() as temp, ExitStack() as stack:
            root = Path(temp)
            browser = root / "dist/bin"
            browser.mkdir(parents=True)
            server = browser / "msixcomserver.dll"
            server.touch()
            (browser / "fenn.exe").touch()
            (browser / "application.ini").write_text("[App]\nVersion=161.0\n")
            for name in ("makeappx", "mt", "makepri", "signtool"):
                (root / f"{name}.exe").touch()

            def mock(name, **kwargs):
                return stack.enter_context(patch.object(package, name, **kwargs))

            stack.enter_context(patch.object(sys, "argv", ["packager", "--check-update", "--sdk-bin", temp]))
            stack.enter_context(patch.object(package, "DEV_OBJDIR", root))
            stamp = {"native": {server.name: package.sha256(server)}}
            origin = unittest.mock.Mock(BUILD="stamp")
            origin.read.return_value = stamp
            staging = types.SimpleNamespace(production_sources=lambda: [])
            mock("load_script", side_effect={"BuildProvenance": origin, "Stage-WinUIPane": staging,
                                             "Stage-FennAdblock": load("Stage-FennAdblock")}.__getitem__)
            stack.enter_context(patch.dict(os.environ, FENN_ADBLOCK_ASSETS="", FENN_ADBLOCK_TRUSTED_ROOT=""))
            mock("current_update_source")
            cert = mock("signing_certificate", return_value={"Trusted": True})
            mock("installed_framework")
            mock("framework_record")
            mock("installed_version", return_value="161.0.3.0")
            feed = mock("registered_feed_version", return_value="161.0.4.0")
            mock("built_versions", return_value=[])
            mkdir = stack.enter_context(patch.object(Path, "mkdir", side_effect=AssertionError("started packaging")))
            publish = mock("publish_feed")
            package.main()
            origin.refresh_token.return_value = ""
            with self.assertRaisesRegex(ValueError, "Build outputs changed"):
                package.main()
            origin.refresh_token.return_value = "valid"
            server.write_bytes(b"changed")
            with self.assertRaisesRegex(ValueError, "Build outputs changed"):
                package.main()
            feed.return_value = "162.0.1.0"
            with self.assertRaisesRegex(ValueError, "must be newer"):
                package.main()
            cert.return_value = {"Trusted": False}
            with self.assertRaisesRegex(ValueError, "trusted"):
                package.main()
            mkdir.assert_not_called()
            publish.assert_not_called()

    def test_current_update_signs_then_publishes_the_validated_package(self):
        for feed_moves in (False, True):
            with self.subTest(feed_moves=feed_moves), tempfile.TemporaryDirectory() as temp, ExitStack() as stack:
                root = Path(temp)
                clean = root / "dist" / package.APP_NAME
                clean.mkdir(parents=True)
                (clean / "omni.ja").touch()
                (clean / "application.ini").write_text("[App]\nVersion=161.0\n")
                server = root / "dist/bin/msixcomserver.dll"
                server.parent.mkdir()
                server.touch()
                (clean / f"{package.APP_NAME}.exe").touch()
                for name in ("makeappx", "mt", "makepri", "signtool"):
                    (root / f"{name}.exe").touch()
                feed_dir = root / "feed"
                lane = dataclasses.replace(package.DEV, runs_dir=root / "runs")
                events = []

                def mock(name, **kwargs):
                    return stack.enter_context(patch.object(package, name, **kwargs))

                def pack(args, **_):
                    built = Path(args[args.index("/p") + 1])
                    events.append(("pack", built, None))
                    built.write_bytes(b"msix")

                def layout(staged, target):
                    target.mkdir()
                    (target / "AppxManifest.xml").write_text("<Package/>")

                source = {"fennDirty": False, "fennRevision": "abcd", "firefoxTree": "tree"}
                origin = unittest.mock.Mock(BUILD="stamp")
                origin.origin.return_value = source
                origin.git.return_value = "abcd"
                modules = {"BuildProvenance": origin, "Stage-FennAdblock": load("Stage-FennAdblock"),
                           "Stage-WinUIPane": types.SimpleNamespace(production_sources=lambda: [])}
                msix = types.ModuleType("mozbuild.repackaging.msix")
                stack.enter_context(patch.dict(sys.modules, {
                    "mozbuild": types.ModuleType("mozbuild"),
                    "mozbuild.repackaging": types.SimpleNamespace(msix=msix),
                    "mozbuild.repackaging.msix": msix}))
                stack.enter_context(patch.object(sys, "argv", [
                    "packager", "--current-update", "--publish", "--sdk-bin", temp]))
                stack.enter_context(patch.dict(os.environ, FENN_ADBLOCK_ASSETS="", FENN_ADBLOCK_TRUSTED_ROOT=""))
                stack.enter_context(patch.object(package.subprocess, "run", side_effect=pack))
                mock("DEV", new=lane)
                mock("DEV_OBJDIR", new=root)
                mock("load_script", side_effect=modules.__getitem__)
                mock("current_update_source", return_value=source)
                mock("signing_certificate", return_value={"Trusted": True, "Thumbprint": "AB"})
                mock("runtime_min_version", return_value="2.0.0.0")
                mock("installed_framework", return_value={"PackageFullName": "framework"})
                mock("framework_record", return_value={"files": []})
                mock("installed_version", return_value="161.0.3.0")
                mock("registered_feed_version",
                     side_effect=["161.0.4.0", "161.0.5.0" if feed_moves else "161.0.4.0"])
                mock("built_versions", return_value=[])
                adblock = mock("stage_adblock")
                for name in ("check_exe_manifest", "stage_upstream_layout", "customize_manifest",
                             "reindex_package_pri"):
                    mock(name)
                mock("take_layout", side_effect=layout)
                def sign_package(signtool, built, thumbprint):
                    # Mark the bytes, so later steps must see this very file after signing.
                    events.append(("sign", built, built.read_bytes()))
                    built.write_bytes(built.read_bytes() + b"+signed")

                def validate_package(built, *_):
                    events.append(("validate", built, built.read_bytes()))
                    return {}

                def publish_feed(built, *args):
                    events.append(("publish", built, built.read_bytes()))
                    return real_publish(built, *args, feed_dir=feed_dir)

                real_publish = package.publish_feed
                sign = mock("sign_package", side_effect=sign_package)
                mock("validate_package", side_effect=validate_package)
                publish = mock("publish_feed", side_effect=publish_feed)

                if feed_moves:
                    with self.assertRaisesRegex(ValueError, "feed changed during packaging"):
                        package.main()
                    publish.assert_not_called()
                    self.assertFalse((lane.runs_dir / "latest.json").exists())
                    continue
                package.main()

                built = sign.call_args.args[1]
                self.assertEqual(built.name, "Fenn.Dev_161.0.5.0_x64.msix")
                self.assertEqual(sign.call_args.args[2], "AB")
                self.assertEqual(events, [("pack", built, None), ("sign", built, b"msix"),
                                          ("validate", built, b"msix+signed"), ("publish", built, b"msix+signed")])
                self.assertTrue(adblock.call_args.kwargs["current_update"])
                feed = ET.parse(feed_dir / "Fenn.Dev.appinstaller").getroot()
                main_package = feed.find(f"{{{package.APPINSTALLER_NS}}}MainPackage")
                self.assertEqual(main_package.get("Version"), "161.0.5.0")
                self.assertEqual(Path(unquote(main_package.get("Uri").removeprefix("file:///"))).name, built.name)
                self.assertEqual((feed_dir / built.name).read_bytes(), b"msix+signed")
                latest = json.loads((lane.runs_dir / "latest.json").read_text(encoding="utf-8"))
                self.assertEqual((latest["version"], Path(latest["feed"]).name), ("161.0.5.0", "Fenn.Dev.appinstaller"))

    def test_signed_update_rejects_inherited_adblock_overrides(self):
        for assets, root in (("test-assets", ""), ("", "test-root"), ("test-assets", "test-root")):
            with self.subTest(assets=assets, root=root), patch.dict(
                    os.environ, FENN_ADBLOCK_ASSETS=assets, FENN_ADBLOCK_TRUSTED_ROOT=root), ExitStack() as stack:
                certificate = stack.enter_context(patch.object(package, "signing_certificate"))
                sign = stack.enter_context(patch.object(package, "sign_package"))
                publish = stack.enter_context(patch.object(package, "publish_feed"))
                for flags in (["--check-update"], ["--current-update", "--publish"]):
                    with patch.object(sys, "argv", ["packager", *flags]), self.assertRaisesRegex(ValueError, "production adblock"):
                        package.main()
                # Exercise the final payload staging boundary independently of preflight.
                with self.assertRaisesRegex(ValueError, "production adblock"):
                    package.stage_adblock(Path("payload"), package.DEV_OBJDIR, current_update=True)
                certificate.assert_not_called()
                sign.assert_not_called()
                publish.assert_not_called()

    def test_version_bounds_and_upgrade_format(self):
        self.assertEqual(package.version_string("0.1.0.0"), "0.1.0.0")
        for value in ("0.0.0.0", "1.2.3", "1.2.3.4", "01.2.3.0", "1.65536.0.0", "../1.0.0.0"):
            with self.subTest(value=value), self.assertRaises(argparse.ArgumentTypeError):
                package.version_string(value)

    def test_firefox_series_carries_the_point_release_and_drops_the_channel(self):
        for version in ("159.0a1", "159.0b3", "159.0rc2", "159.0", "159.0esr"):
            with self.subTest(version=version):
                self.assertEqual(package.firefox_series(version), (159, 0))
        for version, series in (("160.0.1", (160, 1)), ("160.0.2esr", (160, 2)), ("160.0.12", (160, 12))):
            with self.subTest(version=version):
                self.assertEqual(package.firefox_series(version), series)
        with self.assertRaisesRegex(ValueError, "nonzero minor"):
            package.firefox_series("115.1.0")
        for version in ("159", "159.0a", "159.0-dev", "65536.0", "160.0.65536"):
            with self.subTest(version=version), self.assertRaises(ValueError):
                package.firefox_series(version)

    def test_only_release_channel_versions_count_as_releases(self):
        for version in ("159.0", "159.0.1", "160.1"):
            self.assertTrue(package.is_release_version(version), version)
        for version in ("159.0a1", "159.0b3", "159.0rc1", "159.0esr", "159", "159.0.1.0"):
            self.assertFalse(package.is_release_version(version), version)

    def test_firefox_version_reads_packaged_application_ini(self):
        with tempfile.TemporaryDirectory() as temp:
            (Path(temp) / "application.ini").write_text("[App]\nName=Firefox\nVersion=159.0a1\n")
            self.assertEqual(package.firefox_version(Path(temp)), "159.0a1")

    def test_store_rejects_beta_with_release_shaped_application_version(self):
        with tempfile.TemporaryDirectory() as temp:
            objdir = Path(temp)
            config = objdir / "config.status.json"
            for display in ("159.0b5", "159.0rc1", "159.0esr", "159.0a1"):
                config.write_text(json.dumps({"substs": {
                    "MOZ_APP_VERSION": "159.0", "MOZ_APP_VERSION_DISPLAY": display}}))
                with self.subTest(display=display), self.assertRaisesRegex(RuntimeError, "release tag"):
                    package.check_store_version(objdir, "159.0")
            config.write_text(json.dumps({"substs": {
                "MOZ_APP_VERSION": "159.0", "MOZ_APP_VERSION_DISPLAY": "159.0"}}))
            package.check_store_version(objdir, "159.0")
            with self.assertRaisesRegex(RuntimeError, "release tag"):
                package.check_store_version(objdir, "158.0")
            config.unlink()
            with self.assertRaises(FileNotFoundError):
                package.check_store_version(objdir, "159.0")

    def test_next_version_counts_within_the_firefox_series(self):
        self.assertEqual(package.next_version((159, 0), "0.2.0.0", "0.2.2.0"), "159.0.1.0")
        self.assertEqual(package.next_version((159, 0), "159.0.2.0", "159.0.10.0", "158.0.40.0"),
                         "159.0.11.0")  # Numeric, not lexical; other series ignored.
        self.assertEqual(package.next_version((160, 0), "159.0.11.0"), "160.0.1.0")
        # A Firefox point release starts a newer series, above every 160.0.N build.
        after_point = package.next_version(package.firefox_series("160.0.1"), "160.0.32.0")
        self.assertEqual(after_point, "160.1.1.0")
        self.assertGreater(package.version_key(after_point), package.version_key("160.0.32.0"))
        with self.assertRaisesRegex(ValueError, "pass --version"):
            package.next_version((159, 0), "159.0.65535.0")
        self.assertEqual(package.version_string(package.next_version((159, 0), "159.0.65534.0")),
                         "159.0.65535.0")

    def test_built_versions_come_from_finished_packages(self):
        with tempfile.TemporaryDirectory() as temp:
            runs = Path(temp)
            for run, name in (("0.2.0.0-a", f"{package.IDENTITY}_0.2.0.0_x64.msix"),
                              ("0.3.0.0-b", "upstream.msix"),
                              ("0.4.0.0-c", f"{package.IDENTITY}Probe_0.4.0.0_x64.msix")):
                (runs / run).mkdir()
                (runs / run / name).write_bytes(b"")
            (runs / "0.5.0.0-d").mkdir()  # Failed run: no package.
            self.assertEqual(package.built_versions(runs), ["0.2.0.0"])

    def test_staging_copies_the_pane_and_retires_a_self_contained_runtime(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            source, dest, record = root / "source", root / "dest", root / "record.json"
            (dest / "en-us").mkdir(parents=True)
            source.mkdir()
            with self.assertRaisesRegex(RuntimeError, "Build the pane and shell peers first"):
                staging.stage(source, dest, record, shell_dir=source, link_dir=source)
            for name in staging.STAGED:
                (source / name).write_bytes(name.encode())
            # A self-contained staging left the pane runtime beside firefox.exe.
            for name in ("Microsoft.UI.Xaml.dll", "en-us/Microsoft.ui.xaml.dll.mui", "unrelated.dll"):
                (dest / name).write_bytes(b"runtime")
            record.write_text(json.dumps({"files": [
                {"file": name, "sha256": "x", "imageSha256": "x", "preserved": True}
                for name in ("Microsoft.UI.Xaml.dll", "en-us/Microsoft.ui.xaml.dll.mui")]}))
            staging.stage(source, dest, record, shell_dir=source, link_dir=source)
            self.assertEqual(sorted(p.relative_to(dest).as_posix() for p in dest.rglob("*")),
                             sorted(["unrelated.dll", *staging.STAGED]))  # Unrecorded files stay.
            self.assertNotIn("imageSha256", record.read_text())
            staging.stage(source, dest, record, shell_dir=source, link_dir=source)  # A framework-dependent record removes nothing.
            self.assertTrue((dest / "unrelated.dll").exists())

    def test_staging_cleanup_rejects_records_that_leave_the_staging_directory(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            source, dest, record = root / "source", root / "dest", root / "record.json"
            outside = root / "outside.txt"
            dest.mkdir()
            source.mkdir()
            for name in staging.STAGED:
                (source / name).write_bytes(name.encode())
            outside.write_bytes(b"precious")
            (dest / "Microsoft.UI.Xaml.dll").write_bytes(b"runtime")
            hostile = ["../outside.txt", str(outside), "nested/../../outside.txt", "..", "", "sub/C:evil.txt",
                       "C:evil.txt", "runtime.dll:stream"]
            for bad in hostile:
                with self.subTest(entry=bad):
                    # The valid entry comes first: nothing may be deleted before every entry is checked.
                    record.write_text(json.dumps({"files": [
                        {"file": "Microsoft.UI.Xaml.dll", "imageSha256": "x"},
                        {"file": bad, "imageSha256": "x"}]}))
                    with self.assertRaisesRegex(ValueError, "outside the staging directory"):
                        staging.stage(source, dest, record, shell_dir=source, link_dir=source)
                    self.assertEqual(outside.read_bytes(), b"precious")
                    self.assertTrue((dest / "Microsoft.UI.Xaml.dll").exists())
                    self.assertFalse((dest / "FennPane.dll").exists())  # Nothing was staged either.
            # Anchored entries (UNC, root, drive) are rejected from their text alone, before any
            # file-system or network access: only the staging directory itself may be resolved.
            real_resolve = Path.resolve
            resolved = []

            def spy(path, *args, **kwargs):
                resolved.append(str(path))
                if path != dest:  # Never let a regression contact the test host name.
                    raise AssertionError(f"resolved {path}")
                return real_resolve(path, *args, **kwargs)

            slash = chr(92)
            for anchored in ("//server/share/x.dll", slash * 2 + "server" + slash + "share" + slash + "x.dll",
                             "/rooted.dll", slash + "rooted.dll", "C:" + slash + "x.dll"):
                with self.subTest(entry=anchored):
                    resolved.clear()
                    record.write_text(json.dumps({"files": [{"file": anchored, "imageSha256": "x"}]}))
                    with patch.object(Path, "resolve", spy), self.assertRaisesRegex(ValueError, "outside the staging directory"):
                        staging.stage(source, dest, record, shell_dir=source, link_dir=source)
                    self.assertEqual(resolved, [str(dest)])
            record.write_text(json.dumps({"files": [{"file": ["not", "a", "name"], "imageSha256": "x"}]}))
            with self.assertRaisesRegex(ValueError, "outside the staging directory"):
                staging.stage(source, dest, record, shell_dir=source, link_dir=source)
            # Links: a directory link or junction is never followed or removed, and a broken or file
            # link is removed as a link. Creating links needs privileges the host may lack.
            elsewhere = root / "elsewhere"
            elsewhere.mkdir()
            (elsewhere / "keep.dll").write_bytes(b"keep")
            try:
                os.symlink(elsewhere, dest / "dirlink", target_is_directory=True)
                os.symlink(root / "missing.dll", dest / "broken.dll")
            except OSError:
                pass
            else:
                record.write_text(json.dumps({"files": [{"file": name, "imageSha256": "x"}
                                                        for name in ("dirlink", "broken.dll", "dirlink/keep.dll")]}))
                with self.assertRaisesRegex(ValueError, "outside the staging directory"):
                    staging.stage(source, dest, record, shell_dir=source, link_dir=source)
                record.write_text(json.dumps({"files": [{"file": name, "imageSha256": "x"}
                                                        for name in ("dirlink", "broken.dll")]}))
                staging.stage(source, dest, record, shell_dir=source, link_dir=source)
                self.assertTrue((dest / "dirlink").is_symlink())
                self.assertFalse(os.path.lexists(dest / "broken.dll"))
                self.assertEqual((elsewhere / "keep.dll").read_bytes(), b"keep")
                (dest / "dirlink").unlink()
            # A dotted path that stays inside the directory is still a valid, retired runtime file.
            (dest / "sub").mkdir()
            (dest / "sub/old.dll").write_bytes(b"runtime")
            record.write_text(json.dumps({"files": [{"file": "sub/../sub/old.dll", "imageSha256": "x"}]}))
            staging.stage(source, dest, record, shell_dir=source, link_dir=source)
            self.assertFalse((dest / "sub").exists())
            self.assertEqual(outside.read_bytes(), b"precious")

    def staging_fixture(self, root):
        source, dest, record = root / "source", root / "dest", root / "record.json"
        dest.mkdir()
        source.mkdir()
        for name in staging.STAGED:
            (source / name).write_bytes(b"new " + name.encode())
        return source, dest, record

    def assert_staged_cleanly(self, source, dest, record):
        staging.stage(source, dest, record, shell_dir=source, link_dir=source)
        for name in staging.STAGED:
            self.assertFalse((dest / name).is_symlink())
            self.assertEqual((dest / name).read_bytes(), b"new " + name.encode())
        self.assertEqual(sorted(p.name for p in dest.iterdir()), sorted(staging.STAGED))  # No extra files.

    def test_staging_replaces_a_destination_symlink_instead_of_writing_through_it(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            source, dest, record = self.staging_fixture(root)
            outside = root / "outside.txt"
            outside.write_bytes(b"precious")
            try:
                os.symlink(outside, dest / staging.STAGED[0])
            except OSError:
                self.skipTest("this host cannot create symlinks")
            self.assert_staged_cleanly(source, dest, record)
            self.assertEqual(outside.read_bytes(), b"precious")

    def test_staging_replaces_a_destination_hardlink_instead_of_writing_through_it(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            source, dest, record = self.staging_fixture(root)
            sibling = root / "sibling.txt"
            sibling.write_bytes(b"sibling")
            try:
                os.link(sibling, dest / staging.STAGED[1])
            except OSError:
                self.skipTest("this host cannot create hardlinks")
            self.assert_staged_cleanly(source, dest, record)
            self.assertEqual(sibling.read_bytes(), b"sibling")

    def test_a_link_planted_after_the_old_entry_is_removed_is_not_written_through(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            source, dest, record = self.staging_fixture(root)
            outside = root / "outside.txt"
            outside.write_bytes(b"precious")
            target = dest / staging.STAGED[0]
            try:
                os.symlink(outside, target)
            except OSError:
                self.skipTest("this host cannot create symlinks")
            # Simulate a link that reappears after the removal: the exclusive create must refuse it.
            with patch.object(Path, "unlink"), self.assertRaises(FileExistsError):
                staging.copy_replacing(source / staging.STAGED[0], target)
            self.assertEqual(outside.read_bytes(), b"precious")

    def test_staging_replaces_a_link_at_the_record_path_instead_of_writing_through_it(self):
        for kind in ("dangling", "existing"):
            with self.subTest(kind=kind), tempfile.TemporaryDirectory() as temp:
                root = Path(temp)
                source, dest, _ = self.staging_fixture(root)
                record = root / "setup" / "record.json"
                record.parent.mkdir()
                victim = root / "victim.txt"
                if kind == "existing":
                    victim.write_bytes(b"precious")
                try:
                    os.symlink(victim, record)
                except OSError:
                    self.skipTest("this host cannot create symlinks")
                staging.stage(source, dest, record, shell_dir=source, link_dir=source)
                self.assertEqual(victim.exists() and victim.read_bytes(), b"precious" if kind == "existing" else False)
                self.assertFalse(record.is_symlink())
                self.assertEqual([f["file"] for f in json.loads(record.read_text(encoding="utf-8"))["files"]],
                                 list(staging.STAGED))
                self.assertEqual([p.name for p in record.parent.iterdir()], [record.name])

    def test_staging_replaces_a_hardlinked_or_unparseable_record_without_touching_the_other_name(self):
        for kind in ("hardlink to a non-JSON file", "corrupt record", "JSON that is not a record"):
            with self.subTest(kind=kind), tempfile.TemporaryDirectory() as temp:
                root = Path(temp)
                source, dest, _ = self.staging_fixture(root)
                record = root / "setup" / "record.json"
                record.parent.mkdir()
                other = root / "other.txt"
                other.write_bytes(b"not json at all")
                if kind.startswith("hardlink"):
                    try:
                        os.link(other, record)
                    except OSError:
                        self.skipTest("this host cannot create hardlinks")
                else:
                    record.write_bytes(b"{broken" if kind == "corrupt record" else b'["a", "list"]')
                staging.stage(source, dest, record, shell_dir=source, link_dir=source)
                self.assertEqual(other.read_bytes(), b"not json at all")
                self.assertEqual([f["file"] for f in json.loads(record.read_text(encoding="utf-8"))["files"]],
                                 list(staging.STAGED))

    def test_a_receipt_with_malformed_utf8_deletes_nothing(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            source, dest, record = self.staging_fixture(root)
            (dest / "Microsoft.UI.Xaml.dll").write_bytes(b"runtime")
            # Valid JSON syntax, but one entry holds an invalid UTF-8 byte: replacement decoding would
            # have repaired it into a different, parseable file name and honored the whole inventory.
            record.write_bytes(b'{"files": [{"file": "Microsoft.UI.Xaml.dll", "imageSha256": "x"},'
                               b' {"file": "Other' + bytes([0xFF]) + b'.dll", "imageSha256": "x"}]}')
            staging.stage(source, dest, record, shell_dir=source, link_dir=source)
            self.assertEqual((dest / "Microsoft.UI.Xaml.dll").read_bytes(), b"runtime")  # Preserved.
            self.assertEqual([f["file"] for f in json.loads(record.read_text(encoding="utf-8"))["files"]],
                             list(staging.STAGED))

    def test_an_unreadable_valid_receipt_aborts_before_anything_is_staged(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            source, dest, record = self.staging_fixture(root)
            (dest / "Microsoft.UI.Xaml.dll").write_bytes(b"runtime")
            receipt = json.dumps({"files": [{"file": "Microsoft.UI.Xaml.dll", "sha256": "x", "imageSha256": "x"}]})
            record.write_text(receipt)
            real_read = Path.read_bytes

            def deny(path, *args, **kwargs):
                if path == record:
                    raise PermissionError("locked")
                return real_read(path, *args, **kwargs)

            with patch.object(Path, "read_bytes", deny), self.assertRaises(PermissionError):
                staging.stage(source, dest, record, shell_dir=source, link_dir=source)
            # The receipt, the runtime it lists and the old state survive for a retry; nothing was staged.
            self.assertEqual(record.read_text(), receipt)
            self.assertTrue((dest / "Microsoft.UI.Xaml.dll").exists())
            self.assertFalse((dest / staging.STAGED[0]).exists())
            staging.stage(source, dest, record, shell_dir=source, link_dir=source)  # The retry retires it.
            self.assertFalse((dest / "Microsoft.UI.Xaml.dll").exists())

    def test_a_failed_record_write_keeps_the_previous_record_and_leaves_no_temporary_file(self):
        with tempfile.TemporaryDirectory() as temp:
            record = Path(temp) / "setup" / "record.json"
            staging.write_record(record, '{"previous": true}')
            with patch.object(os, "replace", side_effect=PermissionError("locked")), self.assertRaises(PermissionError):
                staging.write_record(record, '{"new": true}')
            self.assertEqual(record.read_text(encoding="utf-8"), '{"previous": true}')
            self.assertEqual([p.name for p in record.parent.iterdir()], [record.name])
            # A failure creating or writing the temporary file (disk full) cleans up too.
            with patch.object(os, "fdopen", side_effect=OSError("disk full")), self.assertRaises(OSError):
                staging.write_record(record, '{"new": true}')
            real_fdopen = os.fdopen

            class FullDisk:
                def __init__(self, *args, **kwargs):
                    self.stream = real_fdopen(*args, **kwargs)

                def __enter__(self):
                    return self

                def __exit__(self, *exc):
                    self.stream.close()

                def write(self, text):
                    raise OSError("disk full while writing")

            with patch.object(os, "fdopen", FullDisk), self.assertRaises(OSError):
                staging.write_record(record, '{"new": true}')
            self.assertEqual(record.read_text(encoding="utf-8"), '{"previous": true}')
            self.assertEqual([p.name for p in record.parent.iterdir()], [record.name])

    def test_an_unreadable_source_leaves_the_existing_output_in_place(self):
        with tempfile.TemporaryDirectory() as temp:
            source, dest, record = self.staging_fixture(Path(temp))
            target = dest / staging.STAGED[0]
            target.write_bytes(b"working runtime")
            real_open = Path.open

            def deny_source(path, *args, **kwargs):
                if path == source / staging.STAGED[0]:
                    raise PermissionError("locked")
                return real_open(path, *args, **kwargs)

            with patch.object(Path, "open", deny_source), self.assertRaises(PermissionError):
                staging.copy_replacing(source / staging.STAGED[0], target)
            self.assertEqual(target.read_bytes(), b"working runtime")

    def test_staging_refuses_a_directory_at_an_output_name_and_keeps_ordinary_overwrites(self):
        with tempfile.TemporaryDirectory() as temp:
            source, dest, record = self.staging_fixture(Path(temp))
            (dest / staging.STAGED[0]).write_bytes(b"old")  # An ordinary previous output is replaced.
            self.assert_staged_cleanly(source, dest, record)
            (dest / staging.STAGED[1]).unlink()
            (dest / staging.STAGED[1]).mkdir()
            with self.assertRaises(OSError):
                staging.stage(source, dest, record, shell_dir=source, link_dir=source)
            self.assertTrue((dest / staging.STAGED[1]).is_dir())

    def test_missing_peer_is_rejected_before_existing_staging_is_modified(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            pane, shell, link, dest = [root / name for name in ("pane", "shell", "link", "dest")]
            for folder in (pane, shell, link, dest): folder.mkdir()
            sources = staging.production_sources(pane, shell, link)
            self.assertEqual([p.name for p in sources], list(staging.STAGED))
            for source in sources[:-1]: source.write_bytes(source.name.encode())
            (dest / "FennPane.dll").write_bytes(b"previous")
            with self.assertRaisesRegex(RuntimeError, "FennEngineLink.dll"):
                staging.stage(pane, dest, root / "record.json", shell_dir=shell, link_dir=link)
            self.assertEqual((dest / "FennPane.dll").read_bytes(), b"previous")
            sources[-1].write_bytes(b"link")
            staging.stage(pane, dest, root / "record.json", shell_dir=shell, link_dir=link)
            receipt = json.loads((root / "record.json").read_text())
            self.assertEqual({row["file"] for row in receipt["files"]}, set(staging.STAGED))
            for row in receipt["files"]:
                self.assertEqual(row["sha256"], hashlib.sha256((dest / row["file"]).read_bytes()).hexdigest())

    def test_header_runtime_minimum_matches_the_pane_sdk(self):
        header = (ROOT / "bridge/WinUIPaneApi.h").read_text(encoding="utf-8")
        value = int(header.split("#define WINUI_PANE_RUNTIME_MIN_VERSION ")[1].split("ull")[0], 16)
        parts = [(value >> shift) & 0xFFFF for shift in (48, 32, 16, 0)]
        self.assertEqual(".".join(map(str, parts)), package.runtime_min_version())
        firefox = ROOT / "upstream/firefox/widget/windows/WinUIPaneApi.h"
        if firefox.exists():
            self.assertEqual(firefox.read_bytes(), (ROOT / "bridge/WinUIPaneApi.h").read_bytes())

    def test_framework_record_names_the_runtime_dlls_the_package_must_not_carry(self):
        with tempfile.TemporaryDirectory() as temp:
            framework = Path(temp)
            for name in ("Microsoft.UI.Xaml.dll", "CoreMessagingXP.dll", "resources.pri", "AppxManifest.xml"):
                (framework / name).write_bytes(b"x")
            info = {"PackageFullName": "Framework", "InstallLocation": str(framework)}
            self.assertEqual(package.framework_record(info)["files"], ["CoreMessagingXP.dll", "Microsoft.UI.Xaml.dll"])

    def test_manifest_gains_framework_dependency(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "AppxManifest.xml"
            path.write_text(f"""<Package xmlns="{package.NS['f']}" xmlns:desktop="{package.NS['desktop']}">
  <Properties><DisplayName>x</DisplayName><Description>x</Description></Properties>
  <Dependencies>
    <TargetDeviceFamily Name="Windows.Desktop" MinVersion="10.0.17763.0"/>
  </Dependencies>
  <Applications><Application><uap:VisualElements xmlns:uap="{package.NS['uap']}" BackgroundColor="#20123A"/><desktop:ExecutionAlias Alias="firefox.exe"/></Application></Applications>
</Package>""", encoding="utf-8")
            package.customize_manifest(path, "2.5.1.0")
            visuals = ET.parse(path).getroot().find(".//uap:VisualElements", package.NS)
            self.assertEqual(visuals.get("BackgroundColor"), "transparent")
            dependencies = ET.parse(path).getroot().findall("f:Dependencies/f:PackageDependency", package.NS)
            self.assertEqual([entry.attrib for entry in dependencies],
                             [{"Name": package.RUNTIME_FRAMEWORK, "MinVersion": "2.5.1.0",
                               "Publisher": package.RUNTIME_PUBLISHER}])
            with self.assertRaisesRegex(ValueError, "dependency contract"):
                package.customize_manifest(path, "2.5.1.0")

    def test_upstream_layout_is_staged_without_packing(self):
        with tempfile.TemporaryDirectory() as temp:
            staging_dir = Path(temp) / "msix-temp"
            module = fake_repackager(staging_dir)
            staged = package.stage_upstream_layout(module, output=str(Path(temp) / "out.msix"))
            self.assertEqual(staged, staging_dir)
            self.assertFalse((Path(temp) / "out.msix").exists())
            self.assertEqual(module.calls, ["1"])  # Other subprocess calls still run.
            self.assertIs(module.subprocess, subprocess)

    def test_upstream_pack_contract_change_is_rejected(self):
        with tempfile.TemporaryDirectory() as temp:
            module = fake_repackager(Path(temp) / "msix-temp", pack=False)
            with self.assertRaisesRegex(RuntimeError, "no longer packs"):
                package.stage_upstream_layout(module, output=str(Path(temp) / "out.msix"))
            self.assertIs(module.subprocess, subprocess)

    def test_prune_keeps_packages_evidence_and_unfinished_runs(self):
        with tempfile.TemporaryDirectory() as temp:
            runs = Path(temp)
            done, failed = runs / "0.1.0.0-done", runs / "0.2.0.0-failed"
            for run in (done, failed):
                for directory in ("payload", "layout"):
                    (run / directory).mkdir(parents=True)
                    (run / directory / "xul.dll").write_bytes(b"x" * 10)
            for name in ("Fenn.Dev_0.1.0.0_x64.msix", "upstream.msix", "package-report.json",
                         "root-pri.xml", "AppxManifest.xml"):
                (done / name).write_bytes(b"keep")
            listed = prune.prune(runs)
            self.assertEqual(sorted(p.name for p, _ in listed), ["layout", "payload", "upstream.msix"])
            self.assertTrue((done / "payload").exists())  # Listing alone deletes nothing.
            prune.prune(runs, apply=True)
            self.assertEqual(sorted(p.name for p in done.iterdir()),
                             ["AppxManifest.xml", "Fenn.Dev_0.1.0.0_x64.msix",
                              "package-report.json", "root-pri.xml"])
            self.assertTrue((failed / "payload").exists())

    def test_prune_superseded_failures_and_old_runs(self):
        with tempfile.TemporaryDirectory() as temp:
            runs = Path(temp)
            names = ["159.0.9.0-a", "159.0.10.0-b", "159.0.11.0-failed", "159.0.12.0-c", "159.0.13.0-failed"]
            for name in names:
                (runs / name / "payload").mkdir(parents=True)
                (runs / name / "build.log").write_text("keep")
                if "failed" not in name:
                    (runs / name / f"Fenn.Dev_{name.split('-')[0]}_x64.msix").write_bytes(b"m")
            (runs / "latest.json").write_text(json.dumps(
                {"package": str(runs / "159.0.12.0-c" / "Fenn.Dev_159.0.12.0_x64.msix")}))
            listed = {p.relative_to(runs).as_posix() for p, _ in prune.prune(runs)}
            # A failure older than the newest finished run loses its intermediates; the newest failure keeps them.
            self.assertIn("159.0.11.0-failed/payload", listed)
            self.assertNotIn("159.0.13.0-failed/payload", listed)
            listed = {p.relative_to(runs).as_posix()
                      for p, _ in prune.prune(runs, keep_runs=1, installed=(159, 0, 9, 0))}
            # Whole old runs go, except the newest, latest.json's and the installed version's.
            self.assertEqual({p for p in listed if "/" not in p}, {"159.0.10.0-b", "159.0.11.0-failed"})
            prune.prune(runs, apply=True, keep_runs=1, installed=(159, 0, 9, 0))
            self.assertEqual(sorted(p.name for p in runs.iterdir() if p.is_dir()),
                             ["159.0.12.0-c", "159.0.13.0-failed", "159.0.9.0-a"])
            self.assertTrue((runs / "159.0.12.0-c" / "build.log").exists())

    def test_prune_smoke_profiles_keeps_newest_and_results(self):
        with tempfile.TemporaryDirectory() as temp:
            smoke = Path(temp)
            for index in range(4):
                run = smoke / f"run{index}"
                (run / "profile").mkdir(parents=True)
                (run / "profile" / "prefs.js").write_text("x")
                (run / "result.json").write_text("{}")
                os.utime(run, (1000 + index, 1000 + index))
            prune.prune_smoke_profiles(smoke, apply=True, keep=2)
            self.assertEqual([(smoke / f"run{i}" / "profile").exists() for i in range(4)],
                             [False, False, True, True])
            self.assertTrue(all((smoke / f"run{i}" / "result.json").exists() for i in range(4)))

    def fixture(self, root, *, missing=False, tampered=False, alias=None, dependency=True,
                private_runtime=False, lane=package.DEV, signed=None, publisher_display_name=None,
                extra=()):
        manifest = ET.Element(f"{{{package.NS['f']}}}Package")
        ET.SubElement(manifest, f"{{{package.NS['f']}}}Identity", {
            "Name": lane.identity, "Publisher": lane.publisher,
            "Version": "0.1.0.0", "ProcessorArchitecture": "x64"})
        properties = ET.SubElement(manifest, f"{{{package.NS['f']}}}Properties")
        ET.SubElement(properties, f"{{{package.NS['f']}}}PublisherDisplayName").text = (
            publisher_display_name or lane.publisher_display_name)
        dependencies = ET.SubElement(manifest, f"{{{package.NS['f']}}}Dependencies")
        if dependency:
            ET.SubElement(dependencies, f"{{{package.NS['f']}}}PackageDependency", {
                "Name": package.RUNTIME_FRAMEWORK, "MinVersion": "2.5.1.0",
                "Publisher": package.RUNTIME_PUBLISHER})
        apps = ET.SubElement(manifest, f"{{{package.NS['f']}}}Applications")
        app = ET.SubElement(apps, f"{{{package.NS['f']}}}Application", {
            "Id": "App", "Executable": "VFS/ProgramFiles/Dev Root/firefox.exe"})
        ET.SubElement(app, f"{{{package.NS['desktop']}}}ExecutionAlias", {"Alias": alias or lane.alias})
        # Each variant is independent. Avoid immediately overwriting a package
        # that Windows may still have open after the previous validation.
        path = root / f"test-{uuid4().hex}.msix"
        with zipfile.ZipFile(path, "w") as archive:
            archive.writestr("AppxManifest.xml", ET.tostring(manifest))
            # Firefox's own package-root PRI must not be mistaken for the runtime's.
            archive.writestr("Resources.pri", b"firefox resources")
            if not missing:
                archive.writestr("VFS/ProgramFiles/Dev%20Root/firefox.exe", b"bad" if tampered else b"exe")
            if private_runtime:
                archive.writestr("VFS/ProgramFiles/Dev%20Root/Microsoft.UI.Xaml.dll", b"runtime")
            if lane.signed if signed is None else signed:
                archive.writestr("AppxSignature.p7x", b"signature")
            for name in extra:
                archive.writestr(name, b"extra")
        return path, {"firefox.exe": hashlib.sha256(b"exe").hexdigest()}

    def test_store_lane_is_the_partner_center_identity_unsigned(self):
        store = package.STORE
        self.assertEqual((store.identity, store.publisher, store.publisher_display_name),
                         ("FennBrowser.FennBrowser", "CN=4EE000D9-3774-42FF-AC7F-E77E790B3C25", "Fenn Browser"))
        self.assertEqual((store.display_name, store.alias, store.signed, store.dev_defaults),
                         ("Fenn", "fenn.exe", False, False))
        with tempfile.TemporaryDirectory() as temp:
            path, hashes = self.fixture(Path(temp), lane=store)
            self.assertEqual(self.validate(path, hashes, store)["identity"]["Name"], store.identity)
            path, hashes = self.fixture(Path(temp), lane=store, signed=True)
            with self.assertRaisesRegex(ValueError, "must remain unsigned"):
                self.validate(path, hashes, store)
            path, hashes = self.fixture(Path(temp), lane=store, extra=[
                "VFS/ProgramFiles/Dev%20Root/browser/defaults/preferences/fenn-dev.js"])
            with self.assertRaisesRegex(ValueError, "development defaults"):
                self.validate(path, hashes, store)
            path, hashes = self.fixture(Path(temp), lane=store, publisher_display_name="Fenn Development")
            with self.assertRaisesRegex(ValueError, "PublisherDisplayName"):
                self.validate(path, hashes, store)

    def test_development_lanes_use_the_fenn_identities(self):
        self.assertEqual((package.DEV.identity, package.DEV.publisher, package.DEV.alias),
                         ("Fenn.Dev", "CN=Fenn Development", "fenn-dev.exe"))
        self.assertEqual(package.UNSIGNED.identity, package.DEV.identity)
        self.assertNotEqual(package.UNSIGNED.publisher, package.DEV.publisher)
        self.assertEqual((package.LOOSE.identity, package.LOOSE.alias), ("Fenn.DevLoose", "fenn-loose.exe"))
        self.assertTrue(all(lane.dev_defaults for lane in (package.DEV, package.UNSIGNED, package.LOOSE)))

    def validate(self, path, hashes, lane=package.DEV):
        return package.validate_package(path, "0.1.0.0", hashes, "2.5.1.0", RUNTIME, lane)

    def test_signature_must_match_the_lane(self):
        with tempfile.TemporaryDirectory() as temp:
            for lane in (package.DEV, package.UNSIGNED):
                with self.subTest(lane=lane.publisher):
                    path, hashes = self.fixture(Path(temp), lane=lane)
                    self.assertEqual(self.validate(path, hashes, lane)["identity"]["Publisher"], lane.publisher)
            path, hashes = self.fixture(Path(temp), signed=False)
            with self.assertRaisesRegex(ValueError, "must be signed"):
                self.validate(path, hashes)
            path, hashes = self.fixture(Path(temp), lane=package.UNSIGNED, signed=True)
            with self.assertRaisesRegex(ValueError, "must remain unsigned"):
                self.validate(path, hashes, package.UNSIGNED)
            path, hashes = self.fixture(Path(temp), lane=package.UNSIGNED)
            with self.assertRaisesRegex(ValueError, "Unexpected package identity"):
                self.validate(path, hashes)  # Same name, other publisher: another package family.

    def test_url_encoded_msix_paths(self):
        with tempfile.TemporaryDirectory() as temp:
            path, hashes = self.fixture(Path(temp))
            result = self.validate(path, hashes)
            self.assertEqual(result["identity"]["Name"], package.IDENTITY)

    def test_missing_manifest_executable_is_rejected(self):
        with tempfile.TemporaryDirectory() as temp:
            path, hashes = self.fixture(Path(temp), missing=True)
            with self.assertRaisesRegex(ValueError, "missing payload"):
                self.validate(path, hashes)

    def test_payload_tampering_is_rejected(self):
        with tempfile.TemporaryDirectory() as temp:
            path, hashes = self.fixture(Path(temp), tampered=True)
            with self.assertRaisesRegex(ValueError, "differs"):
                self.validate(path, hashes)

    def test_firefox_alias_collision_is_rejected(self):
        with tempfile.TemporaryDirectory() as temp:
            path, hashes = self.fixture(Path(temp), alias="firefox.exe")
            with self.assertRaisesRegex(ValueError, "never firefox.exe"):
                self.validate(path, hashes)

    def test_signed_and_unsigned_lanes_share_name_but_not_publisher(self):
        self.assertEqual(package.DEV.identity, package.UNSIGNED.identity)
        self.assertEqual(package.DEV.alias, package.UNSIGNED.alias)
        self.assertTrue(package.DEV.signed)
        self.assertFalse(package.UNSIGNED.signed or package.LOOSE.signed)
        self.assertNotIn("OID.", package.DEV.publisher)  # Must equal the certificate subject.
        self.assertIn("OID.2.25.311729368913984317654407730594956997722=1", package.UNSIGNED.publisher)

    def test_loose_lane_is_a_separate_registrable_identity(self):
        self.assertNotEqual(package.LOOSE.identity, package.DEV.identity)
        self.assertNotIn("OID.", package.LOOSE.publisher)  # Windows refuses the unsigned OID loose.
        self.assertNotEqual(package.LOOSE.alias, package.DEV.alias)
        self.assertNotEqual(package.LOOSE.runs_dir, package.DEV.runs_dir)

    def test_release_build_packages_never_replace_the_development_install(self):
        for unsigned, expected in ((False, package.RELEASE), (True, package.UNSIGNED_RELEASE)):
            with self.subTest(unsigned=unsigned):
                lane = package.select_lane(unsigned=unsigned, release_build=True)
                self.assertIs(lane, expected)
                self.assertEqual((lane.identity, lane.alias), ("Fenn.DevRelease", "fenn-devrelease.exe"))
                self.assertNotEqual(lane.runs_dir, package.DEV.runs_dir)
                self.assertEqual(package.firefox_objdir(lane, release_build=True), package.RELEASE_OBJDIR)
        self.assertTrue(package.RELEASE.signed)
        self.assertFalse(package.UNSIGNED_RELEASE.signed)
        self.assertEqual(package.RELEASE.publisher, package.DEV.publisher)
        self.assertEqual(package.UNSIGNED_RELEASE.publisher, package.UNSIGNED.publisher)
        self.assertIs(package.select_lane(), package.DEV)
        self.assertIs(package.select_lane(unsigned=True), package.UNSIGNED)
        self.assertIs(package.select_lane(loose=True, release_build=True), package.LOOSE)
        self.assertIs(package.select_lane(store=True, release_build=True), package.STORE)

    def test_release_lane_validates_only_its_own_identity(self):
        with tempfile.TemporaryDirectory() as temp:
            path, hashes = self.fixture(Path(temp), lane=package.RELEASE)
            self.assertEqual(self.validate(path, hashes, package.RELEASE)["identity"]["Name"], "Fenn.DevRelease")
            with self.assertRaisesRegex(ValueError, "Unexpected package identity"):
                self.validate(path, hashes)

    def test_layout_validation_matches_archive_validation(self):
        with tempfile.TemporaryDirectory() as temp:
            path, hashes = self.fixture(Path(temp))
            layout = Path(temp) / "layout"
            with zipfile.ZipFile(path) as archive:
                for name in archive.namelist():
                    target = layout / unquote(name)
                    target.parent.mkdir(parents=True, exist_ok=True)
                    target.write_bytes(archive.read(name))
            result = package.validate_layout(layout, "0.1.0.0", hashes, "2.5.1.0", RUNTIME)
            self.assertEqual(result["identity"]["Name"], package.IDENTITY)
            with self.assertRaisesRegex(ValueError, "Unexpected package identity"):
                package.validate_layout(layout, "0.1.0.0", hashes, "2.5.1.0", RUNTIME, package.LOOSE)
            (layout / "VFS/ProgramFiles/Dev Root/firefox.exe").write_bytes(b"bad")
            with self.assertRaisesRegex(ValueError, "differs"):
                package.validate_layout(layout, "0.1.0.0", hashes, "2.5.1.0", RUNTIME)

    def test_manifest_takes_the_lane_name_and_alias(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "AppxManifest.xml"
            path.write_text(f"""<Package xmlns="{package.NS['f']}" xmlns:desktop="{package.NS['desktop']}">
  <Properties><DisplayName>x</DisplayName><Description>x</Description></Properties>
  <Dependencies><TargetDeviceFamily Name="Windows.Desktop" MinVersion="10.0.17763.0"/></Dependencies>
  <Applications><Application><uap:VisualElements xmlns:uap="{package.NS['uap']}" BackgroundColor="#20123A"/><desktop:ExecutionAlias Alias="firefox.exe"/></Application></Applications>
</Package>""", encoding="utf-8")
            package.customize_manifest(path, "2.5.1.0", "described", package.LOOSE)
            manifest = ET.parse(path).getroot()
            self.assertEqual(manifest.find("f:Properties/f:DisplayName", package.NS).text,
                             package.LOOSE.display_name)
            self.assertEqual(manifest.find(".//desktop:ExecutionAlias", package.NS).get("Alias"),
                             package.LOOSE.alias)

    def test_payload_is_stale_only_when_packaged_inputs_change(self):
        with tempfile.TemporaryDirectory() as temp:
            dist = Path(temp)
            (dist / "bin/browser").mkdir(parents=True)
            (dist / package.APP_NAME).mkdir()
            self.assertEqual(package.payload_status(dist, set()), (False, "no clean Firefox package yet"))
            (dist / package.APP_NAME / f"{package.APP_NAME}.exe").write_bytes(b"exe")
            source, pane = dist / "bin/browser/omni-source.js", dist / "bin/FennPane.dll"
            for path in (source, pane):
                path.write_bytes(b"old")
                os.utime(path, (1000, 1000))
            archive = dist / f"{package.APP_NAME}-159.0a1.en-US.win64.zip"
            archive.write_bytes(b"zip")
            os.utime(archive, (2000, 2000))
            other = dist / f"{package.APP_NAME}-159.0a1.en-US.win64.xpt_artifacts.zip"  # Not the package.
            other.write_bytes(b"zip")
            os.utime(other, (5000, 5000))
            staged = {"fennpane.dll"}
            self.assertTrue(package.payload_status(dist, staged)[0])
            os.utime(pane, (3000, 3000))  # Pane-only change: the package takes the pane from its build.
            self.assertTrue(package.payload_status(dist, staged)[0])
            os.utime(source, (3000, 3000))
            self.assertEqual(package.payload_status(dist, staged),
                             (False, "dist/bin/browser/omni-source.js changed after the last mach package"))
            os.utime(archive, (4000, 4000))  # A later mach package covers it.
            self.assertTrue(package.payload_status(dist, staged)[0])

    def test_store_lane_always_packages_the_release_build(self):
        self.assertEqual(package.firefox_objdir(package.STORE), package.RELEASE_OBJDIR)
        self.assertEqual(package.firefox_objdir(package.STORE, release_build=False), package.RELEASE_OBJDIR)
        for lane in (package.DEV, package.UNSIGNED, package.LOOSE):
            self.assertEqual(package.firefox_objdir(lane), package.DEV_OBJDIR)
            self.assertEqual(package.firefox_objdir(lane, release_build=True), package.RELEASE_OBJDIR)

    def test_object_directories_match_the_mozconfigs(self):
        for name, objdir in (("mozconfig", package.DEV_OBJDIR), ("mozconfig.release", package.RELEASE_OBJDIR)):
            text = (ROOT / "configs" / name).read_text(encoding="utf-8")
            self.assertIn(f"mk_add_options MOZ_OBJDIR=@TOPSRCDIR@/../../{objdir.relative_to(ROOT).as_posix()}\n",
                          text)

    def test_latest_record_names_the_lane_and_build(self):
        with tempfile.TemporaryDirectory() as temp:
            lane = package.Lane("Id", "CN=Id", "Id", "id.exe", Path(temp))
            package.write_latest(lane, {"version": "159.0.1.0", "package": "x.msix"})
            record = json.loads((Path(temp) / "latest.json").read_text(encoding="utf-8"))
            self.assertEqual(record, {"identity": "Id", "alias": "id.exe", "loose": False, "store": False,
                                      "version": "159.0.1.0", "package": "x.msix"})

    def test_feed_points_at_the_newest_package_and_keeps_one_previous(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            feed_dir, runs = root / "feed", root / "runs"
            runs.mkdir()
            ns = {"a": package.APPINSTALLER_NS}
            for version in ("159.0.8.0", "159.0.9.0", "159.0.10.0"):
                built = runs / f"{package.IDENTITY}_{version}_x64.msix"
                built.write_bytes(version.encode())
                feed = package.publish_feed(built, package.DEV, version, feed_dir)
            xml = ET.parse(feed).getroot()
            self.assertEqual(xml.get("Version"), "159.0.10.0")
            self.assertEqual(xml.get("Uri"), feed.resolve().as_uri())
            main = xml.find("a:MainPackage", ns)
            self.assertEqual((main.get("Name"), main.get("Publisher"), main.get("Version")),
                             (package.IDENTITY, package.SIGNED_PUBLISHER, "159.0.10.0"))
            self.assertEqual(main.get("Uri"), (feed_dir / f"{package.IDENTITY}_159.0.10.0_x64.msix").resolve().as_uri())
            launch = xml.find("a:UpdateSettings/a:OnLaunch", ns)
            self.assertEqual(launch.get("ShowPrompt"), "false")  # Never block an automated launch.
            self.assertIsNotNone(xml.find("a:UpdateSettings/a:AutomaticBackgroundTask", ns))
            # Numeric ordering: 159.0.10.0 is newest and 159.0.9.0 stays as the previous package.
            self.assertEqual(sorted(p.name for p in feed_dir.glob("*.msix")),
                             [f"{package.IDENTITY}_159.0.10.0_x64.msix", f"{package.IDENTITY}_159.0.9.0_x64.msix"])
            with self.assertRaisesRegex(ValueError, "signed lane"):
                package.publish_feed(built, package.UNSIGNED, "159.0.10.0", feed_dir)

    def test_package_pri_must_be_named_for_the_package_and_resolve(self):
        with tempfile.TemporaryDirectory() as temp:
            layout, dump = Path(temp) / "layout", Path(temp) / "dump.xml"
            (layout / "Assets").mkdir(parents=True)

            def write(name):
                dump.write_text(f"""<PriInfo><ResourceMap name="{name}" primary="true">
  <NamedResource name="Square44x44Logo.png"><Candidate type="Path"><Value>Assets\\Square44x44Logo.png</Value></Candidate></NamedResource>
</ResourceMap></PriInfo>""", encoding="utf-8")

            expected = {("Square44x44Logo.png", "", "Assets\\Square44x44Logo.png")}
            write("firefox")  # Upstream's prebuilt map name.
            with self.assertRaisesRegex(ValueError, "resource map is \\['firefox'\\]"):
                package.check_package_pri(dump, layout, package.IDENTITY, expected)
            write(package.IDENTITY)
            self.assertEqual(package.pri_candidates(dump), expected)
            with self.assertRaisesRegex(ValueError, "missing file"):
                package.check_package_pri(dump, layout, package.IDENTITY, expected)
            (layout / "Assets/Square44x44Logo.png").write_bytes(b"png")
            package.check_package_pri(dump, layout, package.IDENTITY, expected)
            # MakePri succeeds even when it merged nothing; that blanked the Start icons once.
            dump.write_text(f'<PriInfo><ResourceMap name="{package.IDENTITY}" primary="true"/></PriInfo>',
                            encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "differ from upstream"):
                package.check_package_pri(dump, layout, package.IDENTITY, expected)

    def test_manifest_claims_the_tested_windows_version(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "AppxManifest.xml"
            path.write_text(f"""<Package xmlns="{package.NS['f']}" xmlns:desktop="{package.NS['desktop']}">
  <Properties><DisplayName>x</DisplayName><Description>x</Description></Properties>
  <Dependencies><TargetDeviceFamily Name="Windows.Desktop" MinVersion="10.0.17763.0" MaxVersionTested="10.0.22621.1555"/></Dependencies>
  <Applications><Application><uap:VisualElements xmlns:uap="{package.NS['uap']}" BackgroundColor="#20123A"/><desktop:ExecutionAlias Alias="firefox.exe"/></Application></Applications>
</Package>""", encoding="utf-8")
            package.customize_manifest(path, "2.5.1.0")
            family = ET.parse(path).getroot().find("f:Dependencies/f:TargetDeviceFamily", package.NS)
            self.assertEqual((family.get("MinVersion"), family.get("MaxVersionTested")),
                             ("10.0.22000.0", package.MAX_VERSION_TESTED))

    def test_identity_exe_manifest_names_the_identity_package(self):
        identity = load("Register-FennDevIdentity")
        text = """<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<assembly xmlns="urn:schemas-microsoft-com:asm.v1" manifestVersion="1.0">
<assemblyIdentity version="1.0.0.0" name="Firefox" type="win32"></assemblyIdentity>
</assembly>"""
        self.assertIsNone(identity.msix_element(text))
        marked = identity.with_msix_element(text, package.SIGNED_PUBLISHER)
        self.assertEqual(identity.msix_element("﻿" + marked),
                         {"publisher": package.SIGNED_PUBLISHER, "packageName": identity.NAME,
                          "applicationId": identity.APP_ID})
        with self.assertRaisesRegex(ValueError, "already names a package"):
            identity.with_msix_element(marked, package.SIGNED_PUBLISHER)
        manifest = identity.package_manifest(package.SIGNED_PUBLISHER, package.MAX_VERSION_TESTED)
        self.assertIn('Executable="fenn-identity.exe"', manifest)
        self.assertIn("<uap10:AllowExternalContent>true</uap10:AllowExternalContent>", manifest)
        # No framework dependency: dist/bin carries the app-local runtime.
        self.assertNotIn("PackageDependency", manifest)
        # Windows returns the registered manifest without whitespace between elements.
        registered = " ".join(manifest.split("?>", 1)[1].split()).replace("> <", "><")
        self.assertTrue(identity.same_manifest(registered, manifest))
        self.assertFalse(identity.same_manifest(registered.replace("1.0.0.0", "1.0.1.0"), manifest))

    def test_identity_package_reuses_firefox_declarations_for_dist_bin(self):
        identity = load("Register-FennDevIdentity")
        root = "VFS\\ProgramFiles\\Dev Root\\"
        source_text = f"""<Package xmlns="{identity.FOUNDATION}"
  xmlns:uap3="http://schemas.microsoft.com/appx/manifest/uap/windows10/3"
  xmlns:uap5="http://schemas.microsoft.com/appx/manifest/uap/windows10/5"
  xmlns:uap10="http://schemas.microsoft.com/appx/manifest/uap/windows10/10"
  xmlns:com="http://schemas.microsoft.com/appx/manifest/com/windows10"
  xmlns:desktop="http://schemas.microsoft.com/appx/manifest/desktop/windows10">
  <Identity Name="Fenn.Dev" Publisher="CN=x" Version="1.0.0.0" ProcessorArchitecture="x64" />
  <Applications><Application Id="App" Executable="{root}firefox.exe"><Extensions>
    <uap3:Extension Category="windows.protocol"><uap3:Protocol Name="https" /></uap3:Extension>
    <uap3:Extension Category="windows.appExecutionAlias" Executable="{root}firefox.exe" />
    <com:Extension Category="windows.comServer"><com:ComServer><com:SurrogateServer AppId="1">
      <com:Class Id="1" Path="{root}notificationserver.dll" /></com:SurrogateServer></com:ComServer></com:Extension>
    <Extension Category="windows.backgroundTasks" EntryPoint="Host"><BackgroundTasks><Task Type="timer" /></BackgroundTasks></Extension>
    <uap5:Extension Category="windows.startupTask" Executable="{root}firefox.exe" uap10:Parameters="-os-autostart">
      <uap5:StartupTask TaskId="LaunchOnLogin" Enabled="false" DisplayName="Fenn Dev" /></uap5:Extension>
    <desktop:Extension Category="windows.toastNotificationActivation"><desktop:ToastNotificationActivation ToastActivatorCLSID="1" /></desktop:Extension>
  </Extensions></Application></Applications>
  <Extensions>
    <Extension Category="windows.activatableClass.inProcessServer"><InProcessServer><Path>{root}msixcomserver.dll</Path>
      <ActivatableClass ActivatableClassId="Host" /></InProcessServer></Extension>
    <com:Extension Category="windows.comInterface"><com:ComInterface>
      <com:ProxyStub Id="2" Path="{root}AccessibleMarshal.dll" /></com:ComInterface></com:Extension>
  </Extensions>
</Package>"""
        with tempfile.TemporaryDirectory() as temp:
            source, bin_dir = Path(temp) / "AppxManifest.xml", Path(temp) / "bin"
            source.write_text(source_text, encoding="utf-8")
            bin_dir.mkdir()
            for name in ("notificationserver.dll", "msixcomserver.dll"):
                (bin_dir / name).write_bytes(b"dll")
            with self.assertRaisesRegex(FileNotFoundError, "AccessibleMarshal.dll"):
                identity.firefox_declarations(source, bin_dir)
            (bin_dir / "AccessibleMarshal.dll").write_bytes(b"dll")
            declarations = identity.firefox_declarations(source, bin_dir)
            manifest = identity.package_manifest(package.SIGNED_PUBLISHER, package.MAX_VERSION_TESTED, declarations)
            xml = ET.fromstring(manifest.split("?>", 1)[1])
            categories = {e.get("Category") for e in xml.iter() if e.get("Category")}
            self.assertEqual(categories, set(identity.APPLICATION_EXTENSIONS + identity.PACKAGE_EXTENSIONS))
            self.assertNotIn("VFS", manifest)
            self.assertIn('Path="notificationserver.dll"', manifest)
            self.assertIn("<Path>msixcomserver.dll</Path>", manifest)
            startup = next(e for e in xml.iter() if e.get("Category") == "windows.startupTask")
            self.assertEqual(startup.get("Executable"), identity.EXE)
            self.assertEqual(next(iter(startup)).get("DisplayName"), identity.DISPLAY_NAME)
            source.write_text(source_text.replace("windows.backgroundTasks", "windows.other"), encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "no longer declares"):
                identity.firefox_declarations(source, bin_dir)

    def test_superseded_loose_runs_are_removed(self):
        with tempfile.TemporaryDirectory() as temp:
            lane = package.Lane("Id", "CN=Id", "Id", "id.exe", Path(temp))
            old, current = Path(temp) / "159.0.1.0-a", Path(temp) / "159.0.2.0-b"
            for run in (old, current):
                (run / "layout").mkdir(parents=True)
            package.remove_superseded_runs(lane, current)
            self.assertEqual([p.name for p in Path(temp).iterdir()], [current.name])

    def test_missing_framework_dependency_is_rejected(self):
        with tempfile.TemporaryDirectory() as temp:
            path, hashes = self.fixture(Path(temp), dependency=False)
            with self.assertRaisesRegex(ValueError, "must depend only on"):
                self.validate(path, hashes)

    def test_private_runtime_is_rejected(self):
        with tempfile.TemporaryDirectory() as temp:
            path, hashes = self.fixture(Path(temp), private_runtime=True)
            with self.assertRaisesRegex(ValueError, "Private Windows App SDK runtime"):
                self.validate(path, hashes)


class BuildOriginTests(unittest.TestCase):
    def test_refresh_reuse_changed_inputs_and_legacy(self):
        provenance = load("BuildProvenance")
        trees = patch.object(provenance, "matches_tree", return_value=True)
        self.addCleanup(trees.stop)
        trees.start()
        with tempfile.TemporaryDirectory() as temp:
            obj = Path(temp)
            binary = obj / "dist/bin/fenn.exe"
            binary.parent.mkdir(parents=True)
            binary.write_bytes(b"build A")
            source = {"fennRevision": "a" * 40, "firefoxBase": "b" * 40, "fennDirty": False}
            files = {"FennPane.dll": "native hash"}
            token = uuid4().hex
            def origin(clean, refreshed=None, payload=files):
                return provenance.origin(obj, clean, refreshed, payload, files)

            self.assertEqual(origin("clean")["fennRevision"], "unknown")
            provenance.write(obj / provenance.BUILD, {"id": token, "native": files, "source": source,
                                                      "raw": provenance.raw_digest(obj, files)})
            self.assertEqual(provenance.refresh_token(obj), token)
            self.assertEqual(origin("clean")["fennRevision"], "unknown")
            self.assertEqual(origin("clean", token), source)
            self.assertEqual(origin("clean"), source)
            self.assertEqual(origin("modified")["fennRevision"], "unknown")
            self.assertEqual(origin("clean", payload={"FennPane.dll": "new"})["fennRevision"], "unknown")
            binary.write_bytes(b"build B")
            self.assertEqual(provenance.refresh_token(obj), "")
            self.assertEqual(origin("clean"), source)
            self.assertEqual(origin("modified", token)["fennRevision"], "unknown")
            staged = load("Stage-WinUIPane").STAGED
            for name in ("xul.dll", *staged):
                (binary.parent / name).touch()
            pri = binary.parent / "fenn-shell.pri"
            pri.unlink()
            with self.assertRaisesRegex(SystemExit, "Missing staged fenn-shell.pri"):
                provenance.begin_frontend(obj, staged)
            self.assertEqual(origin("clean"), source)
            pri.touch()
            provenance.begin_frontend(obj, staged)
            self.assertFalse((obj / provenance.BUILD).exists())
            self.assertTrue(provenance.read(obj / provenance.CLEAN)["frontendRefreshRequired"])
            self.assertEqual(origin("clean")["fennRevision"], "unknown")

    def test_native_ui_refresh_only_when_the_firefox_build_is_untouched(self):
        provenance = load("BuildProvenance")
        with tempfile.TemporaryDirectory() as temp, ExitStack() as stack:
            obj = Path(temp)
            (obj / "dist/bin").mkdir(parents=True)
            pane, server = obj / "FennPane.dll", obj / "dist/bin/msixcomserver.dll"
            (obj / "dist/bin/fenn.exe").write_bytes(b"firefox")
            pane.write_bytes(b"pane 1")
            server.write_bytes(b"server")
            old = {"fennRevision": "a" * 40, "firefoxBase": "b" * 40, "firefoxTree": "c" * 40, "fennDirty": False}
            sha = provenance.file_sha256
            hashes = {pane.name: sha(pane), server.name: sha(server)}
            token = uuid4().hex
            provenance.write(obj / provenance.BUILD, {"id": token, "source": old, "native": hashes,
                                                      "raw": provenance.raw_digest(obj, hashes)})
            state = {"source": old, "diff": "native/Shell/Main.cpp\ndocs/x.md", "tree": True}
            stack.enter_context(patch.object(provenance, "source", side_effect=lambda _: state["source"]))
            stack.enter_context(patch.object(provenance, "matches_tree", side_effect=lambda *_: state["tree"]))
            git_calls = []
            stack.enter_context(patch.object(provenance, "git", side_effect=lambda *a: git_calls.append(a) or state["diff"]))

            def status():
                return provenance.native_state(obj, [pane], [server], Path(temp))[0]

            self.assertEqual(status(), "current")
            # Rebuilt outputs on an unchanged HEAD are stale too.
            pane.write_bytes(b"pane drift")
            self.assertEqual(status(), "stale")
            pane.write_bytes(b"pane 1")
            # A full build made from a dirty checkout is never refreshed, even once the checkout is clean.
            clean_stamp = provenance.read(obj / provenance.BUILD)
            provenance.write(obj / provenance.BUILD, {**clean_stamp, "source": {**old, "fennDirty": True}})
            state["source"] = {**old, "fennRevision": "d" * 40}
            self.assertEqual(status(), "unusable")
            provenance.write(obj / provenance.BUILD, clean_stamp)
            new = {**old, "fennRevision": "d" * 40}
            state["source"] = new
            self.assertEqual(status(), "stale")
            for diff in ("native/Shell/Main.cpp\nscripts/Build-FennDev.ps1", "patches/0001-fenn-winui-pane.patch", None):
                state["diff"] = diff
                self.assertEqual(status(), "unusable", diff)
            state["diff"] = "native/WinUIPane/A.cpp\ndocs/x.md\ntests/t.py"
            status()
            # A rename out of a protected path must report its source, so renames are not collapsed.
            self.assertIn("--no-renames", git_calls[-1])
            for changed in ({"fennDirty": True}, {"firefoxTree": "e" * 40}, {"fennRevision": "unknown"}):
                state["source"] = {**new, **changed}
                self.assertEqual(status(), "unusable", changed)
            state["source"] = new
            state["tree"] = False
            self.assertEqual(status(), "unusable")
            state["tree"] = True
            (obj / "dist/bin/fenn.exe").write_bytes(b"firefox changed")
            self.assertEqual(status(), "unusable")
            (obj / "dist/bin/fenn.exe").write_bytes(b"firefox")
            server.write_bytes(b"other server")
            self.assertEqual(status(), "unusable")
            server.write_bytes(b"server")

            # A rebuild is recorded only if the checkout did not move while it ran.
            pane.write_bytes(b"pane 2")
            ticket = obj / "ticket.json"
            provenance.write(ticket, {"source": old})
            with self.assertRaisesRegex(SystemExit, "changed during"):
                provenance.native_restamp(obj, ticket, [pane], [server], Path(temp))
            provenance.write(ticket, {"source": new})
            provenance.native_restamp(obj, ticket, [pane], [server], Path(temp))
            recorded = provenance.read(obj / provenance.BUILD)
            self.assertEqual((recorded["id"], recorded["source"], recorded["native"]), (token, new, {
                pane.name: sha(pane), server.name: sha(server)}))
            self.assertEqual(status(), "current")
            self.assertEqual(provenance.refresh_token(obj, Path(temp)), token)
            # Only rebuilt outputs are re-hashed; the validated raw digest and fixed hashes are kept.
            self.assertEqual((recorded["raw"], recorded["native"][server.name]),
                             (provenance.raw_digest(obj, hashes), hashes[server.name]))
            # Firefox-built outputs changing after validation must not be re-hashed into the record.
            pane.write_bytes(b"pane 3")
            provenance.write(ticket, {"source": new})
            validate = provenance.native_state

            def validate_then_change(*args):
                result = validate(*args)
                server.write_bytes(b"server swapped after validation")
                (obj / "dist/bin/fenn.exe").write_bytes(b"firefox swapped after validation")
                return result

            with patch.object(provenance, "native_state", side_effect=validate_then_change):
                provenance.native_restamp(obj, ticket, [pane], [server], Path(temp))
            after = provenance.read(obj / provenance.BUILD)
            self.assertEqual((after["raw"], after["native"][server.name], after["native"][pane.name]),
                             (recorded["raw"], hashes[server.name], sha(pane)))
            self.assertEqual(status(), "unusable")

    def test_native_rebuild_scripts_invalidate_the_shellcore_archive_before_any_link(self):
        # Text contract: the PowerShell cannot run here. Cargo reuses a hard-linked archive in deps/
        # (an in-place edit changes both names), so deleting the public library is not enough, and
        # the pane, shell and engine link all link the same library.
        def read(path):
            return (ROOT / path).read_text(encoding="utf-8")

        environment = read("scripts/Enter-DevEnvironment.ps1")
        helper = environment[environment.index("function Clear-ShellCoreBuild"):]
        self.assertIn("& $cargo clean --offline --locked --package fenn-shell-core --release --target x86_64-pc-windows-msvc", helper)
        self.assertIn("$cargo = if ($env:CargoExe) { $env:CargoExe } else { 'cargo' }", helper)
        self.assertIn("$env:CARGO_TARGET_DIR = $coreTarget", helper)
        self.assertIn("$env:CARGO_BUILD_BUILD_DIR = $coreTarget", helper)
        self.assertNotIn("CARGO_BUILD_BUILD_DIR = $null", helper)
        self.assertIn("if ($LASTEXITCODE) { throw", helper)
        self.assertIn("Remove-Item -LiteralPath $coreLib -Force }", helper)
        self.assertIn('throw "Could not remove the stale ShellCore library', helper)
        self.assertNotIn("SilentlyContinue", helper)
        for path, first_build in (("scripts/Build-WinUIPane.ps1", "FennPane.vcxproj"),
                                  ("scripts/Build-FennShellMilestone.ps1", "FennShell.vcxproj")):
            script = read(path)
            self.assertIn("if ($Rebuild) { Clear-ShellCoreBuild }", script, path)
            self.assertLess(script.index("Clear-ShellCoreBuild"), script.index(first_build), path)
            self.assertIn("$target", script[script.index(first_build):][:300], path)
        # Package-Fenn rebuilds the pane first and stages only after the last link; inherited
        # test switches are cleared for every step.
        package_script = read("scripts/Package-Fenn.ps1")
        steps = package_script.index("Build-WinUIPane.ps1', '-Rebuild'")
        self.assertLess(steps, package_script.index("Build-FennShellMilestone.ps1', '-Rebuild', '-Stage'"))
        # The cleaned target, triple and profile are the ones the projects build and link.
        for path in ("native/Shell/FennShell.vcxproj", "native/WinUIPane/FennPane.vcxproj"):
            project = read(path)
            for fragment in ("build" + chr(92) + "shell-core" + chr(92), "x86_64-pc-windows-msvc", "--release"):
                self.assertIn(fragment, project, path)
        self.assertIn("fenn_shell_core.lib", read("native/Shell/FennShell.vcxproj"))
        self.assertIn('name = "fenn-shell-core"', read("native/ShellCore/Cargo.toml"))

    def test_build_patch_and_package_recipe_must_match_the_actual_firefox_tree(self):
        provenance = load("BuildProvenance")
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            firefox = root / "upstream/firefox"
            firefox.mkdir(parents=True)
            def git(cwd, *args):
                return subprocess.check_output(["git", "-C", str(cwd), "-c", "user.name=test",
                                                "-c", "user.email=test@localhost", *args])

            for repo in (root, firefox):
                git(repo, "init", "--quiet")
                git(repo, "commit", "--quiet", "--allow-empty", "-m", "base")
            pin = git(firefox, "rev-parse", "HEAD").decode().strip()
            provenance.write(root / "configs/toolchain-baseline.json", {"firefox": {"commit": pin}})
            manifest = firefox / "package-manifest.in"
            manifest.write_bytes(b"recipe A\n")
            git(firefox, "add", manifest.name)
            patches = root / "patches"
            patches.mkdir()
            exported = patches / "0001-fenn-winui-pane.patch"
            exported.write_bytes(git(firefox, "diff", "--cached", "--binary"))
            source = provenance.source(root)
            self.assertEqual(source["fennRevision"], git(root, "rev-parse", "HEAD").decode().strip())
            exported.write_bytes(exported.read_bytes().replace(b"+recipe A", b"+recipe B"))
            self.assertEqual(provenance.source(root)["fennRevision"], "unknown")
            self.assertTrue(provenance.matches_tree(firefox, source["firefoxTree"]))
            manifest.write_bytes(b"local packaging recipe\n")
            self.assertFalse(provenance.matches_tree(firefox, source["firefoxTree"]))


if __name__ == "__main__":
    unittest.main()
