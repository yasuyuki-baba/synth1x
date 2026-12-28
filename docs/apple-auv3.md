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

## Build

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
extension, metadata, architecture and linked Objective-C classes. They do not
install or publish the app.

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

The host sets the zoom. The separate desktop palette window is disabled.
On iOS the Add button uses the document picker for individual files. Folder
import and Save are unavailable. Sandbox storage is separate from desktop
product settings and libraries.

The dedicated build leaves the desktop installer and Developer ID release
workflow unchanged. Store distribution still requires signed device tests,
archive validation, assets, privacy information and a
[licensing review](publication/README.md).
