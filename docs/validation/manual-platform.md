# Optional manual platform checks

Portable tests exercise the actual SDK-independent core and bridge. They do not
instantiate an iPlug2 wrapper, editor, operating-system audio device or DAW.
These are reference steps for separate manual work on intended release platforms.
Actual GUI interaction, DAW sessions and physical devices are outside automated-test
scope. This page is not an automated coverage checklist or a pending-test backlog.
Use it when manual platform checks are requested, and record only what actually ran.

## Build and load

Check out the pinned iPlug2 SDK and required format dependencies as described in
[the build boundary](../desktop-build.md). Build Release with the root presets:

| Platform | Configure/build presets | Targets to load |
| --- | --- | --- |
| Windows | `windows`, `windows-app` | VST3, CLAP, standalone APP |
| macOS | `macos`, `macos-app` | VST3, CLAP, standalone app with AUv3 |
| Linux (experimental) | `linux`, `linux-app` | VST3, CLAP, standalone APP |

For example, run `cmake --preset windows`, then
`cmake --build --preset windows`. Repeat with the applicable APP/macOS preset.
A successful compile is a build result; verify each resulting format in a host.
On macOS verify Apple Silicon products with a native arm64 host. Record the product and SDK commits, compiler, architecture, format,
host/version, sample rate, block size and actual result outside this specification.

For a [Mac installer](../../INSTALL.md#macos) check, install each choice on its
own and then all three together. Open the app once, quit it and load AUv3 in
a DAW. Verify that the app and AUv3 can read the same saved patch. For an
[upgrade](../../MIGRATION.md#switch-from-synth1x-auv2-to-auv3), move AUv2 out
of the scan paths after exporting the sounds. Confirm that the DAW finds one
`aumu Sy1X BABA` instrument. Open a copy of an AUv2 project and record whether
the host restores the sound, A/B slots and automation in AUv3.

## Host acceptance

For every plugin format, use a fresh host session and a self-authored patch or the
explicitly imported bank. Record host input/output and steps when a failure occurs.

| Scenario | Required result |
| --- | --- |
| Scan, instantiate and open/close editor repeatedly | Host recognizes the format; editor and audio remain functional |
| Play note/chord, release keys, use sustain and release pedal | Audible notes; pedal holds released keys; release finishes without stuck notes |
| Click the **Synth1X** logo and its subtitle on Synth, MIDI and Library at 50% and 100% scale | Version and active format are legible, the Mac app shows the AUv3 editor's Audio Units mark, and the Windows and Linux apps show no format mark |
| Open **About** while holding a computer key, then release it | The note stops. Playing keys and clicking the dimmed editor leave the synth unchanged. Escape, **×** and outside clicks dismiss the panel |
| Resize with **About** open, then use Tab and Enter to follow each link | The panel stays centered. Links target the Synth1X product page and repository. On iOS check the visible addresses in portrait and landscape |
| Record/play automation of source control and master volume | Correct named control moves and audible change; reopening the editor shows host state |
| Save session after editing and selecting a file-based patch | Reopened session restores controls and selected patch without the original bank file |
| Reload session, render a new note from stopped transport | Restored source produces the same cold-start sound under equal input/setup; running DSP history is not serialized |
| Change tempo with a tempo-synced patch | Host tempo reaches the instrument without non-finite output or a crash |
| Stop/restart playback and change supported rate/buffer configuration | Instrument remains playable; normal note release and effect tails remain valid |
| Multiple instances and repeated instance deletion | Edits and state belong to their own instance; host remains stable |

Compare cold-start audio only after equal prepare/loading/MIDI history and equal
callback configuration. Arbitrary callback partitions can affect native receiver
and gain boundaries. Host plugin-identity compatibility is a separate check from
readability of an old state chunk.

In the Windows and Linux standalone apps, confirm that the About menu item and
the header logo open the same panel. Verify audio and MIDI device selection.
In the Mac app, switch the system output and change the sample rate. Under
**MIDI Input**, choose a controller, then **To Synth1X**, then **Off**. Verify
that only the selected source plays and no notes stick after a switch. Disconnect
a controller while holding a note. Check that the note releases and MIDI input
turns off.

Repeat MIDI/pedal checks with a real device. Edit a sound, close the window,
reopen it and verify the sound. Repeat after quitting and relaunching the
app. Measure device latency separately from portable tests and offline rendering.

## Synth section previews

Use **View → Section Tabs** on desktop or the Synth tabs on iOS. In a large
window, select each group, adjust the corresponding controls and switch A/B.
Check the [previews](../gui/README.md) follow the displayed sound. Swipe across
a graph background while holding a keyboard note, then release the note. Check that a
dial drag still edits its parameter. Shrink and restore the window, rotate the
device and switch to MIDI and Library. Check that no graph obscures controls
or appears on **All** or **Full Panel**.

On Linux/X11 with a retained NanoVG framebuffer, leave the editor untouched
after the library scan finishes. Check that buffer swaps stop in both the main
and Palette windows. Change a knob, send host automation, cover and uncover the
window, and open and close a popup. Check for missing or stale graphics.
With the keyboard hidden, play a MIDI note and show the keyboard while
holding it. Check that the key highlights and releases.

On **OSC**, choose Sine and Saw, raise OSC2 Pitch to +7 st and set Mix
near the center. Raise FM and enable Sync. Check the left-pointing FM arrow,
the right-pointing Sync arrow and the reset marks on **MIX (C4)**. The
**UNLINKED** trace should match the original shape. Enable Ring and check
that it replaces the FM arrow and changes the Mix endpoint to **1×2**.
Changing FM should now leave this Saw example unchanged. Raise Sub Level,
then sweep Mix to the right. Sub should dim and its plus sign should disappear.
Keep Ring on and check that both main oscillators stay highlighted.
Restore the previous sound with A/B and check all four graphs. Rotate from
1024 by 768 to 768 by 1024 points. Both orientations should group OSC1,
OSC2 and the smaller Sub waveform in the left display and keep the mix
in a wider display on the right. At 640 by 640 points, check that Sub
fits beside OSC2 without overlapping the links or the mix.
Drag the Mix and Sub Level markers independently. Select Pulse on both
oscillators. Drag the first falling edge of either waveform and check that
both widths change. Switch both to Saw and check the points disappear.
Repeat the switch via host automation and drag immediately at the previous
edge. The old point should no longer edit Pulse Width.

On **Filter/Amp**, set Cutoff near the middle and raise Resonance. Try all
five filter types. Move Env depth through 63 and check that the ENV marker
crosses CUT from left to right. Changing Attack should reshape only the
filter envelope. Drag CUT horizontally, vertically and diagonally. Check
Cutoff, Resonance and both together. At depth 63 drag the ENV readout and
check that only Env depth changes. Drag the four points in each envelope
and check their knobs. The sustain segment should stay horizontal. A drag
past the panel edge must stay with the point until release.

Record host automation. Check only edited axes receive gestures, with no
changes on a tap or background swipe. Interrupt a drag by resizing or
closing the editor. Check the gesture ends and the knob works again.

On **Voice**, drag Polyphony between 1 and 32, then select Mono or Legato
and drag a glide endpoint. Raise Unison Voices from 1 to 8. Drag the outer
points horizontally for Spread and vertically for Detune. Check that they
move in opposite directions. Drag Gate to zero and back up. Editing a
disabled section should keep it off.

On **All**, route LFO 1 to Filter with Amount above zero. The blue arc
should extend clockwise from Cutoff. Move Env depth above and below 63.
The inner arc should change direction while the pointer and blue arc stay
put. Disable LFO 1 and switch A/B. Check the arcs and header legends follow
the current sound. Try the same steps in **Full Panel** and **Filter/Amp**.
Route Mod env to FM and toggle Ring to hide and restore the FM arc.
Route an LFO to Pulse Width and switch between Saw and Pulse on OSC1
with OSC2 set to Saw.

On **Mod**, toggle Tempo independently on both LFOs. Check that Rate and
the graph change from Hz to a musical division together. Move Rate slowly
within one division, then across its boundary. Check that Key sync leaves
the units unchanged. Drag one LFO point horizontally for Rate, vertically
for Amount and diagonally for both. Check that the other LFO is unchanged.

On **FX**, enable Effect and Chorus. Switch Effect through all ten types.
Check that the right knob reads Output for distortion and compression, Mix
for Decimator and Ring Modulator, and Feedback for phasers. Switch between
**All** and **FX** and recall another sound with A/B. Check that the label
follows the selected effect and fits the available width.
For Decimator, sweep Hold from 1 to 128 samples and Bit Depth from 16 to
1 bit. Switch back to distortion and check that the units disappear.
Check that the phasers show sweep endpoints and that the other types show
input and output. Raise Chorus Depth and switch Voices between 1x, 2x and
4x. Check the tap count, then move Feedback across 64 and watch the bar
reverse. Disable each section and check that its preview dims.
With EQ Level and Tone at 64, switch the host from 44.1 to 96 kHz. Check
that the rate above the EQ graph updates and the high end rolls off less.
Drag each FX point. Check the corresponding knobs against the
[graph controls](../gui/README.md). A vertical drag on Ring Modulator
must leave the unused parameter alone. Test both bars on Chorus and Delay
and move Delay Mix beyond 64. Shrink the window until only Delay and EQ
remain and check that their points still work.

## Library and keyboard interaction

With a large library, change a saved sound and return the dial to its original
value. Check the edit marker in both the header and tooltip. The bank, tags,
filter and scroll position should stay unchanged.

For a library with more banks than fit on screen, open the bank selector and check
platform-menu scrolling, wheel/trackpad behavior and selection near both ends.
Verify indentation, disabled parent headings, All banks and This folder, then open
another menu to confirm custom popup rendering is restored. Check both Windows
and macOS; portable presentation tests do not exercise native menu interaction.

In a temporary desktop library, use **Add... → Add files...** for one patch,
drop multiple files on the list and use **Add folder...** for a nested bank.
Include `Warm Pad.sy1x.xml`, a `.sy1x` patch and an unrelated `settings.xml`
in the folder. Confirm that only the patches appear and **Show all sounds**
clears the registration filter. Check that **Save** on the `.sy1x` patch
prompts before writing to the original filename.

Use **Save → Save as...** with an existing preset. Decline
replacement and verify the original bytes are unchanged. Repeat and close
the confirmation dialog without accepting. Then approve replacement and
reload the saved sound. A new filename should save without prompting.

Edit the loaded sound and use **Save → Export...** outside the library.
Check that the selection, sound name, `*` marker and library count stay
unchanged. Import the exported copy and verify that it contains the edit.
On macOS AUv3, export to a folder outside the sandbox and check both a new
file and a confirmed replacement. On Linux, try a name without the extension
and check that declining replacement keeps the existing `.sy1x.xml` intact.

Open an original Synth1 patch and check that **Save** opens **Save as...**.
For a local Synth1X `ver=200` file, cancel the conversion once and check that
the original remains. Confirm it and check that the new `.sy1x.xml` file replaces
the `.sy1` file and retains its favorite, tags and Program Change assignment.
Repeat with an existing `.sy1x.xml` sibling and check that neither file changes.

Load the same local file in A and B, then make different edits in each.
Choose **Save → Rename...**. Cancel once, try a name that already exists,
then confirm a new name. Check the filename, stored title, original suffix,
favorite, tags and Program Change assignment. Switch slots and verify that
both show the new name and retain their edits and `*` markers. Reload the
file to verify that the edits stayed unsaved. Check that linked files cannot
be renamed. For an archive entry, verify that only **Save as...** and
**Export...** are enabled. Export a copy and then use **Save as...** to
create an editable local copy. Verify that the archive remains unchanged.

Load a favorite and assign a free number under **MIDI → Program Change...**.
Check that the Library row's right-click menu shows the number as occupied.
Remove the assignment on the MIDI tab and verify that the number is free.
Repeat with a non-favorite and check that assignment is unavailable.
See also the [iOS library checks](../apple-auv3.md#check-the-ios-sound-library).

Refresh a library with named Bass/Pad sounds and feature-rich patches. Check that
manual tags use ordinary text and inferred tags use muted text in the same row.
Filter/search both kinds without changing the sounding patch. Use Auto tags to
hide and restore a suggestion, reopen the editor, and confirm persistence. Enter
the same tag manually with different case; it should appear once in the manual
color. Check narrow/overflowing tag columns and selection/readability on both OSes.

Toggle multiple tags in the checked tag menu and verify AND results, the selection
count/tooltip, All tags reset and DAW session recall. Refresh/reopen a large
library twice, then add, remove and replace loose/ZIP sounds externally and
refresh. Check that the updated list and tags reflect the current sources while
the sounding patch and manual/hidden-tag overrides remain intact.

With a filtered library, use Ctrl/Command+F, type a query and confirm it with
Enter. Move with arrows, pages and Home/End: the candidate outline should move
without changing the sounding title. Enter should load it; Escape should return
to the sounding entry if still in the results. Check empty results, invalid
sources, catalog refresh, mouse selection, software-keyboard performance, and
ordinary text editing/host shortcuts while the editor is unfocused. On the
standard keyboard, click white/black keys at different heights and drag between
keys; verify note release on mouse-up. Check PC note release on hiding, focus
loss and editor close. Mouse, PC and external notes share ordinary MIDI ordering
rather than independent ownership of the same pitch.

On iOS, use a polyphonic sound with a short release. Hold two different
on-screen keys and lift one finger. The other key should stay lit and sound.
Repeat with both fingers on one key and verify it releases only on the last
lift. Then hold a key and open the OSC1 waveform menu with a second finger.
Lift both fingers and dismiss the menu. Check that no note or highlight
remains and that tapping the same key again immediately plays and releases it.

Scroll the Library with wheel/trackpad input and drag the scrollbar thumb from
top to bottom; click the track to jump. Check a short/empty list, fractional
rows, first/last bounds, clipped drawing and row/favorite hit tests after scrolling.
Move the keyboard candidate across either viewport edge: reveal only the needed
rows with a short transition, keeping the sounding patch unchanged until Enter.
Check that refresh/filter changes clamp the viewport and session recall restores
the first visible row after scanning. No page buttons should remain.

Use the bank selector arrows alongside its menu. Check identical selectable
ordering, parent folders with direct sounds, All banks and disabled end buttons.
Keywords/tags/favorites and the sounding patch must survive a bank change, while
the registration-only restriction and scroll/candidate reset.

At the standard editor size, check the shared larger type across Synth, MIDI,
Library, header/footer and popup menus. Exercise long choices, long patch/bank
names and tags, extreme unit readouts, Chorus lower-row labels and the compact
filter envelopes. Text should remain inside its control without reducing the
choice font. Confirm numeric-entry hit areas and menu/full-value tooltips.

Resize the standalone window from its frame horizontally, vertically and at a
corner, then shrink it again. Text and controls should scale together at a stable
aspect ratio and fit both available dimensions within the supported scale range.
Check wide and tall windows, maximization/restoration and tiling layouts: the
parent should retain its requested bounds, with unused space when its aspect
ratio differs from the canvas. Test the editor corner handle where available. Open/close
Keyboard at a changed scale and exercise popup, numeric-entry and note hit areas.
In a DAW, resize the host-owned view and check the same uniform fit without
resize-request loops. Repeat on Windows, macOS and Linux and on displays with
different platform pixel scales.

Outside AUv3, check the Synth, MIDI and Library tabs. Scale stays below the
header logo, the sound count aligns below the patch display, and the footer
groups Palette... (where available), Oversampling and Keyboard. Check that clicking beside the logo or
using Scale or View does not open About. Enlarge the view beyond the screen
and reduce it through the header Scale control. Select 75/100/125% from its arrow, then click the numeric field
and enter `112.5%`. Enter commits; Escape and invalid inputs retain the scale.
Check the actual readout after ordinary resizing, maximization and Keyboard
open/close. Requests exceeding the work area or rejected by a plugin host must
fit accepted bounds and display the accepted scale. Close/reopen the editor in
the same instance and confirm its scale is retained. Choose **Set Current Zoom
Level as Default**, then change the current zoom and open a new instance.
Confirm it requests the saved zoom. For standalone, restart the app and verify
the same preference. Restore the original default after the check. Sound
automation, patch exports and project sound state keep display preferences separate.

On desktop choose **View → Section Tabs**. Check **All** and the five focused
tabs at 50%, 100% and 125%. Drag horizontally on a heading or between controls,
then drag a knob across a tab boundary. The knob should keep the gesture.
Hold a PC keyboard note while switching sections and release it afterwards.
On a Windows touchscreen, hold a piano key with one finger and switch tabs
with another. Open a menu during a held note and check for stuck keys.
Verify the selected section survives visits to MIDI and Library. A fresh
instance should remember the display mode and start on **All**. Switch back
to **Full Panel** and confirm the original control positions and values.

The bridge caches mapped source snapshots by a published parameter revision and
random-history validity. Same-value setters, loads and recall publish revisions;
history notifications, pending filter edits, phase resets and master volume remain
callback-visible. PlaybackBehavior compares cached callbacks with explicit refresh.

For non-gating DSP profiling, build `Synth1XRenderProfile` and run:

```sh
./build/core/Synth1XRenderProfile render-profile.csv --blocks 1024 --rounds 3
```

The CSV records thread CPU/wall means and a final-block hash. These offline
measurements do not certify device latency or a hard real-time deadline.

## Palette window

From Synth, MIDI and Library, open **Palette...** in the footer. Verify that a
second click raises the same modeless window and that the main editor remains
usable. Verify all General colors are visible together, with the selected cell outlined;
switch between cells and confirm the adjacent inspector follows the selection.
Verify the left/right pairs match the palette order in the GUI contract.
Switch between General and groups: all cells must retain their positions.
Cells restricted to General must be dimmed and unselectable in groups. Only explicitly
set group colors show Custom; inherited and unavailable cells have no extra
labels. Swatches, HEX values and Custom badges must update immediately after
editing, Use General and Reset group.
Change General panel/text/control colors with the picker, HEX and sliders,
including 0%, 50% and 100% opacity. Check the Synth controls, MIDI, Library,
popup menus and software keyboard. Repeated redraws must not accumulate opacity.

Override one group's panel/text/heading/knob colors; other groups must retain
General. Verify **Use General**, **Reset group** and the default Filter overrides.
With both General edits and group overrides, click **Default colors**: Cancel,
Escape and Return must preserve the preview. **Restore defaults** must reset all
scopes immediately, without saving until Apply. Cancel/discard after resetting
must still restore the opening palette. An already-default palette must not show
a reset confirmation.
Make text transparent and confirm Palette's fixed entry button, edit window and
discard confirmation remain readable. Change a color, then Cancel or close the
palette window: Keep editing must retain both the window and preview; Discard
changes must restore the opening palette and close. Escape/Return in the
confirmation must keep editing, and repeated close requests must not stack
prompts. Verify the title-bar close does not hide the palette before confirmation
on each platform. Unchanged colors, selection-only actions and edits restored to
their opening values close without a prompt. Verify an uncommitted valid HEX or
opacity entry is included when closing through the title bar. Closing the main
editor must close its child and restore the opening palette directly. Apply a
change, reopen the editor and open a second instance; verify the
saved preference loads, while already-open instances retain their appearance.
Switch sounds/A/B and recall DAW state without changing the active palette.

Check the palette window at OS DPI scales used on the platform, including closing
the parent editor while the window or native picker is open. A failure to write
preferences must show an error and leave editing/cancellation available. Use a
temporary user-data directory for destructive preference-file experiments.


## Palette import/export

From the palette window, export a draft with transparent General colors, several
group overrides and inherited colors. Include a valid HEX/RGBA value still being
typed when clicking Export. Verify the chosen file contains the complete draft,
while the active preference file remains unchanged when exporting elsewhere.
Export must leave the edit unsaved; Cancel/title-bar close still asks before
discarding it. Cancelling either file chooser must leave the preview unchanged.

Import the exported file in another editor, verify all colors, alpha values and
Custom badges, then Cancel/discard: restore the opening palette. Repeat with
Apply and reopen to verify activation. Import malformed, oversized and unsupported
XML files and verify the preview remains intact with an error message. Test paths
with non-ASCII characters. Export with and without an extension; verify `.xml`
when omitted. Export to an existing file and test both cancelling and confirming
replacement. A failed export must preserve editing and the current preference.


## Background images

In the palette editor, choose PNG and JPEG images, including a Unicode filename.
Verify immediate main-surface preview, fixed-color palette/recovery controls and
centered cover without stretching at different window scales and with Keyboard
shown/hidden. Make General Panel/Header and Filter Panel half-transparent and
fully transparent; the image must show through panels without opacity accumulating
on redraw. A transparent header must reveal only the Background color; the image
must begin at the header's bottom edge. Switch Synth/MIDI/Library and verify the background remains available.

Cancel the chooser and reject a corrupt/unsupported or oversized image: preserve
the current preview. Check the 8 MiB, 8192-pixel-side and 16-megapixel limits.
Remove image, then Cancel/discard and verify restoration. Default colors must
reset colors while retaining the image; an image alone must not trigger the color
reset confirmation. Image selection/removal must participate in close confirmation.
Apply an image, delete the original source and reopen: the saved background must
still appear. Export/import on another settings directory must retain the image;
import a color-only palette and verify removal. Cancel/discard an import must
restore the opening image. Malformed embedded image data must preserve the current
appearance and show an error. Use temporary settings directories for these checks.
