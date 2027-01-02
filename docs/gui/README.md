# Editor behavior and visual contract

The default desktop Synth panel shows all sound controls in Synth1-inspired
groups. In the wide layout, oscillators occupy the left column above adjacent
Voice and Unison panels. Filter and Amplifier share the center column. The two
LFOs stack above ARP in the right column.
Effects and EQ occupy the bottom. Pan remains in the persistent header beside
Master volume on every view. Allocate panel space by control density
rather than forcing every column into identical row heights. Ordinary knobs
retain similar readable sizes; Cutoff remains the dominant larger control.

On desktop, MIDI uses one compact panel with Pitch Bend range on the left
and two aligned controller assignment rows on the right, separated by thin
dividers.
Keep selector widths close to their content rather than stretching every row
across the editor. Bend range offers the supported 0–24 semitones; imported values
outside this menu remain Custom without rewriting saved words or narrowing the
historical 0–127 host range. Pitch Bend range is independent of selecting
Pitch Bend as a routing input, and remains part of the sound. Each assignment row
contains a named Input selector, continuous Sensitivity knob and named Destination
selector. Inputs are CC1–CC11, channel aftertouch and pitch bend, stored as their
original MIDI source words. Destinations are grouped by synthesis/effect section
to keep menus within the editor; None stays at the root. Destinations retain
their source parameter IDs; None stores -1. Sensitivity displays signed -100% to +100%, with source dials
63–64 neutral. Double-clicking either Sensitivity knob sets it to 0% (source dial 64).
Numeric entry edits the original 0–127 source dial. These
assignments belong to the sound, rather than a global MIDI Learn map.
CC7 also controls the instance's output volume independently of the two
assignments. It starts at 64 and stays separate from the saved Master volume.
The historical host destination range remains 0–127; named editor edits and sound
state preserve the disabled -1 sentinel independently of the host projection.
Displaying imported assignments or synchronizing host values must not edit them.

Use **Program Change...** on the MIDI tab to assign a number to the current
favorite, view assignments or remove one. See [Program Change slots](patch-library.md#program-change-slots).

![MIDI editor: bend range and two controller assignments](../images/midi-routing.png)

The image is a native Linux CLAP editor capture at 100% scale.

Serialized metadata and reserved fields stay outside the editor; their host IDs,
patch values and state serialization remain supported.
There is no Advanced tab. Preset browsing and master
volume remain visible. The header also offers persistent [A/B sound comparison](patch-comparison.md)
for patch audition and sound editing. The supplementary [Library view](patch-library.md) accumulates
imported sounds and combines bank, tag, keyword and favorite filters.
Use the Library tab for explicit view switching rather than a duplicate Library
action button. Clicking the current patch name also opens the Library view.
Keyword search belongs in the Library view; the persistent header does not
duplicate its text input. Search and filter state remain intact across view changes.
View transitions invalidate the complete editor, including its background, after
updating control visibility. Repainting must not invoke parameter edits or sound
loading actions.

Typography uses shared logical sizes: 12 for auxiliary text, 13 for values,
14 for parameter labels and bank/tag metadata, 15 for controls, headings and list
titles, 16 for text entry and SDK menus, and 19 for the selected patch title. Native
bank/tag popups retain the platform's standard menu typography. Secondary controls
stay quiet through color and placement rather than tiny type. Choice values use
measured ellipsis at a fixed size, with full values in tooltips; Random smooth
uses the short display name Rnd smooth. Source words and saved controls are unchanged.
The standard 1280-by-840 view remains supported. Knob label/value bands reserve
space for the larger text. Panel side padding is 8 units and controls start 38
units below the panel top. Both LFOs use a selector row followed by Rate, Amount,
Tempo and Key sync, with full-size Rate/Amount knobs. Both LFO To selectors label
the oscillator pulse-width destination "Pulse Width". Chorus uses three full-width
lower-row columns.
Use Synth1's original functional groupings as a reference while retaining the
larger Nord Lead 2-inspired Cutoff and its filter emphasis. Oscillator rows frame
OSC1 and OSC2 side by side, with OSC1-based Sub and a separate interaction frame
below. OSC1 groups Wave/Detune; OSC2 groups Wave/Pitch/Fine/Track. Sub groups
Wave/Octave/Level. FM (OSC2 to OSC1), Sync (OSC1 to OSC2) and Ring (OSC1 times OSC2)
share the interaction frame. The waveform selectors carry OSC1/OSC2/Sub headings,
and interaction labels show the oscillator relationships. Mod Env and shared
mix/tuning controls remain below those frames; Pulse width, shared Fine and Start phase
labels distinguish their scope from OSC2 tuning. Tooltips explain Sub's OSC1/Mix
dependency, Ring's priority over FM, and phase settings that apply at note-on.
Voice sits directly below the
oscillators, with Mode/Auto glide above Polyphony/Glide. Adjacent Unison keeps
Enabled, Voices, Detune, Spread, Pitch and Phase in one centered row. Both LFOs
retain a selector row and full-size lower knobs in the right column. Amplifier separates
ADSR from level/velocity. EQ arranges Frequency/Level and Q/Tone in two compact rows. The bottom row distributes width by control density, keeping ordinary knob
spacing close across Effect, Chorus, Delay and EQ.

The three Effect knob labels follow the selected type. The right knob controls
**Output** for distortion and compression, **Mix** for Decimator and Ring
Modulator, and **Feedback** for all phasers. Host automation and MIDI assignments
keep the name **Effect Output** for this parameter. Ring Modulator's second knob
is dimmed and disabled, with an **Unused** label.

Time retains its tempo and
stereo-delay readout directly below it. Muted rose headings and thin internal dividers
provide hierarchy without reducing label sizes or moving controls off the main
surface.

On desktop, window-frame resizing scales the complete logical canvas, including
text and input hit areas. Standalone and plugin views outside AUv3 use the
largest uniform scale that fits both parent dimensions within the 0.5–4 scale
limits. A resize notification
never requests another parent-window resize. Different parent and canvas aspect
ratios leave unused space rather than stretching or clipping the canvas. This
space stays below the top-aligned editor in macOS VST3 and CLAP hosts when the
parent is taller than the scaled canvas. The host retains its requested size.
This policy applies equally to ordinary dragging, maximization and tiling layouts.
The corner handle also scales the UI. Both paths retain the scale when the
software keyboard changes the logical height. Platform pixel scaling is accounted
for separately. Bounds below the minimum scaled canvas
size cannot contain the full canvas at the supported minimum scale.

On desktop, use **View → Section Tabs** below the logo to give each group
more space. The first tab, **All**, shows every section together. Choose
**View → Full Panel** to recover the full height of the original panel.
Synth1X saves the display mode in `settings.xml` for new instances and
standalone launches. A fresh installation starts in **Full Panel**.

[AUv3](../apple-auv3.md) takes its size from the host, with a minimum scale of
0.2. On iPhone and iPad the section tabs are always present. **Synth** opens on
**All** when both dimensions of the editor are at least 600 points. Smaller
views start on **OSC**. In portrait the effects wrap into two rows on **All**.

| Tab | Sections | Preview when space permits |
| --- | --- | --- |
| OSC | Oscillators, sub oscillator and modulation envelope | OSC1, OSC2 and Sub shapes, active oscillator links and the resulting mix before filtering |
| Filter/Amp | Filter and amplifier | Filter frequency response and two ADSR envelopes with a shared key release marker and compressed timing |
| Voice | Voice, unison and arpeggiator | Overlapping key presses, unison pitch and stereo positions, and an arpeggio on C, E and G |
| Mod | Both LFOs | Full wave shape and amount-scaled modulation, with a compressed rate scale |
| FX | Effect, chorus, delay and EQ | Effect input and output or phaser sweep, chorus tap movement, stereo repeats and the EQ response at the host sample rate |

These diagrams illustrate settings. They update as parameters change, with no
live audio analysis. Noise and random patterns use repeatable examples. The
delay preview illustrates spacing at 120 BPM, scaled to fit eight repeats.
Use the separate tap readout for actual playback times.

**Drag a highlighted point** to move its linked knobs.
Drag diagonally to edit both axes together. A tap leaves the sound unchanged.
You can adjust a dimmed section before enabling it. On a waveform, the
crosshairs show the two dial settings, so their intersection can be off the
trace.

| Graph | Horizontal drag | Vertical drag |
| --- | --- | --- |
| OSC | Mix and Sub Level bars. Drag the first falling edge of either Pulse to change the shared Pulse width | - |
| Voice | Polyphony bar in Poly mode, or Glide at either pitch transition in Mono or Legato | - |
| Unison | Voices bar or an outer point for Spread | Detune at either outer point |
| Arpeggiator | Gate bar, even at zero gate length | - |
| LFO 1 and 2 | Rate, including tempo divisions | Amount |
| Effect | First effect control, e.g. Drive or Phaser Depth | Second control, e.g. Tone or Phaser Rate. Ring Modulator has no second control |
| Chorus | Rate in the graph. Feedback and Level on the bars | Depth |
| Delay | Feedback and Mix bars | - |
| EQ | Frequency | Level |

The two Unison endpoints move in opposite directions. The EQ point shows the
peaking band settings before Tone. The Delay bars cover the entire dial range
even when changes to the dry level leave the repeat heights unchanged.

**Modulation ranges** appear on Cutoff, OSC2 Pitch, FM and Pulse width in
the section tabs, **All** and **Full Panel**. The pointer stays at the base
value. The **ENV** arc uses the accent color (red by default) and runs from
that value to the envelope peak. The blue **LFO** arc shows the combined
range of the enabled LFOs. When both arcs appear, ENV sits inside LFO.

Each arc starts from the unmodulated setting and stops at the limits of the
dial. The ranges describe possible movement. LFO peaks may occur at different
times. Key tracking, velocity and live MIDI input are excluded. Pitch includes
both OSC2 and OSC1 + 2 routing. Noise hides the OSC2 pitch range, Ring hides
the FM range and Pulse width needs a pulse on either main oscillator.
Amp and Pan LFOs act on gains separately from the knob settings.

On **OSC**, the left display groups OSC1 and OSC2 with a smaller Sub
waveform below them. In short windows Sub moves alongside the pair.
The larger display on the right shows **MIX (C4)** in both orientations.

Each source graph shows two cycles. A dimmed shape has no path to the mix
at the current settings. Raise **Sub Level** with Mix near the center to see
the Sub shape light up and a plus sign appear. The space between OSC1 and
OSC2 shows how they interact.

- **FM** points from OSC2 to OSC1. OSC2 changes how fast OSC1 moves
  through its waveform, even with Mix all the way toward OSC1.
- **Sync** points from OSC1 to OSC2. Try tuning OSC2 up a fifth and
  switching Sync on. Dotted lines on the mix graph mark OSC2 resets.
  Closely spaced resets share a marker.
- **Ring** replaces the FM arrow. It multiplies the two signals and takes
  priority over FM phase modulation. The Mix indicator below the graph
  moves between OSC1 and the product **1×2**. With Ring off, it moves
  between OSC1 and OSC2. Sub follows the OSC1 side in both modes.

**MIX (C4)** shows the first 10.7 ms of middle C (MIDI 60) at 48 kHz and
1x oversampling. The faint **UNLINKED** line shows the same note with
FM, Sync and Ring off. Both traces use the same Mix, tuning, start phase,
noise seed, detune, Sub settings and vertical scale. The reference hides
when the traces match. This single-voice example excludes modulation
envelopes, LFOs, unison, filters and effects.

On **Mod**, each LFO shows its free-running rate in Hz. Turn on **Tempo**
to see the period as a fraction of a whole note. **D** means dotted and
**T** means triplet. The waveform stays at the same spacing while Rate moves
within one of the 30 tempo divisions. **Key sync** only affects phase reset.

On **Filter/Amp**, the filled curve shows the response at the base cutoff
(**CUT**). The second curve shows the response at the peak of the filter
envelope (**ENV**). Set **Env depth** below 63 to sweep down or above 63 to
sweep up. At 63 the curves coincide. The dotted lines mark the nominal cutoff
frequencies. The brighter horizontal line marks 0 dB.

The curves show the small-signal response at 48 kHz before drive and limiting.
They exclude key tracking, velocity, unison and LFO modulation. Narrow panels
keep the ADSR diagram when there is room for only one graph.

Drag the **CUT** marker or dotted line horizontally to change Cutoff and
vertically to change Resonance. Drag **ENV** horizontally to change Env depth.
You can also drag the frequency readouts above the graph, even when the
markers overlap.

Both ADSR graphs have four draggable points, listed from left to right.

| Point | Horizontal drag | Vertical drag |
| --- | --- | --- |
| Peak | Attack | - |
| Start of sustain | Decay | Sustain |
| Key off | - | Sustain |
| End | Release | - |

On **FX**, the Effect and Chorus previews use a nominal 48 kHz sample rate.
Disabled sections show their settings in muted colors.

- **Effect** compares a sine wave (**IN**) with the processed result (**OUT**)
  at 1x oversampling. Both traces share a vertical scale. The readouts show
  peak levels for this example. The three distortion modes include the tone
  filters. The compressor example starts at the onset of the signal.
- **Decimator** shows the average hold interval in samples (**smp**) and
  the effective bit depth of the wet signal. Hold can be fractional. Bit
  Depth steps from 16 bits down to 1 bit. Numeric entry and automation use
  the original 0–127 dials for these controls and both LFO rates.
- **Phaser** shows the frequency response at the low and high ends of the
  sweep from 20 Hz to 20 kHz. The rate appears above the curves.
- **Chorus** shows the delay of each tap before stereo mixing. At 1x the two
  channels move together. At 2x they are a quarter cycle apart. At 4x the
  fainter traces show the two additional taps. The graph magnifies shallow
  sweeps and compresses the rate scale. Read the delay range and rate above
  the graph. The feedback bar extends left for negative feedback and right
  for positive feedback.
- **EQ** combines the peak and Tone responses at the output sample rate
  shown above the graph. The curve stops at 20 kHz or half the sample rate,
  whichever is lower. Until audio setup, the editor assumes 48 kHz.

Previews appear only when the selected section has enough room for its
controls. **FX** uses two columns on wide tablets even in portrait. Shorter
windows keep the Delay and EQ previews when only two graphs fit. **All**
and **Full Panel** retain their original layouts. To swipe between sections
on a graph, start on its background, clear of the draggable points, guides
and readouts.

Click or tap a tab, or drag or swipe horizontally on the strip, a section
heading or empty panel space. Navigation stops at the first or last tab. Drags that start on
a control or key stay with it. Switching sections leaves held keys alone.
The selection stays in the open editor when changing sounds, resizing,
rotating the device or visiting MIDI and Library. The patch and host session
store neither the display mode nor the selected section.

All three iOS tabs fill the same area between the header and footer, so the
tabs and keyboard stay in place when switching views. MIDI places Bend range
and Program Change above two controller assignments. Narrow windows stack
Input and Destination beside each Sensitivity dial. In wider windows the dial
sits between the selectors. [Library](patch-library.md) wraps the toolbar and
adjusts the list to the available space.

The header groups **Master volume** and **Pan** as matching round knobs, aligned
at the label, indicator and value bands. Master volume retains the 0–1 gain
readout with three decimal places. Pan shows C at source value 64 and L/R percentages on either side;
clicking its readout still edits the original 0–127 source value. Both controls
remain visible on Synth, MIDI and Library. Moving Pan does not change host IDs,
patch values, A/B ownership or its existing DSP placement. The lower panel is
labelled EQ and retains its Tone knob.

The desktop editor outside AUv3 places **Scale** below the logo on the left, so it stays
accessible when an enlarged view extends beyond the screen. The library sound
count is below the patch display, aligned with its left edge. The footer shows
status messages on the left and groups **Palette...**, **Oversampling** and
**Keyboard** on the right. AUv3 omits the palette editor.

Click or tap the **Synth1X** logo or its subtitle at the upper left of Synth,
MIDI or Library to open **About** and check the version, format and credits.
Plug-ins display the logo for the current format. The Mac app hosts the AUv3
editor and shows its Audio Units logo. On Windows and Linux the standalone
app shows its version without a format logo. Its About menu item opens the
same panel. The panel links to the product website and GitHub.
On iOS the addresses are visible even if the host restricts opening links.

Opening the panel releases notes held on the computer or on-screen keyboard.
Use Tab or Shift+Tab to move between actions, then Enter or Space to activate.
Close with **×**, Escape or a click or tap outside the panel.

Oversampling and Scale use a bordered value field with a dropdown arrow; Scale
uses a light header label and Oversampling a muted footer label. Oversampling keeps the current multiplier visible and opens the
existing 1x/2x/4x/8x/16x quality menu on click; it does not accept text entry.
Quality remains available
in every view; moving it does not change processing, latency or session recall.

Outside AUv3, **Scale** is an editable percentage. Its dropdown arrow offers
50/75/100/125/150/175/200%; clicking the numeric value accepts direct input from
50 to 400%, including decimals and an optional percent sign. Enter commits and
Escape cancels; invalid or out-of-range input preserves the current view.
100% means the logical editor size before OS DPI scaling. Requests preserve the
canvas aspect ratio. Standalone requests are limited to the desktop work area;
the WM or plugin host owns the accepted parent bounds. If the requested size is
adjusted or refused, the canvas fits the actual bounds and the field shows the
accepted scale, rounded to one decimal place. Frame/corner resizing and keyboard
height changes update that readout too. The scale remains available in every
view and survives closing/reopening the editor within the same instance.
The arrow menu's **Set Current Zoom Level as Default** saves the accepted
percentage in `settings.xml` in the Synth1X user settings directory. The same
file stores the selected preset library location. The older `preset-directory`
file supplies the location when the XML preference is absent or invalid. Saving
the default zoom carries over the legacy location if the XML preference is
missing and leaves the old file on disk. New plugin instances and standalone
launches request the saved zoom, subject to their available bounds.
With no valid preference, they request 100%. Resizing changes the current
instance's scale. Patch and project state continue to hold sound and session
data independently of the default zoom preference.

The footer's **Keyboard** toggle opens/closes the software keyboard on every
view. It starts closed; opening increases the logical editor height from 840 to
936 while retaining the current display scale. This is an editor control, not a
sound parameter or a saved patch value. The background covers the full logical
editor bounds after every resize, including the keyboard margins.

While open and focused, PC keys `A W S E D F T G Y H U J K O L` play chromatically
from MIDI note 48 at velocity 127, matching CheapSynth01. `Z`/`X` lower/raise the
base by an octave within MIDI notes 24–96. Held PC keys are released before an
octave change; key repeat does not retrigger notes or repeatedly change octaves.
Ctrl/Command/Alt shortcuts remain available. Text entry releases and suspends PC
notes. Hiding the keyboard, losing editor focus or closing the editor releases
PC notes and the mouse key retained by the standard control.

On Linux, the standalone app and X11 plug-in editor receive native key events
over the editor's own X11 connection. iPlug2 requests detectable auto-repeat
for that connection and filters legacy release/press repeat pairs before
key translation. VST3 host-forwarded key callbacks can also reach the shared
keyboard handler. That API can report repeated presses as key-down events but
provides no metadata to identify a forwarded release/press pair as repeat.
Hosts may consume keyboard shortcuts before the plug-in receives them.

The on-screen keyboard uses iPlug2's `IVKeyboardControl` for drawing, hit testing,
dragging and velocity. Pointer hover can end while a touch is still down.
Keep the key active until release or cancellation, and send Note Off if a
resize interrupts the press. Mouse and PC notes enter the framework's
`SendMidiMsgFromUI()` queue and reach the same `ProcessMidiMsg()` path as host
MIDI. PC note messages also update the standard control through
`SendMidiMsgFromDelegate()`; incoming host MIDI uses the framework's UI delivery.
There is no separate ownership arbitration for mouse, PC and external notes of
the same pitch: ordinary MIDI note-on/off ordering applies. Keyboard input is
transient and never enters patch/session sound state.

Use restrained red accents, warm-white legends and black controls, with subtle
Nord Lead 2 influence and Synth1X's own identity. Prioritize high-use controls,
especially cutoff; do not invent unsupported instrument features to match a panel.
Bundle editor fonts so installed font families cannot change the layout.

Named selectors write actual source integers while preserving host IDs/ranges.
For example, chorus choices write 1/2/4. Opening the editor must not normalize
noncanonical values: show Default/Custom where appropriate. Numeric editing uses
source values; units are presentation only. Nominal envelope durations are not
measured note lengths. Context-dependent parameters retain source readouts until
an accurate unit conversion is available.

Host and editor numeric editing use integer steps for discrete selections,
quantized tuning, counts and MIDI source/destination words. Continuous dials
retain fractional values, including fine tuning and route sensitivity. Envelope,
fine-tuning and EQ unit readouts use the fractional dial
position rather than rounding to an adjacent integer first. Unit readouts remain
presentation only; numeric entry and host automation use the original source
scale. See the [processor contract](../contracts/processor-state.md).

`EditorLayout`, `EditorAppearance` and `EditorValueDisplay` define
the native editor geometry, appearance and value displays. Failed library
reads or invalid source loads preserve valid state. State recall retains source
text and its patch display name and does not require the source ZIP. UI notifications must not sweep imported
values through native setters and thereby change loading history.

The plugin owns the catalog, selection and dialog lifetime. Controls borrow
them. Keep presentation code independent of the SDK and send keyboard input
to the processor as MIDI.

Check label fit, disabled controls and scaling in the running editor using
the [manual platform guide](../validation/manual-platform.md#host-acceptance).

Momentary editor actions use the shared native ActionButtonControl, which starts
the SDK completion animation before invoking application code. Click feedback
must return to idle even when a menu or dialog captures the release event.
Tab and source-selection controls retain their independent selected-state behavior.

Delay Time uses host-synchronized note choices while preserving source values on
patch/state recall. The Delay panel displays the playback tempo and current left
and right tap times in milliseconds, including Spread, buffer limits and tempo
glides. The readout is audio-thread telemetry; before processing it is unavailable.

## Palette editing

The footer's **Palette...** button opens one modeless native window per editor.
The main surface stays available for preview and sound design. The palette window
and its entry button use fixed, opaque colors so a transparent or low-contrast
palette cannot hide the recovery controls. Reopening the palette window raises
the existing window without replacing its cancellation baseline.

All palette roles stay visible in a fixed two-column color grid while editing.
Related colors appear as left/right pairs, with small gaps between surfaces,
text, controls/state and the display/keyboard colors:

| Left | Right |
| --- | --- |
| Background | Border |
| Header | Header edge |
| Panel | Inner panel |
| Text | Secondary text |
| Group heading | Inner heading |
| Control | Control edge |
| Track | Pointer |
| Accent | Selection |
| Display | Display text |
| White keys | |

General and group scopes use exactly the same cell order and positions. In group
scopes, roles restricted to General keep their slots but appear dimmed and cannot be
selected or edited. Each cell shows its role, a checkerboard-backed color swatch
and RGBA value. Only explicit group overrides carry a **Custom** badge; inherited
and unavailable roles have no extra cell labels or legend. Clicking a
cell selects it for the adjacent color picker/HEX/RGBA editor without hiding the
other colors or changing their values.

**General** sets shared colors. Each Synth group and the MIDI group can override
its panel, inner panel, headings, text, borders, accents and control colors
independently. Unset group colors inherit General; **Use General** clears the
selected override and **Reset group** clears all overrides in that group.
The built-in appearance remains the only supplied palette. Its Filter panel and
heading are ordinary default overrides, not special rendering branches.

Colors accept `#RRGGBB` or `#RRGGBBAA`, a native color picker, RGB sliders/values
and opacity from 0–100%. The bottom canvas is always opaque. Transparent layers
compose above it; window/desktop transparency is not supported. Group palettes also apply to their labels, selectors and knobs;
General applies to the header, library, popup menus and software keyboard.

**Choose image...** selects an 8-bit PNG or JPEG background for the main surface below
the header, including Synth, MIDI and Library. The header never displays the image,
even when its colors are transparent. The image is centered and scaled to cover the
area below the header while retaining its aspect ratio; edges may be cropped. It sits
above the opaque Background color and below all panels and controls, so panel
opacity determines how much shows through. **Remove image** previews its removal.
Selection/removal share the color edit's Apply, Cancel and discard confirmation.
The palette window and recovery button retain their fixed appearance. Default
colors resets only colors and group overrides, keeping the chosen image.

Images are limited to 8 MiB, 8192 pixels per side and 16 megapixels. Selection and
native palette loading/import fully decode images before replacing the preview;
an unreadable or invalid image reports an error and preserves the current palette.
Encoded image bytes are embedded in preferences and exports, so moving or deleting
the original image does not break the saved appearance. No external path is needed.
Color-only files retain version 1; files with embedded images use version 2.

**Import...** and **Export...** in the palette window exchange the complete
palette as XML: General colors, every group's explicit overrides, alpha values
and the optional embedded background image. Importing a color-only palette clears
the current background image.
The exchange format is the same versioned format as `palette.xml` preferences.
New files use the `<Palette>` root. Synth1X also reads older `<Synth2Palette>`
files. Apps from before the rename require the old root to import a palette.
Import validates the selected file before replacing the preview; Apply is still
needed to activate it as the saved user preference. Missing, malformed, oversized
or unsupported imports report an error without changing the current preview or
its cancellation baseline. Cancelling the file chooser changes nothing.

Export writes the current draft, including valid pending text edits and unsaved
changes, to the chosen file. It does not Apply the palette or clear unsaved-change
confirmation. The default export name is `Synth1X-palette.xml`; an omitted extension
gets `.xml`. Replacing an existing file requires confirmation. An export failure
keeps editing available and reports the error in the fixed-color window.

Edits preview only in the owning instance. **Apply** atomically saves the palette
in `palette.xml` in the `Synth1X` user settings directory. Other instances read the
saved preference when their editors are next opened. Missing preferences restore
the built-in appearance, including when the file was deleted while an editor was closed. Sound changes, A/B and DAW
state recall do not change the palette or publish host parameter changes.
**Cancel** and the palette window close button ask **Discard palette changes?**
when the current colors or inheritance overrides differ from the opening palette.
**Keep editing** dismisses the fixed-color confirmation and retains the preview;
**Discard changes** closes the palette window and restores its opening palette.
Escape or Return in the confirmation keeps editing. Selection-only actions and
edits reverted to the opening values close without confirmation. A valid text
entry still in progress is committed to the preview before checking for changes.
Closing the main editor or unloading the plugin still restores the opening
palette directly, since host-driven teardown cannot be vetoed by a child editor.
**Default colors** asks **Restore default colors?** before replacing all General
colors and group overrides with the built-in appearance. Cancel, Escape and Return
keep the current preview. An already-default palette needs no confirmation.
The reset previews immediately after confirmation and is saved only by Apply. A failed save keeps the window open with an error and
preserves the cancellation baseline. Invalid saved preferences leave the current
palette intact and report the error in the editor status.

Palette preferences use a versioned XML document with stable role/group keys and
explicit RGBA values. They are UI-only data, separate from sound/session state.
See `EditorPaletteTest.cpp` for color parsing, inheritance, instance isolation,
transaction rollback and preference persistence/rejection checks. Native window
focus, color picker and host-specific window behavior belong to manual platform
validation.
