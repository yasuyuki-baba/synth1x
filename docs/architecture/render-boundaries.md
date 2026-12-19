# Render boundaries

## Mapping and state

Decode file versions and indexed parameters in the [loading adapter](source-conversion.md).
Render policy uses named controls. Unknown random history limits compatibility
claims but must not select a different algorithm. Never select behavior by
patch title, bank, ordinal or source hash.

A mapper cache hit requires the same live destination, source values, field
presence, native context and relevant history. Replacing an object at the same
address requires an explicit remap. Keep runtime performance offsets out of
cached source values and [saved state](../contracts/processor-state.md).

## Scheduling

- Dispatch MIDI before preparing the shared LFO blocks. Only the engine
  advances the shared clocks and the CRT stream used by LFOs and ARP.
  See [modulation](../contracts/modulation.md) for draw and reset order.
- Apply channel pitch bend once per receiver region, independently of LFO
  activity. Keep routed MIDI pitch separate. Use physical-core portamento
  for glide and preserve its boundaries even when adjacent pitch values match.
- Preserve envelope, glide, FM and filter order across cores. Components
  borrow narrow settings and caller-owned state. Check header isolation with
  the [DSP header audit](../../tools/audit_dsp_headers.py).
- Keep per-core placement in the voice and global balance and pan in the
  [output pipeline](output-pipeline.md). Widen Float32 audio only at the host
  boundary for double output.

## Compatibility constraints when batching voices

Keep each [physical core's history](voice-lifecycle.md) independent. At 1x,
two prepared filters can share a SIMD operation across notes or Unison lanes.
Split at a cutoff change on either lane, finish within the MIDI region and
sum in voice order. An unpaired core must retain the same recurrence.

Preserve Stack lane order, the sub oscillator's extra phase bit while muted
and its interpolation rounding. Keep the Sync and noise reset clock separate
from audible FM phase correction. Noise draws still occur once per host frame
for a non-Stack OSC2 noise slave.

Ring takes priority over FM audio. Continue updating FM targets and elapsed
time while holding the physical slew value and remaining length. Resume the
same slew when Ring turns off. Preserve the distinction between current depth
and a nonzero target when selecting Ring gain.

See [audio rendering](../contracts/audio-rendering.md) for waveform, gain,
filter and oversampling behavior and [verification](../validation/coverage.md)
for regression tests.
