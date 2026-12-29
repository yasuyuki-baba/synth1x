"""Exercise both real iOS document pickers on a disposable simulator."""

import json
import math
import subprocess
import time


def elements(tree):
    # AXe's remote Files views may be siblings of the host application.
    for node in tree:
        label = node.get("AXLabel") or ""
        frame = node.get("frame")
        if label and frame and node.get("type") != "Application":
            if frame["width"] > 0 and frame["height"] > 0:
                point = (frame["x"] + frame["width"] / 2, frame["y"] + frame["height"] / 2)
                # Disabled files still identify the current export directory.
                yield label, point if node.get("enabled", True) else None
        yield from elements(node.get("children") or [])


def find(items, name, *, visible=False):
    # Files hides known extensions and can append date and size to a label.
    for label, point in items:
        title = label.split(",", 1)[0].split("\n", 1)[0].strip()
        if title == name or (name.endswith(".sy1") and title == name[:-4]):
            if visible:
                return True
            if point:
                return point
    return None


def check_export(data):
    lines = data.decode().splitlines()
    if lines[:2] != ["ver=200", 'name="Smoke tone"']:
        raise RuntimeError(f"Incorrect exported patch header: {lines[:2]}")
    controls = {int(key): float(value) for key, value in (line.split(",", 1) for line in lines[2:])}
    # The legacy fixture is converted on export. Check its distinctive dials
    # instead of assuming the original bytes should survive that conversion.
    if (len(lines) != 130 or set(controls) != set(range(129)) - {126}
            or not all(map(math.isfinite, controls.values()))
            or any(controls[key] != value for key, value in {19: 127, 20: 0, 27: 127, 29: 100}.items())):
        raise RuntimeError("Exported controls do not match the loaded smoke sound")


def check_files(udid, family, documents, library, results, points, fixture):
    def axe(*args):
        return subprocess.run(["axe", *args, "--udid", udid], check=True, timeout=25,
                              stdout=subprocess.PIPE, text=True).stdout

    def tap(point):
        axe("tap", "-x", str(point[0]), "-y", str(point[1]))
        time.sleep(0.65)

    def capture(label):
        subprocess.run(["xcrun", "simctl", "io", udid, "screenshot",
                        results / f"{family}-files-{label}.png"], check=True, timeout=30)

    def picker(stage, destination, exporting=False):
        if destination.exists():
            raise RuntimeError(f"Expected a fresh destination for {destination.name}")
        tap(points["save" if exporting else "add"])
        tap(points["export" if exporting else "files"])
        selected = False
        visited = set()
        deadline = time.monotonic() + 45
        last_labels = None
        while time.monotonic() < deadline:
            if destination.is_file():
                if exporting or destination.name.encode() in (library / ".tags.cache").read_bytes():
                    print(f"{family} Files {stage}: {destination.name}", flush=True)
                    time.sleep(0.7)  # Allow dismissal and catalog publication before the next tap.
                    return
            tree = json.loads(axe("describe-ui", "--minimal-keys"))
            items = list(elements(tree))
            labels = [label for label, _ in items]
            if labels != last_labels:
                print(f"{family} Files {stage}: {labels[:24]}", flush=True)
                last_labels = labels
            if selected:
                # Single selection can dismiss immediately. In multi-select
                # mode iOS may also require the separate Open button.
                confirm = find(items, "Open") or find(items, "Done")
                if not exporting and confirm and "Open" not in visited:
                    visited.add("Open")
                    tap(confirm)
            elif exporting and find(items, "Save") and (
                    find(items, source.name, visible=True) or ("Synth1X" in labels and "Synth1X" in visited)):
                capture(stage)
                tap(find(items, "Save"))
                selected = True
            elif not exporting and find(items, destination.name):
                capture(stage)
                tap(find(items, destination.name))
                selected = True
            else:
                # Start in Recents, Browse, or the previously selected folder.
                for name in ("Synth1X", "Synth1XApple", f"On My {family}", "Browse", "Locations", "Show Sidebar"):
                    point = find(items, name)
                    if point and name not in visited:
                        visited.add(name)
                        tap(point)
                        break
                else:
                    time.sleep(0.4)
        raise RuntimeError(f"{family} Files {stage} timed out waiting for {destination.name}")

    print(f"{family} Files tap targets: {points}", flush=True)
    source = documents / "PickerInput.sy1"
    exported = documents / "Smoke tone.sy1"
    if source.resolve().parent == library.resolve() or not (library / ".tags.cache").exists():
        raise RuntimeError(f"Expected separate Files and App Group locations, got {documents} and {library}")
    try:
        picker("import", library / source.name)
        if (library / source.name).read_bytes() != fixture:
            raise RuntimeError("The imported library file differs from the source")
        tap(points["load"])
        capture("loaded")
        picker("export", exported, exporting=True)
        check_export(exported.read_bytes())
        picker("reimport", library / exported.name)
        if (library / exported.name).read_bytes() != exported.read_bytes() or source.read_bytes() != fixture:
            raise RuntimeError("The exported file changed on reimport or the original was overwritten")
        capture("complete")
        print(f"{family} Files round trip passed", flush=True)
    except Exception:
        capture("failure")
        subprocess.run([results.parent / "check-screen", results / f"{family}-files-failure.png", "Files"],
                       timeout=30)
        raise
