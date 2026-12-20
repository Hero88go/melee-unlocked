#!/bin/bash
# Run the real iOS input pipeline against programmable GameController snapshots.
set -euo pipefail
cd "$(dirname "$0")/../.."
export DEVELOPER_DIR="${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}"
sdk="$(xcrun --sdk iphonesimulator --show-sdk-path)"
out="$PWD/build-ios/controllers"
mkdir -p "$out"
. port/ios/Tests/mobile-objects.sh
xcrun --sdk iphonesimulator swiftc -target arm64-apple-ios16.0-simulator -sdk "$sdk" -swift-version 5 \
    -import-objc-header port/ios/App/MobileHost.h port/ios/App/{Bindings,Controllers}.swift \
    port/ios/Tests/ControllerSnapshots.swift "${objects[@]}" -lc++ -o "$out/snapshots"
xcrun simctl spawn "${1:-booted}" "$out/snapshots"
