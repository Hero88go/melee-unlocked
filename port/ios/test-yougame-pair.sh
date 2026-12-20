#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
export DEVELOPER_DIR="${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}"
mkdir -p build-ios
out="$(mktemp -d "$PWD/build-ios/yg-pair.XXXXXXXX")"
sdk="$(xcrun --sdk iphonesimulator --show-sdk-path)"
. port/ios/Tests/mobile-objects.sh
xcrun --sdk iphonesimulator swiftc -target arm64-apple-ios16.0-simulator -sdk "$sdk" -swift-version 5 \
  -import-objc-header port/ios/App/MobileHost.h port/ios/App/YouGame.swift port/ios/Tests/YouGamePair.swift \
  "${objects[@]}" -lc++ -o "$out/pair"
python3 -IB port/ios/Tests/YouGameServer.py "$out/port" &
server=$!
trap 'kill "$server" 2>/dev/null || true' EXIT
for n in {1..80}; do
  if test -s "$out/port"; then break; fi
  sleep 0.1
done
test -s "$out/port"
xcrun simctl spawn "${1:-booted}" "$out/pair" "$(cat "$out/port")"
