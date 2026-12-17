# Verifying the Linux port

How the Linux port's correctness claims are established, and how to re-establish them. Everything
here is reproducible: each procedure names its inputs, its commands and what a passing result
looks like. Paths below are relative to the repository root; `build-linux` is the ninja build
tree and `build-linux-game` the game-library tree.

## The submodule is generated content

`sourceport/extern/melee` is not hand-edited source: it is a pinned upstream commit plus the
patch series in `sourceport/patches/`, applied by `tools/prepare_native_sources.py`. Its dirty
state is expected. `melee_game.so` must be rebuilt whenever the host ABI
(`MU_HOST_API_VERSION`) or the patch series moves — a stale library either fails the version
check at boot or hits missing-declaration errors at build time. To re-sync after the patch
series changes:

1. In `sourceport/extern/melee`, reset to the pinned base commit and delete the untracked files
   the patches create. They survive a plain `git clean` when gitignored (for example
   `src/Runtime/eabi_save_restore.s`); enumerate them from the patches themselves rather than
   cleaning blindly.
2. Run `python3 tools/prepare_native_sources.py`, then build `melee_game` in `build-linux-game`
   and `melee_source` in `build-linux`. The host build copies the fresh library automatically.
3. Point `TMPDIR` at a real disk for large builds if `/tmp` is a small tmpfs; GCC otherwise dies
   with `error writing to /tmp/cc*.s: Disk quota exceeded` mid-compile.

## Replay playback is the rigorous comparison harness

`--replay <file.slp>` is deterministic from recorded inputs, so two runs of the same replay
differ only where the software genuinely differs. Menu-driven runs cannot do this: menu RNG
diverges across runs and cascades. Measured on identical seed and script, vanilla and modded
digests were bit-identical for the first 362 frames, then diverged at the first menu RNG draw —
and `--match` overrides the VS outcome but not the path to it. Use replays for anything visual
or comparative.

Capture alignment matters: `--capture-sim-frame N` counts sim frames **from process start**,
and the match start shifts with disc load time. Align captures by the in-game timer, not by
absolute sim frame; a pair misaligned by six frames differed in about 9% of pixels purely from
animation.

Capture mechanics on Linux: `--capture out.ppm --capture-sim-frame N` writes the presented
window after sim frame N with either renderer. Capture needs the real renderer — no
`--headless`, no `--fast` (fast mode skips presentation entirely). A short windowed run on the
desktop is enough; real-time pacing makes presented frames track sim frames.
`MELEE_TEST_SHOT=<dir>:<n,n>` is the GL renderer's own frame-capture hook, and `:all` hashes
every frame. The Vulkan renderer needs no spirv-cross at runtime; the GL renderer does.

## Artwork verification, end to end

The cosmetic pipeline's correctness claims, in increasing strength:

1. `ctest --test-dir build-linux -R linux_vcdiff` — decoder fixtures: plain, DJW-secondary and LZMA2/xz-secondary
   windows, multi-window xz streams continuous per section type.
2. `ctest --test-dir build-linux -R linux_cosmetic_mods` — the catalog pipeline against the compat layer: zip imports,
   download/unpack, in-process patching.
3. `linux_cosmetic_mods_test --install-official <which> <retail.iso>` — the real one-click
   install flow by hand, network and all, pin-verified.
4. `MELEE_BUILD_LOOKS=<patch folder> build-linux/port/linux/full/melee_source --iso <retail.iso>
   --settings-path <tmp>/settings.ini` — builds and pin-verifies the shipped discs in-process.
5. The visual proof: the same replay under vanilla and under a layered mod disc (`--mod-iso`),
   captured at the same in-game moment. The cel-shaded anime character art and redone stage
   textures are unmistakable next to stock Melee art; comparison captures live in
   `docs/screenshots/linux/`.

Digest evidence alongside the visual one: in the menu phase vanilla and modded runs are
bit-identical — the mod layer changes assets, not game logic.

## The static engine on Linux

`melee_port` is the Static Recomp engine: `port/app/main.cpp` without `MELEE_SOURCE_PORT`,
exactly as on Windows, linked against `$<LINK_GROUP:RESCAN,full_guest,full_runtime>`. The
rescan group is load-bearing — the translation and the runtime call each other, and plain
archive ordering drops symbols. `full_guest` compiles the 147 generated translation units with
the host's floating-point flags (`-ffp-contract=off -fno-strict-aliasing`, plus the arch
flags); the translation is freestanding, and its one MSVC-ism, `<intrin.h>`, is answered by
`port/linux/compat/intrin.h`. RAM-injected code runs on the interpreter through
`port/linux/full/ram_translator_stub.cpp` — correct, at interpreter speed.

The post-build step copies `port/sys_deltas` into `deltas/` beside the executable as the
release packaging lays them out. Without them sysgen cannot compose `GameSetup_gui.dat` and
the boot dies — if you copy `melee_port` somewhere by hand, copy `deltas/` with it.

Boot smoke test, headless:

```
build-linux/port/linux/full/melee_port --iso <retail.iso> --sys-dir \
    build-linux/port/linux/full/Sys --frames 600 --headless --fast --time-base 0 --rng-seed 1
```

A passing boot shows the Slippi code tables installing over EXI (boot writes, boot hooks, the
main GCT) and exits with the performance summary. Measured on an i7-8750H: 1.65 ms/frame mean
in menus against the source port's 2.35 — the translation is faster than the decompiled native
game. RAM-resident execution meanwhile is tiny: over a 5,500-frame scripted run the interpreter
saw 17,829 calls and 1.14 million instructions, all in the Gecko code handler — about 200
instructions per frame, single-digit microseconds. The copy-and-patch JIT
(`tools/extract_ppc_stencils.py` reads MSVC COFF today) is therefore a shipping optimization
for Gecko-heavy play, not a correctness requirement; the measurement to run before porting it
is a CPU-heavy match with the 20XX AI block loaded, which replaces per-frame input processing
with RAM-resident code.

## Routine-level parity

`linux_native_parity` holds the translation to the GCC-built game routines bit for bit. It is
not a ctest because it needs the retail disc:

```
ninja -C build-linux-game mu_parity    # once, when the game library changes
build-linux/port/linux/full/linux_native_parity --iso <retail.iso> \
    --dll build-linux-game/mu_parity.so [--edge] [--iterations N] [--only name]
```

Result on Linux: zero mismatches in roughly 1.4 million calls across all 55 matrix, vector,
trig, sqrt and collision routines. With `--edge`, mismatches appear only for non-finite
inputs — NaN payload sign bits, where the translation produces the console's canonical
positive QNaN and the x86-native library produces x86's indefinite NaN. The translation is the
faithful side of that difference; finite-input arithmetic is bit-exact everywhere.

`linux_static_gecko_test` is the no-disc regression net (`ctest --test-dir build-linux -R linux_static_gecko`): the
shipped PowerPC Gecko code handler executes inside the engine against in-memory fixtures —
C0/C2 injections, interpreted RAM continuations, write-generation tracking.

## Engine differences that are not bugs

- `--slippi-menus`, `--match` and `--vanilla-game` compile in only under `MELEE_SOURCE_PORT`,
  by design: the vanilla-game concept is "the Source engine without the always-on code set".
  The static engine always runs the full Slippi-injected game, as hardware does.
- Scene timing differs hugely between engines. The static engine executes the real boot path
  and sits in the opening scene for hundreds of frames where the source port passes in a
  handful; input scripts authored against one engine's frame numbers do not transfer to the
  other. Scripts need slack or repetition to be portable.
- Replay playback does not currently engage in the static engine's boot on Linux — the boot
  serves the main GCT and the playback code list is never requested. Whether Windows shares
  this gap is untested.
- `--log-file` in the static engine does not produce the named file on Linux, though console
  output is complete; the source port writes it correctly with the same flags.
