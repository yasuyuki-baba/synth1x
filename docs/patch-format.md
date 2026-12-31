# Synth1X patch format

Synth1X saves each sound as a UTF-8 XML file such as `Warm Pad.sy1x.xml`.
The library recognizes the full `.sy1x.xml` suffix and ignores other `.xml`
files. Existing `.sy1x` files use the same XML schema and remain readable.

Synth1X also reads original Synth1 `.sy1` files and the version 200 text files
written by earlier Synth1X releases. Synth1 and older Synth1X releases cannot
open XML patches. See [saving and edited sounds](gui/patch-library.md#saving-and-edited-sounds)
for conversion and overwrite behavior.

## XML schema 1

This excerpt omits the middle dials for brevity.

```xml
<?xml version="1.0" encoding="UTF-8"?>
<Synth1XPatch schemaVersion="1" patchFormat="200">
    <Metadata>
        <Name>Glass &amp; Air</Name>
        <Author>Example</Author>
        <Color>blue</Color>
        <Header>category=pad</Header>
    </Metadata>
    <Dials>
        <Param id="0" value="1"/>
        <Param id="1" value="2"/>
        <!-- IDs 2 through 125 go here. -->
        <Param id="127" value="0"/>
        <Param id="128" value="0.75"/>
    </Dials>
</Synth1XPatch>
```

`schemaVersion` describes the XML structure. `patchFormat` specifies how
to interpret the dials. The reader requires one `Metadata` section and one
`Dials` section. It rejects unsupported versions and unexpected fields before
changing the current sound. A malformed XML file cannot become a legacy
title-only patch.

## Metadata and opaque headers

`Name` may appear once. An absent or empty name becomes `Untitled`.
`Author` and `Color` correspond to the `author=` and `color=` headers.
`Header` carries other single-line `key=value` fields. The reader preserves
their order and repeated keys. The codec reserves `name` and `ver`.
Unknown colors are retained without a library marker. Tags, favorites and
Program Change assignments stay in the library. Saving fails if a name or
header contains invalid UTF-8 or characters that XML 1.0 cannot represent.

## Version 200 dials

- Include each ID from 0 through 125, plus 127 and 128, exactly once.
  Order is immaterial. Missing, duplicate and out-of-range values are errors.
- Values use dial units. The range is 0–127 except for p9 (-24–24), p86
  and p88 (-1–65535) and master volume p128 (0–1). MIDI destinations p87
  and p89 also accept -1 to disable the route.
- Decimal and scientific notation use a decimal point in every locale.
  Values must be finite. The writer uses enough digits to recover each
  stored float exactly. Selectors keep their existing discrete meanings.
- The header carries the version. The file excludes p126. Its legacy host
  ID and 0–127 range remain stable and a version 200 load initializes it to
  113. Host edits to p126 do not change the version 200 mapping mode.

Export resolves the original Synth1 dials and applies live edits. Version 200
loads these values directly without a second legacy conversion. A preset
excludes running oscillator phases, clocks, random generator state, effect
buffers and global oversampling. Compare cold playback with matching
preparation and MIDI histories.

## Earlier text files and project recall

Version 200 text files start with the following header.

```text
ver=200
name="Patch name"
```

The quoted name escapes backslashes and double quotes with a backslash.
Commas, `#` and `;` inside the name are literal. An unquoted title before
the version header is also accepted. Each dial occupies one `index,value`
line. Blank lines, CRLF and `#` or `;` comments outside the quoted name are
accepted. Names and metadata must fit on one line.

`ProcessorBridge::savePatch()` still returns this line format. XML input is
converted to the same representation for the [processor state](contracts/processor-state.md),
including both A/B sounds. Session recall does not depend on an external file.
Original Synth1 files keep their source-version rules and the explicit
Synth1 semantic export API still writes version 113.
