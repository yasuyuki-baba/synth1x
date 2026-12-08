# DAW Favorites prototype

The development tool `Synth1XPresetPrototype` converts a single patch into a
self-contained session. Its `--favorites LIBRARY OUTPUT_DIRECTORY` mode reads
Favorite assignments from a Synth1X library and writes a new directory of
sessions. Use an isolated test library when validating the prototype.

```sh
cmake --build build --target Synth1XPresetPrototype
build/Synth1XPresetPrototype tests/native/patches/0-tone.sy1 Tone.s1xpreset
python tools/wrap_daw_preset.py Tone.s1xpreset Tone.vstpreset
python tools/wrap_daw_preset.py Tone.s1xpreset Tone.aupreset
```

Use the DAW's VST3 and AU preset import commands for their respective files.
For CLAP, place the `.s1xpreset` under `DAW Favorites/CLAP` inside the
[Synth1X user data directory](../gui/patch-library.md). Host discovery uses
the filename for the display name. On Linux the following command runs the
validators against an isolated CLAP preset directory.

```sh
profile=$(mktemp -d)
mkdir -p "$profile/Synth1X/DAW Favorites/CLAP"
cp Tone.s1xpreset "$profile/Synth1X/DAW Favorites/CLAP/"
XDG_DATA_HOME="$profile" python tools/validate_native_plugins.py --build build --platform linux
```

Compare discovery, display name and preset recall in representative DAWs before
choosing where the Library publish action should install files. Record whether
each host requires a rescan or restart. Compare the recalled audio with the
original patch at the same sample rate, quality and MIDI events.

The native smoke suite exports the authored tone patch and compares its stereo
output before and after loading each preset file. VST3 uses the SDK's
`PresetFile` reader. AU passes the parsed property list to the built Audio
Unit's ClassInfo property on macOS.

```sh
ctest --test-dir build -C Release -R '^NativePresetSmoke-' --output-on-failure
```
