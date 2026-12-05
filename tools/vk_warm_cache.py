"""Warms the Vulkan shader cache a release ships, through an off-screen fighter (review round 5, H29).

    python tools/vk_warm_cache.py                      # into ./shadercache, MSAA off, 2, 4 and 8
    python tools/vk_warm_cache.py --cache build/warm --msaa 1

The Vulkan renderer never builds a pipeline in a match: a draw whose pipeline is not built yet is
skipped until the worker delivers it, and the off-screen lens shows the Redesigned UI's stand-in
meanwhile. A release ships the recipes of a warm run (tools/package_release.py and
tools/package_linux_release.py copy shadercache/vulkan-v1 as vk_recipes.shipped.bin), so a player's
first session builds them before its first frame. This runs the hidden game on Vulkan, one run at a
time into one cache folder, through matches where a fighter leaves the screen at the bottom and at
the top (1v1 and four players), with the Redesigned UI on and off, once per MSAA sample count, so
the lens's pipelines are in vk_recipes.bin for every sample count the release prewarms. Run it on top
of the usual warm session, with the same build that is packaged.

Uses tools/rui_capture.py (hands-off: hidden window, scripted pads, scratch user folders).
Original code. SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
# The shots whose routes put a fighter off screen (the lens), plus the match's common states.
SURFACES = ["hud_lens_plate", "hud_lens_top", "hud_lens_four", "hud_offscreen_human", "burst_match_ready", "pause",
            "banner_game_ov", "banner_complete_at"]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--cache", type=Path, default=ROOT / "shadercache", help="shader cache folder (vulkan-v1 inside it)")
    ap.add_argument("--msaa", default="1,2,4,8", help="sample counts to warm, comma separated")
    ap.add_argument("--iso", type=Path)
    ap.add_argument("--exe", type=Path)
    ap.add_argument("--out", type=Path, default=ROOT / "captures/vk_warm", help="where the runs' captures go")
    a = ap.parse_args()
    cache = a.cache.resolve()
    cache.mkdir(parents=True, exist_ok=True)
    for msaa in [int(m) for m in a.msaa.split(",") if m.strip()]:
        cmd = [sys.executable, str(ROOT / "tools/rui_capture.py"), "--backend", "vulkan", "--jobs", "1", "--rui", "both",
               "--msaa", str(msaa), "--shader-cache", str(cache), "--surfaces", ",".join(SURFACES), "--no-gif",
               "--out", str((a.out / ("msaa%d" % msaa)).resolve())]
        if a.iso:
            cmd += ["--iso", str(a.iso)]
        if a.exe:
            cmd += ["--exe", str(a.exe)]
        print("vk_warm_cache: MSAA %d" % msaa, flush=True)
        code = subprocess.run(cmd, cwd=ROOT).returncode
        if code not in (0, 1):   # 1: a shot missed; the cache is still warmed
            return code
    recipes = cache / "vulkan-v1" / "vk_recipes.bin"
    if not recipes.is_file():
        print("vk_warm_cache: no recipes were written to %s" % recipes)
        return 1
    print("vk_warm_cache: %s holds %d bytes of recipes" % (recipes, recipes.stat().st_size))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
