# Continuous integration and candidate packages

The public pipeline uses this repository and public dependencies. It does not
use an original DLL, Wine, private fixtures or another investigation checkout.
Workflow actions are pinned to commits and jobs have read-only repository access.

## Build checks

[Build Synth1X](../.github/workflows/build.yml) runs on main pushes, pull
requests and manual dispatch. The Release matrix builds the portable core,
tests and optional tools with Ninja on Ubuntu, Windows and macOS. These jobs
leave iPlug2 uninitialized. Linux also checks workflow syntax and DSP header
isolation.

A separate Ubuntu job runs `Synth1XPatchTests` in Debug with Clang AddressSanitizer
and UndefinedBehaviorSanitizer. This job instruments C++ code and excludes
the native wrappers and optional tools.

After the portable matrix passes, [native jobs](../.github/workflows/native.yml)
build VST3, CLAP and standalone on all three platforms, plus AUv2 on macOS.
See the [desktop guide](desktop-build.md) for toolchains and SDK setup.

The [audio smoke tests](../tests/native/README.md) exercise state recall, MIDI
and rendering through built plugins at 1x and 8x without opening an editor.
The same CTest label also runs Linux parameter checks and macOS GUI tests for
AU editor lifetime and Cocoa view alignment. Windows and Linux separately
check [VST3 host notifications](../tests/README.md#vst3-patch-host-check).

Each native job also runs [pluginval](https://github.com/Tracktion/pluginval)
on the built VST3 at strictness level 5 with GUI tests disabled, and
[clap-validator](https://github.com/free-audio/clap-validator) on the built
CLAP. The runner verifies the pinned tool archives by SHA-256 and saves
validator reports in `build/plugin-validation` for failure diagnostics.
Validation failures fail the native job. clap-validator skips checks whose
required capabilities are absent, including preset discovery, configurable
audio ports, audio input and input note ports supporting native CLAP note events.

## Local equivalents

Use the [test guide](../tests/README.md) for focused runs. To reproduce the
portable Release matrix, run the following from the repository root with
Ninja available. On Windows use an x64 Visual Studio developer shell.

```sh
cmake -S . -B build/ci -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_EXPORT_COMPILE_COMMANDS=ON -DSYNTH1X_BUILD_IPLUG2=OFF -DSYNTH1X_BUILD_TOOLS=ON -DSYNTH1X_BUILD_TESTS=ON
cmake --build build/ci --parallel 4
ctest --test-dir build/ci -L portable --output-on-failure --no-tests=error
python tools/audit_dsp_headers.py --build-dir build/ci
```

For native products, follow the [desktop build steps](desktop-build.md).
The [native workflow](../.github/workflows/native.yml) gives the platform
presets, validator commands and packaging arguments.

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
