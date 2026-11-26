"""Keeps shared build options aligned and the host trial development-only."""
import json
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[1]
DEV_RUST = json.loads((ROOT / "configs/toolchain-baseline.json").read_text(encoding="utf-8"))["rust"]
DEVELOPMENT_ONLY = {"ac_add_options --enable-fenn-development-native-host",
                    "ac_add_options --enable-debug-symbols",
                    f"export RUSTUP_TOOLCHAIN={DEV_RUST}"}
RELEASE_ONLY = {"ac_add_options --disable-debug-symbols",
                "ac_add_options --enable-release", "ac_add_options MOZ_PGO=1",
                "ac_add_options --enable-lto=cross", "export RUSTUP_TOOLCHAIN=1.95.0"}


def options(name):
    lines = (ROOT / "configs" / name).read_text(encoding="utf-8").splitlines()
    directives = ("ac_add_options ", "mk_add_options ", "export ")
    return [line.strip() for line in lines if line.lstrip().startswith(directives)]


def objdir(lines):
    found = [line.split("=", 1)[1] for line in lines if line.startswith("mk_add_options MOZ_OBJDIR=")]
    assert len(found) == 1, found
    return found[0]


class ReleaseMozconfigTests(unittest.TestCase):
    def test_release_repeats_every_development_option(self):
        development, release = options("mozconfig"), options("mozconfig.release")
        shared = [line for line in development if not line.startswith("mk_add_options MOZ_OBJDIR=") and line not in DEVELOPMENT_ONLY]
        self.assertEqual([line for line in shared if line not in release], [])

    def test_release_adds_only_the_optimizations(self):
        development, release = options("mozconfig"), options("mozconfig.release")
        extra = {line for line in release if line not in development
                 and not line.startswith("mk_add_options MOZ_OBJDIR=")}
        self.assertEqual(extra, RELEASE_ONLY)

    def test_native_host_trial_is_development_only(self):
        self.assertTrue(DEVELOPMENT_ONLY.issubset(options("mozconfig")))
        self.assertTrue(DEVELOPMENT_ONLY.isdisjoint(options("mozconfig.release")))

    def test_macos_repeats_the_identity_and_service_options(self):
        shared = {"ac_add_options --enable-application=browser",
                  "ac_add_options --with-branding=browser/branding/fenn",
                  "ac_add_options MOZ_APP_REMOTINGNAME=fenn", "ac_add_options --with-app-name=fenn",
                  "ac_add_options --disable-updater", "ac_add_options --disable-crashreporter",
                  "ac_add_options --enable-optimize"}
        self.assertTrue(shared.issubset(options("mozconfig")))
        self.assertTrue(shared.issubset(options("mozconfig.macos")))
        self.assertTrue(DEVELOPMENT_ONLY.isdisjoint(options("mozconfig.macos")))
        self.assertEqual(objdir(options("mozconfig.macos")), "@TOPSRCDIR@/../../build/firefox")

    def test_release_builds_into_its_own_objdir(self):
        self.assertEqual(objdir(options("mozconfig")), "@TOPSRCDIR@/../../build/firefox")
        self.assertEqual(objdir(options("mozconfig.release")), "@TOPSRCDIR@/../../build/firefox-release")


if __name__ == "__main__":
    unittest.main()
