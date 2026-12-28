# Experimental Apple AUv3 build

This target uses the pinned iPlug2 AUv3 wrapper, the Synth1X instrument and
the desktop IGraphics panel with NanoVG and Metal. The app asks AVAudioUnit
to open the extension out of process and displays its view. Both the app and
a DAW use the same editor. The extension embeds its fonts and Init patch in
the binary.

The AUv3 instrument registers as `aumu Sy3X BABA`. It can coexist with the
desktop AUv2 (`aumu Sy1X BABA`). Existing AUv2 sessions still need AUv2.
Remove any previous experimental Synth1X AUv3 app before testing. Prototype
session formats and parameter addresses can change.

## Check the editor on GitHub Actions

Open [Apple AUv3](../.github/workflows/apple-auv3.yml) under Actions and
select a run for the commit you want to inspect. Changes to the covered build
and instrument paths trigger the workflow on the development branch and main.
Once the workflow is on the default branch you can also use **Run workflow**
and choose a branch. The macOS and iOS device builds run on GitHub-hosted
Macs without signing credentials.

The simulator job is optional and skipped by default. To enable it for
`main` and `feature/iplug-auv3`:

1. Register a dedicated Apple silicon Mac as a self-hosted Actions runner.
   Keep the default `self-hosted`, `macOS` and `ARM64` labels and add
   `auv3-simulator`. Install Xcode with an iOS runtime and both device
   families, CMake 3.25+ and Python 3 in the runner's environment.
2. With the runner online, go to **Settings > Secrets and variables > Actions >
   Variables** and set the repository variable `AUV3_SIMULATOR_ENABLED` to
   `true`. The next eligible run will build and test the simulator app.
3. Set the variable to `false` or remove it before taking the Mac offline.
   The switch does not probe runner availability. With it enabled, GitHub
   queues the job until a matching runner is online.

The simulator job installs the app into fresh iPad and iPhone simulators and
launches its AUv3 host. Open the run summary and download
**AUv3-simulator-screenshots** under Artifacts within 14 days.

- Compare `iPad.png` and `iPhone.png` with `iPad-landscape.png` and
  `iPhone-landscape.png` for clipping and legibility. Each orientation also
  includes `-midi.png` and `-library.png` captures of those tabs. The runner
  uses [AXe](https://github.com/cameroncooke/AXe) to rotate the simulator.
  The [simulator host](../tests/native/AUv3Simulator.swift) confirms the AU
  view follows the scene orientation and recalls each tab through the AU's
  saved session. The [image check](../tests/native/CheckAUv3Screen.swift) verifies the selected
  tab, header position, labels and panel coverage.
- Listen to `iPad-midi.wav` and `iPhone-midi.wav` for a single Init note.
  A fresh launch of the host renders the installed AUv3 offline at 48 kHz
  with 256-frame blocks. The test sends MIDI note 60 at velocity 100,
  holds it for 512 ms and sends Note Off. The [runner](../tools/smoke_auv3_simulator.py)
  measures the original Float32 audio before saving 16-bit stereo WAVs.
  Each channel must be finite, initially quiet (RMS at most 0.00001),
  audible while held (RMS at least 0.001) and below or equal to 10% of
  the held RMS in the last 80 blocks. The relative threshold allows for
  the Init delay tail.
- On failure, inspect the job log, last screenshot and simulator log when
  available. The tab checks use an empty library. Verify tab taps, patch selection,
  MIDI routing edits, physical audio output and DAW behavior separately.

To repeat the simulator job locally, install an iOS Simulator runtime in Xcode
and make sure iPhone and iPad models are available. Install AXe for
rotation with `brew install cameroncooke/axe/axe`. CI uses AXe 2.4.1 only in
the simulator job. No AXe code ships in the app or extension. The script creates and
removes its own devices and writes results under
`build/iplug-auv3-simulator/screenshots`.

```sh
git submodule update --init modules/iPlug2
bash tools/build_auv3.sh simulator
python3 tools/smoke_auv3_simulator.py iPad
python3 tools/smoke_auv3_simulator.py iPhone
```

## Build for Mac and iOS devices

On an Apple silicon Mac with Xcode, CMake 3.25+ and Python 3, run the following
from the repository root.

```sh
git submodule update --init modules/iPlug2
bash tools/build_auv3.sh macos
bash tools/build_auv3.sh ios
```

The script creates separate Xcode projects in `build/iplug-auv3-macos` and
`build/iplug-auv3-ios`. It targets arm64 on macOS 13+ and iPhone/iPad with
iOS/iPadOS 16+. The builds are unsigned. The checks inspect the app, embedded
extension, metadata, architecture and linked Objective-C classes. On iOS both
bundles must declare support for iPhone and iPad. The builds do not install
or publish the app.

## Test the installed extension

1. Open the generated Synth1X.xcodeproj, configure signing for Synth1XApple
   and Synth1XUnit and run Synth1XApple. For custom registered identifiers,
   reconfigure with e.g. `cmake -S . -B build/iplug-auv3-ios -DSYNTH1X_APP_ID=your.bundle.id`.
   The extension ID adds `.AUv3`.
2. Verify the Synth1X panel appears. Show the keyboard, play notes and
   check that opening and closing the keyboard fits the whole panel.
   Rotate the device and try a small host view.
3. Relaunch an AUv3 host such as GarageBand. Insert babab's Synth1X AUv3 as
   a software instrument. On Mac also run `auval -v aumu Sy3X BABA`.
4. Import a [test patch](../tests/native/patches/0-tone.sy1), send MIDI,
   automate cutoff and reopen the editor during playback. Check that two
   instances retain independent settings. Save and reload the project.
5. Verify note release, host tempo, oversampling, audio route changes and
   suspend/resume on each target device.

The host sets the zoom. On iOS the [editor layout](gui/README.md) adapts to
the space provided by the app or DAW, including split windows. The app keeps
controls clear of the camera and home indicator. The separate desktop palette
window is disabled.
On iOS the Add button uses the document picker for individual files. Folder
import and Save are unavailable. Sandbox storage is separate from desktop
product settings and libraries.

The dedicated build leaves the desktop installer and Developer ID release
workflow unchanged. Store distribution still requires signed device tests,
archive validation, assets, privacy information and a
[licensing review](publication/README.md).
