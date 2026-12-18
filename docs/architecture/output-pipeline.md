# Output processing ownership

Use the controls and pan values from each MIDI region. A later edit must
never change earlier samples in the callback or write outside its region.

Process nonlinear MultiFX/Phaser and EQ/Tone, global balance/Pan,
Delay then Chorus, and startup gain in that order. Preserve native gain units,
wet sample-rate guards, mono handling and the recurrence/finishing boundaries.
The delay must capture the balanced/Pan-processed input in its recirculating path.

Wet effects bypass outside 10,000 to 384,000 Hz. Explicit preparation outside
that range clears wet state. Neutral Tone still filters, while neutral Peak EQ
bypasses its band. Silent input can leave audible tails. Startup gain advances
even during silence and effect bypass.

Retain voices only in poly mode with initialized shared modulation and
at least one native shared LFO clock. Other histories need independent
evidence before extending these rules.

| Lifecycle event | Required treatment |
| --- | --- |
| Prepare in the retained-voice route | Keep held voices/allocation and startup-gain history; update rates when changed |
| Prepare outside that route | Stop notes and reset allocation/startup gain rather than promising held-note continuation |
| Native Pan/Phaser/MultiFX prepare | Preserve state after shared modulation has initialized |
| Rate change while retaining voices | Update Tone sample rate without erasing its retained history; prepare the other effect stages |
| Release in the retained-voice route | Retain Tone delay samples; reset the other release-owned effect stages |
| Release outside that route | Reset Tone along with the other release-owned effect stages |

Patch loading must not introduce an unconditional output-history reset. Output
processing never advances shared LFO clocks. These retention rules are required
behavior; component lifecycle checks alone do not establish every conditional
Engine transition or arbitrary host-history equivalence.

See [audio rendering](../contracts/audio-rendering.md) for operation-order constraints.

Delay frame targets use compatible source-dial anchors, but all integral and
fractional coordinates share one sample-processing path. A prior fractional edit
must not select a different path after reset or a subsequent integral time edit.
Tap coordinates use Float32; the common slew settles within 0.1 frame
using the native endpoint rule, then reaches the exact target. Delay Tone maps
integer coefficient knots and fractional interpolation to one three-coefficient
recurrence, with a neutral bypass that retains filter history. Algebraic
reassociation can change float rounding; record those differences separately.

Delay-time slews retain Float32 distance from each target. Updating the remaining
distance avoids stalls when the next change is smaller than one Float32 step at
a long absolute delay length. Reconstruct the current tap coordinate in Float32
and retain the shared settling rule for integer and fractional targets. Compute
the decay coefficient without subtracting nearly equal values.

Paired channels and adjacent FIR outputs must preserve each channel's tap
order and independent history. Use the scalar path where pairing changes
floating-point contraction or rounding.
