#!/bin/bash
# Test the embedded instrument in place. Never switch another installed copy
# off or leave a temporary build registered after the probe exits.
set -euo pipefail
app=$(cd "${1:?Expected path to Synth1X.app}" && pwd -P)
unit="$app/Contents/PlugIns/Synth1XUnit.appex"
host=${2:-build/Synth1XAudioSmoke}
id=io.github.yasuyuki-baba.Synth1X.AUv3
lsregister=/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister
[[ -x "$host" && -x "$unit/Contents/MacOS/Synth1XUnit" ]]
[[ "$(/usr/libexec/PlistBuddy -c 'Print :CFBundleIdentifier' "$unit/Contents/Info.plist")" == "$id" ]]
codesign --verify --deep --strict "$app"
for dir in /Library/Audio/Plug-Ins/Components "$HOME/Library/Audio/Plug-Ins/Components"; do
  if [[ -e "$dir/Synth1X.component" ]]; then
    echo "::error::AUv2 shares these component codes. Use a clean Mac for validation." >&2
    exit 1
  fi
done

mkdir -p build
xcrun swiftc -target arm64-apple-macos13.0 -parse-as-library -swift-version 5 Synth1X/apple/MacMidi.swift Synth1X/apple/MacSession.swift \
  tests/native/MacStandalone.swift -o build/mac-midi-test
build/mac-midi-test

registrations() {
  pluginkit -m -A -D -v -i "$id" | awk 'index($0, ".appex")'
}
existing=$(registrations)
if [[ -z "$existing" ]]; then
  cleanup() {
    pluginkit -r "$unit" || echo "::warning::Could not unregister $unit"
    "$lsregister" -u "$app" || echo "::warning::Could not unregister $app"
  }
  trap cleanup EXIT
  trap 'exit 1' HUP INT TERM
  "$lsregister" -f "$app"
  pluginkit -a "$unit"
else
  while IFS= read -r entry; do
    if [[ "$entry" != *"$unit" ]]; then
      echo "::error::Another Synth1X AUv3 is registered. Run this check in a clean test account." >&2
      exit 1
    fi
  done <<< "$existing"
fi

# Launch Services and the Audio Component Registrar update asynchronously.
for ((attempt = 1; attempt <= 30; ++attempt)); do
  if [[ "$(registrations)" == *"$unit"* ]] && \
    auval -a | awk '$1 == "aumu" && $2 == "Sy1X" && $3 == "BABA" { found = 1 } END { exit !found }'; then
    auval -v aumu Sy1X BABA
    "$host" auv3 "$app" tests/native/patches
    exit 0
  fi
  sleep 1
done
echo "::error::Timed out waiting for $id at $unit" >&2
exit 1
