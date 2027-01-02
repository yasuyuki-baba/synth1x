# Synth1X

[![CI](https://github.com/yasuyuki-baba/synth1x/actions/workflows/build.yml/badge.svg?branch=main&event=push)](https://github.com/yasuyuki-baba/synth1x/actions/workflows/build.yml)
[![License: GPL-3.0-or-later](https://img.shields.io/badge/License-GPLv3%2B-blue.svg)](LICENSE)
[![C++20](https://img.shields.io/badge/C%2B%2B-20-blue.svg)](DEVELOPMENT.md#build-and-test)
[![iPlug2](https://img.shields.io/badge/Framework-iPlug2-orange.svg)](https://github.com/iPlug2/iPlug2)
[![DeepWiki](https://img.shields.io/badge/DeepWiki-synth1x-blue.svg)](https://deepwiki.com/yasuyuki-baba/synth1x)

Synth1X is a virtual analog synth built to play your Synth1 patches and preserve their original sound.

**Listen and compare** · Stereo MP3 · 256 kbps

<table>
  <tr>
    <th scope="row">Demo 1 · 0:18</th>
    <td><a href="docs/audio/afterimage-synth1.mp3?raw=true">Synth1</a></td>
    <td><a href="docs/audio/afterimage-synth1x-1x.mp3?raw=true">Synth1X</a></td>
    <td><a href="docs/audio/afterimage-synth1x-8x.mp3?raw=true">Synth1X (8x oversampling)</a></td>
    <td><a href="docs/audio/synth1x-demo-1.zip?raw=true">Patches + MIDI</a></td>
  </tr>
  <tr>
    <th scope="row">Demo 2 · 1:00</th>
    <td><a href="docs/audio/sweep-synth1.mp3?raw=true">Synth1</a></td>
    <td><a href="docs/audio/sweep-synth1x-1x.mp3?raw=true">Synth1X</a></td>
    <td><a href="docs/audio/sweep-synth1x-8x.mp3?raw=true">Synth1X (8x oversampling)</a></td>
    <td><a href="docs/audio/synth1x-demo-2.zip?raw=true">Patches + MIDI</a></td>
  </tr>
</table>

Each version uses the same patches, MIDI and mix levels for that track.
The synth plays every part, including the drums, with no external samples or effects.
In Demo 2, listen for the plucked chords opening up around 0:20 as the mod wheel raises the filter cutoff.

Each ZIP includes the `.sy1` patches, a multitrack MIDI file, individual MIDI parts and a mixing guide.

We played C4 on **2,000 patches** in Synth1X at 1× and in Synth1 v1.13 beta 3.
The median stereo waveform error was **0.0041%**, and **96%** of patches
had less than 0.1% error. See the [audio comparison](#synth1-audio-comparison)
for the full range of results and what accounts for the largest differences.

- Loads Synth1 patches (`.sy1`) and saves edits as [Synth1X patches](docs/patch-format.md) (`.sy1x.xml`).
- Import patches and ZIP, RAR, or 7z banks from disk or a
  [direct HTTPS link](docs/gui/patch-library.md#add-from-url). Linked sounds
  work offline. Choose **Refresh** to check for updates.
- Search by name, filter by tags, and mark favorites.
- Runs on Windows, macOS (Apple Silicon), and Linux (experimental) as VST3,
  CLAP, or standalone. AUv2 is available on macOS.
- Free and open source under [GPL-3.0-or-later](LICENSE).

Synth1X starts with Init and an empty library. No patches are bundled.

![Synth1X editor showing the Init patch](docs/images/synth1x.png)

## Synth engine

- **Sound sources** - two main oscillators and a sub oscillator, with noise,
  pulse-width modulation, FM, hard sync and ring modulation.
- **Tone and modulation** - resonant low-pass, high-pass, band-pass and diode
  filters, filter and amplifier ADSR envelopes, an oscillator modulation
  envelope, and two LFOs with tempo and key sync. Each LFO can modulate pitch,
  pulse width, FM, filter cutoff, amp level or pan.
- **Performance** - up to 32 polyphonic voices, with unison drawing from the
  same voice pool. Mono and legato modes, glide, and a tempo-synced arpeggiator.
- **Output** - multi-effects, chorus, delay, EQ, and selectable oversampling up
  to 16×.

Solid arrows carry audio. Dotted arrows carry note events or modulation. The sub oscillator
follows OSC 1's phase. All voices share the effects after the voice sum.

```mermaid
flowchart TD
    subgraph notes["Note input"]
        direction LR
        midi["MIDI notes"] -.->|ARP on| arp["Arpeggiator"]
        arp -.-> alloc["Voice allocation"]
        midi -.->|ARP off| alloc
    end
    subgraph voices["Per voice"]
        direction LR
        osc1["OSC 1"] --> mix["Oscillator mix<br/>Optional ring modulation: OSC 1 × OSC 2"]
        sub["Sub oscillator"] --> mix
        osc2["OSC 2"] --> mix
        osc2 -.->|FM| osc1
        osc1 -.->|Hard sync| osc2
        mix --> filter["Filter"] --> amp["Amplifier"]
        fe["Filter envelope"] -.-> filter
        ae["Amp envelope"] -.-> amp
    end
    subgraph output["Shared output"]
        direction LR
        sum["Voice sum"] --> fx["Multi-effects"] --> eq["EQ / Tone"]
        eq --> pan["Pan"] --> delay["Delay"] --> chorus["Chorus"] --> out["Stereo out"]
    end
    notes -.-> voices
    voices --> output
```

## Download and install

Choose a download from the **Assets** section of the
[latest release](https://github.com/yasuyuki-baba/synth1x/releases/latest).

| Platform | Download | Plug-in formats |
| --- | --- | --- |
| [Windows x64](INSTALL.md#windows) | Setup EXE or ZIP | VST3, CLAP |
| [macOS 13+ on Apple Silicon](INSTALL.md#macos) | Signed and notarized DMG | VST3, CLAP, AUv2 |
| [Linux x86_64](INSTALL.md#linux) (experimental) | tar.gz | VST3, CLAP |

The standalone app is available on all three platforms. On Windows and macOS,
select it during installation if you want to play without a DAW.

See the [installation guide](INSTALL.md) for setup, plug-in locations and
rescanning, and the [verification scope](docs/README.md#verification-scope)
for details on host and device testing.

Upgrading from Synth2 0.1.x to Synth1X 0.2.x or later requires manual migration.
See the [migration guide](MIGRATION.md) before upgrading.

## Using Synth1X

- [Load the instrument and add your first patches](INSTALL.md#load-and-play)
- [Browse the library by keyboard](docs/gui/patch-library.md#keyboard-patch-selection)
- [Save or export an edited sound](docs/gui/patch-library.md#saving-and-edited-sounds)
- [Compare two sounds with A/B](docs/gui/patch-comparison.md)
- [Assign a favorite sound to MIDI Program Change](docs/gui/patch-library.md#program-change-slots) or check the [MIDI Implementation Chart](docs/midi-implementation.md).

## Synth1 audio comparison

### 2,000 patches at C4

We measured the difference between Synth1X and Synth1 v1.13 beta 3 over
each 3.5-second recording, including the release. The error is the RMS
level of the stereo difference divided by the RMS level of the Synth1
recording. We left the volume and timing unchanged. All 99 controls we
checked matched on every patch.

![Stereo waveform error for 2,000 patches in ascending order. The median was 0.0041%, the 95th percentile was 0.0767% and the maximum was 3.89%.](docs/images/patch-comparison-2000.png)

The vertical axis uses a logarithmic scale. Each step up means ten times
the error. Three patches exceeded 1% error. Synth1X keeps fractional volume
levels as a note fades in. Small differences at this stage can grow when
an effect such as the Decimator processes the sound.

[Measurement details and analysis of the eight largest differences](docs/validation/reference-comparisons.md#2000-patches-at-c4)

### Rydeen bank at three pitches

In a separate test, we rendered all 15 patches in the official Rydeen bank
with Synth1 and Synth1X v0.2.0 at C2, C4 and C6. Across the 45 comparisons,
the largest normalized stereo waveform error (NRMSE) was **0.027%**.
Even in that case, the difference signal had about **1/3,700** of the
Synth1 reference's RMS amplitude, or
**71 dB below** the reference RMS. The 99 compared patch controls matched in
every run.

![Stereo waveform error between Synth1X and Synth1 v1.13 beta 3 for 15 Rydeen patches at C2, C4 and C6, plotted against the 0.5% comparison target.](docs/images/rydeen-comparison.png)

Each dot is one patch at one pitch. The panels share a logarithmic scale, with
smaller errors toward the left. The dashed line marks the project's
[0.5% comparison target](docs/contracts/validation.md#precision-audio-acceptance).

#### Waveform excerpts

![Separate Synth1 v1.13 beta 3, Synth1X and difference waveforms for Rydeen melo A2 at C4 and Rydeen Strings 1 at C2.](docs/images/rydeen-waveforms.png)

For each of the two highest-error patches, the figure shows the 20 ms window
with the largest RMS difference in the left channel. All three traces in each
column share the same amplitude scale. The bottom row shows the difference
between Synth1X and Synth1. The NRMSE labels use the full stereo renders.
[Results and test conditions](docs/validation/reference-comparisons.md#rydeen-bank-comparison)

## Oversampling

Synth1X offers 2×, 4×, 8× and 16× oversampling in addition to its 1× mode.
Hard sync can generate harmonics above half the output sample rate. These
can fold back into the audible range as unwanted tones, a form of digital
distortion called aliasing. Oversampling runs the synth at a higher internal
sample rate and filters out high frequencies before converting back to the
output rate, reducing that foldback.

The difference can be easier to hear on high notes with hard sync or
strong FM, which can generate substantial high-frequency energy. Mellow
low notes or patches with a low filter cutoff may sound similar across
settings. Above 1×, smoother pitch modulation can make subtle vibrato
more noticeable. A smoothed random LFO glides between pitches.
Changes in square-wave LFO timing can stand out when modulating pitch
over a wide range or filter cutoff at high resonance. Fast Mod Env attacks
on OSC2 pitch and FM amount also change within each sample. Pulse-width
sweeps stay smooth through slow attacks and the end of the decay. If the
envelope retriggers during a sweep, it picks up from the current level.
On patches with distortion, the more precise 100 Hz high-pass filter can
change the bass response. Choose 1× to keep the original sound.

Higher oversampling settings increase CPU load because the synth processes
more samples. Try playing the same phrase at 1× and 4×, then choose the
lowest setting that gives you the sound you want.

![Spectra of the same C6 hard-sync note at 1×, 4× and 16×. Harmonic peaks remain visible at every setting, and the peaks between them fall as oversampling increases.](docs/images/oversampling-spectrum.png)

In this example, the ratio of energy between harmonics to energy at the
harmonics fell by **26 dB at 4×** and **38 dB at 16×** compared with 1×. [Test conditions](docs/validation/reference-comparisons.md#oversampling-example)

## Development

Build from source and run the tests with the [development guide](DEVELOPMENT.md).
See the [contribution guide](CONTRIBUTING.md) for bug reports and pull requests.

## License

SPDX-License-Identifier: GPL-3.0-or-later

Synth1X's project-owned source code is free software: you can redistribute it and/or
modify it under the terms of the GNU General Public License as published by the
Free Software Foundation, either version 3 of the License, or (at your option)
any later version.

It is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY;
without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR
PURPOSE. See [LICENSE](LICENSE) for the complete terms.

The editor embeds Liberation Sans and Liberation Mono under the
[SIL Open Font License 1.1](Synth1X/resources/fonts/LICENSE.txt).
Native packages include their copyright notices and license in
`notices/fonts-LICENSE.txt`.

Third-party components retain their own licenses and notices. This grant
does not establish redistribution rights for separately authored user patches
or historical assets; see the
[distribution requirements](docs/publication/README.md).
