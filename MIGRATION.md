# Upgrading to Synth1X

## Switch from Synth1X AUv2 to AUv3

On macOS the standalone app now hosts the AUv3 instrument. It replaces the
former standalone app at `/Applications/Synth1X.app`. Before updating,
save any edits to your library and back up the old app and its data in
`~/Library/Application Support/Synth1X/`. The new app starts with its own
session and uses the system audio output.

The Mac AUv3 uses the same Audio Unit identifier as the released AUv2
(`aumu Sy1X BABA`). Your DAW may recognize the replacement, but project recall
depends on the host. The VST3 and CLAP identities stay the same.

1. Back up your projects. With the old instrument still installed, use
   **Save → Save as...** to export each sound as a `.sy1` file. Save both
   sides if you use A/B. Note automation assignments and oversampling settings.
2. Quit the DAW and standalone app. Move `Synth1X.component` to a backup
   outside the plug-in folders. Check both `/Library/Audio/Plug-Ins/Components/`
   and `~/Library/Audio/Plug-Ins/Components/`. The installer leaves the old
   component in place. Keeping both registered can cause a conflict.
3. [Install the app](INSTALL.md#macos), open it once, then rescan Audio Units
   in your DAW. Open a copy of a project and check the sound and automation
   before saving. If needed, insert a new AUv3 instance, load the exported
   sounds and reassign automation.

If you tested `Synth1X AUv3.app` on Mac, export your sounds and remove that
test app before installing. Those projects reference `aumu S1X3 BABA` and
will need the new instrument inserted manually. iPhone and iPad keep
`aumu S1X3 BABA`.

The AUv3 extension stores its library in a sandbox. In the Mac app or AUv3,
choose your existing library with **Add... → Choose library folder...**
to grant access to it.

## Upgrading from Synth2 0.1.x to Synth1X 0.2.x or later

I've decided to rename the plugin from Synth2 to Synth1X to avoid confusion.
I'm sorry for the extra work this creates for anyone already using Synth2.

This upgrade requires manual migration. Starting with 0.2.x, the plugin and
standalone filenames change from `Synth2` to `Synth1X`, and user data and
standalone settings use new directories. Copy your existing library and settings
to the new locations.

The VST3 class ID, Audio Unit subtype and CLAP plugin ID also change. Export your
patches from existing instances before replacing them in your DAW projects.

On macOS the migration script copies data for VST3 and CLAP. To use that
library in the new app or AUv3, select the copied `Library` folder as above.

### Prepare your projects

Keep a copy of your DAW projects, the old Synth2 binaries and the old user data
folders. If you use a custom library folder, back it up as well. While you can
still open your projects with Synth2, prepare each instance you want to migrate:

1. In each instance, use **Save → Save as...** to export its sound as a `.sy1`
   file inside the active library folder. Use a distinct filename for each
   instance so you can find it later. If you use both A/B sounds, select and save
   each side under a different name. Keep a copy of the exported files with
   your project backup.
2. Note any DAW automation assignments and shared instance settings you want to
   reproduce, such as oversampling. A `.sy1` file carries one sound. The DAW
   project carries automation and the full plugin state.
3. Close the DAW and the standalone app before copying data or replacing files.

### Copy your library and settings

Each native package includes a migration script beside this guide. After closing
your DAW and both standalone apps, open a terminal in the extracted `Synth1X`
folder and run the preview first. The second command applies the copy. In a source
checkout, the scripts are in `tools/`.

Windows (PowerShell):

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\migrate-synth2.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\migrate-synth2.ps1 -Apply
```

macOS and Linux (Bash):

```sh
bash ./migrate-synth2.sh
bash ./migrate-synth2.sh --apply
```

The scripts copy files from the paths below and keep any files already present
in Synth1X. Review the reported skips if you have already used Synth1X. The
scripts skip links, disposable caches and temporary write files. If you use a
custom library, [copy it separately](#custom-library). Continue with the plugin
installation and DAW steps after copying.

#### Manual copy and folder locations

Before opening or scanning Synth1X, copy the contents of the old user data
folder into the new one. This brings over the default library, tags, favorites
and palette. On Windows and Linux it also carries over the standalone patch
state. If both folders already contain data, compare overlapping files before
copying.

| Platform | Old user data folder | New user data folder |
| --- | --- | --- |
| Windows | `%APPDATA%/Synth2` | `%APPDATA%/Synth1X` |
| macOS | `~/Library/Application Support/Synth2` | `~/Library/Application Support/Synth1X` |
| Linux | `~/.local/share/Synth2` | `~/.local/share/Synth1X` |

On Linux, use `$XDG_DATA_HOME` in place of `~/.local/share` if set.

On Windows and Linux, copy `settings.ini` from the old folder to the new one
before the first launch to keep your standalone audio and MIDI selections.

| Platform | Old standalone settings folder | New standalone settings folder |
| --- | --- | --- |
| Windows | `%LOCALAPPDATA%/Synth2` | `%LOCALAPPDATA%/Synth1X` |
| Linux | `~/.config/Synth2` | `~/.config/Synth1X` |

The Mac app uses the system output. Reselect your MIDI input in the app.
On Linux, use an absolute `$XDG_CONFIG_HOME` in place of `~/.config` if set.

#### Custom library

A manual copy of the user data can retain the absolute path to your old custom
library. The scripts skip that saved path. To keep the Synth2 library available
for rollback, copy the custom folder and select the copy in Synth1X with
**Add... → Choose library folder...** before editing or saving any library data.

Synth1X can open existing Synth2 palette files. Keep the original XML if you
also use Synth2, which expects the original palette tag.

Copy existing library tag settings as they are. Synth1X reads Synth2's `.tags`
files and writes `tag overrides v1` when saving tag edits. If you return to
Synth2, use the original tag files from your backup. Synth1X rebuilds its
automatic tag cache on the first scan if the new cache file is missing.

### Install and reopen

Move the old `Synth2` plugins out of your DAW's scan folders, install the
matching `Synth1X` products using the [platform installation instructions](INSTALL.md)
and rescan. The DAW will see these as new plugins.

| Format | Identifier change |
| --- | --- |
| VST3 | The four-character code used in the class ID changes from `Syn2` to `Sy1X`. |
| CLAP | The ID changes from `io.github.yasuyuki-baba.Synth2` to `io.github.yasuyuki-baba.Synth1X`. |
| Audio Unit | Synth2 used `Syn2`. Synth1X uses `Sy1X` on macOS and `S1X3` on iPhone and iPad. |

Open a copy of your project, replace each old instance with a new Synth1X
instance, and load the exported sounds from the library. If you kept them
outside the active library, use **Add... → Add files...** first. If you exported both
A/B sounds, select each side in the new instance and load the corresponding
patch. Restore any shared settings you noted and reassign DAW automation.
Check playback and automation before saving the project copy.

Launch the new standalone app and update any shortcuts. Check the
[audio and MIDI setup](INSTALL.md#standalone) on the first launch.

To return to Synth2, close the DAW and app, swap the plugin files in the scan
folders back to the old versions, then rescan. Open the unmodified project
backup with the old user data folders in place.
