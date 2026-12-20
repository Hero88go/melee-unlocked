#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
export DEVELOPER_DIR="${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}"
port/ios/Engine/prepare.sh
xcodebuild -project port/ios/MeleeUnlocked.xcodeproj -scheme MeleeUnlocked \
  -destination "generic/platform=${PLATFORM:-iOS}" \
  -configuration "${CONFIGURATION:-Debug}" \
  -derivedDataPath "$PWD/build-ios/DerivedData" CODE_SIGNING_ALLOWED=NO "$@" build
