"""Measures Redesigned UI captures with code (review rounds: lens keep-out, pause right ends).

    python tools/rui_measure.py lens captures/rui/p1_r4/rui/hud_lens_plate.png --port 2 --aspect 4:3
    python tools/rui_measure.py pause captures/rui/p1_r4/rui/pause.png --aspect 4:3

`lens` finds the overlay's port-colour ring on a lens (a RANSAC circle fit on the ring's colour), and
reports its centre and its outer edge (the 3u void outside the 6u colour band) in the 1080-unit grid,
plus the boundary of the lens picture's black interior at 360 angles: the picture is cleared to
black, so where that black meets the ring's inner void is where the picture reaches at least.
`pause` measures, for the Camera, Z and Quit rows, the horizontal gap between the rightmost button
or label pixel and the blade's edge at the same height, in u.
`--aspect` says how the picture sits in the image: 4:3 (pillarboxed, height-filling) or anything
else (the picture fills the image).

    python tools/rui_measure.py budget captures/rui/p1_r5_43 [more sets...]

`budget` reads every `rui-budget` line of every run of a capture set (`<set>/_work/<mode>/<run>/
stdout.txt`), not only the frames of a shot (DIRECTION.md section 9, round 4; review round 4, F19),
and writes `<set>/budget.md` and `budget.json`: per event (match start, each banner start, pause,
unpause) the median and max of its first three frames across runs; the first drawn frame of every
banner against the median of the ten after it; event frames over 0.5 ms in two or more runs (scored);
every match frame over 0.5 ms, split into "state and vertex count equal the frame before" and
"changed"; `pw` on the first match frame of every run, `inkq` on every match frame, and the glyphs
each prewarm restart rasterised after the boot one; the highest HUD-only vertex count by lens count.
Original code. SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import json
import math
import random
import re
import statistics
import sys
from pathlib import Path

import numpy as np
from PIL import Image

PORT_RGB = {1: (0xFF, 0x47, 0x57), 2: (0x3F, 0x8C, 0xFF), 3: (0xFF, 0xC5, 0x3D), 4: (0x35, 0xD0, 0x7F)}
TAN10 = math.tan(math.radians(10.0))


def picture(img_w, img_h, aspect):
    if aspect == "4:3":
        w = img_h * 4.0 / 3.0
        x0 = (img_w - w) / 2.0
        return x0, 0.0, x0 + w, float(img_h)
    return 0.0, 0.0, float(img_w), float(img_h)


def grid(img_w, img_h, aspect):
    px0, py0, px1, py1 = picture(img_w, img_h, aspect)
    W, H = px1 - px0, py1 - py0
    u = H / 1080.0
    safe_w = min(W, H * 16.0 / 9.0)
    safe_x0 = px0 + (W - safe_w) / 2.0
    return {"px0": px0, "py0": py0, "px1": px1, "py1": py1, "W": W, "H": H, "u": u, "safe_x0": safe_x0,
            "cx": safe_x0 + safe_w / 2.0, "narrow": W / H < 1.55}


def fit_circle(xs, ys):
    A = np.c_[2 * xs, 2 * ys, np.ones(len(xs))]
    b = xs ** 2 + ys ** 2
    (cx, cy, c), *_ = np.linalg.lstsq(A, b, rcond=None)
    return cx, cy, math.sqrt(max(0.0, c + cx * cx + cy * cy))


def ring_fit(im, rgb, g, tol=40):
    d = np.abs(im[:, :, :3].astype(int) - np.array(rgb)).sum(axis=2)
    ys, xs = np.nonzero(d < tol)
    if len(xs) < 50:
        return None
    xs, ys = xs.astype(float), ys.astype(float)
    u = g["u"]
    r_lo, r_hi = 55.0 * u, 75.0 * u
    best, rng = None, random.Random(7)
    pts = list(range(len(xs)))
    for _ in range(4000):
        i, j, k = rng.sample(pts, 3)
        try:
            cx, cy, r = fit_circle(xs[[i, j, k]], ys[[i, j, k]])
        except np.linalg.LinAlgError:
            continue
        if not (r_lo <= r <= r_hi):
            continue
        n = int((np.abs(np.hypot(xs - cx, ys - cy) - r) < 3.5 * u).sum())
        if best is None or n > best[0]:
            best = (n, cx, cy, r)
    if best is None:
        return None
    _, cx, cy, r = best
    for _ in range(3):
        m = np.abs(np.hypot(xs - cx, ys - cy) - r) < 4.0 * u
        cx, cy, r = fit_circle(xs[m], ys[m])
    return cx, cy, r, int(m.sum())


def interior(im, cx, cy, r_band_mid, u):
    """The black interior's boundary at 360 angles (radius of the last near-black pixel)."""
    bx, by, radii = [], [], []
    for a in range(360):
        t = math.radians(a)
        last = None
        rr = 0.45 * r_band_mid
        while rr < r_band_mid:
            x, y = int(round(cx + rr * math.cos(t))), int(round(cy + rr * math.sin(t)))
            if not (0 <= y < im.shape[0] and 0 <= x < im.shape[1]):
                break
            p = im[y, x, :3]
            if int(p.max()) <= 2:
                last = rr
            rr += 0.25
        if last is not None:
            radii.append(last)
            bx.append(cx + last * math.cos(t))
            by.append(cy + last * math.sin(t))
    if len(bx) < 30:
        return None
    # Angles where the fighter in the picture stops the black short are left out of the fit.
    top = max(radii)
    keep = [i for i, r in enumerate(radii) if r >= top - 1.5 * u]
    fx, fy, fr = fit_circle(np.array(bx)[keep], np.array(by)[keep])
    kept = [radii[i] for i in keep]
    return {"angles": len(keep), "r_min_u": round(min(kept) / u, 2), "r_max_u": round(max(kept) / u, 2),
            "centre_offset_px": round(math.hypot(fx - cx, fy - cy), 2)}


def cmd_lens(a):
    im = np.asarray(Image.open(a.image).convert("RGB"))
    g = grid(im.shape[1], im.shape[0], a.aspect)
    f = ring_fit(im, PORT_RGB[a.port], g)
    if not f:
        return {"image": a.image, "ring": None}
    cx, cy, r, n = f
    u = g["u"]
    outer = r + 6.0 * u   # the colour band's middle is 3u outside the picture's rim; 3u + 3u void beyond
    out = {"image": a.image, "u": u, "ring_pixels": n,
           "centre_u": [round((cx - g["safe_x0"]) / u, 1), round((cy - g["py0"]) / u, 1)],
           "centre_from_centre_line_u": round((cx - g["cx"]) / u, 1),
           "band_radius_u": round(r / u, 2),
           "outer_top_u": round((cy - outer - g["py0"]) / u, 1), "outer_bottom_u": round((cy + outer - g["py0"]) / u, 1)}
    out["interior"] = interior(im, cx, cy, r, u)
    return out


def cmd_pause(a):
    im = np.asarray(Image.open(a.image).convert("RGB")).astype(int)
    g = grid(im.shape[1], im.shape[0], a.aspect)
    u = g["u"]
    if g["narrow"]:
        bottom_x, rows_y, row_h = 400.0, 330.0, 68.0
    else:
        bottom_x, rows_y, row_h = 665.0, 362.0, 84.0
    lum = im.mean(axis=2)
    edge_at = lambda y: g["safe_x0"] + bottom_x * u + (g["py1"] - y) * TAN10   # blade edge, sheared about the bottom
    rows = {}
    for i, name in ((1, "camera"), (2, "z"), (3, "quit")):
        mid = g["py0"] + (rows_y + row_h * (i + 0.5)) * u
        best = None
        for y in range(int(mid - 0.3 * row_h * u), int(mid + 0.3 * row_h * u) + 1):
            e = edge_at(y + 0.5)
            x_hi = int(e - 2.0 * u)
            seg = lum[y, int(e - 400 * u):x_hi]
            hits = np.nonzero(seg > a.threshold)[0]
            if len(hits) == 0:
                continue
            x_end = int(e - 400 * u) + hits[-1] + 1   # the pixel's right side
            gap = (e - x_end) / u
            if best is None or gap < best[0]:
                best = (gap, y)
        # where the blade's edge stripe actually starts on this row (a saturated pauser colour)
        y = int(mid)
        e = edge_at(y + 0.5)
        found = None
        for x in range(int(e - 8 * u), int(e + 8 * u)):
            p = im[y, x]
            if p.max() - p.min() > 120:
                found = x
                break
        rows[name] = {"gap_u": round(best[0], 2) if best else None,
                      "edge_offset_px": (round(found - e, 1) if found is not None else None)}
    gaps = [v["gap_u"] for v in rows.values() if v["gap_u"] is not None]
    return {"image": a.image, "u": u, "rows": rows, "spread_u": round(max(gaps) - min(gaps), 2) if gaps else None}


# ------------------------------------------------------------------------------------------------
# budget: every frame of every run of a capture set
# ------------------------------------------------------------------------------------------------
BUDGET_LINE_RE = re.compile(r"rui-budget (.*)")
MATCH_SCREEN = 5
OVER_US = 500.0
BANNERS = {1: "TIME!", 2: "SUDDEN DEATH", 3: "READY", 4: "GO!", 5: "GAME!", 6: "COMPLETE", 7: "FAILURE"}
BAND_BANNERS = (2, 6, 7)   # the band banners whose first frame draws nothing in Full motion (F16)
STATE_KEYS = ("screen", "banner", "paused", "tp", "t", "off", "dmg", "stk", "fd")
EVENT_FRAMES = 40          # frames after an event lined up across runs


def parse_budget(text):
    """Every rui-budget line of a log as a dict of its key=value fields (lists for a,b,c values)."""
    out = []
    for m in BUDGET_LINE_RE.finditer(text):
        d = {}
        for tok in m.group(1).split():
            k, sep, v = tok.partition("=")
            if not sep:
                continue
            try:
                d[k] = [float(x) for x in v.split(",")] if "," in v else float(v)
            except ValueError:
                d[k] = v
        if "us" in d and "screen" in d:
            out.append(d)
    return out


def run_logs(set_dir):
    """(run name, lines) for every run of the set that drew the overlay."""
    runs = []
    for so in sorted(Path(set_dir).glob("_work/*/*/stdout.txt")):
        lines = parse_budget(so.read_text(errors="replace"))
        if not lines and (so.parent / "game.log").is_file():
            lines = parse_budget((so.parent / "game.log").read_text(errors="replace"))
        if lines:
            runs.append(("%s/%s" % (so.parent.parent.name, so.parent.name), lines))
    return runs


def events(lines):
    """(event name, index of its first frame) in one run."""
    ev = []
    for i, ln in enumerate(lines):
        if ln["screen"] != MATCH_SCREEN:
            continue
        prev = lines[i - 1] if i > 0 else None
        if prev is None or prev["screen"] != MATCH_SCREEN:
            ev.append(("match start", i))
            prev = {"banner": 0, "paused": 0}
        b = int(ln.get("banner", 0))
        if b and b != int(prev.get("banner", 0)):
            ev.append(("banner %s" % BANNERS.get(b, b), i))
        if ln.get("paused") == 1 and prev.get("paused") == 0:
            ev.append(("pause", i))
        if ln.get("paused") == 0 and prev.get("paused") == 1:
            ev.append(("unpause", i))
    return ev


def same_state(a, b):
    return all(a.get(k) == b.get(k) for k in STATE_KEYS) and a.get("vtx") == b.get("vtx")


def budget_report(set_dir):
    set_dir = Path(set_dir)
    runs = run_logs(set_dir)
    rep = {"set": str(set_dir), "runs": len(runs), "match_frames": 0, "frames": 0}
    per_event = {}         # name -> offset -> [(us, run)]
    first_frames = []      # banner starts: first drawn frame against the ten after it
    over_same, over_changed = [], []
    pw_bad, inkq_bad, has_pw, has_ink = [], [], False, False
    restarts = []          # glyphs rasterised by each prewarm restart after the boot one
    ink_max = 0.0
    vtx_by_lenses = {}
    standin = []           # match frames with the lens stand-in up (lsi=1)
    # Vulkan: pipelines built on the render thread inside a match, from each run's log (review round 5, H29).
    match_builds, build_lines = [], 0
    for log in sorted(set_dir.glob("_work/*/*/game.log")):
        m = re.search(r"pipelines built on the render thread inside a match: (\d+)", log.read_text(errors="replace"))
        if m:
            build_lines += 1
            if int(m.group(1)):
                match_builds.append(("%s/%s" % (log.parent.parent.name, log.parent.name), int(m.group(1))))
    for name, lines in runs:
        rep["frames"] += len(lines)
        # The prewarm's glyph count restarts at 0 with every re-key; a run's first segment is the boot.
        seg, segs = None, []
        for ln in lines:
            g = ln.get("pwg")
            if g is None:
                continue
            if seg is None or g < seg:
                segs.append(0)
            segs[-1] = max(segs[-1], int(g))
            seg = g
        for k, n in enumerate(segs[1:], 1):
            restarts.append((n, name, k))
        first_match = True
        for i, ln in enumerate(lines):
            if ln["screen"] != MATCH_SCREEN:
                first_match = True
                continue
            rep["match_frames"] += 1
            if ln.get("lsi") == 1:
                standin.append((name, i))
            if first_match:
                first_match = False
                if "pw" in ln:
                    has_pw = True
                    if ln["pw"] != 1:
                        pw_bad.append(name)
            if "inkq" in ln:
                has_ink = True
                if ln["inkq"] != 0:
                    inkq_bad.append((name, i))
                ink_max = max(ink_max, ln.get("ink", 0.0))
            if ln["us"] > OVER_US:
                prev = lines[i - 1] if i > 0 else None
                rec = (round(ln["us"] / 1000.0, 3), name, i)
                (over_same if prev and prev["screen"] == MATCH_SCREEN and same_state(prev, ln) else over_changed).append(rec)
            if not ln.get("banner") and not ln.get("paused") and not ln.get("tp"):
                lenses = bin(int(ln.get("off", 0))).count("1")
                vtx_by_lenses[lenses] = max(vtx_by_lenses.get(lenses, 0), int(ln.get("vtx", 0)))
        for ev, i in events(lines):
            frames = lines[i:i + EVENT_FRAMES]
            for k, ln in enumerate(frames):
                if ln["screen"] != MATCH_SCREEN:
                    break
                per_event.setdefault(ev, {}).setdefault(k, []).append((ln["us"], name))
            if ev.startswith("banner ") and len(frames) >= 12:
                f1 = frames[1]["us"]
                after = statistics.median(f["us"] for f in frames[2:12])
                b = int(frames[0].get("banner", 0))
                first_frames.append({"banner": BANNERS.get(b, b), "run": name, "first_drawn_ms": round(f1 / 1000.0, 3),
                                     "median_after_ms": round(after / 1000.0, 3),
                                     "excess_ms": round((f1 - after) / 1000.0, 3),
                                     "pass": f1 - after <= 100.0 and f1 <= OVER_US, "band": b in BAND_BANNERS})
    # Per event: its first three frames across runs.
    table = []
    for ev in sorted(per_event):
        offs = per_event[ev]
        row = {"event": ev, "runs": len(offs.get(0, []))}
        for k in range(3):
            v = [u for u, _ in offs.get(k, [])]
            row["f%d" % k] = (round(statistics.median(v) / 1000.0, 3), round(max(v) / 1000.0, 3)) if v else None
        table.append(row)
    scored = []
    for ev, offs in per_event.items():
        for k, v in sorted(offs.items()):
            bad = [(round(u / 1000.0, 3), r) for u, r in v if u > OVER_US]
            if len(bad) >= 2:
                scored.append({"event": ev, "frame": k, "runs_over": len(bad), "of": len(v), "ms": sorted(b[0] for b in bad)})
    restarts.sort(reverse=True)
    rep.update({
        "events": table, "scored": scored, "banner_first_frames": first_frames,
        "over_same_state": sorted(over_same, reverse=True), "over_changed": sorted(over_changed, reverse=True),
        "pw_checked": has_pw, "pw_not_done_on_first_match_frame": pw_bad,
        "inkq_checked": has_ink, "inkq_nonzero_match_frames": len(inkq_bad), "inkq_examples": inkq_bad[:10],
        "ink_max_ms": round(ink_max / 1000.0, 3),
        "prewarm_restart_glyphs_max": restarts[0][0] if restarts else 0,
        "prewarm_restarts_over_100": [r for r in restarts if r[0] > 100],
        "hud_vtx_max_by_lenses": {str(k): v for k, v in sorted(vtx_by_lenses.items())},
        "lens_standin_frames": len(standin), "lens_standin_examples": standin[:10],
        "vk_match_builds_runs_reported": build_lines, "vk_match_builds": match_builds,
    })
    (set_dir / "budget.json").write_text(json.dumps(rep, indent=1))
    (set_dir / "budget.md").write_text(budget_markdown(rep), encoding="utf-8")
    return rep


def budget_markdown(r):
    def ms(p):
        return "%.3f / %.3f" % p if p else ""
    md = ["# Overlay budget: every frame of every run", "",
          "`tools/rui_measure.py budget`: %d runs, %d frames, %d match frames. Budget 0.5 ms a frame (DIRECTION.md 5); "
          "a frame over it is scored when the same event and frame is over in two or more runs (section 9)." %
          (r["runs"], r["frames"], r["match_frames"]), "",
          "## Checks", "",
          "| check | result |", "|---|---|",
          "| `pw=1` on the first match frame of every run | %s |" % (
              ("pass" if not r["pw_not_done_on_first_match_frame"] else "FAIL in %d runs: %s" % (
                  len(r["pw_not_done_on_first_match_frame"]), ", ".join(r["pw_not_done_on_first_match_frame"][:8])))
              if r["pw_checked"] else "not in these logs"),
          "| `inkq=0` on every match frame | %s |" % (
              ("pass" if not r["inkq_nonzero_match_frames"] else "FAIL on %d frames" % r["inkq_nonzero_match_frames"])
              if r["inkq_checked"] else "not in these logs"),
          "| ink pass, longest frame | %.3f ms |" % r["ink_max_ms"],
          "| glyphs rasterised by a prewarm restart after the boot one (max) | %d%s |" % (
              r["prewarm_restart_glyphs_max"], "" if not r["prewarm_restarts_over_100"] else ", FAIL: %d restarts over 100" %
              len(r["prewarm_restarts_over_100"])),
          "| event frames over 0.5 ms in two or more runs (scored) | %s |" % ("none" if not r["scored"] else "%d" % len(r["scored"])),
          "| match frames over 0.5 ms, state and vertices equal the frame before | %d |" % len(r["over_same_state"]),
          "| match frames over 0.5 ms, changed | %d |" % len(r["over_changed"]),
          "| band banners: first drawn frame within 0.10 ms of the ten after and under 0.5 ms | %s |" % (
              "%d of %d" % (sum(1 for f in r["banner_first_frames"] if f["band"] and f["pass"]),
                            sum(1 for f in r["banner_first_frames"] if f["band"]))),
          "| HUD-only vertices, highest, by lenses up | %s |" % (
              ", ".join("%s: %d" % (k, v) for k, v in r["hud_vtx_max_by_lenses"].items()) or "no HUD frames"),
          "| match frames with the lens stand-in (`lsi=1`) | %d |" % r["lens_standin_frames"],
          "| Vulkan: pipelines built on the render thread inside a match | %s |" % (
              "not on Vulkan" if not r["vk_match_builds_runs_reported"] else
              "0 in all %d runs" % r["vk_match_builds_runs_reported"] if not r["vk_match_builds"] else
              "FAIL: %s" % ", ".join("%s %d" % b for b in r["vk_match_builds"][:8])),
          "", "## Events: first three frames across runs (median / max ms)", "",
          "| event | runs | frame 0 | frame 1 | frame 2 |", "|---|---|---|---|---|"]
    for e in r["events"]:
        md.append("| %s | %d | %s | %s | %s |" % (e["event"], e["runs"], ms(e["f0"]), ms(e["f1"]), ms(e["f2"])))
    md += ["", "## Banner starts: the first drawn frame (frame 1) against the median of frames 2 to 11", "",
           "| banner | run | frame 1 ms | median after | excess | pass |", "|---|---|---|---|---|---|"]
    for f in sorted(r["banner_first_frames"], key=lambda f: (f["banner"], f["run"])):
        md.append("| %s | %s | %.3f | %.3f | %+.3f | %s |" % (f["banner"], f["run"], f["first_drawn_ms"], f["median_after_ms"],
                                                         f["excess_ms"], "yes" if f["pass"] else "NO"))
    md += ["", "## Scored: the same event frame over 0.5 ms in two or more runs", ""]
    md += ["- %s, frame %d: %d of %d runs (%s ms)" % (s["event"], s["frame"], s["runs_over"], s["of"], ", ".join("%.3f" % v for v in s["ms"]))
           for s in r["scored"]] or ["None."]
    md += ["", "## Match frames over 0.5 ms", ""]
    for title, key in (("Changed from the frame before", "over_changed"), ("Same state and vertices as the frame before (preemption when in one run only)", "over_same_state")):
        md.append("%s: %d." % (title, len(r[key])))
        md += ["- %.3f ms, %s, line %d" % o for o in r[key][:20]]
        md.append("")
    return "\n".join(md) + "\n"


def cmd_budget(a):
    out = []
    for s in a.sets:
        r = budget_report(s)
        link_index(Path(s))
        out.append({"set": s, "runs": r["runs"], "match_frames": r["match_frames"], "scored": len(r["scored"]),
                    "pw_fail": len(r["pw_not_done_on_first_match_frame"]), "inkq_nonzero": r["inkq_nonzero_match_frames"],
                    "restart_glyphs_max": r["prewarm_restart_glyphs_max"], "over_same": len(r["over_same_state"]),
                    "over_changed": len(r["over_changed"]),
                    "band_first_pass": "%d/%d" % (sum(1 for f in r["banner_first_frames"] if f["band"] and f["pass"]),
                                                  sum(1 for f in r["banner_first_frames"] if f["band"])),
                    "hud_vtx_by_lenses": r["hud_vtx_max_by_lenses"]})
    return out


def link_index(set_dir):
    """Adds the budget report's link to the set's index.md (once)."""
    idx = set_dir / "index.md"
    if not idx.is_file():
        return
    text = idx.read_text(encoding="utf-8")
    line = "Every frame of every run: [`budget.md`](budget.md) (`tools/rui_measure.py budget`)."
    if line not in text:
        head, sep, rest = text.partition("\n\n")
        idx.write_text(head + sep + line + "\n\n" + rest if sep else text + "\n" + line + "\n", encoding="utf-8")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    l = sub.add_parser("lens")
    l.add_argument("image")
    l.add_argument("--port", type=int, default=2)
    l.add_argument("--aspect", default="4:3")
    p = sub.add_parser("pause")
    p.add_argument("image")
    p.add_argument("--aspect", default="4:3")
    p.add_argument("--threshold", type=float, default=100.0, help="luminance a button or label pixel is over")
    b = sub.add_parser("budget")
    b.add_argument("sets", nargs="+", help="capture set folders (each with _work/<mode>/<run>/stdout.txt)")
    a = ap.parse_args()
    if a.cmd == "budget":
        for r in cmd_budget(a):
            print(json.dumps(r))
        return 0
    print(json.dumps(cmd_lens(a) if a.cmd == "lens" else cmd_pause(a)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
