#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
mkdir -p build-ios/modules
out="$(mktemp -d "$PWD/build-ios/check.XXXXXXXX")"
trap 'rm -f "$out"/{HostTests,SwiftTests,Host.o,Paths.o,GX.o,test.iso,previous.iso}; rmdir "$out"' EXIT
flags=(-std=c++17 -Wall -Wextra -Werror)
clang++ "${flags[@]}" -c port/ios/App/MobileHost.cpp -o "$out/Host.o"
clang++ "${flags[@]}" -c port/runtime/host/disc_fst_paths.cpp -o "$out/Paths.o"
clang++ "${flags[@]}" -c port/runtime/gx/gx_texture.cpp -o "$out/GX.o"
for platform in -DMU_IOS=1 -UMU_IOS; do
  clang++ "${flags[@]}" "$platform" port/ios/Tests/HostTests.cpp "$out/Host.o" "$out/Paths.o" "$out/GX.o" -o "$out/HostTests"
  "$out/HostTests" "$out/test.iso"
done
swiftc -module-cache-path "$PWD/build-ios/modules" -swift-version 5 -import-objc-header port/ios/App/MobileHost.h \
  port/ios/App/{Bindings,Library,YouGame,SlippiProfile}.swift port/ios/Tests/{BindingsTests,YouGameTests}.swift \
  "$out/Host.o" "$out/Paths.o" "$out/GX.o" -lc++ -o "$out/SwiftTests"
"$out/SwiftTests" "$out/test.iso"
