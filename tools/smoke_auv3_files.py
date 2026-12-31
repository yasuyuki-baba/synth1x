"""Exercise both real iOS document pickers on a disposable simulator."""

import json
import math
import subprocess
import time
import xml.etree.ElementTree as ET


def find(items, name):
    # The local Files provider can hide extensions. OCR can confuse "1" with "l".
    def normalize(text):
        return "".join(c for c in text.lower() if c.isalnum()).replace("1", "l").replace("i", "l")

    for label, point in items:
        title = normalize(label)
        if title == normalize(name):
            return point
        if name.endswith((".sy1", ".sy1x", ".sy1x.xml")) and title.startswith(normalize(name.rsplit(".", 1)[0].split()[0])):
            return point
        if name == "Synth1X" and title.startswith("synth") and len(title) > 5:
            return point
    return None


def check_export(data):
    root = ET.fromstring(data)
    if (root.tag != "Synth1XPatch" or root.get("schemaVersion") != "1" or root.get("patchFormat") != "200"
            or root.findtext("Metadata/Name") != "Smoke tone"):
        raise RuntimeError("Incorrect exported XML patch header")
    dials = root.findall("Dials/Param")
    controls = {int(dial.attrib["id"]): float(dial.attrib["value"]) for dial in dials}
    # The legacy fixture is converted on export. Check its distinctive dials
    # instead of assuming the original bytes should survive that conversion.
    if (len(dials) != 128 or set(controls) != set(range(129)) - {126}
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
        # iPad presents a centered sheet over the still-readable instrument.
        # Exclude the underlying header, its Save button and the footer.
        top, bottom = (0.22, 0.85) if family == "iPad" else (0.05, 1)
        return [(label, (round(x * screen[0]), round(y * screen[1])))
                for label, x, y in json.loads(output) if top < y < bottom]

    def picker(stage, destination, exporting=False):
        if destination.exists():
            raise RuntimeError(f"Expected a fresh destination for {destination.name}")
        tap(points["save" if exporting else "add"])
        tap(points["export" if exporting else "files"])
        # The remote service can take several seconds to present on first use.
        time.sleep(2)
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
            # The editor logo and the destination folder have the same name.
            # Never send picker taps to an opening or dismissed sheet.
            if (not items or "All banks" in labels or
                    (family == "iPad" and not any(find(items, name) for name in
                                                  ("On My iPad", "iCloud Drive", "Open", "Save")))):
                time.sleep(0.4)
                continue
            folder = find(items, "Synth1X")
            # The folder title is centered above the files. The same label
            # under a folder icon on the parent screen is a navigation target.
            in_folder = find(items, source.name) or (folder and
                0.4 * screen[0] < folder[0] < 0.7 * screen[0] and folder[1] < screen[1] / 3)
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
                    print(f"{family} Files {stage}: confirm at {confirm}", flush=True)
                    tap(confirm)
            elif exporting and in_folder and (find(items, "Save") or checkmark):
                confirm = find(items, "Save") or checkmark
                print(f"{family} Files {stage}: save at {confirm}", flush=True)
                tap(confirm)
                selected = True
            elif not exporting and find(items, destination.name):
                point = find(items, destination.name)
                print(f"{family} Files {stage}: select at {point}", flush=True)
                tap(point)
                selected = True
            else:
                # Start in Recents, Browse, or the previously selected folder.
                for name in ("Synth1X", f"On My {family}", "Browse", "Locations", "Show Sidebar"):
                    point = find(items, name)
                    if point and not in_folder and name not in visited:
                        visited.add(name)
                        print(f"{family} Files {stage}: {name} at {point}", flush=True)
                        tap(point)
                        break
                else:
                    time.sleep(0.4)
        raise RuntimeError(f"{family} Files {stage} timed out waiting for {destination.name}")

    print(f"{family} Files tap targets: {points}", flush=True)
    source = documents / "Demo.sy1"
    exported = documents / "Smoke tone.sy1x.xml"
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
