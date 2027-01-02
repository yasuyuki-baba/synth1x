# Modulation and execution-history contract

## Required behavior

Engine owns shared LFO sources, clocks, routing history and the CRT random stream.
ARP draws remain bound to that same stream and retain their position in the
scheduler. Phase/VCO randomness remains separate from the Engine-owned LFO pair. Do not fit seeds to patches or add draws to conceal a mismatch.

History setters, receiver queries and clock advances are distinct ordered actions.
The shared LFO clock keeps free-rate mapping, fractional interpolation, frequency
slew and phase rescaling in Float32, matching the real control buffers.
Musical divisions, sample periods, counters and query indices remain discrete.
Preserve callback/receiver spans, slot order, random advancement, fractional-rate
handling and state retention. Disabled shared sources may still advance their
native histories. Destination enable and evidence validity are separate facts; evidence validity
does not select the rendering algorithm.

Consumers use read-only clock/random/block views. They must not advance shared
clocks, reset them or draw additional random values. Key-synchronized sources are shared across all voices. The first held
upstream key resets phase; overlapping keys do not. Generate waveform signals
after MIDI dispatch, including events inside a host block. Keep the shared CRT stream across key resets without note-based reseeding;
requested random-target resets retain their observed draw order. Reprepare does not unconditionally clear held keys or
running native history; apply the documented lifecycle and observed transition.

Source/loaded controls, explicit same-value edits and observed initialization
history remain distinct. Equal visible control values do not establish equal
clock state. Unresolved histories must stay marked unverified, rather than silently being
presented as native parity or selecting another generator.

During a full load, MIDI routing re-dispatches the loaded rate using the retained
sync mode. The ordinary rate setter follows those re-dispatches, then the sync
setter applies the new mode and re-applies the rate. Preserve that order even when
the resulting visible rate or sync value is unchanged.

History publication uses bounded storage. A full queue rejects the new event,
counts the drop and retains already accepted events in FIFO order. Slots can be
reused after consumption. Once history is lost, subsequent rendering must not
claim the original random-history path is valid. Draining the queue permits new
notifications; it does not reconstruct discarded history or clear the cumulative
drop count.

Deterministic shared LFO depth retains fractional dials for sine, triangle, saw
and square receivers. Depth mapping retains the compatible whole-dial knots and
held spans. Fractional positions combine adjacent depth responses and use the earlier
held boundary, while borrowing the same clock and leaving random history intact.
Resolved deterministic LFOs and supported oscillator-envelope destinations use
common receiver composition for every source format. Source-version conversion
remains a loading concern; a format alone must not select a second modulation,
oscillator, tuning or filter algorithm after mapping. This includes disabled LFOs,
tempo sync and overlapping keys. Random receivers use the same retained CRT
stream when evidence is incomplete. Keep that uncertainty in diagnostics; do not
invent a substitute stream or promote it to verified original-engine history.
Each active amplitude slot reaches one independent physical VCA factor.
Random held and smoothed targets retain real current/previous levels. Each
nonzero effective range uses one shared CRT draw and projects that same word
through compatible endpoint knots; a zero range consumes no draw. Queries never
advance the stream. Fractional depth edits overlay the observed integer setter
history without redrawing held targets. Subsequent draws and key-sync resets use
the fractional range. Free-rate dials retain fractions through compatible Hz
knots, including both shared slots and sync-mode restoration. Tempo sync selects
a discrete musical division while retaining the free dial. Phase counters, sample
periods and the CRT integer recurrence remain separate boundaries. Compatible target projection and downstream receiver curves
can retain plateaus; storing a fractional edit does not guarantee a distinct
audio result for every pair of nearby settings.

Shared sine amplitude and pan receivers retain the remainder of the phase-word
quotient when reading the waveform. They interpolate adjacent compatible
phase-coordinate responses, including the wrap to the first table coordinate;
exact table coordinates keep their existing values. Fractional depth and phase
remain independent coordinates. The clock's 32-bit phase-word wrapping, sample
period, held-query spans and random history remain unchanged. Native pitch,
pulse-width, FM and filter sine receivers retain compatible whole table
coordinates where phase interpolation exceeds the audio comparison bound.
Native FM receivers keep these query positions and histories. Downstream
product precision and compatibility phase correction use a common path
regardless of waveform or envelope stage.
That correction does not add coefficient filtering. Its audible phase correction
and separate compatible Sync reference are defined in
[audio rendering](audio-rendering.md).

## Input coordinates and consumption

Every active slot supplies prepared physical control values and held spans.
Pitch uses128 units per octave, filter uses1024 units of headroom-relative depth,
pulse uses128 units of relative width depth, FM uses512 units of relative depth,
amplitude uses2048 attenuation units, and pan uses64 units per side. Retain real
coordinates and compatible fractional-depth knots. Missing prepared views are
neutral. No normalized signal projection or second per-slot consumption route
remains. Filter/FM inputs enter before transfer/slew, pitch composes before the
common pitch curve, and pulse composes with the physical oscillator envelope.

Above 1x, project all six LFO waveforms for filter cutoff, pulse width and
amplitude from the shared phase and period before advancing each clock.
Sum the slots separately for unipolar cutoff and bipolar pulse width.
For amplitude, multiply the two independent gain factors at the VCA.
At a saw reset, the first internal sample uses the positive peak of the
cutoff and pulse-width LFOs and zero attenuation. Square and sample-and-hold switch
immediately at their waveform boundaries. For smoothed random, interpolate
the retained targets in the receiver's native direction at internal sample
times.

For pitch and FM amount above 1x, evaluate all six waveforms at the midpoint of each host
frame. Preserve the high side of the saw reset. Square waves switch at the
half-period and wrap. Sample-and-hold keeps its value until the next draw.
Smoothed random interpolates between retained targets. OSC2 can receive
both pitch routes while OSC1, Stack and Sub follow only the shared route.
Keep the original depth knots and apply the pitch curve after combining
the controls.

Use the projected values for [audible interpolation](audio-rendering.md#optional-audio-oversampling).
Keep the held sine value when the period would wrap the 32-bit phase word.
Preserve native receiver queries, key sync and random draws.

For OSC modulation Attack and Decay, normalize integer dials in Float32 and
compute power and scale in Float64 before rounding to Float32 seconds.
Interpolate fractional dials between these time values. Multiply by the
sample rate in Float32 before truncating to whole frames.

MIDI wheel and routed pitch use ControllerRuntime destination setters. Keep running
inputs separate from mapped/source/getter/state values. There is no additional
Voice wheel-target/amount route. Ordinary pitch bend has channel-owned receivers;
native omni ingress uses channel1. Preserve its7-bit slew targets and signed
128-units-per-octave conversion separately from the14-bit routed pitch input.
Equal-value bend messages still request a root receiver update. Source/history
admission does not select an alternative tuning or bend transfer.

## Verification and limits

[ModulationBehaviorTest.cpp](../../tests/ModulationBehaviorTest.cpp) checks
waveform bounds, depth/phase, tempo response, key synchronization, disabled shared
clock advancement and read-only consumer access.
Coverage is limited to the tested edit sequences, MIDI traffic and sample rates.

[HistoryQueueBehaviorTest.cpp](../../tests/HistoryQueueBehaviorTest.cpp) checks
queue saturation, wraparound/reuse, concurrent producers and bridge recovery of
publication after a drain. The realtime suite also checks that draining a saturated
history queue does not use the measured heap allocators.

Amplitude control composition retains each slot's physical held spans. Preserve aligned gain storage, per-core VCA state and
release/retirement behavior. An explicitly declared VCA interpolation can continue
across fragments of that dispatch. The engine's host callbacks, MIDI events,
generated ARP boundaries and receiver changes delimit complete dispatches.
Each uses its actual frame count, including callbacks shorter than the prepared
maximum and the final partial workspace of a long callback. Keep amplitude
envelope lifetime separate from gain interpolation. Release segments retain their
remaining natural horizon when a buffer ends inside an explicitly extended
dispatch; complete native dispatches retain their original progression.
Shared clocks retain their native setter/query/advance cadence; changing that
cadence requires separate compatibility validation.
There is no shared/nonshared amplitude renderer mode
or Voice-level postmix tremolo factor. The explicit offline envelope bypass
bypasses the entire VCA, including its LFO attenuation.

Engine stores physical pan controls at each MIDI subregion's depth. Output
consumes each active slot once, using that prepared value and its held span.

All pan LFO inputs use the existing output cubic response, smoothing and
retained device state after MultiFX/Tone and before wet effects. The output
balance slew retains its 88.2-frame half-life across host sample rates. Voice consumes
no global pan-LFO offset; its core/unison placement remains separate. Output
chunks must stay within the current prepared source block, including oversized
host callbacks. Preserve admitted output-region timing, semantic-silence behavior
and the receiver's existing stereo-only domain. Static non-LFO balance also
belongs to output, after MultiFX/Tone and before wet effects, independently of
source/history admission. Common output processing does not prove an unknown
source's native history.
