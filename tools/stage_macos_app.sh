#!/bin/bash
# Assemble the desktop products in the native build tree. The Swift host and AUv3 use
# Xcode while VST3 and CLAP keep the same Ninja build as the other platforms.
set -euo pipefail
build=$(cd "${1:-build}" && pwd -P)
cd "$(dirname "$0")/.."
umask 022
[[ -x "$build/Synth1XAudioSmoke" && -d "$build/out" ]]
bash tools/build_auv3.sh macos
app=build/iplug-auv3-macos/Synth1X/Release/Synth1X.app
for binary in "$build"/out/Synth1X.{vst3,clap}/Contents/MacOS/Synth1X \
  "$app/Contents/MacOS/Synth1X" "$app/Contents/PlugIns/Synth1XUnit.appex/Contents/MacOS/Synth1XUnit"; do
  if [[ "$(lipo -archs "$binary")" != arm64 ]]; then
    echo "::error::Expected arm64 in $binary" >&2
    exit 1
  fi
done
bash tools/check_macos_auv3.sh "$app" "$build/Synth1XAudioSmoke"
# Keep a repeated stage free of retired resources from older builds.
destination="$build/out/Synth1X.app"
[[ ! -L "$destination" ]]
rsync -a --delete "$app/" "$destination/"
codesign --verify --deep --strict "$destination"
