#!/bin/bash
# Exercise Mac MU's peer code on a booted arm64 iPhone simulator.
set -euo pipefail
cd "$(dirname "$0")/../.."
device=${2:-booted}
export DEVELOPER_DIR=${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}
sdk=$(xcrun --sdk iphonesimulator --show-sdk-path)
target=(-target arm64-apple-ios16.0-simulator -isysroot "$sdk" -Iport/third_party/enet/include)
port/ios/Engine/prepare.sh
. port/ios/Tests/peer-objects.sh
out="$PWD/build-ios/timed"
mkdir -p "$out"
native="$PWD/build-ios/native"
test -s "$native/game-simulator.o"
flags=("${target[@]}" -I"$native" -Iport/runtime/mu_net -std=c++17 -g -O1 -ffp-contract=off \
  -DMU_SQUAD=1 -DMELEE_DOUBLES=1 -DYOUGAME_RANKED_BRANCH=1 -DMELEE_LINUX_GRAPHICS -Inative -Iport/third_party -DMU_IOS=1 -DMELEE_NO_SLIPPI -I"$out" -Iport/ios/Engine -Iport/linux -Iport/runtime/{abi,host,hle,ppc,gx})

variant=normal
if [[ "${MU_DUEL_STRESS:-0}" == 1 ]]; then
  flags+=(-DMU_TEST_FORCED_REWINDS=1)
  variant=stress
fi
for src in \
  port/linux/{host_services,input_script,gx_host_compat}.cpp port/runtime/gx/{gx_core,gx_texture,gx_shader,native_draw_audit,native_pose_bridge,rtx_semantics}.cpp port/mac/linux_abi_arm64.cpp port/runtime/hle/ax_ucode.cpp \
  port/third_party/slippilib/SlippiGame.cpp port/runtime/hle/{native_replay_stream,native_savestate}.cpp port/ios/Engine/{static_game,Recording,Rollback}.cpp port/ios/Tests/OnlineEngine.cpp; do
  obj="$out/$(basename "$src").o"
  case "$src" in
    */Rollback.cpp|*/OnlineEngine.cpp) obj="$obj.$variant.o" ;;
  esac
  if [[ ! -e "$obj" || "$src" -nt "$obj" || port/linux/host_services.h -nt "$obj" || ( "$src" == */OnlineEngine.cpp && ( port/ios/Engine/PeerInputs.h -nt "$obj" || port/ios/Engine/DirectGame.h -nt "$obj" ) ) ||
        ( "$src" == */Rollback.cpp && "$native/ios_sound_ranges.h" -nt "$obj" ) ]]; then
    clang++ "${flags[@]}" -c "$src" -o "$obj"
  fi
  objects+=("$obj")
done

xcrun clang++ "${target[@]}" -std=c++17 -O1 -Wl,-dead_strip -DMU_TEST_LOOPBACK=1 -DMU_TEST_ENGINE=1 -DMU_IOS=1 "${netflags[@]}" \
  -framework Network -framework Foundation build-ios/peer/service.o port/runtime/hle/slippi_net.cpp port/ios/Tests/PeerTestHost.cpp \
  "${objects[@]}" "$native/game-simulator.o" -o "$out/duel"
python3 port/ios/Tests/duel.py "$device" "$out" "$1" "${3:-slippi}"
