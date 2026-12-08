"""Export an authored source patch and exercise the format's preset reader."""
from pathlib import Path
import subprocess
import sys
import tempfile


def main():
    exporter, host, plugin_format, plugin, patch = sys.argv[1:]
    extension = {"vst3": ".vstpreset", "au": ".aupreset"}[plugin_format]
    wrapper = Path(__file__).resolve().parents[2] / "tools" / "wrap_daw_preset.py"
    with tempfile.TemporaryDirectory(prefix="synth1x-preset-") as directory:
        state = Path(directory) / "Tone.s1xpreset"
        preset = state.with_suffix(extension)
        subprocess.run([exporter, patch, state], check=True)
        subprocess.run([sys.executable, wrapper, state, preset], check=True)
        reference = state.with_suffix(".pcm")
        # AU registers the built component in-process, once per identifier.
        subprocess.run([host, plugin_format, plugin, patch, reference], check=True)
        subprocess.run([host, plugin_format, plugin, preset, reference], check=True)


if __name__ == "__main__":
    main()
