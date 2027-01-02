# Apple AUv3 instrument and standalone app

This target uses the pinned iPlug2 AUv3 wrapper, the Synth1X instrument and
the desktop IGraphics panel with NanoVG and Metal. The app asks AVAudioUnit
to open the extension out of process and displays its view. Both the app and
a DAW use the same editor. The extension embeds its fonts and Init patch in
the binary.

Both Apple platforms use `Synth1X.app` with the embedded `Synth1XUnit.appex`.
On Mac the [desktop installer](../INSTALL.md#macos) and App Store builds use
`aumu Sy1X BABA`, the identifier of the released AUv2. iPhone and iPad keep
`aumu S1X3 BABA`. Before replacing AUv2 or the experimental Mac AUv3 build,
[back up your projects and patches](../MIGRATION.md#switch-from-synth1x-auv2-to-auv3).

In the Mac app, choose a controller under **MIDI Input** or select **To Synth1X**
for notes from another app. Audio follows the system output.

If the app cannot start audio, check the output device and tap **Retry**.
The app reuses the instrument if it was already attached. After an interruption,
use **Resume Audio** if playback does not restart automatically.

## Check the editor on GitHub Actions

Open [Apple AUv3](../.github/workflows/apple-auv3.yml) under Actions and
select a run for the commit you want to inspect. Changes to the covered build
and instrument paths trigger the workflow on the development branch and main.
Once the workflow is on the default branch you can also use **Run workflow**
and choose a branch. The macOS and iOS device builds produce unsigned
Xcode archives on GitHub-hosted Macs. Each check requires an application
archive with the AUv3 extension embedded in the app. To repeat these checks
locally, append `--archive` to the build commands below.

The [owner PR workflow](../.github/workflows/owner-pr-mac.yml) checks
simulators separately. When the owner's Mac is online and idle, the private
build workflow checks out the verified PR head and runs the
[simulator suite](../tools/check_auv3_simulator.sh) after the desktop tests.
A hosted fallback runs only the desktop tests. The public workflow never
schedules a job directly on the personal Mac.

For a branch without a PR, the owner can dispatch **Mac build** in the
private build repository with task `synth1x` and the reviewed full commit
SHA. Select `local` when the Mac is online and idle. This goes directly to
the Mac and will queue if it is unavailable. The `auto` option uses a
GitHub-hosted Linux job to check availability and can fall back to a hosted
desktop build. Check the private run summary for the selected runner,
any missing iOS runtime and the local results directory.

By default the personal Mac keeps simulator screenshots, MIDI renders
and failure logs locally. Each new save removes local simulator results
older than 14 days. For a GitHub copy, enable `upload_results`
when dispatching the build, or run **Mac build** later with task
`upload-auv3` and the private summary's `RUN_ID-ATTEMPT` key as the
revision. The latter uses the saved files without rebuilding. Download
**AUv3-simulator-screenshots** from the upload run within 3 days.

The suite creates fresh iPad and iPhone simulators
and launches the app with its embedded AUv3. The automated checks use
offline rendering so the runner can operate without an audio output device.
Normal launches still use live audio.

- Compare `iPad.png` and `iPhone.png` with `iPad-landscape.png` and
  `iPhone-landscape.png` for clipping and legibility. Each orientation also
  includes `-midi.png` and `-library.png` captures of those tabs. The runner
  uses [AXe](https://github.com/cameroncooke/AXe) to rotate the simulator.
  The [simulator host](../tests/native/AUv3Simulator.swift) confirms the AU
  view covers its window's safe area in both orientations and recalls each tab through the AU's
  saved session. The [image check](../tests/native/CheckAUv3Screen.swift) verifies the selected
  tab, header position, labels and panel coverage. The host also reads the
  new library cache created by the AUv3 through the shared App Group.
- The simulator forces the first start to fail after the instrument is attached.
  AXe taps **Retry** and the app checks that the same single instrument remains.
  Before playing, the simulator stops the offline engine and sends the app
  synthetic configuration, route and interruption notifications. It checks
  that the same AU remains attached, stays paused during interruption and
  resumes when the session permits it.
- On the portrait Synth tab, AXe opens the software keyboard and touches
  middle C. The runner checks the pressed and released key colors in
  `-key-down.png` and `-key-up.png`. The same AU instance renders
  `-keyboard.wav` offline using only the keyboard's own MIDI messages.
  This uses the same timing and audio checks as the host MIDI test below.
- With the keyboard closed, AXe taps each of the six Synth tabs, then
  swipes from **All** to **OSC** and back. The runner checks the selected
  tab color in each `-synth-tap-*.png` and `-synth-swipe-*.png` capture.
- After the tab checks, [the Files test](../tools/smoke_auv3_files.py) returns
  to portrait and taps **Add... → Add files...**. It opens the local Synth1X
  folder in the system picker, imports `Demo.sy1` and loads its first
  Library row. **Save → Export...** writes `Smoke tone.sy1x.xml` to the same
  folder. The test checks the converted patch name, version and controls,
  imports the copy again and compares the files in the App Group byte for
  byte. The `-files-` screenshots show the pickers and the loaded sound.
  Only simulator builds expose the host's Documents folder in Files.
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
  available. The Files check uses local storage on fresh English-language
  simulators. Check iCloud Drive, third-party providers, MIDI routing edits,
  physical audio output and DAW behavior separately.

To repeat the checks locally, install an iOS Simulator runtime in Xcode
with iPhone and iPad models. The script downloads and verifies AXe 2.4.1
in a temporary directory. No AXe code ships in the app or extension.
It removes its own devices and writes results under
`build/iplug-auv3-simulator/screenshots`.

```sh
git submodule update --init modules/iPlug2
bash tools/check_auv3_simulator.sh
```

## Play the app in Xcode 27

In **Xcode → Open Developer Tool → Device Hub**, start one iPad or iPhone
simulator. From the repository root, run the following on an Apple silicon
Mac with CMake 3.25+ and Python 3. If several devices are running, replace
`booted` with the device ID from `xcrun simctl list devices booted`.

```sh
git submodule update --init modules/iPlug2
bash tools/build_auv3.sh simulator
app=build/iplug-auv3-simulator/Synth1X/Release-iphonesimulator/Synth1X.app
xcrun simctl install booted "$app"
sleep 3
xcrun simctl launch booted io.github.yasuyuki-baba.Synth1X
```

Show **Keyboard** and hold a white key. Move the pointer off the keyboard
and release it. The highlight should clear and the note should decay.
Repeat while rotating the simulator.

If you see the iPad wallpaper beside Synth1X after rotation, maximize the
window with its green button. To keep apps full screen, choose **Settings →
Multitasking & Gestures → Full Screen Apps** inside the simulated iPad.
The [iPadOS window manager](https://developer.apple.com/documentation/technotes/tn3192-migrating-your-app-from-the-deprecated-uirequiresfullscreen-key)
sets the window size. The AUv3 editor fits the space its host provides.

## Build for Mac and iOS devices

On an Apple silicon Mac with Xcode, CMake 3.25+ and Python 3, run the following
from the repository root.

```sh
git submodule update --init modules/iPlug2
bash tools/build_auv3.sh macos
bash tools/build_auv3.sh ios
```

The script creates separate Xcode projects in `build/iplug-auv3-macos` and
`build/iplug-auv3-ios`. The Mac app and extension target Apple Silicon on
macOS 13+ and build without VST3 or CLAP SDKs. The mobile project targets
iPhone and iPad with iOS/iPadOS 16+.

The local Mac build uses ad hoc signing. The iOS device build
and both `--archive` builds are unsigned. The checks inspect the app, embedded
extension, metadata, architecture and linked Objective-C classes. On iOS both
bundles must declare support for iPhone and iPad. The builds do not install
or publish the app.

For the Mac host check, use a clean test account without another registered
Synth1X Audio Unit. Run the [macOS smoke test](../tests/native/README.md#macos-auv3)
against the locally built app.

## Test the installed extension

1. Open the generated `Synth1X.xcodeproj`, configure signing for `Synth1X`
   and `Synth1XUnit` and run the `Synth1X` scheme. For custom registered identifiers,
   reconfigure with e.g. `cmake -S . -B build/iplug-auv3-ios -DSYNTH1X_APP_ID=your.bundle.id`.
   The extension ID adds `.AUv3`. On iOS, register the App Group
   `group.<app bundle identifier>` and enable it for both targets in the
   provisioning profiles. The default is `group.io.github.yasuyuki-baba.Synth1X`.
2. Verify the Synth1X panel appears. Show the keyboard, play notes and
   check that opening and closing the keyboard fits the whole panel.
   Rotate the device and try a small host view.
3. Relaunch an AUv3 host such as GarageBand. Insert babab's Synth1X AUv3 as
   a software instrument. On Mac also run `auval -v aumu Sy1X BABA`.
4. Import a [test patch](../tests/native/patches/0-tone.sy1), send MIDI,
   automate cutoff and reopen the editor during playback. Check that two
   instances retain independent settings. Save and reload the project.
5. Verify note release, host tempo and oversampling on each target device.
   In the container app, edit a sound and switch to an audio interface with
   a different sample rate. Play again and check that the edit survived.
   On iOS, also interrupt playback and return to the app. If the system
   withholds automatic playback or the engine fails to start, tap **Resume
   Audio** once the output is available and check the sound again.

The host sets the zoom. On iOS the [editor layout](gui/README.md) adapts to
the space provided by the app or DAW, including split windows. The app keeps
controls clear of the camera and home indicator. The separate desktop palette
window is disabled.

## Check the iOS sound library

The container app displays the AUv3 editor. Both targets use the same App
Group. On first use, the extension copies its previous private library and
settings when the group has no Synth1X data yet. The original stays intact.
A development build without group access falls back to extension storage.
The desktop library remains separate.

1. In **Add...**, try **Add files...** with two patches and an archive,
   then **Add folder...** with nested banks. Try both local Files storage
   and iCloud Drive. Check duplicate names, cancellation, folder names and
   reopening the editor after the original files move.
2. Select a patch, edit it and use **Save → Save as...** with a new folder.
   Check overwrite confirmation with **Save**. Export a further edit to Files
   and reimport it. Check the edited marker before reimporting.
3. Mark the saved sound as a favorite, edit tags and assign a free slot under
   **MIDI → Program Change...**. Use **Save → Rename...** to cancel once,
   then enter a new name and tap **Rename**. Open another instance in a DAW.
   Refresh its library and check the new name, favorite, tags and slot.
   Each instance keeps its own sound, A/B edits and filters.
4. Check [Add from URL...](gui/patch-library.md#add-from-url), **Refresh** and
   **Unlink URL...**. Try a refresh offline and play the cached patch again.

For signed distribution see [TestFlight and App Store](apple-store.md).
The desktop installer and Developer ID release workflow remain separate.
