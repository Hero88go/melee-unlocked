#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
export DEVELOPER_DIR="${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}"
port/ios/Engine/prepare.sh
xcodebuild -project port/ios/MeleeUnlocked.xcodeproj -scheme MeleeUnlocked \
  -destination "platform=iOS Simulator,id=${1:?Pass an iPhone simulator UDID}" \
  -derivedDataPath "$PWD/build-ios/DerivedData" -parallel-testing-enabled NO test
