# Installing Synth1X

Download the file for your operating system from the **Assets** section of
the [latest Synth1X release](https://github.com/yasuyuki-baba/synth1x/releases/latest).

| Platform | Installer | Manual installation |
| --- | --- | --- |
| [Windows x64](#windows) | `Synth1X-windows-setup.exe` | `Synth1X-windows.zip` |
| [macOS 13+ on Apple Silicon](#macos) | `Synth1X-macos.dmg` | - |
| [Linux x86_64](#linux) (experimental) | - | `Synth1X-linux.tar.gz` |

Close your DAW and the standalone app before installing or updating. If you
are upgrading from Synth2 0.1.x, follow the [migration guide](MIGRATION.md)
before replacing Synth2.

The Windows ZIP and Linux tar.gz each contain a `Synth1X` folder. Extract the
archive first. When updating manually, replace each old plug-in with the
complete new file or bundle. Keep `LICENSE` and `notices/` with your download.
The file `dependencies.json` lists the source and SDK revisions.

## Windows

### Setup

1. Run `Synth1X-windows-setup.exe` with administrator privileges.
2. Setup selects VST3 and CLAP on first installation.
   Choose **Custom installation** to change formats or add the standalone app.
3. Finish Setup and [open Synth1X](#load-and-play). Setup uses the shared
   plug-in folders below. The standalone app defaults to
   `C:\Program Files\Synth1X`.

### SmartScreen

The Windows installer and binaries are unsigned. SmartScreen may warn you
when you run Setup or launch the standalone app. If you trust the download,
select **More info > Run anyway** when Windows offers that option. Managed
computers may restrict unsigned software.

### Manual installation from ZIP

Extract `Synth1X-windows.zip`. If Windows blocks the ZIP, check the source
before using **Properties > Unblock > Apply** and extracting it again.
Copy the formats your DAW supports to the corresponding folders.

| Product in `Synth1X/` | Destination folder |
| --- | --- |
| `Synth1X.vst3` (entire folder) | `C:\Program Files\Common Files\VST3\` |
| `Synth1X.clap` | `C:\Program Files\Common Files\CLAP\` |

These shared folders usually require administrator permission. Copy the entire
VST3 folder, including its `Contents` subfolder. If your DAW supports a custom
scan folder, you can use a folder you own and add it to the DAW's search paths.

For standalone use, keep `Synth1X.exe` and any accompanying runtime files together
in a folder you own and launch the executable. You can create a shortcut for future use.

## macOS

Synth1X requires Apple Silicon (arm64) and macOS 13 or later. Starting with
v0.2.8, the release DMG is signed with Developer ID and notarized by Apple.

**Upgrading from AUv2 or a test build?** Follow the
[migration guide](MIGRATION.md#switch-from-synth1x-auv2-to-auv3) first.
Export your patches and move `Synth1X.component` out of the Components
folders before installing. The installer leaves it in place. AUv2 and the
new Mac AUv3 share an identifier, so keeping both installed can cause a DAW
to load the wrong version. Project recall depends on your DAW.

1. Open `Synth1X-macos.dmg` and double-click `Synth1X.pkg`.
2. The installer selects all three items by default. Use **Customize** to
   change the selection. Keep **Standalone app and AUv3** selected to install
   both together.
3. Follow the prompts and eject the disk image.
4. Open `Synth1X.app` once to register AUv3. Keep the app installed. You can
   quit it before using the instrument in a DAW with AUv3 support.

| Product | Installed location |
| --- | --- |
| VST3 | `/Library/Audio/Plug-Ins/VST3/Synth1X.vst3` |
| CLAP | `/Library/Audio/Plug-Ins/CLAP/Synth1X.clap` |
| Standalone app and AUv3 | `/Applications/Synth1X.app` |

If you previously installed Synth1X manually, check the matching folders
under `~/Library/Audio/Plug-Ins/` in your home folder. Remove any older
copies of the formats you just installed to avoid duplicate entries in your
DAW. Then [reopen your DAW and rescan](#load-and-play).

## Linux

The Linux build is experimental. It targets x86_64 on Ubuntu 24.04
(glibc 2.39) or a compatible newer distribution. The editor requires X11
and OpenGL 3. Wayland sessions need XWayland. Runtime dependencies include
GTK3, FreeType, fontconfig, ALSA, JACK, PulseAudio and libcurl.

On Ubuntu 24.04, install any missing runtime dependencies with this command.

```sh
sudo apt-get install libgtk-3-0t64 libasound2t64 libjack-jackd2-0 libpulse0 libgl1 libcurl4t64
```

Extract `Synth1X-linux.tar.gz` on Linux to preserve permissions and symlinks.
Copy the formats you need from the extracted folder.

| Product in `Synth1X/` | Destination folder |
| --- | --- |
| `Synth1X.vst3` (entire bundle) | `~/.vst3/` |
| `Synth1X.clap` | `~/.clap/` |
| `Synth1X` (standalone) | A folder you own, such as `~/.local/opt/Synth1X/` |

Create missing folders. Keep any `Synth1X.clap.resources` directory beside
`Synth1X.clap`, and any `Synth1X.resources` directory beside the standalone binary.
Keep the VST3 bundle intact, including `Contents/x86_64-linux/Synth1X.so` and its
resources. The standalone app requires a working ALSA device or JACK server.
For other Linux platforms, see the [build guide](https://github.com/yasuyuki-baba/synth1x/blob/main/docs/desktop-build.md).

## Load and play

### In a DAW

1. Reopen your DAW after installation.
2. Enable the installed format, check its scan paths and run a plug-in rescan.
   If Synth1X previously failed scanning, use the host's option to retry failed
   or blocked plug-ins.
3. Load **Synth1X** on an instrument/MIDI track. Select the MIDI input, enable
   track monitoring and configure your audio output.

### Standalone

On Windows and Linux, open Synth1X and select your audio device and MIDI input
in the app settings. On macOS, choose the output in **System Settings > Sound**,
then open Synth1X and click **Keyboard** to play. In the Mac app's **MIDI Input**
menu, select one connected controller, **To Synth1X** for a virtual input from
another app, or **Off** to disable external input. MIDI input starts off.

### Load a patch

Synth1X starts with Init and an empty library. You can add your own Synth1 patches.

1. Open the **Library** tab.
2. Choose **Add... → Add files...** to select a patch (`.sy1`, `.sy1x.xml` or
   `.sy1x`) or a ZIP, RAR or 7z bank. Use **Add folder...** for a whole folder.
3. Click a patch name in the list to load it, then play a note.

The default oversampling factor is 1x. Higher factors use more CPU and can change
tone and level. Reduce the factor or increase your audio buffer if playback
crackles.

### If the plug-in is missing

Check the installation folder, the formats and CPU architecture your host
supports, and the DAW's scan log. On macOS, run your DAW natively on Apple
Silicon. Intel and Rosetta hosts cannot load these arm64-only plug-ins.
If AUv3 is missing, check that you installed the app, open it from Applications,
then quit and reopen the DAW. If necessary, log out and back in to refresh
Audio Unit registration, then rescan.

A successful build is not a guarantee of host/device compatibility. See the
[manual platform checks](https://github.com/yasuyuki-baba/synth1x/blob/main/docs/validation/manual-platform.md) for verification scope.

## Uninstall

Close the DAW and standalone app. If you used Windows Setup, uninstall
Synth1X from **Settings > Apps > Installed apps**. Otherwise, remove the
Synth1X products from the installation folders listed for your platform.
On macOS, removing the app also removes its AUv3 extension. An older AUv2
component remains separate. Rescan if the DAW still lists the plug-in.

Removing the products leaves your user data in place. The default library is in
the `Library` subfolder of the user data directory. A custom library stays in the
folder you selected.

| Platform | User data directory | Standalone device settings file |
| --- | --- | --- |
| Windows | `%APPDATA%\Synth1X\` | `%LOCALAPPDATA%\Synth1X\settings.ini` |
| macOS VST3 and CLAP | `~/Library/Application Support/Synth1X/` | - |
| macOS app and AUv3 | `Library/Application Support/Synth1X/` inside the extension sandbox | - |
| Linux | `~/.local/share/Synth1X/` | `~/.config/Synth1X/settings.ini` |

On macOS, the app and AUv3 share a library. To open an existing library from
another format, select its folder with **Add... → Choose library folder...**.
The standalone app saves its session in
`Library/Application Support/Synth1X/Session.plist` inside the app sandbox.

On Linux, `$XDG_DATA_HOME` replaces `~/.local/share` when set. An absolute
`$XDG_CONFIG_HOME` replaces `~/.config` for the standalone settings.
