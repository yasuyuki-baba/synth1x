"""Sign and export one AUv3 app on a disposable Mac. No App Store API key required."""

import argparse
import base64
from contextlib import contextmanager, ExitStack
from datetime import datetime, timezone
import os
from pathlib import Path
import plistlib
import re
import secrets
import shlex
import subprocess
import tempfile
import uuid


def require(condition, message):
    if not condition:
        raise SystemExit(message)


def validate_version_and_build(version, build):
    require(re.fullmatch(r"(?:0|[1-9][0-9]*)(?:\.(?:0|[1-9][0-9]*)){2}", version)
            and version != "0.0.0", "Use a numeric release version such as 1.0.0")
    major, minor, patch = map(int, version.split("."))
    require(major <= 65535 and minor <= 255 and patch <= 255, "Version exceeds the plugin version range")
    require(re.fullmatch(r"[1-9][0-9]{0,3}", build), "Use a build number from 1 to 9999")


def validate_inputs(version, build, team, app_id):
    validate_version_and_build(version, build)
    require(re.fullmatch(r"[A-Z0-9]{10}", team), "Set APPLE_TEAM_ID to the Apple team identifier")
    require(re.fullmatch(r"[a-zA-Z0-9-]+(?:\.[a-zA-Z0-9-]+)+", app_id),
            "Set SYNTH1X_APP_ID to the registered app bundle ID")


def check_host_audio(entitlements, *, required, source):
    if required:
        require(entitlements.get("inter-app-audio") is True, f"Missing inter-app-audio in {source}")
    else:
        require("inter-app-audio" not in entitlements, f"Unexpected inter-app-audio in {source}")


def profile_id(profile, platform, team, app_id, bundle):
    entitlements = profile["Entitlements"]
    identity = entitlements.get("application-identifier") or entitlements.get("com.apple.application-identifier")
    require(team in profile["TeamIdentifier"] and
            any(identity == f"{prefix}.{bundle}" for prefix in profile["ApplicationIdentifierPrefix"]),
            f"Wrong team or bundle ID in the profile for {bundle}")
    require(("iOS" if platform == "ios" else "OSX") in profile["Platform"],
            f"Wrong platform in the profile for {bundle}")
    require(profile["ExpirationDate"].replace(tzinfo=timezone.utc) > datetime.now(timezone.utc),
            f"Expired profile for {bundle}")
    require(not profile.get("ProvisionedDevices") and not profile.get("ProvisionsAllDevices")
            and not entitlements.get("get-task-allow") and not entitlements.get("com.apple.security.get-task-allow"),
            f"Use an App Store distribution profile for {bundle}")
    if platform == "ios":
        require(f"group.{app_id}" in entitlements.get("com.apple.security.application-groups", []),
                f"Missing shared App Group for {bundle}")
        # Profiles are allowlists. The extension can leave an allowed capability unused.
        if bundle == app_id:
            check_host_audio(entitlements, required=True, source=f"the profile for {bundle}")
    return str(uuid.UUID(profile["UUID"])).upper()


def export_options(team, profiles, platform):
    options = {
        "method": "app-store-connect",
        "destination": "export",
        "teamID": team,
        "signingStyle": "manual",
        "signingCertificate": "Apple Distribution",
        "provisioningProfiles": profiles,
        "manageAppVersionAndBuildNumber": False,
    }
    if platform == "macos":
        options["installerSigningCertificate"] = "Mac Installer Distribution"
    return options


def check_archive(archive, platform, app_id, version, build):
    contents = "Contents" if platform == "macos" else ""
    app = archive / "Products/Applications/Synth1X.app"
    unit = app / contents / "PlugIns/Synth1XUnit.appex"
    for path, identifier in ((app, app_id), (unit, app_id + ".AUv3")):
        info = plistlib.loads((path / contents / "Info.plist").read_bytes())
        require(info["CFBundleIdentifier"] == identifier and info["CFBundleShortVersionString"] == version
                and info["CFBundleVersion"] == build, f"Unexpected bundle ID or version in {path.name}")
        if path == unit:
            components = info["NSExtension"]["NSExtensionAttributes"]["AudioComponents"]
            expected = {"type": "aumu", "manufacturer": "BABA", "subtype": "Sy1X" if platform == "macos" else "S1X3"}
            require(len(components) == 1 and all(components[0].get(k) == v for k, v in expected.items()),
                    f"Incorrect Audio Unit identity for {platform}")
        subprocess.run(["codesign", "--verify", "--strict", path], check=True)
        signed = plistlib.loads(subprocess.check_output(["codesign", "-d", "--entitlements", "-", "--xml", path]))
        if platform == "ios":
            require(f"group.{app_id}" in signed.get("com.apple.security.application-groups", []),
                    f"Missing signed App Group in {path.name}")
            check_host_audio(signed, required=path == app, source=f"the signature of {path.name}")
        else:
            require(signed.get("com.apple.security.app-sandbox"), f"Missing sandbox in {path.name}")
            if path == unit:
                for key in ("com.apple.security.files.user-selected.read-write",
                            "com.apple.security.files.bookmarks.app-scope"):
                    require(signed.get(key) is True, f"Missing {key} in the signature of {path.name}")


@contextmanager
def signing_keychain(work, p12, password):
    keychain = str(work / "signing.keychain-db")
    key = secrets.token_hex(32)
    original = shlex.split(subprocess.check_output(["security", "list-keychains", "-d", "user"], text=True))

    def security(*args):
        # Never include the command line (which can contain passwords) in a failure.
        result = subprocess.run(["security", *args], stdout=subprocess.DEVNULL)
        require(result.returncode == 0, f"security {args[0]} failed")

    with ExitStack() as cleanup:
        security("create-keychain", "-p", key, keychain)
        cleanup.callback(security, "delete-keychain", keychain)
        cleanup.callback(security, "list-keychains", "-d", "user", "-s", *original)
        security("set-keychain-settings", "-lut", "3600", keychain)
        security("unlock-keychain", "-p", key, keychain)
        p12_path = work / "store.p12"
        p12_path.write_bytes(p12)
        security("import", str(p12_path), "-k", keychain, "-P", password,
                 "-T", "/usr/bin/codesign", "-T", "/usr/bin/productbuild")
        p12_path.unlink()
        security("set-key-partition-list", "-S", "apple-tool:,apple:", "-s", "-k", key, keychain)
        security("list-keychains", "-d", "user", "-s", keychain, *original)
        yield


def export(platform, version, build):
    team = os.environ.get("APPLE_TEAM_ID", "")
    app_id = os.environ.get("SYNTH1X_APP_ID", "")
    validate_inputs(version, build, team, app_id)
    # Do not pass signing secrets through to CMake, Xcode or any build phase.
    credentials = {}
    for name in ("STORE_P12_BASE64", "STORE_P12_PASSWORD", "APP_PROFILE_BASE64", "UNIT_PROFILE_BASE64"):
        value = os.environ.pop(name, "")
        require(value, f"Set {name} in the apple-store-{platform} environment")
        credentials[name] = base64.b64decode("".join(value.split()), validate=True) if name.endswith("_BASE64") else value

    workdir = Path.cwd() / f"build/iplug-auv3-{platform}-store"
    profiles_dir = Path.home() / "Library/Developer/Xcode/UserData/Provisioning Profiles"
    profiles_dir.mkdir(parents=True, exist_ok=True)
    suffix = ".mobileprovision" if platform == "ios" else ".provisionprofile"
    profiles = {}
    with tempfile.TemporaryDirectory() as temp, ExitStack() as cleanup:
        work = Path(temp)
        for name, bundle in (("APP", app_id), ("UNIT", app_id + ".AUv3")):
            data = credentials[f"{name}_PROFILE_BASE64"]
            decoded = subprocess.check_output(["security", "cms", "-D"], input=data)
            identifier = profile_id(plistlib.loads(decoded), platform, team, app_id, bundle)
            path = profiles_dir / (identifier + suffix)
            with path.open("xb") as f:
                cleanup.callback(path.unlink, missing_ok=True)
                f.write(data)
            profiles[bundle] = identifier
        cleanup.enter_context(signing_keychain(work, credentials["STORE_P12_BASE64"], credentials["STORE_P12_PASSWORD"]))
        subprocess.run(["bash", "tools/build_auv3.sh", platform, "--store"], check=True, umask=0o022,
                       env=dict(os.environ, SYNTH1X_RELEASE_TAG=f"v{version}", SYNTH1X_APP_BUILD=build,
                                SYNTH1X_APP_PROFILE=profiles[app_id], SYNTH1X_UNIT_PROFILE=profiles[app_id + ".AUv3"]))
        archive = workdir / "Synth1X.xcarchive"
        check_archive(archive, platform, app_id, version, build)
        options = work / "ExportOptions.plist"
        options.write_bytes(plistlib.dumps(export_options(team, profiles, platform)))
        output = workdir / "export"
        subprocess.run(["xcodebuild", "-exportArchive", "-archivePath", archive,
                        "-exportPath", output, "-exportOptionsPlist", options], check=True, umask=0o022)
        packages = list(output.glob("*.ipa" if platform == "ios" else "*.pkg"))
        require(len(packages) == 1, f"Expected one exported package in {output}")
        package = packages[0]
        require(package.is_file() and not package.is_symlink() and package.stat().st_size,
                f"Invalid exported package {package}")
        if platform == "macos":
            subprocess.run(["pkgutil", "--check-signature", package], check=True)
        return package


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("platform", choices=("ios", "macos"))
    parser.add_argument("version")
    parser.add_argument("build_number")
    args = parser.parse_args()
    os.umask(0o077)
    package = export(args.platform, args.version, args.build_number)
    if "GITHUB_OUTPUT" in os.environ:
        with open(os.environ["GITHUB_OUTPUT"], "a") as output:
            print(f"path={package}", file=output)
