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
    return {
        "TeamIdentifier": [TEAM],
        "ApplicationIdentifierPrefix": [TEAM],
        "Platform": ["iOS" if ios else "OSX"],
        "UUID": "00000000-0000-0000-0000-00000000000" + ("1" if bundle == APP else "2"),
        "ExpirationDate": datetime(2099, 1, 1),
        "Entitlements": {
            ("application-identifier" if ios else "com.apple.application-identifier"): TEAM + "." + bundle,
            "com.apple.security.application-groups": ["group." + APP] if ios else [],
        },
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
                       {"ProvisionsAllDevices": True}, {"Entitlements": {"application-identifier": TEAM + "." + APP}}]:
            with self.subTest(change=change), self.assertRaises(SystemExit):
                release.profile_id({**profile("ios", APP), **change}, "ios", TEAM, APP, APP)
        with self.assertRaises(SystemExit):
            release.profile_id(profile("ios", APP), "ios", TEAM, APP, APP + ".AUv3")

    def test_export_and_cleanup(self):
        for platform, fail in [("ios", False), ("macos", False), ("ios", True)]:
            with self.subTest(platform=platform, fail=fail), tempfile.TemporaryDirectory() as temp:
                self.exercise_export(Path(temp), platform, fail)

    def exercise_export(self, home, platform, fail):
        app = profile(platform, APP)
        unit = profile(platform, APP + ".AUv3")
        calls = []

        def output(args, **kwargs):
            if args[0] == "codesign":
                return plistlib.dumps({"com.apple.security.app-sandbox": True,
                                       "com.apple.security.application-groups": ["group." + APP]})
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
                bundle = products / ("Synth1X AUv3.app" if platform == "macos" else "Synth1X.app")
                for identifier in (APP, APP + ".AUv3"):
                    folder = bundle / contents
                    folder.mkdir(parents=True)
                    (folder / "Info.plist").write_bytes(plistlib.dumps({
                        "CFBundleIdentifier": identifier, "CFBundleShortVersionString": "1.2.3",
                        "CFBundleVersion": "42",
                    }))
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
                (folder / ("Synth1X.ipa" if platform == "ios" else "Synth1X AUv3.pkg")).write_bytes(b"test")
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
            else:
                result = release.export(platform, "1.2.3", "42")
                self.assertEqual(result.suffix, ".ipa" if platform == "ios" else ".pkg")
        self.assertEqual(calls[-2:], [["security", "list-keychains"], ["security", "delete-keychain"]])
        self.assertEqual(["xcodebuild", "-exportArchive"] in calls, not fail)
        self.assertEqual(list(home.rglob("*.mobileprovision")) + list(home.rglob("*.provisionprofile")), [])


if __name__ == "__main__":
    unittest.main()
