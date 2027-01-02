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
build VST3, CLAP and standalone on all three platforms. On macOS, Ninja builds
VST3 and CLAP. The combined `AU;APP` selection adds the `NativeMacApp` test.
Its [staging script](../tools/stage_macos_app.sh) builds the app with its AUv3
instrument in Xcode and runs the Mac host check. See the
[desktop guide](desktop-build.md) for toolchains and SDK setup.

[Apple AUv3](apple-auv3.md) checks unsigned Xcode archives separately.
The [TestFlight and App Store workflow](apple-store.md) runs only on
manual dispatch from `main`. Desktop release tags do not trigger it.

The [audio smoke tests](../tests/native/README.md) exercise state recall, MIDI
and rendering through built VST3 and CLAP plug-ins at 1x and 8x without
opening an editor.
The same CTest label also runs Linux parameter checks and Mac Cocoa view
alignment tests. The [Mac host check](../tests/native/README.md#macos-auv3)
runs `auval` and exercises the embedded AUv3, including state recall from an
AUv2-format dictionary. Windows and Linux separately check
[VST3 host notifications](../tests/README.md#vst3-patch-host-check).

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
The Mac job stages `Synth1X.app` alongside VST3 and CLAP in `build/out`.
The app uses ad hoc signing for CI. Each product, including the nested extension,
must contain only arm64 code. GitHub keeps ordinary build packages and diagnostics
for 3 days.
[Release candidate packages](../.github/workflows/release.yml) keeps its artifacts
for 14 days so publication can be retried. These limits leave published release
assets and the separate signing workflow unchanged.

Tag builds derive product and resource versions from the tag at configure time.
Branch/PR builds use dated development labels; source files carry no maintained
release version. See [build versions](desktop-build.md#build-versions).

A successful `v*` tag build triggers **Publish release packages** on `main`.
It verifies the upstream workflow, the tag-to-commit mapping, and that the
commit is in `main` history. It builds the Apple Silicon installer again at
that exact commit with the tag's version, using the reusable Developer ID
workflow. Publishing waits for notarization and stapled-ticket validation,
then verifies the DMG's SHA-256 against the signing job's output. It never
uses the macOS artifacts from the native candidate build.

The release contains the notarized macOS DMG, the Windows installer and ZIP,
the Linux archive, and `SHA256SUMS`. The macOS manual archive remains in
candidate builds only. The publisher does not replace existing releases.

To test the whole path without publishing, push a new tag ending exactly in
`-signing-test` at a commit on `main` (for example, `v0.2.8-signing-test`).
The signing job still uploads its verified DMG to the workflow run, where
anyone with repository read access can download it for seven days. The
publication step is skipped for these tags. Test that DMG in Finder and a DAW
before shipping, including an upgrade over the previous stable release.

To retry an eligible tag build without moving its tag, manually dispatch
**Publish release packages** on `main` with the successful candidate run ID.
The Linux and Windows artifacts must still be available. A branch build
cannot be published this way. The publishing job has `contents: write`, but
it does not check out or execute code from artifacts. The signing job has
read-only repository access and is the only job with the signing environment.
Distribution follows the [publication requirements](publication/README.md).

The format validators scan and instantiate the built plugins in their own
hosts. For DAW scanning, GUI interaction, session compatibility and device
behavior, use the [manual platform guide](validation/manual-platform.md).

## macOS Developer ID candidate

[macOS signing and notarization candidate](../.github/workflows/macos-signing.yml)
can run manually as a preview or be called by the release publisher. It always
runs in the context of this repository's main branch and cannot publish a
GitHub Release. It signs the AUv3 extension before its containing app, signs
VST3 and CLAP, then signs the distribution PKG and the DMG. It submits the DMG
to Apple and validates the stapled ticket. The workflow omits the manual archive
from signing and upload.

Before the first run, create a GitHub Actions environment named
`macos-signing`. Restrict deployments to the `main` branch (not tags). Do not
use repository-wide secrets for this workflow. Set these environment entries:

| Kind | Name | Value |
| --- | --- | --- |
| Variable | `APPLE_TEAM_ID` | Apple Developer Team ID |
| Secret | `APPLE_SIGNING_P12_BASE64` | Base64 of the password-protected PKCS#12 backup containing both Developer ID signing identities |
| Secret | `APPLE_SIGNING_P12_PASSWORD` | Password used when exporting the backup |
| Secret | `APPLE_NOTARY_EMAIL` | Apple Account for the notarization service |
| Secret | `APPLE_NOTARY_PASSWORD` | A dedicated Apple app-specific password, not the Apple Account password |

On the signing Mac, with GitHub CLI already authenticated to this repository,
pipe the backup directly into the environment secret instead of printing it:

```sh
base64 -i "$HOME/Documents/Apple Developer ID/DeveloperID-Signing-Backup.p12" |
  gh secret set APPLE_SIGNING_P12_BASE64 --repo yasuyuki-baba/synth1x --env macos-signing
```

Keep those values out of git, workflow inputs, logs and chat. The runner
imports the identities into a temporary keychain and removes it after signing.
Dispatch the workflow on main. Leave `upload_preview` off for the first
verification-only run. If you enable it, anyone with read access to the public
repository can download the workflow artifact while it is retained. A successful
run is not a DAW compatibility or clean-Mac install check. Test those separately.

See [GitHub's signing credential guide](https://docs.github.com/en/actions/how-tos/deploy/deploy-to-third-party-platforms/sign-xcode-applications)
and [Apple's notarization guide](https://developer.apple.com/documentation/security/notarizing-macos-software-before-distribution).
