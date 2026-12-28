#!/bin/bash
# Generate an Xcode project and check unsigned bundles without signing credentials.
set -euo pipefail
cd "$(dirname "$0")/.."
case "${1:-}" in
  macos) platform=; sdk=macosx; minimum=13.0; plugins=Contents/PlugIns; contents=Contents/ ;;
  ios) platform=iOS; sdk=iphoneos; minimum=16.0; plugins=PlugIns; contents= ;;
  *) echo 'Usage: bash tools/build_auv3.sh macos|ios' >&2; exit 2 ;;
esac
build="build/iplug-auv3-$1"
cmake -S . -B "$build" -G Xcode -DSYNTH1X_IPLUG2_FORMATS=AUV3 \
  -DSYNTH1X_BUILD_TESTS=OFF -DSYNTH1X_BUILD_TOOLS=OFF -DIGRAPHICS_RENDERER=METAL \
  ${platform:+-DIPLUG2_IOS_DEPLOYMENT_TARGET=$minimum} \
  ${platform:+-DCMAKE_SYSTEM_NAME=$platform} "-DCMAKE_OSX_SYSROOT=$sdk" \
  "-DCMAKE_OSX_DEPLOYMENT_TARGET=$minimum" -DCMAKE_OSX_ARCHITECTURES=arm64 \
  "-DPython3_EXECUTABLE=$(command -v python3)" \
  "-DSYNTH1X_RELEASE_TAG=${SYNTH1X_RELEASE_TAG:-}" "-DSYNTH1X_APP_BUILD=${SYNTH1X_APP_BUILD:-1}"
cmake --build "$build" --config Release --target Synth1XApple -- \
  CODE_SIGNING_ALLOWED=NO CODE_SIGNING_REQUIRED=NO -quiet
app=$(find "$build" -name Synth1XApple.app -type d -print | sed -n '1p')
test -n "$app"
unit="$app/$plugins/Synth1XUnit.appex"
for bundle in "$app" "$unit"; do
  plist="$bundle/${contents}Info.plist"
  plutil -lint "$plist"
  executable=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleExecutable' "$plist")
  lipo "$bundle/${contents}${contents:+MacOS/}$executable" -verify_arch arm64
done
# Confirm the principal class and iPlug2 classes are in the embedded binary.
principal=$(/usr/libexec/PlistBuddy -c 'Print :NSExtension:NSExtensionPrincipalClass' "$plist")
strings -a "$unit/${contents}${contents:+MacOS/}$executable" > "$build/unit-strings.txt"
for name in "$principal" IPlugAUViewController_vSynth1X IPlugAUAudioUnit_vSynth1X IGraphicsView_vSynth1X_auv3; do
  grep -Fx "$name" "$build/unit-strings.txt"
done
