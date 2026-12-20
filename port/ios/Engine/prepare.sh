#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
set -euo pipefail
cd "$(dirname "$0")/../../.."
out="$PWD/build-ios/native"
if [[ -n "${MU_MAC_SOURCE:-}" || ! -s "$out/guest.o" || ! -s "$out/ios_sound_ranges.h" ||
      sourceport/game/shim/mu_readable.c -nt "$out/guest.o" ||
      port/ios/Engine/compile_game.py -nt "$out/guest.o" || port/ios/Engine/layout.ld -nt "$out/guest.o" ||
      tools/snapshot_audio_ranges.py -nt "$out/guest.o" ]]; then
  python3 port/ios/Engine/compile_game.py "${MU_MAC_SOURCE:-$HOME/Developer/melee-unlocked-mac-launch}"
fi
metadata="$out/native_recording_codes.h"
if [[ ! -s "$metadata" || tools/native_recording_codes.py -nt "$metadata" || port/slippi_sys_general/GameSettings/GALE01r2.ini -nt "$metadata" ]]; then
  python3 tools/native_recording_codes.py "$metadata"
fi
for platform in ios simulator; do
  obj="$out/game-$platform.o"
  if [[ ! -s "$obj" || "$out/guest.o" -nt "$obj" || port/ios/Engine/apple_object.py -nt "$obj" ]]; then
    python3 port/ios/Engine/apple_object.py "$out/guest.o" "$obj" "$platform"
  fi
done
