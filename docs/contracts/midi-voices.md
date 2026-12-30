# MIDI, arpeggiator and voice contract

## Required behavior

Preserve the exact MIDI timeline, including sub-block offsets and equal-timestamp
ordering. Native keyboard/performance input uses one omni state. Keep sustained
upstream keys separate from generated ARP notes and Voice note flags. Routed
controller offsets belong to `ControllerRuntime` and callback adaptation; they
must not enter source getters, mapper caches or saved patch values. Restore the
mapped render controls at the callback boundary after applying performance offsets.
The Pan destination applies the resolved dial to the output balance of held and
subsequent notes, independently of amp velocity sensitivity.
When the two route offsets for a destination sum to zero, use the exact mapped
control, including any fractional value. Other destinations retain their offsets.
A routed ARP Gate edit reschedules the current step at the MIDI event's sample
offset, including when the new release falls inside the same audio callback.
The VST3 event input advertises all 16 MIDI channels and maps CC, channel
pressure and pitch bend on each channel. Process every point in a mapped
controller queue at its sample offset. For simultaneous points, preserve the
host's queue order and each queue's point order.

The AUv3 adapter delivers events timestamped before the current render block
at sample zero in arrival order. It passes all in-block offsets through unchanged.

CC7 drives the shared output-gain target at the input event's sample offset,
including when both routes are disabled. Use the Synth1 channel-volume targets
with the existing output gain smoothing. The initial value is 64, and the
running value is independent of saved Master volume, patch loads and A/B.

Program Change uses one shared library bank for MIDI values 0 to 127 on all
channels. The VST3 adapter translates the host's program parameter into the
same MIDI message handled by the other formats. Recall
uses the control thread and may wait for the library to load. When several
requests arrive before recall, the newest one takes effect.

In Synth1-compatible performance mode, both CC120 and CC123 clear the shared
keyboard and release voices using the sound's envelope. CC121 resets ordinary
bend separately from routed pitch, wheel and pedal state.
Equal-value controller setters may still split rendering or restart receivers.
Keep per-note velocity gain and actual physical-core ownership through program
changes. Combine root region limits before advancing shared modulation state.

Native ARP stop clears held keys and pedal state, but restarts the empty clock.
Random order consumes its shared draw; ordered modes do not draw random values.
An absent-key Note Off can also restart that clock. Ordered and admitted random
ARP retain empty-keyboard render boundaries at partial and full gate. Full gate
has one boundary per period, including while existing voices are releasing.
Preserve upstream LFO key/pedal tracking. Same-timestamp legato Off/On replacements retain
the sounding core through assignment, including partial/full ARP gates, bypass
binding changes and intervening same-time ordinary controllers. An unmatched
Note Off is flushed before audio advances; panic messages still take effect.
For native Mono and Legato input with the arpeggiator bypassed, a run of
same-timestamp Note Ons starts only the latest held key. Earlier pending
keys remain available for fallback. When multiple keys are released together,
remove the released fallback keys before releasing or reassigning the
sounding voice.
In Mono mode, full-gate Random ARP preserves overlap across a same-timestamp
Off/On replacement so Auto Glide can use the preceding note.
Enabling an ordered ARP on an empty keyboard starts its gate and period
boundaries immediately. These silent boundaries partition shared LFO rate slew
until the first key starts a new arpeggio. Deterministic LFO waveforms do not
by themselves invalidate the running ARP clock.

Polyphonic admission collects the keyboard state for one timestamp before
starting voices. Admit new keys most-recent first, up to the physical voice
count. Each admitted key claims its requested Unison group from the shared
pool. When the groups exceed the pool, later assignments can reuse slots
claimed earlier at the same timestamp, even within a group. A repeated
pending key retains its latest velocity/order, and a key cancelled before
admission must not start a voice. Preserve a pending key released under sustain
until pedal-up. Input traces and upstream keyboard order remain unchanged.

Mono and poly modes share the 32-core physical pool. Unison consumes physical
cores from that budget; logical note counts do not create an independent pool. Mono admission relinquishes ownership of higher
core groups without destroying receiver history. Returning to poly mode does not
resume those retired notes; a later note may reuse their physical histories. A changed effective voice count
resets the pool allocation cursor; an equal-count load preserves it. Neither
operation implies erasing the retained physical state.

In Mono and Legato, initialize the requested Unison group and render only the
first cores allowed by Polyphony. A live Polyphony change releases held cores
outside the new limit. Their DSP state stays paused until they are in range
again, when any outstanding release can advance.

A legato assignment binds the requested first physical Unison group. Continuing
cores retain their envelopes and filter note; newly admitted cores receive an
ordinary note start and their own filter note. A smaller group relinquishes its
extra cores without erasing their retained physical histories.

On entry to mono, release held physical keys outside the preceding Unison
group before the new group size takes effect. Increasing that size does not
cancel those releases. Later legato notes start the released lanes while
continuing the still-held lanes, including their separate filter notes.
Pedal-up reevaluates the most recently held mono key even when the current
sounding key remains physically down after a mode/state change.

Logical note retirement is separate from VCA/filter/FM history. Reuse decisions
inspect actual physical VCA activity. Consume pending Retrigger/Legato/Retained-
Retrigger and glide transitions at their defined start/prepare boundaries;
retirement alone must not erase a pending transition or reset every receiver.

## Verification and limits

[PerformanceBehaviorTest.cpp](../../tests/PerformanceBehaviorTest.cpp) checks
sample-accurate dispatch, equal-time order, sustain, CC121 and source/state
isolation with generated MIDI. Dispatcher markers isolate event timing from
callback-sensitive DSP histories; they do not assert whole-engine waveform
identity across arbitrary callback partitions.


Single-note results do not establish repeated-note, arbitrary live-edit or all
controller behavior. See [voice lifecycle](../architecture/voice-lifecycle.md) for ownership.

ARP absolute sample positions use integer frame counters, independently of the
Float32 sample-rate and tempo inputs. Very slow tempos saturate period/gate frame
counts before conversion, and long-running clocks must retain sub-block offsets.

Tempo and beat edits rescale the elapsed integer cycle counter using Float32
multiply/divide followed by integer truncation at each setter. Recompute gate
boundaries from that counter and the current period/gate, including live gate
edits that cross a previously queried boundary. Keep absolute clocks integer.
Do not substitute fractional pending deadlines or a Double scheduling path.

Ordered ARP selection retains the last keyboard key, octave and direction across
held-key membership edits. All generated notes retain the first-key trigger
velocity until the keyboard is reset. Bypass restores held keys in physical
press order; enabling releases bypassed keys through ordinary note events.

MIDI timestamps define input regions before the prepared/256-frame workspace
limit is applied. Restart that workspace budget at each input region while
keeping equal-timestamp event groups intact. Bend advances once per root span
of at most 32 frames; a large callback must not add an extra step by carrying
a workspace boundary across an intervening MIDI event.

A MIDI event at the workspace end remains owned by the next region. The preceding
amplitude dispatch ends there for both held and arpeggiated notes.

Mono Note Off and pedal-up reselection use the current primary physical owner
for shared native input, including the first Poly-to-Mono program/state recall.
A prior Mono note is not required to establish that ownership.
