"""Exercise both real iOS document pickers on a disposable simulator."""

import json
import math
import subprocess
import time


def find(items, name):
    # The local Files provider can hide extensions. OCR can confuse "1" with "l".
    def normalize(text):
        return "".join(c for c in text.lower() if c.isalnum()).replace("1", "l").replace("i", "l")

    for label, point in items:
        title = normalize(label)
        if title == normalize(name):
            return point
        if name.endswith(".sy1") and title.startswith(normalize(name[:-4])):
            return point
        if name == "Synth1X" and title.startswith("synth"):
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


def check_files(udid, family, documents, library, results, points, screen, fixture):
    def tap(point):
        subprocess.run(["axe", "tap", "-x", str(point[0]), "-y", str(point[1]), "--udid", udid],
                       check=True, timeout=30)
        time.sleep(0.9)

    def capture(label):
        path = results / f"{family}-files-{label}.png"
        subprocess.run(["xcrun", "simctl", "io", udid, "screenshot", path],
                       check=True, timeout=30, stderr=subprocess.PIPE)
        return path

    def picker_text(stage):
        output = subprocess.check_output([results.parent / "check-screen", capture(stage), "Files"], timeout=30)
        return [(label, (round(x * screen[0]), round(y * screen[1])))
                for label, x, y in json.loads(output) if y > 0.05]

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
            items = picker_text(stage)
            labels = [label for label, _ in items]
            if labels != last_labels:
                print(f"{family} Files {stage}: {items[:40]}", flush=True)
                last_labels = labels
            folder = find(items, "Synth1X")
            in_folder = find(items, source.name) or (folder and "Synth1X" in visited)
            # Compact iOS toolbars can use a checkmark in place of the
            # action label. Only consider it while the local folder is open.
            checkmark = None
            if family == "iPhone" and in_folder and folder and folder[1] < screen[1] / 4:
                checkmark = (screen[0] * 0.91, folder[1])
            if selected:
                # Single selection can dismiss immediately. In multi-select
                # mode iOS may also require the separate Open button.
                confirm = find(items, "Open") or find(items, "Done") or checkmark
                if not exporting and confirm and "Open" not in visited:
                    visited.add("Open")
                    tap(confirm)
            elif exporting and in_folder and (find(items, "Save") or checkmark):
                tap(find(items, "Save") or checkmark)
                selected = True
            elif not exporting and find(items, destination.name):
                tap(find(items, destination.name))
                selected = True
            else:
                # Start in Recents, Browse, or the previously selected folder.
                for name in ("Synth1X", f"On My {family}", "Browse", "Locations", "Show Sidebar"):
                    point = find(items, name)
                    if point and name not in visited:
                        visited.add(name)
                        tap(point)
                        break
                else:
                    time.sleep(0.4)
        raise RuntimeError(f"{family} Files {stage} timed out waiting for {destination.name}")

    print(f"{family} Files tap targets: {points}", flush=True)
    source = documents / "Demo.sy1"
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
        print(f"{family} Files failure: {picker_text('failure')[:60]}", flush=True)
        raise
