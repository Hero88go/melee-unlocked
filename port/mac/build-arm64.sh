#!/bin/bash
# Standalone Apple Silicon host checks. No game or third-party inputs.
set -euo pipefail
cd "$(dirname "$0")/../.."
build=build-mac-arm64
mkdir -p "$build"
flags=(-arch arm64 -mmacosx-version-min=15.0 -std=c++17 -O2 -fno-strict-aliasing
  -ffp-contract=on -DMELEE_NO_SLIPPI -Iport/linux -Iport/runtime/abi
  -Iport/runtime/hle -Iport/runtime/host -Iport/runtime/ppc -Iport/runtime/gx -Inative)
/usr/bin/clang++ "${flags[@]}" -Wl,-dead_strip port/mac/metal_recipe_check.cpp \
  port/runtime/gx/gx_shader.cpp port/runtime/gx/gx_texture.cpp -o "$build/metal-recipe-check"
"$build/metal-recipe-check"
/usr/bin/clang++ "${flags[@]}" port/mac/metal_cache_check.cpp -o "$build/metal-cache-check"
scratch="$(mktemp -d "$build/cache.XXXXXX")"
trap 'rm -rf -- "$scratch"' EXIT
"$build/metal-cache-check" "$scratch/fixture"
/usr/bin/clang++ "${flags[@]}" -fobjc-arc -framework Metal -framework Foundation \
  port/mac/arm64_main.mm port/linux/host_services.cpp port/linux/input_script.cpp \
  port/runtime/hle/ax_ucode.cpp -o "$build/melee_mac"
"$build/melee_mac" "$@"
