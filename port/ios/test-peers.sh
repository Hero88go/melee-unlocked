#!/bin/bash
# Exercise Mac MU's peer code on a booted arm64 iPhone simulator.
set -euo pipefail
cd "$(dirname "$0")/../.."
device=${1:-booted}
export DEVELOPER_DIR=${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}
sdk=$(xcrun --sdk iphonesimulator --show-sdk-path)
target=(-target arm64-apple-ios16.0-simulator -isysroot "$sdk" -Iport/third_party/enet/include)
. port/ios/Tests/peer-objects.sh
xcrun clang++ "${target[@]}" -std=c++17 -O1 -Wl,-dead_strip -DMU_TEST_LOOPBACK=1 \
  -framework Network -framework Foundation build-ios/peer/service.o \
  -DMU_IOS=1 "${netflags[@]}"   port/runtime/hle/slippi_net.cpp port/ios/Tests/PeerTestHost.cpp \
  port/tests/slippi_netplay_rematch_test.cpp "${objects[@]}" -o build-ios/peer/rematch
xcrun simctl spawn "$device" "$PWD/build-ios/peer/rematch"
