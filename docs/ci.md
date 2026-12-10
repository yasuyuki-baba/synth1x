# Continuous integration and candidate packages

The public pipeline uses this repository and public dependencies. It does not
use an original DLL, Wine, private fixtures or another investigation checkout.
Workflow actions are pinned to commits and jobs have read-only repository access.

## Build checks

`build.yml` runs on main pushes, pull requests and manual dispatch. Its portable
matrix covers Ubuntu 24.04, Windows Server 2022/MSVC and macOS 15. Checkouts leave
iPlug2 uninitialized. All CI builds use CMake's single-configuration Ninja
generator with an explicit Release build type. Windows first initializes the
MSVC x64 developer environment; Ninja runs the same MSVC compiler. Ninja is
installed at a fixed version through the job's Python interpreter.
Each portable job configures Release with native wrappers and optional tools
disabled, builds the actual portable bridge/tests, and runs all
portable CTest entries. Required Probe/comparator executables are included by the
test configuration. Linux also runs actionlint and the independent DSP header
audit. No virtual display or native audio/GUI packages are needed.

After portable checks pass, the reusable `native.yml` builds Linux VST3/CLAP/APP,
Windows VST3/CLAP/APP and macOS VST3/CLAP/AUv2/APP. Linux uses Ubuntu 24.04
x86_64 with X11 and NanoVG/GL3; its job installs the required development libraries.
Windows uses the `windows-ci` Ninja preset with MSVC x64; macOS uses the
`macos-ci` Ninja preset with Apple Clang, Apple Silicon arm64 and the macOS 13
deployment target. These inherit the platform settings from the desktop presets;
the local `windows` Visual Studio and `macos` Xcode presets remain available.
Windows/macOS use their NanoVG default renderers (GL2/Metal). The unused SDK
WebView extra is disabled so its
WIL/WebView2 downloads do not enter configuration. Plugin deployment to system folders stays disabled.
Native jobs do not configure the portable test target again.

Before packaging, the same jobs run the [built-plugin audio smoke tests](../tests/native/README.md)
against their actual VST3/CLAP modules and macOS AUv2 component. Public format
state/MIDI/audio APIs must restore an authored tone/mute/tone sequence and render
the expected signal or silence at 1x/8x. No GUI or audio device is opened.
CTest output records RMS/peak; failure diagnostics include its logs. This is
coarse native audio coverage, separate from DAW acceptance and the VST3
headless patch-publication regression.

Each native job also runs [pluginval](https://github.com/Tracktion/pluginval)
on the built VST3 at strictness level 5 with GUI tests disabled, and
[clap-validator](https://github.com/free-audio/clap-validator) on the built
CLAP. The runner verifies the pinned tool archives by SHA-256 and saves
validator reports in `build/plugin-validation` for failure diagnostics.
Validation failures fail the native job. clap-validator skips checks whose
required capabilities are absent, including preset discovery, configurable
audio ports, audio input and input note ports supporting native CLAP note events.

The iPlug2 gitlink and lock entry must match. `prepare_native_sdks.py` also fetches
locked VST3/CLAP/helper commits and required VST3 submodules without relying on
upstream download-script branch defaults. It records source identities in
`build/dependencies.json`. Compiler/runtime setup must stay consistent: the
portable MSVC test runtime follows the parent CMake configuration, while the
native SDK uses its static-runtime configuration.

## Local equivalents

```sh
cmake -S . -B build/ci -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_EXPORT_COMPILE_COMMANDS=ON -DSYNTH1X_BUILD_IPLUG2=OFF -DSYNTH1X_BUILD_TOOLS=OFF -DSYNTH1X_BUILD_TESTS=ON
cmake --build build/ci --config Release --parallel 4
ctest --test-dir build/ci -C Release -L portable --output-on-failure --no-tests=error
python tools/audit_dsp_headers.py --build-dir build/ci
```

The header audit requires a compile database or Ninja; CI also runs it explicitly
on Linux. Install Ninja before configuring, and use an x64 Visual Studio developer
shell on Windows so MSVC and the Windows SDK are available. Use a fresh build
directory when switching generators.
For native products, first initialize `modules/iPlug2` and run the dependency helper as in
[the desktop guide](desktop-build.md). On the corresponding native platform:

```sh
cmake --preset windows-ci -B build "-DSYNTH1X_IPLUG2_FORMATS=VST3;CLAP;APP"
# On macOS instead:
cmake --preset macos-ci -B build "-DSYNTH1X_IPLUG2_FORMATS=VST3;CLAP;AU;APP"
cmake --build build --config Release --parallel 4
python tools/validate_native_plugins.py --build build --platform windows
python Synth1X/scripts/package_native.py --build build --platform windows --manifest build/dependencies.json --output dist --installer
# Use --platform macos on macOS.
# On Linux, use --preset linux with VST3;CLAP;APP and --platform linux.
```

## Candidate artifacts and releases

Native jobs require every selected product and package only the known product
names from `build/out`. Windows packages use ZIP; Linux and macOS packages use tar.gz to
retain executable permissions and symlinks. Linux archives also retain any
adjacent binary-specific `.resources` directories. Archives include the dependency manifest,
project license, dependency notices and [installation instructions](../INSTALL.md),
including unsigned-build steps. Failure diagnostics are uploaded separately.
Windows also builds an Inno Setup EXE, and macOS builds a DMG with a component
PKG. Both use the same staged binaries and notices as the manual archives.
Run `package_native.py` with `--installer` on Windows or macOS to build both
outputs. Windows requires Inno Setup 6, installed in its default location or
with `ISCC.exe` on `PATH`. macOS uses the system packaging tools.
Before packaging, macOS checks every product with `lipo` and requires exactly
arm64 code. Artifacts expire after 14 days and are identified by the workflow run/commit.

Tag builds derive product and resource versions from the tag at configure time.
Branch/PR builds use dated development labels; source files carry no maintained
release version. See [build versions](desktop-build.md#build-versions).

`release.yml` runs on `v*` tags or manual dispatch and reuses the complete build
pipeline. After a successful tag build, `publish-release.yml` downloads its Linux, Windows
and macOS artifacts and publishes the native packages plus `SHA256SUMS` to the
matching GitHub Release. Windows and macOS installers are published alongside the manual
archives when the tag build provides them. Only the publisher has `contents: write`; build jobs keep
read-only access. The publisher checks the upstream repository, workflow path,
push event, completed success status and tag-to-commit identity before downloading
packages. All three native archives must be present before publication.
It does not check out or execute code from an upstream artifact.

To publish an already completed tag build, manually dispatch **Publish release
packages** on main and provide its Actions run ID. Its artifacts must still be
available and contain all three native packages. Older Windows/macOS-only runs
are not eligible. This publishes the packages from that build without moving
the tag or rebuilding it.
A manual candidate build from a branch cannot be published through this path.
Repeated publication updates the same tag's assets; repository visibility is
unchanged. Distribution follows the [publication requirements](publication/README.md).
Candidates are unsigned and macOS builds are not notarized.

The format validators scan and instantiate the built plugins in their own
hosts. For DAW scanning, GUI interaction, session compatibility and device
behavior, use the [manual platform guide](validation/manual-platform.md).

The Windows/Linux native jobs also run the headless VST3 patch-publication check
from `tests/sdk/vst3`. It exercises the actual wrapper and controller readback,
including an audio render after a host readback/echo; it does not exercise a DAW
or GUI. See [the test guide](../tests/README.md#vst3-patch-host-check).
