# Reference comparison methodology

Product requirements and reproducible public tests are defined in the
[contracts](../README.md), [test guide](../../tests/README.md) and
[test input description](../contracts/validation.md). No original instrument is needed to build
or run the portable suite.

## 2,000 patches at C4

We compared the [Synth1X renderer at 58409bf](https://github.com/yasuyuki-baba/synth1x/commit/58409bfc27ff0d15dcbe103d7dd6d1ef4cee6a6c)
with the Synth1 v1.13 beta 3 Windows x64 DLL under Wine. The portable
Synth1X build ran on Linux x86-64 in Release mode at 1× oversampling.

The [Synth1GAN collection](https://github.com/jskripchuk/Synth1GAN/tree/aae7871758979094e6b8835b7b0d9cf5cebaa363)
supplied 2,000 distinct patch files. We reused 500 archived Synth1 recordings
and recorded 1,500 additional patches. For the extension we selected files
in a deterministic hash order, excluding repeated sets of parameter values
and restricting titles to printable ASCII of up to 23 characters for the
reference host. We selected the patches before measuring their errors.

Both engines loaded the same starting patch followed by the test patch,
processing one quiet block after each load. We played MIDI note 60 at
velocity 100 for 1.5 seconds and recorded another 2 seconds after note-off.
The sample rate was 44.1 kHz, the block size was 64 frames and the tempo was
120 BPM. All 99 controls checked after loading matched on all 2,000 patches.

We divided the RMS of the sample-by-sample stereo difference by the RMS of
the Synth1 recording over the full 3.5 seconds. This normalized root mean
square error (NRMSE) includes phase, timing and level differences. We applied
no gain correction or time alignment. The percentage describes waveform
error for this note and velocity. It does not predict audibility or cover
chords, other pitches or higher oversampling settings.

| Patch group | Median NRMSE | 95th percentile | Maximum | Below 0.1% |
| --- | ---: | ---: | ---: | ---: |
| Original 500 | 0.00436% | 0.0749% | 0.549% | 484 |
| Additional 1,500 | 0.00395% | 0.0770% | 3.895% | 1,436 |
| **All 2,000** | **0.00410%** | **0.0767%** | **3.895%** | **1,920** |

Counting each byte-identical Synth1 recording once left 1,993 waveforms
and a median error of 0.00411%. Across all 2,000 files, 1,990 were below
the [0.5% comparison target](../contracts/validation.md#precision-audio-acceptance),
seven were between 0.5% and 1%, and three exceeded 1%.

### Why the eight largest differences occur

During the amplifier envelope's attack, Synth1X retains the fractional part
of each target level on a scale from 0 to 2,048. This preserves small changes
in gain as the note starts. To isolate this calculation, we rendered the same
patches again in a diagnostic build that truncated only these targets to whole
numbers. The shipped algorithm retains
[fractional attack levels](../contracts/audio-rendering.md).
The README and the table above report the standard renderer.

| Patch | Standard NRMSE | Diagnostic NRMSE |
| --- | ---: | ---: |
| Chainsaw | 3.8946% | 0.000407% |
| DESERT 001 | 3.0044% | 0.000042% |
| Burning Hats-Arp | 1.3046% | 0.000351% |
| Quirk-lk | 0.8824% | 0.000152% |
| Handicap Flute | 0.8703% | 0.000222% |
| Longrun | 0.8279% | 0.000028% |
| ALIEN WIND 002 | 0.7132% | 0.000009% |
| MD Geist | 0.6086% | 0.001163% |

Fresh Synth1 recordings and control snapshots for all eight patches matched
the first captures byte for byte. Truncating the targets reduced the error
below 0.0012% in all eight, identifying attack precision as the main cause.

Two examples illustrate how to interpret the percentages. On Chainsaw,
turning off the Decimator in both engines reduced the standard renderer's
error from 3.89% to 0.30%. The effect quantizes the incoming signal, so
a small change in gain can move a sample across a quantization boundary.
On DESERT 001, the reference was very quiet at −95.9 dBFS RMS. The difference
was only −126.4 dBFS RMS even though the relative error was 3.00%.

## Rydeen bank comparison

This run compared all 15 named patches from the official Rydeen bank
(`rydsound.zip`) using the Synth1 v1.13 beta 3 Windows x64 DLL and the portable
Synth1X renderer from the [v0.2.0 source tree](https://github.com/yasuyuki-baba/synth1x/tree/v0.2.0).
These patches have no version header. The ZIP SHA-256 is
`0bb65940b6b58bd775f5123a63cb205c9f53e1ab2af47b61c642d579824fb3eb`.
[Original bank download and documentation](https://daichilab.sakura.ne.jp/softsynth/)

Each engine loaded a donor patch before the target, with one quiet block per
load. Each capture used 44.1 kHz, 64-frame blocks, 120 BPM, velocity 100, a
1.5-second note hold and 2 seconds of release. Synth1X ran at 1× oversampling.
The DLL ran under Wine. NRMSE is the RMS of the sample-wise stereo difference
divided by the reference RMS, over the complete 3.5-second capture. The
comparison used the rendered levels and timing directly.

| Note (MIDI) | Patches | Median NRMSE | Max NRMSE | Patch at maximum |
| --- | ---: | ---: | ---: | --- |
| C2 (36) | 15 | 0.000199% | 0.0264% | Rydeen melo A2 |
| C4 (60) | 15 | 0.000165% | 0.0269% | Rydeen melo A2 |
| C6 (84) | 15 | 0.000162% | 0.0256% | Rydeen melo A2 |

All 99 compared controls matched after target loading for all 45 renders.
The results describe single notes at these pitches and settings.

## Before/after regression procedure

Run these examples from the repository root in a shell with Python 3 available.
The portable tools work on macOS, Windows and Linux; the Python helpers locate
both ordinary and `.exe` binaries. No original instrument or external patch bank
is involved.

```sh
cmake --preset core
cmake --build build/core --target Synth1XProbe Synth1XLoadingProbe CompareWaves
```

### Prepare immutable inputs

Create a fresh example directory. This step refuses to replace existing inputs;
run it once, before changing the implementation:

```sh
python3 - <<'PY'
from pathlib import Path

inputs = Path("build/core/comparison-example/inputs")
inputs.mkdir(parents=True, exist_ok=False)
case = inputs / "basic"
case.mkdir()
common = "\n57,0\n58,0\n59,0\n65,0\n66,0\n77,0\n"
(case / "001.sy1").write_text(
    "Owned donor\nver=105\n19,73\n29,80" + common, encoding="ascii")
(case / "002.sy1").write_text(
    "Owned target\nver=113\n0,1\n1,1\n5,32\n19,91\n"
    "25,0\n26,0\n27,127\n28,0\n29,80" + common, encoding="ascii")
(inputs / "cases.txt").write_text("basic\n", encoding="ascii")
(inputs / "midi.txt").write_text(
    "0 144 60 100\n66150 128 60 0\n", encoding="ascii")
PY
```

The MIDI file has four decimal integers per row: absolute sample offset, status
byte (including channel), data byte 1 and data byte 2. Keep rows in timestamp
order; equal-time rows retain their file order. `--midi-timeline` replaces the
probe's generated note events. It accepts Note On/Off, pitch bend and CC
1/64/120/121/123, not arbitrary MIDI messages.

### Capture each implementation

Run the following block with `before` while the preceding implementation is
built. Then make the implementation change, rebuild the same targets, and run
the block again with `after` in place of `before`. Do not regenerate the inputs
or reuse an output directory. For a documentation-only check, two captures of
the same build check repeatability, not regression preservation.

```sh
python3 - before <<'PY'
import json
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path("tools").resolve()))
from measurement_common import built_executable, clean_environment, digest, run_logged

stage = sys.argv[1]
if stage not in ("before", "after"):
    raise SystemExit("Expected before or after")
work = Path("build/core/comparison-example")
inputs = work / "inputs"
output = work / stage
output.mkdir()
probe = built_executable("build/core", "Synth1XProbe")
loading = built_executable("build/core", "Synth1XLoadingProbe")
env = clean_environment()
env.update(SYNTH1X_PROBE_SAMPLE_RATE="44100", SYNTH1X_PROBE_BLOCK_SIZE="64",
           SYNTH1X_PROBE_VELOCITY="100")
run_logged(
    [loading, inputs, inputs / "cases.txt", output / "controls.tsv", "--dsp-routes"],
    output / "loading.log", env=env)
run_logged(
    [probe, "-p", inputs / "basic/002.sy1",
     "--initial-preset", inputs / "basic/001.sy1", "--preset-warmup-blocks", "1",
     "--transactional-preset-load", "--midi-timeline", inputs / "midi.txt",
     "--float-wav", "-d", "3.5", "--tempo", "120", "-o", output / "audio.wav"],
    output / "render.log", env=env)
record = {
    "source_commit": subprocess.check_output(
        ["git", "rev-parse", "HEAD"], text=True).strip(),
    "worktree": subprocess.check_output(
        ["git", "status", "--porcelain"], text=True),
    "binaries": {p.name: digest(p) for p in (probe, loading)},
    "inputs": {str(p.relative_to(inputs)): digest(p)
               for p in sorted(inputs.rglob("*")) if p.is_file()},
    "sample_rate": 44100, "block_size": 64, "tempo": 120,
}
(output / "context.json").write_text(json.dumps(record, indent=2), encoding="utf-8")
print(output)
PY
```

Retain the compiler/version, architecture, build flags and build logs alongside
these outputs. A commit ID alone does not identify a dirty source tree; preserve
the source diff or an exact source snapshot for each capture.

`Synth1XLoadingProbe CASE_ROOT CASE_LIST OUTPUT_TSV --dsp-routes` reads one case
directory name per whitespace-separated entry in the case list. Each directory
must contain `001.sy1` (donor) and `002.sy1` (target). This mode loads both with a
64-frame silent callback after each, then renders at 44,100 Hz and 120 BPM. It
starts note 60 at velocity 100 at sample 0, releases it at 66,150 and ends at
154,350. Its note timeline matches the example MIDI file, but the tools have
different initialization ordering: the loading probe prepares before loading the
donor, while the audio probe loads the donor before preparing. Compare each tool
against its own preceding result; these are not paired observers of one renderer.
The loading probe does not accept an arbitrary MIDI timeline.

The TSV has four columns: case, elapsed sample offset, field name and value.
It emits all 99 resolved source controls (`control_0` through `control_98`) and
selected DSP route/settings fields at the initial, changed and designated
boundary snapshots. These are not every member of `RenderControls` or a complete
receiver-state trace. This mode requires sources supported by the native resolver.
The probe's default mode instead requires `001.sy1`, `002.sy1` and `003.sy1` and
reports source values and typed-import adaptation; do not treat that output as
the resolved native control set.

### Compare without transformations

```sh
python3 - <<'PY'
import json
from pathlib import Path
import sys

sys.path.insert(0, str(Path("tools").resolve()))
from measurement_common import digest, raw_stereo_nrmse, read_wav

work = Path("build/core/comparison-example")
before, after = work / "before", work / "after"
contexts = [json.loads((p / "context.json").read_text()) for p in (before, after)]
if contexts[0]["inputs"] != contexts[1]["inputs"]:
    raise SystemExit("Input bytes changed")
for directory in (before, after):
    rate, channels, values, _ = read_wav(directory / "audio.wav")
    if (rate, channels, len(values)) != (44100, 2, 154350 * 2):
        raise SystemExit("Unexpected WAV dimensions")
    if not any(values):
        raise SystemExit("Example rendered only silence")
failed = []
for name in ("audio.wav", "controls.tsv"):
    same = (before / name).read_bytes() == (after / name).read_bytes()
    print(name, "IDENTICAL" if same else "DIFFERENT",
          digest(before / name), digest(after / name))
    if not same:
        failed.append(name)
print("Raw stereo NRMSE:",
      raw_stereo_nrmse(before / "audio.wav", after / "audio.wav"))
if failed:
    raise SystemExit("Regression differences: " + ", ".join(failed))
PY
```

Investigate a difference; do not regenerate expectations or align/scale the audio
to obtain a pass. `CompareWaves reference.wav candidate.wav --window 0` is an
optional diagnostic, not this acceptance check: it still downmixes for its
analysis, and its exit status is not a byte-identity assertion.

This example checks one sparse patch transition and one note. It is not a complete
loading/render-control oracle, repeated-note/controller matrix or replacement for
the applicable product suite. Add cases and exact timelines for the behavior
being changed, and use additional observations when the selected TSV fields do
not cover it.

## Oversampling example

The README spectrum uses a [hard-sync test patch](oversampling-hard-sync.sy1)
with a sine master and a saw slave. Only the slave is audible in the
oscillator mix. Synth1X Release build `ffe2324` rendered MIDI note 84 (C6)
at a 48 kHz output sample rate and a 256-frame block size.

```sh
for factor in 1 4 16; do
  SYNTH1X_PROBE_SAMPLE_RATE=48000 SYNTH1X_PROBE_BLOCK_SIZE=256 \
    SYNTH1X_PROBE_VELOCITY=127 SYNTH1X_NOTE_OFF_SEC=1.5 \
    build/core/Synth1XProbe --float-wav -p docs/validation/oversampling-hard-sync.sy1 \
    -n 84 -d 1.6 --oversampling "$factor" -o "build/core/sync-${factor}x.wav"
done
```

The plot shows a one-second Blackman-windowed FFT of the left channel from
0.25 to 1.25 seconds. All three panels use the same dBFS scale. Within
30 Hz to 20 kHz, bins within ±7 Hz of each harmonic of the measured
fundamental (about 1,046.5 Hz) count as harmonic energy. The ratio of
remaining energy to harmonic energy was −14.5 dB at 1×, −40.6 dB at 4× and
−52.8 dB at 16×. This ratio is an aliasing indicator for this steady note.

## Independent original-instrument observations

When reporting an independent original-instrument observation, identify the exact
binary, sample rate, block configuration, patch/loading history and MIDI timeline.
Retain raw complete stereo and file hashes. Aligned, downmixed or gain-fitted
metrics are diagnostics and cannot replace raw comparison. An experiment supports
its sampled conditions; it does not automatically become a product requirement.

Use the [product tools](../../tools/README.md) for candidate rendering and diagnostics.
Keep numerical operation order and state lifetime intact during refactors, and
compare candidate WAV bytes and loaded controls with the preceding implementation.
