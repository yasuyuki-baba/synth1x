# Source and binary distribution requirements

Project-owned source is GPL-3.0-or-later, with the full text in
[LICENSE](../../LICENSE) and the grant in [README](../../README.md#license).
Preserve applicable source authorship and copyright notices. The project license
does not relicense third-party components or grant rights over separately
created patches, fonts or other assets; resolve contributor scope and asset
permissions before distributing additional material.

## Included assets and dependencies

- Init is the startup sound and the library is initially empty. No factory bank
  is bundled; public tests generate their own patch banks. Preserve Init
  provenance and review rights for any future bundled sounds independently.
- The About panel embeds the format mark for each plug-in. Review the
  [artwork sources and trademark notices](../../Synth1X/about/ARTWORK.md)
  before replacing or redistributing these assets.
- When updating editor fonts, verify the font files against their distribution
  and update the [font notice](../../Synth1X/resources/fonts/LICENSE.txt)
  with the matching version, copyright and license. Native packages ship
  this file as `notices/fonts-LICENSE.txt`.
- Review both the [desktop packages](../../Synth1X/scripts/package_native.py)
  and [AUv3 container](../../Synth1X/AppleAUv3.cmake) when changing SDK
  revisions, renderers or linked components. Check the full sources for new
  terms, including any changes to the currently identical VST3 licenses.
  Keep sample and optional component notices out of packages that omit them.
- Preserve the pinned iPlug2 gitlink and public submodule URL in source checkouts.
  Source archives do not include submodule contents; native builders must
  initialize the documented dependency.

### Notices inside dependency sources

- The macOS IGraphics text field in `IGraphics/Platforms/IGraphicsMac_view.mm`
  uses [Red Sweater Software code](../../Synth1X/resources/RED-SWEATER-LICENSE.txt).
  Include its MIT terms in the desktop macOS distribution and macOS AUv3 app.
  The iOS view uses a different implementation.
- The Mac app embeds an AUv3 extension. Only older AUv2 packages need the
  Destroy FX terms from `IPlug/AUv2/dfx-au-utilities.c`. The Windows and Linux
  standalone apps still require RtAudio and RtMidi notices.
- All formats ship the [libarchive source notices](../../third_party/libarchive/NOTICES).
  Preserve secondary blocks, including UC Berkeley's file flag handling in
  `archive_entry.c` and the PostgreSQL error table in `archive_windows.c`.
  This shared file also covers platform-specific code and optional fallbacks.

Run [the packaging tests](../../tests/test_build_tools.py) to check the
vendored libarchive texts, desktop archive contents and staged disk image.
The [AUv3 build](../../tools/build_auv3.sh) checks notices in the app's
`notices` directory on iOS and `Contents/Resources/notices` on macOS.

## Distribution contents and verification

Distribute product source and required assets without local builds, downloaded
banks, recordings, credentials or investigation outputs. Source and binary
packages must retain their applicable licenses, notices and provenance.
Publishing a source snapshot does not itself clear historical asset rights or
resolve contributor scope.

Product requirements, build instructions and portable tests must remain
self-contained. Verify source packages with public dependencies or explicit
source caches using the [test guide](../../tests/README.md). Review actual package
contents, dependency pins and metadata; an inventory or secret scanner alone does
not establish distribution readiness. Native packaging and its verification
boundaries are described in [CI](../ci.md).

See [validation](../contracts/validation.md) for test input and evidence rules and
[product contracts](../README.md) for supported behavior. Portable success does
not certify native plugin/DAW operation, and these distribution rules do not
change repository visibility.
