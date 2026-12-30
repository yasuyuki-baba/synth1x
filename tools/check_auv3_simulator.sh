#!/bin/bash
# Run on a Mac with Xcode. Do not alter the user's installed simulators or PATH.
set -euo pipefail
cd "$(dirname "$0")/.."

ios=$(xcrun simctl list runtimes available --json | python3 -c 'import json, sys
for runtime in json.load(sys.stdin)["runtimes"]:
    if ".iOS-" in runtime["identifier"] and runtime["isAvailable"]:
        print(runtime["identifier"])
        break')
if [[ -z "$ios" ]]; then
  message="AUv3 simulator checks skipped. Install an iOS Simulator runtime in Xcode."
  echo "::warning::$message"
  if [[ -n "${GITHUB_STEP_SUMMARY:-}" ]]; then
    echo "$message" >> "$GITHUB_STEP_SUMMARY"
  fi
  exit 0
fi

bash tools/build_auv3.sh simulator
xcrun --sdk macosx clang++ -std=c++20 -ISynth1X/core tests/native/AUv3TouchTargets.cpp \
  -o build/iplug-auv3-simulator/touch-targets
axe_dir=$(mktemp -d "${TMPDIR:-/tmp}/synth1x-axe.XXXXXX")
trap 'rm -rf "$axe_dir"' EXIT
(
  cd "$axe_dir"
  curl -fsSL --retry 3 -o axe.tar.gz https://github.com/cameroncooke/AXe/releases/download/v2.4.1/AXe-macOS-v2.4.1-universal.tar.gz
  echo "8863d3a5dea5d03347dcea593591556b71dec601b307135e659ac1848eb951bb  axe.tar.gz" | shasum -a 256 -c -
  tar -xzf axe.tar.gz
)
export PATH="$axe_dir:$PATH"

# Collect both devices' results even if the first test fails.
status=0
for family in iPad iPhone; do
  python3 tools/smoke_auv3_simulator.py "$family" || status=1
done
exit "$status"
