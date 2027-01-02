#!/bin/bash
# Build the AUv3 host and check the embedded extension. Only --store signs for distribution.
set -euo pipefail
cd "$(dirname "$0")/.."
build_options=(CODE_SIGNING_ALLOWED=NO CODE_SIGNING_REQUIRED=NO)
ios_platform=OS
app_name=Synth1X.app
subtype=S1X3
case "${1:-}" in
  macos)
    platform=; sdk=macosx; minimum=13.0; plugins=Contents/PlugIns; contents=Contents/; subtype=Sy1X
    # Local registration and unsigned installer checks need sandboxed ad hoc
    # signatures. Leave generic archives unsigned and Store signing separate.
    if [[ -z "${2:-}" ]]; then build_options=(CODE_SIGNING_ALLOWED=YES CODE_SIGN_IDENTITY=-); fi
    ;;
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
  app="$build/Synth1X/Release${platform:+-$sdk}/$app_name"
fi
test -d "$app"
unit="$app/$plugins/Synth1XUnit.appex"
app_id=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleIdentifier' "$app/${contents}Info.plist")
[[ "$(/usr/libexec/PlistBuddy -c 'Print :CFBundleIdentifier' "$unit/${contents}Info.plist")" == "$app_id.AUv3" ]]
[[ "$(/usr/libexec/PlistBuddy -c 'Print :CFBundleDisplayName' "$app/${contents}Info.plist")" == Synth1X ]]
printf 'Verified Synth1X bundle IDs %s and %s.AUv3\n' "$app_id" "$app_id"
# Check the packaged resources in the actual container, including archives.
notices="$app/notices"
if [[ "$1" == macos ]]; then
  notices="$app/Contents/Resources/notices"
  [[ "$(/usr/libexec/PlistBuddy -c 'Print :CFBundleExecutable' "$app/Contents/Info.plist")" == Synth1X ]]
  test -s "$app/Contents/Resources/AppIcon.icns"
  if [[ -z "${2:-}" ]]; then
    codesign --verify --deep --strict "$app"
  fi
  cmp Synth1X/resources/RED-SWEATER-LICENSE.txt "$notices/Red-Sweater-LICENSE.txt"
else
  test ! -e "$notices/Red-Sweater-LICENSE.txt"
fi
test ! -e "$notices/Destroy-FX-LICENSE.txt"
cmp LICENSE "$notices/LICENSE.txt"
cmp Synth1X/resources/fonts/LICENSE.txt "$notices/fonts-LICENSE.txt"
cmp third_party/libarchive/NOTICES "$notices/libarchive-NOTICES.txt"
for bundle in "$app" "$unit"; do
  plist="$bundle/${contents}Info.plist"
  plutil -lint "$plist"
  if [[ "$platform" == iOS ]]; then
    python3 - "$plist" "$build/Synth1X" "$ios_platform" <<'PY'
from pathlib import Path
import plistlib
import sys

from tools.release_auv3 import check_host_audio

with open(sys.argv[1], "rb") as file:
    info = plistlib.load(file)
families = info.get("UIDeviceFamily", [])
if not isinstance(families, list) or 1 not in families or 2 not in families:
    sys.exit(f"{sys.argv[1]} must support iPhone and iPad, got UIDeviceFamily={families}")
extension = "NSExtension" in info
simulator = sys.argv[3] == "SIMULATOR"
path = Path(sys.argv[2]) / ("AppGroup.entitlements" if extension else "AppHost.entitlements")
with path.open("rb") as file:
    entitlements = plistlib.load(file)
check_host_audio(entitlements, required=not extension and not simulator, source=path)
app_id = info["CFBundleIdentifier"]
if extension:
    app_id = app_id.removesuffix(".AUv3")
else:
    for key in ("UIFileSharingEnabled", "LSSupportsOpeningDocumentsInPlace"):
        if info.get(key, False) != simulator:
            sys.exit(f"Unexpected {key} for {sys.argv[3]}")
if entitlements.get("com.apple.security.application-groups") != ["group." + app_id]:
    sys.exit(f"Incorrect App Group in {path}")
PY
  fi
  executable=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleExecutable' "$plist")
  lipo "$bundle/${contents}${contents:+MacOS/}$executable" -verify_arch arm64
done
# The macOS Audio Unit keeps the desktop codes. Mobile hosts use S1X3.
component=NSExtension:NSExtensionAttributes:AudioComponents:0
[[ "$(/usr/libexec/PlistBuddy -c "Print :$component:type" "$plist")" == aumu ]]
[[ "$(/usr/libexec/PlistBuddy -c "Print :$component:manufacturer" "$plist")" == BABA ]]
[[ "$(/usr/libexec/PlistBuddy -c "Print :$component:subtype" "$plist")" == "$subtype" ]]
# Confirm the principal class and iPlug2 classes are in the embedded binary.
principal=$(/usr/libexec/PlistBuddy -c 'Print :NSExtension:NSExtensionPrincipalClass' "$plist")
strings -a "$unit/${contents}${contents:+MacOS/}$executable" > "$build/unit-strings.txt"
for name in "$principal" IPlugAUViewController_vSynth1X IPlugAUAudioUnit_vSynth1X IGraphicsView_vSynth1X_auv3; do
  grep -Fx "$name" "$build/unit-strings.txt"
done
