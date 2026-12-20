#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
set -euo pipefail
cd "$(dirname "$0")/../../.."
out="$PWD/build-ios/native"
python3 port/ios/Engine/compile_game.py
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
