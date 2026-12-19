# Source-version conversion architecture

Patch parsing, source-version conversion, value mapping, render-policy selection
and DSP processing have separate responsibilities. Select an immutable conversion
strategy once per load, then use the shared `Synth1PatchMapper` across versions.
Do not spread source-version checks into DSP kernels or create version-named
mapper subclasses to encode loading rules.

| Source | Conversion contract |
| --- | --- |
| 100 / supported named unversioned | Pre-105 curves followed by 105 conversion; dependent fields read original source |
| 104 | Its selected conversion table; MIDI assignment words retained |
| 105–106 | Versioned curves and original-source sensitivity conversion; legacy MIDI assignments discarded; p21=128 resolves to 127 |
| 107–108 | Legacy dependent conversion and discarded MIDI assignments; p21=128 retained |
| 109–113, including 112 | Selected version's table, extended MIDI words and p21=128 |

The loader accepts explicit versions 1–113. Versions outside the native conversion
table above, including 99 and 101–103, retain the legacy pre-105 conversion path.
Their acceptance does not imply independently verified original-engine behavior.

Source 105–108 resets phase dials p91/p92 to zero. FM p45 retains its source dial.
Source 105–106 resets Unison spread p84 to 64; source 104 and 107–113 preserve
explicit spread values. The omitted spread default is 64. These conversions do
not replace the original source metadata.

Keep source presence, resolved controls and render values separate. Reject versions
outside the accepted range and invalid fields before mutating processor state. Serialized source
limits, public host ranges and DSP limits are independent; preserving a source
integer does not require expanding host automation ranges.

## Choosing a conversion path

For native legacy inputs, resolve the complete default overlay once. Decoding
already resolved controls a second time through the family converter changes
omitted fields. Typed legacy imports and older non-native states instead use
family-specific remaps and implicit defaults. Preserve their predicate order.
The historical corrections depend on source fields and have limited evidence
outside those combinations.

Version 200 bypasses legacy conversion. See [patch loading](../contracts/patch-loading.md)
for the distinction between saving a Synth1X patch and exporting a Synth1 patch.

Prepare the import workspace and immutable maps before audio processing.
Changing conversion strategy invalidates the mapper cache and controller
context. Reuse the workspace on the audio thread.
