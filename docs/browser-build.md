# Experimental browser build

Use Emscripten 4.0.23, CMake, Ninja and Python 3. The SDK provides Node.js; no
global Node.js or npm installation is needed for these build commands. Run from
the repository root in Bash, with the pinned iPlug2 submodule initialized.

```sh
mkdir -p build/web
git clone --depth 1 --branch 4.0.23 https://github.com/emscripten-core/emsdk.git build/emsdk
(cd build/emsdk && ./emsdk install 4.0.23 && ./emsdk activate 4.0.23)
source build/emsdk/emsdk_env.sh

emcmake cmake -S iPlug2/Examples/IPlugEffect -B build/web/sample -G Ninja \
  -DCMAKE_BUILD_TYPE=Release
cmake --build build/web/sample --target IPlugEffect-wasm-dist

emcmake cmake -S . -B build/web/synth -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DSYNTH1X_BUILD_IPLUG2=ON -DSYNTH1X_BUILD_TESTS=OFF -DSYNTH1X_BUILD_TOOLS=OFF
cmake --build build/web/synth --target Synth1X-wasm-dsp-dist
cmake --build build/web/synth --target Synth1X-wasm-dist
```

Serve the distribution over local HTTP, not `file:`:

```sh
python3 projects/Synth1X/web/serve.py build/web/synth/out/Synth1X
```

Open `http://127.0.0.1:18765/`. The on-screen keyboard is visible on load.
Play and release an on-screen key, then check the browser console. If the
browser requires a gesture, playing a key starts audio without a separate
click on **Start Audio**. After an explicit **Stop Audio**, use **Start Audio**
to turn it back on. The **Keyboard** toggle still hides or shows the keyboard.
With the on-screen keyboard visible, focus the editor by clicking it or tabbing
to it. Play chromatically with `A W S E D F T G Y H U J K O L` and change octaves
with `Z` / `X`. Leaving the editor or switching tabs releases held PC notes.
Text fields and the Online Banks dialog do not play notes.
Track build, display, note-on and note-off independently. Persistent storage,
Web MIDI, full dialog coverage and public deployment are out of scope. The
native palette window and background library scan are disabled in this build.
The browser editor does not show the **Palette...** or **Save** buttons.

In **Online Banks…**, select the example URL for Synth1 Factory Preset or Rydeen
Sound Patch Files to fill the **Bank URL** field. Then select **Load from URL**
to load the official bank through the loopback server. The server fetches only
these two URLs on demand; the banks are not bundled or saved to disk. Static
hosting does not provide this endpoint. No manual download is required.
For other banks, enter a direct HTTPS ZIP URL (up to 64 MiB) under
**Load from URL**. The browser fetches it without using the loopback server as
a proxy. The ZIP host must allow the app's origin via CORS.
Opening a bank shows it in the editor's **Library** without changing the current
sound. Automatic tags use the same inference as the desktop library, without
writing a persistent cache.
Click a Library row or use the header's previous and next buttons to
choose a patch. A selection made before audio starts is applied when you click
**Start Audio**. An unreadable ZIP or
a ZIP without patches leaves the previous bank and sound in place. The bank
is kept only in the current tab. Local files are not accepted.