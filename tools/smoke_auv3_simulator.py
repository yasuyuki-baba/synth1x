"""Launch the installed AUv3 host on a disposable iOS simulator and check its panel."""

from array import array
import json
import math
from pathlib import Path
import plistlib
import struct
import subprocess
import sys
import time
import wave

from smoke_auv3_files import check_files

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build/iplug-auv3-simulator"
RESULTS = BUILD / "screenshots"


def simctl(*args, timeout=180, **kwargs):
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


def await_file(directory, name):
    for _ in range(80):
        error = directory / "failure.txt"
        if error.is_file():
            raise RuntimeError(error.read_text())
        if (directory / name).is_file():
            return directory / name
        time.sleep(0.5)
    raise RuntimeError(f"Timed out waiting for {name}")


def check_audio(family, raw, source="midi"):
    # The simulator writes 320 planar stereo blocks, 256 frames per channel.
    samples = array("f", raw)
    if len(samples) != 320 * 512 or not all(map(math.isfinite, samples)):
        raise RuntimeError("Incomplete or non-finite AUv3 render")
    stereo = [array("f"), array("f")]
    for offset in range(0, len(samples), 512):
        for i, channel in enumerate(stereo):
            channel.extend(samples[offset + i * 256:offset + (i + 1) * 256])

    with wave.open(str(RESULTS / f"{family}-{source}.wav"), "wb") as wav:
        wav.setparams((2, 2, 48000, 0, "NONE", "not compressed"))
        pcm = array("h", (round(32767 * min(1, max(-1, v))) for pair in zip(*stereo) for v in pair))
        wav.writeframes(pcm.tobytes())

    def rms(values):
        return math.sqrt(sum(v * v for v in values) / len(values))

    for side, channel in zip(("left", "right"), stereo):
        # Note On at block 32, Off at 128. Leave room for the Init delay tail.
        quiet = rms(channel[:32 * 256])
        held = rms(channel[48 * 256:128 * 256])
        tail = rms(channel[240 * 256:])
        print(f"{family} {source} {side} RMS before={quiet:.7f} held={held:.7f} released={tail:.7f}", flush=True)
        if quiet > 1e-5 or held < 1e-3 or tail > held * 0.1:
            raise RuntimeError(f"Unexpected {source} response on {side} channel")


def portrait_targets(directory):
    frame = json.loads((directory / "portrait-frame.json").read_bytes())
    targets = subprocess.check_output([BUILD / "touch-targets", *map(str, frame[:4])], timeout=10)
    return json.loads(targets), frame[4:]


def check_synth_tabs(udid, family, points, screen):
    def check(tab, *gesture):
        subprocess.run(["axe", *gesture, "--udid", udid], check=True, timeout=30)
        time.sleep(0.8)
        suffix = tab.lower().replace("/", "-")
        png = RESULTS / f"{family}-synth-{gesture[0]}-{suffix}.png"
        simctl("io", udid, "screenshot", png)
        position = [str(v / dimension) for v, dimension in zip(points[tab], screen)]
        subprocess.run([BUILD / "check-screen", png, "synth-tab", *position], check=True, timeout=15)

    for tab in ("OSC", "Filter/Amp", "Voice", "Mod", "FX", "All"):
        x, y = points[tab]
        check(tab, "tap", "-x", str(x), "-y", str(y))

    # Neither endpoint is the expected page. A tap cannot pass for a swipe.
    left, y = points["Filter/Amp"]
    right, _ = points["Voice"]
    for tab, start, end in (("OSC", right, left), ("All", left, right)):
        check(tab, "swipe", "--start-x", str(start), "--start-y", str(y),
              "--end-x", str(end), "--end-y", str(y))


def check_keyboard(udid, family, directory, points, screen):
    def input_at(target, *flags):
        x, y = points[target]
        subprocess.run(["axe", "touch" if flags else "tap", "-x", str(x), "-y", str(y),
                        *flags, "--udid", udid], check=True, timeout=30)
        time.sleep(0.8)

    await_file(directory, "key-ready")
    input_at("show")
    position = [str(v / dimension) for v, dimension in zip(points["key"], screen)]
    for direction in ("down", "up"):
        if direction == "up":
            await_file(directory, "key-held")
        input_at("key", f"--{direction}")
        name = f"key-{direction}"
        png = RESULTS / f"{family}-{name}.png"
        simctl("io", udid, "screenshot", png)
        subprocess.run([BUILD / "check-screen", png, name, *position], check=True, timeout=15)
        (directory / name).touch()
    check_audio(family, await_file(directory, "keyboard.f32").read_bytes(), "keyboard")
    input_at("hide")


def check_page(udid, png, page, orientation):
    # Discovery and audio initialization take longer than switching tabs.
    for delay in ((8, 10, 15) if page == "Synth" else (1, 2, 4)):
        time.sleep(delay)
        simctl("io", udid, "screenshot", png)
        # Normalize the native framebuffer after UIKit confirms landscape.
        if orientation == "landscape":
            with png.open("rb") as image:
                width, height = struct.unpack(">II", image.read(24)[16:24])
            if width < height:
                subprocess.run(["sips", "-r", "90", png], check=True, timeout=30)
        result = subprocess.run([BUILD / "check-screen", png, page], timeout=15)
        if result.returncode == 0:
            return
    raise RuntimeError(f"No {orientation} {page} panel detected in {png.name}")


def check_editor(udid, family, directory):
    for orientation in ("portrait", "landscape"):
        suffix = "" if orientation == "portrait" else "-landscape"
        png = RESULTS / f"{family}{suffix}.png"
        try:
            if orientation == "landscape":
                # Windowed iPadOS rejects rotation requests from the app itself.
                subprocess.run(["axe", "rotate", "left", "--timeout", "15", "--udid", udid],
                               check=True, timeout=60)
            size = await_file(directory, f"{orientation}.txt").read_text()
            print(f"{family} {orientation} editor size: {size}", flush=True)
        except Exception:
            simctl("io", udid, "screenshot", png)
            raise
        check_page(udid, png, "Synth", orientation)
        if orientation == "portrait":
            points, screen = portrait_targets(directory)
            check_keyboard(udid, family, directory, points, screen)
            check_synth_tabs(udid, family, points, screen)
        for page in ("MIDI", "Library"):
            (directory / f"{orientation}-{page.lower()}").touch()
            check_page(udid, RESULTS / f"{family}{suffix}-{page.lower()}.png", page, orientation)


def capture(family):
    app = BUILD / "Synth1X/Release-iphonesimulator/Synth1X.app"
    with (app / "Info.plist").open("rb") as info:
        bundle = plistlib.load(info)["CFBundleIdentifier"]
    RESULTS.mkdir(parents=True, exist_ok=True)
    for path in RESULTS.glob(f"{family}*"):
        path.unlink()
    udid = simctl("create", f"Synth1X-{family}", *device(family),
                  capture_output=True, text=True).stdout.strip()
    try:
        simctl("bootstatus", udid, "-b", timeout=420)
        simctl("install", udid, app, timeout=300)
        time.sleep(3)  # Allow registration of the embedded AUv3 before discovery.
        container = Path(simctl("get_app_container", udid, bundle, "data",
                                capture_output=True, text=True).stdout.strip())
        directory = container / "Library/Caches"
        directory.mkdir(parents=True, exist_ok=True)
        documents = container / "Documents"
        documents.mkdir(exist_ok=True)
        fixture = (ROOT / "tests/native/patches/0-tone.sy1").read_bytes()
        (documents / "Demo.sy1").write_bytes(fixture)
        simctl("launch", udid, bundle, "--check-rotation", "--check-startup-retry",
               "-AppleLanguages", "(en)", timeout=240)
        try:
            retry = await_file(directory, "retry-point.json")
            time.sleep(0.8)  # Let the launch animation and any relayout finish.
            x, y = json.loads(retry.read_bytes())
            print(f"{family} tapping Retry at {x}, {y}", flush=True)
            subprocess.run(["axe", "tap", "-x", str(x), "-y", str(y), "--udid", udid],
                           check=True, timeout=30)
            check_editor(udid, family, directory)
            # Leave the empty-library screenshots above unchanged. Return to
            # portrait so AXe's taps use the host's recorded screen coordinates.
            subprocess.run(["axe", "rotate", "right", "--timeout", "15", "--udid", udid],
                           check=True, timeout=60)
            check_page(udid, RESULTS / f"{family}-files-start.png", "Library", "portrait")
            targets, screen = portrait_targets(directory)
            library = Path((directory / "library-path.txt").read_text())
            check_files(udid, family, documents, library, RESULTS, targets, screen, fixture)
        finally:
            # Render in a fresh host with the same installed AU, independent of UI success.
            (directory / "failure.txt").unlink(missing_ok=True)
            simctl("launch", "--terminate-running-process", udid, bundle, "--check-midi", timeout=120)
            check_audio(family, await_file(directory, "midi.f32").read_bytes())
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
