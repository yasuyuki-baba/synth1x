"""Exercise the Store export with synthetic profiles and no Apple credentials."""

import base64
from datetime import datetime
import os
from pathlib import Path
import plistlib
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import release_auv3 as release


TEAM = "123456789A"
APP = "com.example.synth"


def profile(platform, bundle):
    ios = platform == "ios"
    entitlements = {
        ("application-identifier" if ios else "com.apple.application-identifier"): TEAM + "." + bundle,
        "com.apple.security.application-groups": ["group." + APP] if ios else [],
    }
    if ios and bundle == APP:
        entitlements["inter-app-audio"] = True
    return {
        "TeamIdentifier": [TEAM],
        "ApplicationIdentifierPrefix": [TEAM],
        "Platform": ["iOS" if ios else "OSX"],
        "UUID": "00000000-0000-0000-0000-00000000000" + ("1" if bundle == APP else "2"),
        "ExpirationDate": datetime(2099, 1, 1),
        "Entitlements": entitlements,
    }


class StoreRelease(unittest.TestCase):
    def test_version_and_build(self):
        release.validate_inputs("1.0.0", "42", TEAM, APP)
        for version, build in [("0.0.0", "42"), ("1.0.0-beta", "42"), ("01.2.3", "1"),
                               ("1.0.0", "0"), ("1.0.0", "01"), ("1.0.0", "10000"), ("1.256.0", "1")]:
            with self.subTest(version=version, build=build), self.assertRaises(SystemExit):
                release.validate_inputs(version, build, TEAM, APP)

    def test_reject_unusable_profiles(self):
        for change in [{"TeamIdentifier": ["ANOTHER"]}, {"Platform": ["OSX"]},
                       {"ExpirationDate": datetime(2000, 1, 1)}, {"ProvisionedDevices": ["device"]},
                       {"ProvisionsAllDevices": True},
                       {"Entitlements": {"application-identifier": TEAM + "." + APP, "inter-app-audio": True}}]:
            with self.subTest(change=change), self.assertRaises(SystemExit):
                release.profile_id({**profile("ios", APP), **change}, "ios", TEAM, APP, APP)
        with self.assertRaises(SystemExit):
            release.profile_id(profile("ios", APP), "ios", TEAM, APP, APP + ".AUv3")

    def test_host_audio_profile_permission(self):
        app = profile("ios", APP)
        del app["Entitlements"]["inter-app-audio"]
        for permission in (None, False, "true"):
            if permission is not None:
                app["Entitlements"]["inter-app-audio"] = permission
            with self.subTest(permission=permission), self.assertRaisesRegex(SystemExit, "inter-app-audio"):
                release.profile_id(app, "ios", TEAM, APP, APP)
        unit = profile("ios", APP + ".AUv3")
        unit["Entitlements"]["inter-app-audio"] = True
        self.assertEqual(release.profile_id(unit, "ios", TEAM, APP, APP + ".AUv3"), unit["UUID"])

    def test_export_and_cleanup(self):
        for platform, fail in [("ios", False), ("macos", False), ("ios", True)]:
            with self.subTest(platform=platform, fail=fail), tempfile.TemporaryDirectory() as temp:
                self.exercise_export(Path(temp), platform, fail)

    def test_archive_version_mismatch_stops_before_export(self):
        for bundle in (APP, APP + ".AUv3"):
            with self.subTest(bundle=bundle), tempfile.TemporaryDirectory() as temp:
                self.exercise_export(Path(temp), "ios", False, wrong_version=bundle)

    def test_wrong_platform_subtype_stops_before_export(self):
        for platform in ("ios", "macos"):
            with self.subTest(platform=platform), tempfile.TemporaryDirectory() as temp:
                self.exercise_export(Path(temp), platform, False, wrong_subtype=True)

    def test_wrong_host_audio_signature_stops_before_export(self):
        for claims in ((), (".app", ".appex")):
            with self.subTest(claims=claims), tempfile.TemporaryDirectory() as temp:
                self.exercise_export(Path(temp), "ios", False, audio_claims=claims)

    def test_missing_library_permission_stops_before_export(self):
        for key in ("com.apple.security.files.user-selected.read-write", "com.apple.security.files.bookmarks.app-scope"):
            with self.subTest(key=key), tempfile.TemporaryDirectory() as temp:
                self.exercise_export(Path(temp), "macos", False, missing_permission=key)

    def exercise_export(self, home, platform, fail, wrong_version=None, audio_claims=(".app",),
                        missing_permission=None, wrong_subtype=False):
        app = profile(platform, APP)
        unit = profile(platform, APP + ".AUv3")
        wrong_audio = platform == "ios" and audio_claims != (".app",)
        calls = []

        def output(args, **kwargs):
            if args[0] == "codesign":
                if platform == "macos":
                    extension = args[-1].suffix == ".appex"
                    filename = "Synth1XUnit.entitlements" if extension else "Sandbox.entitlements"
                    signed = plistlib.loads((Path(__file__).resolve().parents[1] / "Synth1X/apple" / filename).read_bytes())
                    if extension and missing_permission:
                        del signed[missing_permission]
                    return plistlib.dumps(signed)
                signed = {"com.apple.security.application-groups": ["group." + APP]}
                if args[-1].suffix in audio_claims:
                    signed["inter-app-audio"] = True
                return plistlib.dumps(signed)
            if args[1] == "list-keychains":
                return '"/original keychain"'
            self.assertEqual(args, ["security", "cms", "-D"])
            return kwargs["input"]

        def run(args, **kwargs):
            calls.append(args[:2])
            if args[0] == "bash":
                env = kwargs["env"]
                self.assertEqual(env["SYNTH1X_APP_PROFILE"], app["UUID"])
                self.assertEqual(env["SYNTH1X_UNIT_PROFILE"], unit["UUID"])
                self.assertEqual(env["SYNTH1X_RELEASE_TAG"], "v1.2.3")
                self.assertEqual(env["SYNTH1X_APP_BUILD"], "42")
                self.assertFalse(set(env).intersection(credentials))
                self.assertEqual(kwargs["umask"], 0o022)
                if fail:
                    raise subprocess.CalledProcessError(1, args)
                contents = "Contents" if platform == "macos" else ""
                products = home / f"build/iplug-auv3-{platform}-store/Synth1X.xcarchive/Products/Applications"
                bundle = products / "Synth1X.app"
                for identifier in (APP, APP + ".AUv3"):
                    folder = bundle / contents
                    folder.mkdir(parents=True)
                    info = {
                        "CFBundleIdentifier": identifier, "CFBundleVersion": "42",
                        "CFBundleShortVersionString": "9.9.9" if identifier == wrong_version else "1.2.3",
                    }
                    if identifier != APP:
                        subtype = "Sy1X" if (platform == "macos") != wrong_subtype else "S1X3"
                        component = {"type": "aumu", "manufacturer": "BABA", "subtype": subtype}
                        info["NSExtension"] = {"NSExtensionAttributes": {"AudioComponents": [component]}}
                    (folder / "Info.plist").write_bytes(plistlib.dumps(info))
                    bundle = folder / "PlugIns/Synth1XUnit.appex"
            elif args[0] == "xcodebuild":
                options = plistlib.loads(args[-1].read_bytes())
                self.assertEqual(options["method"], "app-store-connect")
                self.assertEqual(options["destination"], "export")
                self.assertFalse(options["manageAppVersionAndBuildNumber"])
                self.assertEqual(options["provisioningProfiles"], {APP: app["UUID"], APP + ".AUv3": unit["UUID"]})
                self.assertEqual("installerSigningCertificate" in options, platform == "macos")
                folder = args[args.index("-exportPath") + 1]
                folder.mkdir(parents=True)
                (folder / ("Synth1X.ipa" if platform == "ios" else "Synth1X.pkg")).write_bytes(b"test")
            return subprocess.CompletedProcess(args, 0)

        credentials = {"STORE_P12_BASE64": "ZmFrZQ==", "STORE_P12_PASSWORD": "fake",
                       "APP_PROFILE_BASE64": base64.b64encode(plistlib.dumps(app)).decode(),
                       "UNIT_PROFILE_BASE64": base64.b64encode(plistlib.dumps(unit)).decode()}
        with patch.dict(os.environ, APPLE_TEAM_ID=TEAM, SYNTH1X_APP_ID=APP, **credentials), \
                patch.object(Path, "home", return_value=home), patch.object(Path, "cwd", return_value=home), \
                patch.object(subprocess, "check_output", output), patch.object(subprocess, "run", run):
            if fail:
                with self.assertRaises(subprocess.CalledProcessError):
                    release.export(platform, "1.2.3", "42")
            elif wrong_version:
                with self.assertRaisesRegex(SystemExit, "Unexpected bundle ID or version"):
                    release.export(platform, "1.2.3", "42")
            elif wrong_subtype:
                with self.assertRaisesRegex(SystemExit, "Incorrect Audio Unit identity"):
                    release.export(platform, "1.2.3", "42")
            elif wrong_audio:
                with self.assertRaisesRegex(SystemExit, "inter-app-audio"):
                    release.export(platform, "1.2.3", "42")
            elif missing_permission:
                with self.assertRaisesRegex(SystemExit, missing_permission):
                    release.export(platform, "1.2.3", "42")
            else:
                result = release.export(platform, "1.2.3", "42")
                self.assertEqual(result.suffix, ".ipa" if platform == "ios" else ".pkg")
        self.assertEqual(calls[-2:], [["security", "list-keychains"], ["security", "delete-keychain"]])
        self.assertEqual(["xcodebuild", "-exportArchive"] in calls,
                         not (fail or wrong_version or wrong_subtype or wrong_audio or missing_permission))
        self.assertEqual(list(home.rglob("*.mobileprovision")) + list(home.rglob("*.provisionprofile")), [])


class ReleaseSource(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.repo = Path(temp.name)
        self.output = self.repo / "gha-output"
        self.tool = Path(__file__).resolve().parents[1] / "tools/resolve_auv3_release.py"
        self.git("init", "-q")
        self.git("config", "user.name", "Fixture")
        self.git("config", "user.email", "fixture@example.invalid")
        (self.repo / "tools").mkdir()
        (self.repo / "tools/release_auv3.py").write_text("# Fixture exporter\n")
        self.git("add", "tools")
        self.git("commit", "-qm", "Release")
        self.tag_sha = self.git("rev-parse", "HEAD")
        self.git("tag", "-a", "v1.2.3", "-m", "Release")
        self.git("commit", "--allow-empty", "-qm", "Advance main")
        self.main_sha = self.git("rev-parse", "HEAD")
        self.git("branch", "v1.2.3")  # Not the release commit.

    def git(self, *args):
        return subprocess.check_output(["git", *args], cwd=self.repo, text=True).strip()

    def invoke(self, destination, tag, version, build="42"):
        return subprocess.run(
            [sys.executable, self.tool, "--", destination, tag, version, build],
            cwd=self.repo, env={**os.environ, "GITHUB_OUTPUT": str(self.output)},
            capture_output=True, text=True,
        )

    def test_upload_pins_tag_commit_not_branch_or_main(self):
        result = self.invoke("upload", "v1.2.3", "")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(dict(line.split("=", 1) for line in self.output.read_text().splitlines()),
                         {"sha": self.tag_sha, "version": "1.2.3", "build": "42", "tag": "v1.2.3"})

    def test_untagged_test_export_uses_dispatch_commit(self):
        result = self.invoke("export", "", "1.0.0")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn(f"sha={self.main_sha}\n", self.output.read_text())
        self.assertIn("version=1.0.0\n", self.output.read_text())

    def test_rejects_invalid_release_inputs_before_emitting_outputs(self):
        for destination, tag, version, build, error in [
            ("upload", "", "1.0.0", "42", "Upload requires"),
            ("upload", "v1.2.3", "2.0.0", "42", "Leave the test version empty"),
            ("export", "v1.2.3-beta", "", "42", "stable"),
            ("upload", "v01.2.3", "", "42", "numeric"),
            ("upload", "v2.0.0", "", "42", "does not exist"),
            ("export", "", "1.0.0", "0", "build number"),
        ]:
            with self.subTest(tag=tag, version=version, build=build):
                result = self.invoke(destination, tag, version, build)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(error, result.stderr)
                self.assertFalse(self.output.exists())

    def test_rejects_tag_outside_dispatch_history(self):
        self.git("checkout", "-q", "--detach", self.tag_sha)
        self.git("commit", "--allow-empty", "-qm", "Side branch")
        self.git("tag", "v2.0.0")
        self.git("checkout", "-q", "--detach", self.main_sha)
        result = self.invoke("upload", "v2.0.0", "")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("not in main history", result.stderr)
        self.assertFalse(self.output.exists())


if __name__ == "__main__":
    unittest.main()
