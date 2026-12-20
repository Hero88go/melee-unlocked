#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
port/ios/Engine/prepare.sh
out="$PWD/build-ios/native"
data="${MU_TEST_DATA:-$out}"
mkdir -p "$data/Card A"
if [[ ! -e "$out/game-mac.o" || "$out/guest.o" -nt "$out/game-mac.o" || port/ios/Engine/apple_object.py -nt "$out/game-mac.o" ]]; then
  python3 port/ios/Engine/apple_object.py "$out/guest.o" "$out/game-mac.o" macos
fi
flags=(-arch arm64 -mmacosx-version-min=15.0 -std=c++17 -g -O1 -ffp-contract=off \
  -DMU_SQUAD=1 -DMELEE_DOUBLES=1 -DYOUGAME_RANKED_BRANCH=1 -DMELEE_LINUX_GRAPHICS -Inative -Iport/third_party -DMU_IOS=1 -DMELEE_NO_SLIPPI -I"$out" -Iport/ios/Engine -Iport/linux -Iport/runtime/{abi,host,hle,ppc,gx})
objects=()
for src in \
  port/linux/{host_services,input_script,gx_host_compat}.cpp port/runtime/gx/{gx_core,gx_texture,gx_shader,native_draw_audit,native_pose_bridge,rtx_semantics}.cpp port/mac/linux_abi_arm64.cpp port/runtime/hle/ax_ucode.cpp \
  port/third_party/slippilib/SlippiGame.cpp port/runtime/hle/{native_replay_stream,native_savestate}.cpp port/ios/Engine/{static_game,Recording,Rollback}.cpp port/ios/Tests/EngineTests.cpp; do
  obj="$out/$(basename "$src").o"
  if [[ "$0" -nt "$obj" || ! -e "$obj" || "$src" -nt "$obj" || port/linux/host_services.h -nt "$obj" ||
        ( "$src" == */Rollback.cpp && "$out/ios_sound_ranges.h" -nt "$obj" ) ]]; then
    clang++ "${flags[@]}" -c "$src" -o "$obj"
  fi
  objects+=("$obj")
done
clang++ "${flags[@]}" -fobjc-arc -c port/ios/App/GameRenderer.mm -o "$out/renderer.o"
clang++ -framework CoreGraphics -framework ImageIO -framework QuartzCore -framework Metal -framework Foundation "$out/renderer.o" "${flags[@]}" "${objects[@]}" "$out/game-mac.o" -o "$out/test-engine"
"$out/test-engine" "$1" "$data/Card A" "${@:2}"
