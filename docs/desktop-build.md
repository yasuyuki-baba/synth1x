# Desktop instrument and build boundary

The root `Synth1X/` directory is the product project, following iPlug2OOS's
`TemplateProject/` layout. Product code, native resources, installer
definitions and packaging scripts live there. The portable core in
`Synth1X/core` must remain independent of iPlug2 headers. Production,
tools and the portable build graph do not depend on JUCE or an original Synth1 DLL.
ZIP/RAR/7z/XML support uses bundled miniz/libarchive/liblzma/tinyxml2 implementations.
The static RAR/7z reader needs no external decompressor or network download; see
[the vendored dependency notes](../third_party/libarchive/VENDORED.md).

| Platform | Intended native formats |
| --- | --- |
| Windows | VST3, CLAP, standalone APP |
| macOS | VST3, CLAP, standalone app with AUv3 |
| Linux (experimental) | VST3, CLAP, standalone APP |

Use the root CMake presets for the configured toolchain/SDK. `core` disables the
native wrapper and builds the SDK-independent core/tests. Native format presets
require the appropriate iPlug2 checkout, SDK and platform compiler. The macOS
presets request Apple Silicon arm64 builds with macOS 13 as the deployment target.
A configured target is not evidence that it built or ran in a DAW.

## Preparing the native build

Install CMake 3.25+, Python 3 and Git. Portable `core` builds also require Ninja
and a C++20 compiler. Windows native presets require Visual Studio 2022 with the
Desktop development with C++ workload and a Windows SDK. macOS native presets
require full Xcode, its selected command-line tools and the arm64 SDK/toolchain.
For Windows portable builds, use a Visual Studio developer shell so Ninja can
find the C++ compiler.

## Build targets and compiler requirements

`SYNTH1X_BUILD_TOOLS` selects offline tools independently of native wrappers and
public tests. When tests are enabled without optional tools, only their required
`Synth1XProbe` and `CompareWaves` executables are added. With tools and tests both
disabled, no offline executable targets are added. Native presets select this
product-only configuration; the portable core preset includes tools and tests.

C++20 is a public target requirement of `Synth1XCore` and `Synth1PatchCore` and
propagates to linked consumers, including consumers in a parent CMake project.
Project libraries and executables declare their compiler requirements on targets;
they do not set a parent project's global C++ standard. The native SDK retains
its own C++/Objective-C++ configuration. Third-party XML support declares its own
C++11 requirement; C archive support is independent of C++ settings.

## SDK checkout and additional dependencies

`modules/iPlug2/` is a Git submodule pinned to the revision in
[dependencies.lock.json](../dependencies.lock.json). Windows, macOS and Linux all
use [yasuyuki-baba/iPlug2](https://github.com/yasuyuki-baba/iPlug2/tree/integration2),
branch `integration2`. Its current tree is based on upstream `master` with the
[AUv2 host-resize changes](https://github.com/iPlug2/iPlug2/pull/1456),
[X11 host-resize notifications](https://github.com/yasuyuki-baba/iPlug2/pull/12),
and [Linux CLAP X11 floating editors](https://github.com/iPlug2/iPlug2/pull/1490) applied.
Builds use the recorded commit. Initialize it from the product repository root:

```sh
git submodule sync -- modules/iPlug2
git submodule update --init modules/iPlug2
```

After updating an older checkout that used the root `iPlug2/` path, initialize
the new path and use a fresh CMake build directory. An existing CMake cache may
point to the old checkout.

Portable `core` builds need neither this checkout nor its additional SDKs. CMake
never initializes, fetches or advances the submodule. The default `IPLUG2_DIR`
points at it; `-DIPLUG2_DIR=/path/to/iPlug2` selects an external checkout instead.
For a reproducible external build, use the same recorded revision. Updating iPlug2
requires reviewing the new revision, validating affected native targets, and
updating both the gitlink and lock entry together.

The pinned iPlug2 checkout includes its small vendored libraries. VST3, CLAP and
CLAP helpers are separate dependencies with full revisions in the `native_sdks`
section of the lock file. Initialize iPlug2, then fetch the same SDKs used by CI:

```sh
python tools/prepare_native_sdks.py --output build/dependencies.json
```

The helper verifies the iPlug2 revision and installs the exact additional SDK
commits and required VST3 submodules. It refuses populated unmanaged SDK folders,
different installed revisions and modified SDK code. Tracked iPlug2 readme
placeholders are preserved; they are not compiled SDK files. Existing external
SDKs can be selected using `--iplug2 /path/to/iPlug2`. Pin and review dependency
updates in the lock file; upstream download-script defaults are moving branches.
The dedicated AUv3 and standalone-only presets do not require VST3 or CLAP SDKs.

Synth1X leaves the SDK WebView extra disabled; its dependency downloads and unused
object library are excluded from native configuration/builds.
CI uses the vendored NanoVG backend: GL2 on Windows and Metal on macOS. Other
backends may need extra libraries; see `modules/iPlug2/Dependencies/README.md` and
`modules/iPlug2/Dependencies/IGraphics/README.md`. The platform/build pipeline and candidate
archive formats are described in [continuous integration](ci.md).

## Native presets

Return to the repository root and select the preset for the desired format:

| Platform | Configure/build preset | Build directory | Formats |
| --- | --- | --- | --- |
| Windows | `windows` | `build/windows` | VST3, CLAP |
| Windows | `windows-app` | `build/windows-app` | APP |
| macOS | `macos` | `build/macos` | VST3, CLAP |
| macOS | `macos-app` | `build/macos-app` | Standalone app with AUv3 |
| Linux | `linux` | `build/linux` | VST3, CLAP |
| Linux | `linux-app` | `build/linux-app` | APP |

For example:

```sh
cmake --preset macos
cmake --build --preset macos
cmake --preset macos-app
cmake --build --preset macos-app
```

The Mac app builds in a separate Xcode tree at
`build/macos-app/Synth1X/Release/Synth1X.app`. It embeds `Synth1XUnit.appex`
in `Contents/PlugIns`. The [AUv3 build script](apple-auv3.md#build-for-mac-and-ios-devices)
uses its own build directory and checks the bundle contents.

Native build presets select Release and disable portable tests. For portable
validation, run `cmake --preset core`, `cmake --build --preset core` and
`ctest --preset core`.

## Experimental Linux build

Linux uses the same `modules/iPlug2/` submodule, `iplug2` lock entry and `native_sdks`
revisions as Windows and macOS. Initialize the pinned submodule and prepare its
format SDKs using the common instructions above.

Install CMake 3.25+, a C++20 compiler, Python 3, Git and the Linux development
packages (Ubuntu/Debian names):

```sh
sudo apt-get install ninja-build pkg-config \
  libfreetype-dev libfontconfig-dev libcurl4-openssl-dev \
  libx11-dev libx11-xcb-dev libxcb1-dev libxi-dev libxext-dev libxrender-dev \
  libxrandr-dev libxfixes-dev libxcursor-dev libgl-dev libgtk-3-dev \
  libasound2-dev libjack-jackd2-dev libpulse-dev
```

Native Linux targets use libcurl 7.84 or newer for HTTPS library downloads.
The SDK-free targets do not require libcurl.

From the product root:

```sh
git submodule sync -- modules/iPlug2
git submodule update --init modules/iPlug2
python3 tools/prepare_native_sdks.py --output build/linux-dependencies.json
cmake --preset linux
cmake --build --preset linux --parallel 4
cmake --preset linux-app
cmake --build --preset linux-app --parallel 4
```

Linux native builds are opt-in: these presets enable `SYNTH1X_BUILD_IPLUG2` while
a plain Linux configure keeps the portable default. Both use X11 and NanoVG/GL3;
a Wayland desktop needs XWayland. Native Wayland, Skia and WebView are outside the
fork's Linux support scope. GTK3 and audio development packages are needed even
for plugin-only configurations because the SDK discovers standalone support too.

Artifacts stay under the respective build directory's `out/`;
`IPLUG_DEPLOY_PLUGINS` defaults to `OFF`. Copy the complete VST3 bundle to
`~/.vst3/` or the CLAP binary to `~/.clap/` for manual installation. Keep any
adjacent binary-specific `.resources` directory with its flat binary. APP audio
requires a working ALSA device or JACK server. A successful build or smoke host
run does not certify a DAW session, physical audio/MIDI devices or latency.

## Host boundary and verification

The wrapper serializes calls into ProcessorBridge and preserves stable parameter
IDs/ranges, exact MIDI offsets, prepared capacity and state contracts. The editor
uses the same parameter/loading boundary as tests. Keep DAW plugin-identity
compatibility and native host/program enumeration separate from readable processor
state chunks.

See [processor contract](contracts/processor-state.md), [GUI contract](gui/README.md)
and [tests](../tests/README.md). Portable success does not establish native plugin,
DAW, signing/notarization or hardware real-time behavior.

The [optional manual guide](validation/manual-platform.md) describes wrapper, automation,
session recall and standalone-device checks. These are outside automated-test scope
and are not tracked as missing automated tests.

## Product identity

The plugin, editor and standalone window display `Synth1X`. The Linux
standalone also uses `Synth1X` as its X11 window class.
The displayed manufacturer name is `babab`, and the four-character manufacturer
ID is `BABA`. The VST3 class ID uses `Sy1X`. The CLAP descriptor ID is
`io.github.yasuyuki-baba.Synth1X`. On macOS the AUv3 instrument uses
`aumu Sy1X BABA` to match the released AUv2. iPhone and iPad keep
`aumu S1X3 BABA`. See the [upgrade guide](../MIGRATION.md#switch-from-synth1x-auv2-to-auv3)
before testing older projects.

| macOS target | Default bundle ID |
| --- | --- |
| `Synth1X` | `io.github.yasuyuki-baba.Synth1X` |
| `Synth1XUnit` | `io.github.yasuyuki-baba.Synth1X.AUv3` |
| `Synth1X-vst3` | `io.github.yasuyuki-baba.vst3.Synth1X` |
| `Synth1X-clap` | `io.github.yasuyuki-baba.clap.Synth1X` |

The former Mac standalone app used `io.github.yasuyuki-baba.app.Synth1X`.
The new app keeps the Apple AUv3 container ID and offers the virtual MIDI
input `To Synth1X`. The Windows and Linux standalone target is `Synth1X-app`.
Keep config.h, native resource metadata and build presets consistent.
Internal class names do not define parameter identities.

On Windows, the standalone SDK uses the app bundle name for its single-instance
mutex and window lookup. Synth1X uses its own mutex.

DAW plugin-identity compatibility is not established by readable state chunks.
Parameter IDs, ordering, ranges and processor state encoding remain independent
contracts.

## Build versions

Version numbers are generated at CMake configure time; do not edit version strings
in source or resource templates. GitHub Actions tag builds use their `vMAJOR.MINOR.PATCH`
ref, optionally with a prerelease suffix. Plugin numeric version words, Windows
resource metadata and desktop macOS bundle versions share that input. The
[App Store workflow](apple-store.md) also sets a separate upload build number.

Local builds default to `0.0.0-dev.YYYYMMDD.g<commit>` (UTC date, with the Git suffix
omitted for source archives). Numeric-only plugin/bundle fields use `0.0.0` for
these development builds. Reconfigure to refresh the label after changing commits
or dates; `SOURCE_DATE_EPOCH` provides a reproducible development date.

For an explicit local release build or a source archive, configure with
`-DSYNTH1X_RELEASE_TAG=vMAJOR.MINOR.PATCH`. Clear that cache value with
`-DSYNTH1X_RELEASE_TAG=` to return to development labeling. The override affects
metadata only and does not create or move a Git tag. Minor and patch components
must fit the plugin format's 8-bit fields; major uses 16 bits. Prerelease labels
remain in display strings while numeric bundle fields retain the version triplet.
