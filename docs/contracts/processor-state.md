# Processor and state contract

## Session boundaries

Host state operations use a published browser snapshot. The editor consumes a
restored snapshot on layout or idle. A session mutex protects the snapshot and
A/B changes outside the audio and MIDI callbacks.

Each source and display name is limited to 4 MiB before XML escaping. Allow
up to six encoded bytes per input byte plus 64 KiB for processor metadata.
Each slot has a separate 32 MiB browser budget. Standalone files use the
same two-slot limits as host sessions.

## Required behavior

`ProcessorBridge` is the SDK-independent host boundary. Parameter IDs, ordering,
ranges and default values are stable contracts. Continuous GUI controls retain
fractional host values; selectors and switches use discrete source values.
The CLAP wrapper declares the host-visible values of the bundled Init patch as
parameter defaults. These defaults are set when the instance is created and
remain stable across later edits and state recalls.
Version 3 processor states render continuous controls without the Synth1 integer
patch conversion. Versions 1 and 2 retain the legacy integer mapping. Validate saved values
by stable parameter ID rather than XML child order or numeric text spelling.
States for Synth1X version 200 patches retain `patchFormat="200"` and use the
direct fractional mapping mode. The processor stores a loaded `.sy1x` patch in
`presetText` as version 200 lines, so existing state readers can recall it
without parsing XML patch files. The file schema, patch format and processor
state version are independent. The legacy p126 host range is unchanged.

Host/UI editing uses continuous parameters for continuous dials and integer steps
for selectors, switches, quantized tuning, voice counts, MIDI source/destination
words and serialized metadata. Fine tuning is continuous outside its neutral band;
route sensitivity p50/p51 is continuous, while source/destination p86–p89 is discrete.
Preserve source ranges: sparse choices such as
chorus 1/2/4 must not be replaced by menu ordinals or narrowed enum ranges.
Known choices have names; historical noncanonical values remain representable.
MIDI destinations p87/p89 also preserve the disabled patch value -1 in sound state
and version 200 patch files. The named editor handles that value explicitly while
the existing host range remains 0–127. Its clamped host projection and unchanged
host echoes must not overwrite the disabled assignment.
SDK editing steps do not quantize the loading adapter or saved bridge state;
opening the editor or synchronizing SDK values must not send parameter setters
back into the processor. Fractional historical selector values remain in bridge
state until explicitly edited, while SDK controls present integer resolution.

GUI/DAW parameter resolution is independent of MIDI message resolution. Ordinary
CC data remains 7-bit, pitch bend remains 14-bit and Synth1-compatible controller
routes retain their existing integer-dial conversion. Do not infer fractional
MIDI modulation or smoothing from continuous host parameter metadata.

Read the retained legacy binary XML state format. Preserve imported source text,
loading metadata, edits and program ordinal through save/restore; recall must work
without an external bank. Preserve the selected patch display name independently
of the library; legacy states without a name recover it from embedded source
text where available. Rejected patch loads and malformed state restores must
leave the current valid state intact. A state file is not a snapshot of running
oscillators, effect delay buffers, clocks or RNG execution history.

`ProcessorState` and its codec own the binary/XML document, validation and source
context reconstruction. `ProcessorBridge` snapshots controls for saving and
applies only a fully validated decoded state. The codec owns no engine, atomics,
audio buffers or receiver clocks. Parameter metadata is a separate value type.
Patch and state I/O share a private C-locale numeric conversion without changing
the host's global locale. State documents retain legacy finite-number spellings;
version 200 patch tokens retain their stricter decimal-only syntax and range checks.

Serialize host calls. `prepare` establishes sample rate and buffer capacity before
rendering. Valid process calls produce stereo output within prepared capacity.
Reject and silence oversized callbacks without reallocating or splitting DSP to
hide the error. Prepared zero-frame callbacks accept null output pointers and
retain queued MIDI. Preserve event offsets and equal-timestamp order.
Double output is an exact widening of the float synthesis path. MIDI publication
is bounded; rejected events and overflow must remain observable. When an overflowed
batch is consumed, replace it with channel-stop messages so a dropped Note Off
cannot leave its note held indefinitely. Do not silently keep a partial batch. The 60-second host tail declaration is approximate
metadata and must not truncate the rendered tail.

## Host lifecycle

Repeated program changes, state recall, note release and subsequent playback after
reprepare must remain valid within the documented lifecycle rules. Sample-rate
changes must not manufacture a note-on or promise continuation of every physical
history. Prepared capacity, zero-frame MIDI and oversized-callback rejection
follow the process contract above; conditional voice/output retention is defined
by the [output pipeline](../architecture/output-pipeline.md).

After an internal patch recall, synchronize the native format's host-readable
parameter state before emitting edit notifications. A host querying a reported
parameter must receive the loaded value. Publishing the patch must not replay
SDK parameter setters into the already-loaded processor or round fractional
recalled controls back through discrete SDK presentation.

A host returning the current SDK-presented value is synchronization, not a new
source edit. Ignore that echo at the native host boundary, including stepped
presentation of fractional recalled selectors. Preserve legacy load conversion,
receiver history and serialized state. Actual host value changes and explicit
UI/controller setters still apply normally; keep their native ordering semantics.

## Verification

The public `ParameterContract` in
[LoadingBehaviorTest.cpp](../../tests/LoadingBehaviorTest.cpp) independently pins
all host IDs, ordering, ranges and declared defaults.


Public ProcessorBridge/ProcessorState/ProcessorContracts tests use self-authored
sources, explicit public parameter identities and generated save/restore data.
They verify API rejection, queues, submitted-state equality and interface behavior.
The public tests require no previous-implementation state archive.

[StateRepresentationTest.cpp](../../tests/StateRepresentationTest.cpp) verifies
stable-ID binding with reversed XML children and equivalent fixed/scientific
numeric spellings for native-context and legacy states. Unknown and duplicate IDs
remain atomic rejections after reordering.

[HostLifecycleTest.cpp](../../tests/HostLifecycleTest.cpp) covers variable block
sizes/rates, generated-patch recall, dense voices, stop/retrigger and finite
output. These generated histories do not establish arbitrary host behavior.

## Limits

Readable processor state chunks do not by themselves establish DAW plugin-identity
compatibility. Actual plugin/DAW interoperability and concurrent SDK host behavior
require platform checks.

Legacy loading resolves compatible integer parameters, including defaults and
source-version conversion, before exact promotion to floating-point dials.
Subsequent fractional edits must not undergo legacy conversion again.

The native wrapper's v3 envelope retains both A/B sounds and their edit baselines
plus the shared browser state and selected side. It accepts wrapper v1/v2 and
initializes both sides from a legacy single-sound recall. Both sound payloads and
metadata validate before committing a recall; library paths are never needed.
See [A/B comparison](../gui/patch-comparison.md) and
[library/session behavior](../gui/patch-library.md).
