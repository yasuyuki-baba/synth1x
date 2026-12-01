# Voice audio component boundaries

| Component | Input boundary | Mutable state owner |
| --- | --- | --- |
| OscillatorAudioRenderer | Oscillator settings, frequencies, control words and read-only LFO view | Caller-owned OscillatorSection |
| WaveTableRead | Selected table and fixed-point read phase | Stateless |
| PulseWidthRead | Real pulse-offset coordinate and caller-provided sample lookup | Stateless |
| FmPhaseCorrection | Applied FM depth/source, phase increment and native correction enable | Caller-owned OscillatorSection |
| FilterAudioRenderer | Filter mode/resonance/saturation, signal and resolved real cutoff index | Caller-owned Filter |
| AmplitudeBlockRenderer | Per-slot shared/additional attenuation, LFO spans and aligned gain region | Caller-owned AmplitudeEnvelope |

Components must not depend on Voice, Engine, patch documents, SDK parameters or
the full render aggregate. `render/VoiceAudioConfiguration.h` adapts aggregate
settings at the segment boundary. All use the portable audio/types layer.

Voice retains physical-core selection, noise draws, stereo summing and retirement.
Compose pitch controls before the single lookup, retaining fractional receiver
values and exact integer anchors; preserve FM/PW
selection, filter setup/bypass order, VCA gain partitions and buffer alignment.
No component extraction may introduce a new RNG source, allocation or reset.
See [audio rendering](../contracts/audio-rendering.md). Public checks in
[DspBasicsTest.cpp](../../tests/DspBasicsTest.cpp) and
[FilterBehaviorTest.cpp](../../tests/FilterBehaviorTest.cpp) use generated signals
for oscillator pitch, envelope lifecycle and filter properties. They do not
establish every receiver history or original-engine sample identity.

OSC1 and OSC2 use the same Oscillator class. Both and the sub oscillator use
WaveTableRead for cyclic indexing and linear interpolation. The sub scales the
fraction after multiplying the sample delta to preserve its rounding order.
Stack lanes use the same index with discrete sample reads. At 1x a dry voice
can render independent oscillator spans before the filter. OscillatorAudioRenderer
splits spans at changes in the pitch, glide or pulse-width signals. The section
prepares the table reads once per run. All four OSC1 waveforms accumulate independent Stack lanes in
the original order. Pulse reads share a prepared width coordinate. The sub
uses its octave-adjusted phase for scalar reads and the original Stack lane
phases for discrete reads. Tonal FM, sync and ring can reuse prepared reads.
Pitch and PWM envelope changes split these runs, and each run consumes its
envelope value before reusing the buffer for oscillator audio. Each frame still
applies its FM product, carry, reset and phase advancement.
A non-Stack OSC2 noise slave draws once per frame and synchronizes on the
same master wraps. The section advances
the sub phase with OSC1, retaining the extra octave bit even while muted.

OscillatorSection owns the common native FM phase correction and the compatible
local phase used by Sync/slave/noise resets. Keep that reference distinct from the
audible phase correction. Voice resets correction on an explicit oscillator phase
start; the render adapter selects native FM independently of LFO waveform or
modulation-envelope stage. The correction accepts the applied coefficient without
an extra filter; it needs no envelope signal or pending-transition span. Native
receiver partitioning remains in OscillatorControlRenderer, with caller-owned
real FM depth and existing control spans.

[FmPhaseCorrectionTest.cpp](../../tests/FmPhaseCorrectionTest.cpp) checks cumulative
fractional phase, coefficient changes, reset/disabled behavior and synchronized
noise history with generated inputs.

FilterAudioRenderer consumes one cutoff coordinate prepared from the physical
filter envelope and receiver controls. It does not select a second envelope or
cutoff approximation. Oscillator envelope generation likewise belongs to the
physical core; adapters borrow prepared physical LFO controls.

At 1x, the dispatcher can pair the filters of two independent physical cores
whose oscillator spans are already prepared. Cores can belong to one Unison
voice or to separate polyphonic notes. Each core keeps its own coefficients,
recurrence state and limiter. The pair splits at cutoff changes on either core.
Polyphonic notes share the same dispatch regardless of how many notes are active.
The renderer completes each pair within its original MIDI receiver span and
writes each note to the output in voice order. A core without a partner uses
scalar filtering, as do unstaged oscillators and oversampled audio. Targets
without the required SIMD support use the scalar renderer.

Static and modulated FM consume the same physical-core depth buffer and phase
correction. Voice owns no separate static-FM smoother, and the audio adapter has
no static/modulated depth selector. All LFO slots enter their physical receivers
before transfer/slew; no generic normalized-input router or additional-buffer API
remains. AmplitudeBlockRenderer combines independent per-slot attenuation at the
physical VCA while preserving held spans, gain horizons and output alignment.

StereoBalance supplies only static left/right balance coefficients. Voice core
placement and output balance keep distinct positions and their defined float
multiplication order. PanLfo retains its cubic response,
state and two-millisecond half-life; common static coefficients do not move pan
across nonlinear effects or replace that receiver with a per-voice panner.

Pan LFO is an output responsibility for every input source. Voice retains core
and unison placement but has no global pan offset or unused per-voice pan state.
Engine prepares real pan controls for each MIDI subregion; output borrows one
value per active slot. The cubic curve, smoothing and lifecycle belong to the
same physical PanLfo state for all sources.

Static global balance is also an output responsibility for every caller. Voice
retains per-core/unison positions only, without a separate global sum factor.
OutputPipelineSettings has no native-performance flag selecting static balance. Keep
source/history-aware scheduling separate from that kernel and retain the
mono/stereo coefficient rules.

Ring takes precedence over FM audio processing. Its control dispatch still updates
FM targets and elapsed receiver time, but retains the physical FM slew value and
remaining samples. Disabling Ring resumes that same slew. The FM renderer passes
the current depth and whether the target is nonzero to the oscillator. Both
inform the waveform-specific Ring wrapper gain selection.

OscillatorControlRenderer refines modulation-envelope spans with each portamento
region before FM rendering. Those spans are scheduling metadata, independent of
whether adjacent real pitch values are equal. FM must retain the nested glide
dispatch boundaries; all-core envelope, glide, FM and filter ordering is preserved.

FM product correction preserves the float-product/truncated integer knots of real
phase-depth coordinates. Fractional depth interpolates adjacent knots before the
existing bounded carry/feedback step. Sync/noise retains its compatible reference
clock. Filter-envelope retrigger uses a discrete whole-level restart anchor while
keeping the real retained level through peak edits and note assignment.
