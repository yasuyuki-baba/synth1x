#!/bin/bash
# Build the AUv3 host and check the embedded extension. Only --store signs for distribution.
set -euo pipefail
cd "$(dirname "$0")/.."
build_options=(CODE_SIGNING_ALLOWED=NO CODE_SIGNING_REQUIRED=NO)
ios_platform=OS
app_name=Synth1X.app
case "${1:-}" in
  macos) platform=; sdk=macosx; minimum=13.0; plugins=Contents/PlugIns; contents=Contents/; app_name='Synth1X AUv3.app' ;;
  ios) platform=iOS; sdk=iphoneos; minimum=16.0; plugins=PlugIns; contents= ;;
  simulator)
    platform=iOS; sdk=iphonesimulator; minimum=16.0; plugins=PlugIns; contents=
    # Keep all targets on the same architecture, including the archive readers.
    ios_platform=SIMULATOR
    build_options=(ARCHS=arm64 CODE_SIGNING_ALLOWED=YES CODE_SIGN_IDENTITY=-)
    ;;
  *) echo 'Usage: bash tools/build_auv3.sh macos|ios|simulator' >&2; exit 2 ;;
esac
build="build/iplug-auv3-$1"
configure=("-DSYNTH1X_RELEASE_TAG=${SYNTH1X_RELEASE_TAG:-}" "-DSYNTH1X_APP_BUILD=${SYNTH1X_APP_BUILD:-1}")
case "${2:-}" in
  '') ;;
  --archive|--store)
    [[ "$1" != simulator ]] || { echo 'A simulator cannot be archived.' >&2; exit 2; }
    build="$build-${2#--}"
    # Only the app overrides this default. Installing build tools or static
    # libraries in Products would produce a generic archive.
    configure+=(-DCMAKE_XCODE_ATTRIBUTE_SKIP_INSTALL=YES)
    if [[ "$2" == --store ]]; then
      configure+=("-DSYNTH1X_APP_ID=${SYNTH1X_APP_ID:?}" "-DSYNTH1X_STORE_TEAM=${APPLE_TEAM_ID:?}"
                  "-DSYNTH1X_APP_PROFILE=${SYNTH1X_APP_PROFILE:?}" "-DSYNTH1X_UNIT_PROFILE=${SYNTH1X_UNIT_PROFILE:?}")
      build_options=(CODE_SIGNING_ALLOWED=YES)
    fi
    ;;
  *) echo 'Expected --archive or --store.' >&2; exit 2 ;;
esac
cmake -S . -B "$build" -G Xcode -DSYNTH1X_IPLUG2_FORMATS=AUV3 \
  -DSYNTH1X_BUILD_TESTS=OFF -DSYNTH1X_BUILD_TOOLS=OFF -DIGRAPHICS_RENDERER=METAL \
  ${platform:+-DIPLUG2_IOS_DEPLOYMENT_TARGET=$minimum} \
  ${platform:+-DIPLUG2_IOS_PLATFORM=$ios_platform} \
  ${platform:+-DCMAKE_SYSTEM_NAME=$platform} "-DCMAKE_OSX_SYSROOT=$sdk" \
  "-DCMAKE_OSX_DEPLOYMENT_TARGET=$minimum" -DCMAKE_OSX_ARCHITECTURES=arm64 \
  "-DPython3_EXECUTABLE=$(command -v python3)" "${configure[@]}"
if [[ -n "${2:-}" ]]; then
  archive="$PWD/$build/Synth1X.xcarchive"
  destination='generic/platform=macOS'
  if [[ "$1" == ios ]]; then destination='generic/platform=iOS'; fi
  xcodebuild archive -project "$build/Synth1X.xcodeproj" -scheme Synth1X -configuration Release \
    -destination "$destination" -archivePath "$archive" "${build_options[@]}" \
    GCC_GENERATE_DEBUGGING_SYMBOLS=YES DEBUG_INFORMATION_FORMAT=dwarf-with-dsym -quiet
  app_path=$(/usr/libexec/PlistBuddy -c 'Print :ApplicationProperties:ApplicationPath' "$archive/Info.plist")
  [[ "$app_path" == "Applications/$app_name" ]]
  app="$archive/Products/$app_path"
else
  cmake --build "$build" --config Release --target Synth1X -- "${build_options[@]}" -quiet
  app=$(find "$build" -name "$app_name" -type d -print | sed -n '1p')
fi
test -n "$app"
unit="$app/$plugins/Synth1XUnit.appex"
app_id=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleIdentifier' "$app/${contents}Info.plist")
[[ "$(/usr/libexec/PlistBuddy -c 'Print :CFBundleIdentifier' "$unit/${contents}Info.plist")" == "$app_id.AUv3" ]]
[[ "$(/usr/libexec/PlistBuddy -c 'Print :CFBundleDisplayName' "$app/${contents}Info.plist")" == Synth1X ]]
printf 'Verified Synth1X bundle IDs %s and %s.AUv3\n' "$app_id" "$app_id"
for bundle in "$app" "$unit"; do
  plist="$bundle/${contents}Info.plist"
  plutil -lint "$plist"
  if [[ "$platform" == iOS ]]; then
    python3 - "$plist" "$build/Synth1X/AppGroup.entitlements" "$ios_platform" <<'PY'
import plistlib
import sys

with open(sys.argv[1], "rb") as file:
    info = plistlib.load(file)
families = info.get("UIDeviceFamily", [])
if not isinstance(families, list) or 1 not in families or 2 not in families:
    sys.exit(f"{sys.argv[1]} must support iPhone and iPad, got UIDeviceFamily={families}")
with open(sys.argv[2], "rb") as file:
    groups = plistlib.load(file).get("com.apple.security.application-groups")
app_id = info["CFBundleIdentifier"]
if "NSExtension" in info:
    app_id = app_id.removesuffix(".AUv3")
else:
    for key in ("UIFileSharingEnabled", "LSSupportsOpeningDocumentsInPlace"):
        if info.get(key, False) != (sys.argv[3] == "SIMULATOR"):
            sys.exit(f"Unexpected {key} for {sys.argv[3]}")
if groups != ["group." + app_id]:
    sys.exit(f"Incorrect App Group for {sys.argv[1]}: {groups}")
PY
  fi
  executable=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleExecutable' "$plist")
  lipo "$bundle/${contents}${contents:+MacOS/}$executable" -verify_arch arm64
done
# Confirm the principal class and iPlug2 classes are in the embedded binary.
principal=$(/usr/libexec/PlistBuddy -c 'Print :NSExtension:NSExtensionPrincipalClass' "$plist")
strings -a "$unit/${contents}${contents:+MacOS/}$executable" > "$build/unit-strings.txt"
for name in "$principal" IPlugAUViewController_vSynth1X IPlugAUAudioUnit_vSynth1X IGraphicsView_vSynth1X_auv3; do
  grep -Fx "$name" "$build/unit-strings.txt"
done
