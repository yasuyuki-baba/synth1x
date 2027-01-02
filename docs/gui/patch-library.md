# Persistent sound library

The Library view combines bank, tag, keyword and favorites filters. The matching
sound count sits directly below these filters and is visible only in Library;
the shared bottom status line is reserved for operation messages and errors.
The filter toolbar gives the search field and bank selector most of the width,
with compact tag/favorite selectors and utility buttons. Long bank labels retain
their ending and expose the full path in a tooltip. The search field shows a
placeholder when empty. On desktop, keyboard help appears opposite the matching
count. The tag menu
uses checkmarks to toggle up to 32 selections; a sound must contain every selected
tag (AND). All tags clears only the tag selections. The button shows the active
count and its tooltip lists the selections. Selections survive session recall;
older single-tag sessions remain readable. All search
words match independently against the title, relative file/archive entry location and
tags. ASCII matching is case insensitive; other UTF-8 text matches its original
bytes. The standard desktop viewport fits 17 rows with 30-unit row spacing.

On iPhone and iPad, narrow windows keep search and bank navigation in the first
row and move the remaining filters and actions to a second row. Sound, Bank and
Tags share their column boundaries with the tap targets. The list fits whole
rows to the available height and keeps its scroll offset within the new limits
when the window rotates or the keyboard opens.

A right-hand scrollbar shows the position within
all matching sounds; drag its thumb or click its track to jump. The mouse wheel
scrolls continuously (including fractional trackpad deltas), with a short visual
transition rather than replacing pages. Previous/next selects
within that filter. Only explicit sound selection loads a sound. Registration,
refresh, filtering and metadata edits preserve the sounding processor.
The processor starts with Init and the library starts empty; no factory bank is
bundled, privileged or automatically added.

Library work has a visible activity label and an indeterminate animated bar next
to the filters. The first scan shows Loading library and explains that files and
automatic tags are being prepared, rather than reporting zero matching sounds.
Refresh keeps the existing catalog visible and available for audition while showing
Updating library. Its known sound count remains in the header. Adding sounds and saving
have their own activity labels. Activity follows the actual background job,
independently of search/filter messages, and ends when that job is consumed.
It does not claim a completion percentage or introduce a minimum wait.

After a successful scan, an empty library offers Add, while an empty filtered
result offers clearing a filter. A failed initial scan shows Library unavailable
and points to Refresh and the status-line error. A failed refresh retains the
previous catalog and reports the error in the status line.

The persistent [A/B header](patch-comparison.md) retains both sounds. The selected
side receives Library loads; switching sides preserves the current filters. The
display shows only the selected sound's patch name and edited marker on the first
line, with the selected entry's bank path on a smaller second line and its tags
on a third line. Header tags use the same manual/automatic colors as the list;
long content is ellipsized and the tooltip includes every tag. Init and sounds
without a matching catalog entry show only the patch name. The tooltip includes
the full title, bank path and tags. The display remains clickable to open the Library view. The
selected result row uses a contrasting background, a left accent stripe and a bold
title; favorites remain a separate indicator. Long titles are ellipsized at the
end and long bank paths at the beginning, using measured UTF-8-safe text widths
to prevent column overlap. Row tooltips expose the full title, bank path and tags. Filtering does not change the selected
sound or mark another row as selected.

Clicking a bank name in the BANK column selects that exact bank through the same
filter path as the bank selector. Clicking an individual visible manual or
automatic tag toggles that tag in the AND filter, using the tag menu's case
matching and 32-tag limit. Search text, favorites and the other tag selections
remain intact; bank selection clears registration-only filtering as usual.
These links reset the scroll/candidate and preserve the sounding patch and edit
baseline. The filter toolbar reflects each selection. A compact row beside the matching
count lists active bank, search, favorites, registration and tag conditions as
removal buttons. Clicking a condition removes only that condition and preserves
all others. Long labels are measured and ellipsized; hover reveals the complete
condition. A measured `+N more` button opens a native, scrollable menu for removing
individual conditions that do not fit. This row keeps the result viewport's
height unchanged; keyboard help remains visible when no conditions are selected
and is also available on the matching count's tooltip. Bank/tag links use a hand
cursor and an accent underline on hover. Tag gaps, overflow markers and column
gutters do not audition a sound; sound-name cells and the separate favorite
indicator retain their own actions. SOUND uses a narrower column so BANK can
show more of a long directory/archive path without reducing tag space.


## Keyboard patch selection

Ctrl+F (Windows) or Command+F (macOS) opens Library and focuses the search field.
Enter commits the query; while editing text, ordinary edit keys stay with the
text field. In Library outside text entry, Up/Down move the outlined candidate,
Page Up/Down move by one result page, and Home/End jump to the first/last match.
Movement clamps at the ends and never loads a sound. Enter loads the candidate;
Escape clears the outline and returns the view to the sounding entry when that
entry belongs to the current results. The filled selected row and persistent
header continue to identify the sounding patch until a successful load.

Navigation follows the active bank, keyword, tag and favorite filters, reveals
the candidate with the smallest necessary scroll and handles empty results.
Arrows keep the viewport still while the candidate is fully visible; crossing
an edge scrolls by the required rows with a short transition. Wheel and scrollbar
movement never load a sound. Dedicated page buttons are not shown. Mouse audition and header
previous/next keep the keyboard candidate aligned. Shortcuts are editor-focus
scoped, leave modified navigation keys to the host and coexist with PC-key
performance while the software keyboard is open. No general Tab focus traversal
is provided by this patch-selection feature.

## iPhone and iPad

Tap a search or manual tag field to use the device keyboard.
The app and DAW instances share the on-device library through an
[App Group](../apple-auv3.md#check-the-ios-sound-library). Use **Refresh** to
pick up changes from another instance. Use Files to
[import patches and banks](#files-and-registration) or
[export a sound](#saving-and-edited-sounds).

## Add from URL

Choose **Add... → Add from URL...** and paste a direct HTTPS link to a
patch (`.sy1`, `.sy1x.xml` or `.sy1x`) or a bank (`.zip`, `.rar` or `.7z`).
On desktop, press Enter and confirm the file and site. On iPhone or iPad,
tap **Download**.
Synth1X validates the download and caches the file in the current library.
If the filename is taken, choose **Replace**, **Keep both** or **Skip**.
Use **Cancel** in the header to stop the transfer.

**Avoid links containing access tokens or other secrets.** Synth1X saves
each URL in plain text under `UrlSources/` in your user settings, grouped
by library. The saved URL includes the query string and omits the fragment.
Web pages and links requiring sign-in are unsupported. If a host blocks
networking, add the file from disk.

The link must point to a file with a supported extension in its path.
Only HTTPS redirects are allowed, up to five. Limits are 4 MiB per patch
and 64 MiB per bank. A download must contain at least one readable sound
with a patch version or parameter data. Use local file import for legacy
patches containing only a title.

Opening the editor, recalling a session and sending a MIDI Program Change
work offline. Only **Refresh** checks all linked files for updates.
Synth1X uses `ETag` and `Last-Modified` headers when available to avoid
downloading unchanged files. It downloads missing files in full. Network
failures and invalid downloads leave the last good copy in place. Refresh
preserves local edits and the sound you're playing.

After a bank update, the **Registered sounds** filter reflects the bank's
current entries. Sounds with the same relative file path and archive entry
keep their favorites, tags and Program Change assignments.

When the library has links, choose **Add... → Unlink URL...** to stop
checking a link. **Keep file** leaves a regular local copy.
**Delete file** removes the cached copy if
it has no local edits. Earlier one-time URL imports remain local until you
add the URL again.

## Files and registration

Choose **Add... → Add files...** to import a patch or a ZIP, RAR or 7z bank.
The desktop file picker accepts one file at a time. To add several,
drop them on the Library list. On iPhone and iPad, select one or more files
in Files. **Add... → Add folder...** imports supported files in a folder and
its subfolders.

Synth1X copies external files into the library and keeps the folder hierarchy.
Import them again to pick up changes to the originals. Files already in the
library are used in place.

Synth1X scans the library folder, subfolders and archives for `.sy1`,
`.sy1x.xml` and `.sy1x` files. It ignores other `.xml` files.
External additions and replacements become visible on refresh or
editor reopen. A manual Refresh requested during another library job is queued
and rescans after that job completes. Archives remain single files: they are read in memory and never expanded
or rewritten. Invalid sources remain visible with an error and do not prevent
other files from appearing. Selecting an invalid row preserves the current sound.

RAR banks support RAR4 stored/compressed entries and RAR5 stored/compressed and
solid entries. Password-protected banks and RAR4 solid compression are unsupported
and produce a visible source error. Each bank must fit in a single archive file. RAR and 7z
reads use the same patch/bank size limits as ZIP; their limit also counts
non-patch data and all headers because solid entries can require decoding earlier
files. Japanese/Unicode filenames do not depend on the host process locale.

7z banks support stored, LZMA, LZMA2 and PPMd data, including solid archives and
compressed headers. Encrypted 7z banks and BZip2/Deflate/Zstd compression are
unsupported and remain visible with a source error. The decoder working-memory
limit is 256 MiB; decoded headers, solid folders and BCJ2 substreams must each fit
the 64-MiB bank limit. Header entry counts are bounded before allocation.

Loose patches in the same folder share a bank, and
archive entry subdirectories form banks under the archive's relative filename.
For example, `Pads/Collection.zip/Analog/Soft` is distinct from
`Leads/Collection.zip/Analog/Soft`. The bank menu shows directory and archive hierarchy in one indented list, without
submenus. The bank selector uses the platform popup menu so long lists use OS
scrolling rather than the SDK custom popup, whose wheel handler is unimplemented.
Parents are disabled classification headings. A parent with direct sounds
offers an indented **This folder** row. Selecting a bank includes only its direct sounds; **All banks**
at the top searches across every bank while retaining tag, keyword and favorite
filters. The bank selector has previous/next buttons grouped on its right, matching the
patch selector. They follow the
menu order, skip classification headings, include All banks at the beginning,
and stop with a disabled button at each end. Switching banks retains keywords,
tags, favorites and the sounding patch, clears registration-only filtering and
resets the scroll/candidate. Empty directories are omitted. Files directly in the library root use `Library root`.
Bank paths use forward slashes on every platform. Empty folders are omitted.
Grouping leaves sound IDs, tags, favorites, source text and original archive program
ordinals unchanged. Archive directory grouping never expands or rewrites the archive.
A filename conflict offers **Replace**, **Keep both** or **Skip**, with an
apply-to-all option. **Keep both** numbers the copy before the full suffix,
as in `Warm Pad (2).sy1x.xml`. Source text and sound titles do not determine
collisions. Two different filenames may intentionally contain identical sounds.
**Replace** keeps the existing file if the incoming patch is unreadable or
the incoming bank contains no readable sounds. In a mixed bank, playable
sounds remain available and invalid entries show individual errors.

After registration, the browser clears other filters and shows exactly that
registration's item IDs, including the entries of registered archives. The registration
filter is indicated in the header. Choose **Add... → Show all sounds** to
clear all filters or select a bank to leave the registration view.
If no new sounds can be shown, the library stays unfiltered. The result summary
distinguishes registered files, skipped files and errors. No sound is automatically selected. Filesystem scans, registration and
saving run on worker jobs outside rendering; conflict choices are handled by the
editor with dialog lifetime guards.

## Saving and edited sounds

The **Save** menu lets you save, export or rename the active A/B sound.
Saving and exporting write the edits as a [Synth1X XML patch](../patch-format.md), preserving
fractional controls, reserved values and master volume. New files use the
full `.sy1x.xml` suffix, as in `Warm Pad.sy1x.xml`.

- **Save** asks before overwriting a local `.sy1x.xml` or `.sy1x` file
  in place. For a local Synth1X `.sy1` file with `ver=200`, it offers to
  replace the file with a `.sy1x.xml` file in the same folder.
  Confirming saves the edits and transfers the
  favorite, manual tags, hidden tags and Program Change assignments. Cancel
  to leave the original untouched. If the destination already exists or you
  want to keep both versions, choose **Save as...** and use a different name.
  For original Synth1 patches outside archives, linked files, Init and
  missing sources, **Save** opens **Save as...**.
- **Save as...** writes a named patch in the library. On iPhone and iPad,
  enter an optional subfolder such as `Live/Pads` or leave the folder blank
  for the library root. Use a separate local file for edits to a linked sound
  or an archive entry. Replacing an existing file requires confirmation.
- **Export...** writes a copy to a location you choose. It leaves the current
  sound, library selection and `*` marker unchanged. The copy retains its sound
  name even if you change the filename. If you export into the library folder,
  use **Refresh** to pick up the file. In the sandboxed macOS version, keep the
  full `.sy1x.xml` suffix. If the picker returns a different suffix, a second
  save panel asks you to confirm the corrected filename.
- **Rename...** changes the stored patch name and filename together. On
  desktop, enter the new name in the header without a folder or extension,
  press Enter and confirm. On iPhone and iPad, enter the name and tap
  **Rename**. The file stays in its folder and keeps its original format
  and suffix (`.sy1x.xml`, `.sy1x` or `.sy1`). Rename never replaces another file.

Rename leaves unsaved edits and the `*` marker intact. If both A/B slots
refer to the file, both show the new name and keep their own edits. The
file retains its favorite status, manual tags, hidden tags and Program
Change assignments.

For sounds inside ZIP, RAR or 7z archives, **Save** and **Rename...** are
disabled. Choose **Save as...** to create an editable library patch or
**Export...** to share a copy. Both leave the archive untouched.

Use **Save as...** for Init, linked files and managed bank
records. Also use **Save as...** for `.sy1` files that lack both a title and
a version. Adding a title alone would change how Synth1X interprets the controls.

**Save** and **Save as...** stage the complete file before publishing it.
If another instance has changed a local patch since the last library scan,
**Save** and **Rename...** stop before replacing it. Use **Save as...** to
keep your edits in a new file. Use **Refresh** to see the other instance's
changes before editing tags, favorites or Program Change assignments.
A successful save selects and reveals the file and establishes a new baseline.
Failed saves preserve the sounding state and its edit baseline.
The current sound name shows `*` when its parameter values differ from the last
load/save baseline; returning all values to that baseline clears it. Performance
MIDI, tags, favorites and browser operations do not mark the sound edited. DAW
parameter automation does. DAW project saving preserves the baseline and therefore
does not clear unsaved preset edits. Sound changes do not prompt on every audition.

## Metadata and storage

A patch with a red, green, blue, yellow, magenta or cyan `color` header shows a
matching marker beside its Library title. A missing, default or unrecognized
color leaves the row unmarked. The marker is independent of selection and
favorites. The Library offers no color editor or color filter.

Tags and favorites remain shared user preferences separate from source files and
DAW sound state. Library refresh discovers current files and archive entries, then
reuses cached validation results and automatic tags for unchanged source contents.
Only added or changed sounds are loaded and classified using an isolated bridge
on the library worker. Removed sounds disappear from the cache. No audio is
rendered and the sounding processor is not loaded.

The disposable `.archives.cache` holds catalog entries for ZIP, RAR and 7z
banks. A scan reads each archive's compressed bytes and compares their BLAKE2s
digest with the cache. A match reuses the entries without decoding the archive.
Changed banks and missing or damaged cache entries are decoded from the source.
The cache is published atomically, pruned on scan, and bounded to 128 MiB.

The disposable `.tags.cache` in the library root compares the full text of each
sound, including archive entries. For XML patches it compares the decoded
version 200 text, so indentation changes alone keep the cached tags.
Rule or loading changes must bump the cache revision. Cache publication is atomic. Missing, corrupt or incompatible
caches rebuild; an unwritable cache does not block library use. The cache is bounded
to 64 MiB; entries beyond the bound remain usable and are reclassified next scan.
It contains copies of source text and derived tags, reasons and errors, while manual tags and
hidden-tag overrides stay in separate user metadata. Backups may omit the cache.
External additions, deletions and replacements are detected on Refresh or editor
reopen; the cache does not introduce a background filesystem watcher.
Tag inference never uses filenames, bank identity or source hashes. Invalid sources
receive no inferred tags.

The manual-tag editor is a compact single footer row with a muted label and
secondary automatic-tag button. Its tooltip identifies the sound and explains
comma separation and Enter to save, keeping repeated patch names and editing
instructions out of the visible footer.

Manual tags use the ordinary text color; automatic tags use the muted text color
in the same list. Both participate in the same tag and keyword filters. Enter up
to 32 comma-separated manual tags of 128 UTF-8 bytes each and press Enter. Manual
tag spelling wins over an ASCII-case-equivalent automatic tag, which is shown
only once. Removing that manual tag reveals the inference again unless hidden.
**Auto tags...** hides individual inferred tags or restores hidden tags for the
selected sound. Hidden automatic tags remain hidden across refresh/reopen, even
when inference rules or the source change. Hiding a tag does not remove a manual
copy. User overrides are published atomically in the existing `.tags` sidecar;
legacy comma-separated tag sidecars remain readable.

Name rules recognize whole English words, camel-case boundaries (including
acronyms followed by a capitalized word, such as LDSoft) and selected leading
abbreviations. Bass accepts BS/BAS/BA, Lead LD/LED, Pad PD, Pluck PLK,
Keys KYS/KY/KEY/PNO, Organ ORG, Strings STR, Brass BRS, Wind WND, Sequence SEQ,
Bell BL and Percussion PRC/DRM. Abbreviations match leading tokens, including after numbering
or punctuation, rather than arbitrary substrings. They suggest Bass, Lead, Pad, Pluck,
Keys, Organ, Strings, Brass, Wind, Bell, Percussion, Sequence, FX and Arp. Wind
includes named woodwind and reed instruments. Sequence is a name-derived category;
it does not assert that the arpeggiator is enabled. Arp follows the actual
arpeggiator setting, including when it appears in the name. Named Pad, Pluck and
Percussion categories remain visible alongside envelope features such as Slow attack;
an amp envelope alone does not determine intended use. Name matches remain
heuristic; they are not ground truth.

Each automatic suggestion retains its matched name word/category or a settings
explanation. Hovering an automatic tag in the Library list shows that explanation;
manual tags and hidden automatic tags do not expose an automatic explanation.
Cached reasons survive refresh/reopen without loading the sound again. The
offline [tag report tool](../../tools/README.md#automatic-tag-reports) uses the same
loading and inference code and adds rule identifiers for diagnostics. No audio is
rendered for either form of explanation.

Feature tags include Poly, Mono and Legato as distinct modes resolved from settings
even when the name suggests a different mode, plus Unison, FM, Sync, Ring mod,
Noise, Arp, Distortion, Slow attack, Long release, Short decay and Filter pluck.
They describe settings, not guaranteed audible characteristics. Slow attack means
at least 150 ms nominal amp attack; Long release means at least one second nominal
amp release. Short decay requires fast attack, low amp sustain and decay within
two seconds. Filter pluck considers a fast low-pass envelope with low sustain,
positive depth and a restrained base cutoff. FM is omitted when Ring takes
precedence. No inferred tag changes DSP settings or original patch/archive bytes.

Metadata IDs use relative file plus archive-entry identity; safe encoded keys prevent
path/underscore collisions. Existing managed `banks/bank-*` directories and their
metadata remain readable with their original IDs and ordinals. Only recognized
legacy records are excluded from file indexing to avoid duplicates. Ordinary
ZIP/RAR/7z banks and loose patches remain discoverable alongside managed records.

| Platform | Default library folder |
| --- | --- |
| Windows | `%APPDATA%/Synth1X/Library` |
| macOS VST3 and CLAP | `~/Library/Application Support/Synth1X/Library` |
| macOS app and AUv3 | `Library/Application Support/Synth1X/Library` in the extension sandbox |
| Linux portable tools | `$XDG_DATA_HOME/Synth1X/Library` or `~/.local/share/Synth1X/Library` |

On desktop, **Add... → Open library folder** reveals this folder.
**Add... → Choose library folder...** changes the shared root without moving
files. Other instances using the same settings adopt the configured root on
editor reopen. The Mac app and a DAW both load the same AUv3 extension. To use
a VST3 or CLAP library in that extension, select the folder in its editor to
grant access.
Back up the complete library directory to retain
favorites, tags and Program Change assignments. URL links live separately
in your user settings.

For [linked files](#add-from-url), unlink the URL before moving or deleting
the file to prevent Refresh from downloading it again. Use **Save → Rename...**
to keep library metadata with a local patch. To remove a file, choose
**Open library folder**, delete the file and then choose **Refresh**.
File deletion leaves the current sound and saved project state intact.
Separate instances see committed file and metadata changes on refresh.

Per-file and per-archive PatchLibrary limits still apply. The catalog retains its
100,000-sound and 512 MiB decoded-text limits. Bank and display names remain bounded to 16 KiB.

Synth1X checks each file before publishing it. Replacements count only the new
contents. An oversized addition leaves earlier successful files in place and
reports the rejected file. A failed URL refresh keeps the previous file and link.

When a folder is already over the limit, the browser loads managed records and
loose presets first, then whole archives in path order. The status line names the
first skipped source. Skipped files stay on disk. Adding one in place reports
the skipped file and leaves it out of the registration count. To recover, move
a bank out of the folder, replace banks with smaller ones or remove a linked
download, then choose **Refresh**. You can reduce an oversized library in steps.
Each replacement must bring the library within both limits or reduce at least
one excess without creating or increasing another.
A failed catalog reload retains the previous valid snapshot. Catalog indices are
not host program ordinals; archive entries retain their source-bank ordinal.

## Program Change slots

Load a sound in the Library and mark it as a favorite. Open
**MIDI → Program Change...**, choose **Assign** with the sound's name and pick
a free number. On desktop, you can also right-click a favorite's Library row
to assign it directly. The numbers match MIDI values 0 to 127 in a single bank.
Patch filenames are independent of the assigned numbers.

The same MIDI menu lists assigned numbers and sound names. To free a number,
open its entry and select **Remove assignment**.
Removing a favorite leaves its assignment in place. If a sound is removed from
the library, its slot stays available for removal from this menu.

The assignments live in the library's `programs/` folder and are shared by
instances that use that library. Keep this folder with the sound files when
backing up the library. A received number recalls the sound into the active A/B
slot. An unassigned number leaves the current sound alone.

## Session recall

Each plugin instance saves its query, bank/tag/favorite filters, registration IDs,
selection, first visible row, view and edit baseline in wrapper state v2. Wrapper
v1 remains readable and retains the processor's patch name. The existing processor
state independently embeds the sounding source and edits. Recall never reloads a
selected library file, so moved/deleted/replaced files cannot overwrite the saved
sound. Sub-row scroll fractions are not saved. Project recall applies the restored
filters to the current catalog. If the initial scan is still pending, its result
sets the bounds for the restored scroll offset. Project recall also supersedes
pending jobs' browser and baseline updates.

The standalone apps save their session on normal shutdown and restore it on
startup. The Mac app stores AUv3 state in its own sandbox. The browser state
and sounding patch belong to each instance.

## Developer references

- [Patch metadata and opaque headers](../patch-format.md#metadata-and-opaque-headers)
- [Automated library and editor checks](../validation/coverage.md#loading-state-and-editor)
- [Manual library and keyboard checks](../validation/manual-platform.md#library-and-keyboard-interaction)
