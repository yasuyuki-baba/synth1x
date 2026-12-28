"""Launch the installed AUv3 host on a disposable iOS simulator and check its panel."""

import json
from pathlib import Path
import plistlib
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build/iplug-auv3-simulator"
RESULTS = BUILD / "screenshots"


def simctl(*args, timeout=90, **kwargs):
    return subprocess.run(["xcrun", "simctl", *args], timeout=timeout, check=True, **kwargs)


def device(family):
    # Reuse a supported device/runtime pairing, never the user's simulator data.
    output = simctl("list", "devices", "available", "--json", capture_output=True).stdout
    devices = json.loads(output)["devices"]
    runtimes = [key for key in devices if ".iOS-" in key]
    for runtime in sorted(runtimes, key=lambda key: list(map(int, key.split("-")[1:])), reverse=True):
        for model in devices[runtime]:
            if model["name"].startswith(family) and model.get("deviceTypeIdentifier"):
                print(f'Testing {model["name"]} on {runtime}', flush=True)
                return model["deviceTypeIdentifier"], runtime
    raise RuntimeError(f"Install an iOS Simulator runtime with an available {family} model")


def capture(family):
    app = BUILD / "Synth1X/Release-iphonesimulator/Synth1XApple.app"
    with (app / "Info.plist").open("rb") as info:
        bundle = plistlib.load(info)["CFBundleIdentifier"]
    RESULTS.mkdir(parents=True, exist_ok=True)
    png = RESULTS / f"{family}.png"
    png.unlink(missing_ok=True)
    udid = simctl("create", f"Synth1X-{family}", *device(family),
                  capture_output=True, text=True).stdout.strip()
    try:
        simctl("bootstatus", udid, "-b", timeout=240)
        simctl("install", udid, app)
        time.sleep(3)  # Allow registration of the embedded AUv3 before discovery.
        simctl("launch", udid, bundle)
        # Remote AU discovery, audio initialization and rendering are asynchronous.
        for delay in (8, 10, 15):
            time.sleep(delay)
            simctl("io", udid, "screenshot", png)
            if subprocess.run([BUILD / "check-screen", png], timeout=15).returncode == 0:
                return
        raise RuntimeError(f"No Synth1X panel detected on {family}")
    except Exception:
        with (RESULTS / f"{family}.log").open("w") as log:
            subprocess.run(["xcrun", "simctl", "spawn", udid, "log", "show", "--last", "2m",
                            "--style", "compact", "--predicate",
                            'process BEGINSWITH "Synth1X" OR eventMessage CONTAINS "Synth1X"'],
                           stdout=log, stderr=subprocess.STDOUT, timeout=60)
        raise
    finally:
        subprocess.run(["xcrun", "simctl", "shutdown", udid], timeout=60)
        simctl("delete", udid)


if __name__ == "__main__":
    if sys.argv[1:] not in (["iPad"], ["iPhone"]):
        sys.exit("Usage: python3 tools/smoke_auv3_simulator.py iPad|iPhone")
    subprocess.run(["xcrun", "--sdk", "macosx", "swiftc", ROOT / "tests/native/CheckAUv3Screen.swift",
                    "-o", BUILD / "check-screen"], check=True)
    capture(sys.argv[1])
