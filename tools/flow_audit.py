#!/usr/bin/env python3
"""End-to-end flow audit for the built Source Port: real game, scripted pad input, state assertions.

Each flow runs the real melee_source.exe hidden (no window, never the real mouse or keyboard), drives it
with a generated --script, and reads back one "flow:" line per game frame (MELEE_TEST_FLOW_TRACE=1,
port/runtime/host/flow_trace.h): wall time, the game thread's time, the scene, the pads the game read
and, with the Redesigned UI on, the menu and character select state. Checks assert on that state
(scene reached, menu kind, door kinds) and on how many frames an input takes to show; every frame
time is kept, so a stall shows as a number, not a feeling.

    python tools/flow_audit.py                      # every flow, Redesigned UI on and vanilla
    python tools/flow_audit.py --flows css_slot     # only flows whose id starts with css_slot
    python tools/flow_audit.py --list
    python tools/flow_audit.py --ctest              # the unattended set; exit 1 on a failed check

Output (default captures/flow/<timestamp>/): report.md and report.json (pass/fail per check, frame
time table, stalls), and _work/<mode>/<flow>/ with each run's script, command and game log.
See docs/flow-audit.md.
"""
import argparse
import concurrent.futures
import datetime
import json
import os
import re
import shutil
import statistics
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from melee_iso import find_iso  # noqa: E402
import rui_capture as rc  # noqa: E402  (Script, geometry, settings, private bin copy)
from PIL import Image, ImageChops, ImageDraw  # noqa: E402

MODES = {"on": "rui", "off": "vanilla"}
A, B, X, Y, Z, START = "A", "B", "X", "Y", "Z", "START"
DOWN, UP, LEFT, RIGHT = "sy=-127", "sy=127", "sx=-127", "sx=127"
BTN = {"A": 0x0100, "B": 0x0200, "X": 0x0400, "Y": 0x0800, "START": 0x1000, "Z": 0x0010, "L": 0x0040, "R": 0x0020}

# Melee MenuKind (sourceport/extern/melee/src/melee/mn/forward.h)
MK = {"online": 8, "main": 0, "1p": 1, "vs": 2, "toy": 3, "options": 4, "data": 5, "regular": 6, "event": 7, "stadium": 9,
      "special": 12, "rules": 13, "rules_extra": 15, "rules_items": 16, "rules_stage": 17, "name_entry": 18,
      "rumble": 19, "sound": 20, "display": 21, "language": 23, "erase": 24, "snapshots": 25,
      "records": 28, "data_special": 29}
SCREEN = {"none": 0, "title": 1, "menu": 2, "css": 3, "sss": 4, "match": 5, "results": 6, "rules": 11, "name_entry": 12}

# ------------------------------------------------------------------------------------------------
# Trace
# ------------------------------------------------------------------------------------------------
FLOW_RE = re.compile(r"flow: f=(\d+) rt=(\d+) wall=([\d.]+) sim=([\d.]+) sc=([0-9A-F]{2}):([0-9A-F]{2}) "
                     r"pad=([0-9A-F]{4}),([0-9A-F]{4}) sf=(\d+)(.*)")


def parse_trace(text):
    out = []
    for m in FLOW_RE.finditer(text):
        g = m.groups()
        ln = {"f": int(g[0]), "rt": int(g[1]), "wall": float(g[2]), "sim": float(g[3]),
              "sc": "%s:%s" % (g[4], g[5]), "pad": (int(g[6], 16), int(g[7], 16)), "sf": int(g[8])}
        for tok in g[9].split():
            k, _, v = tok.partition("=")
            if k.startswith("p") and k[1:].isdigit():
                f = v.split(",")
                ln[k] = {"kind": int(f[0]), "char": int(f[1]), "locked": int(f[2]), "lv": int(f[3]), "team": int(f[4]),
                         "hold": int(f[5]), "slider": int(f[6][0]), "tags": int(f[6][1])}
            elif k in ("sss", "mt"):
                ln[k] = [int(x) for x in v.split(",")]
            elif v.lstrip("-").isdigit():
                ln[k] = int(v)
        out.append(ln)
    return out


def at_rt(trace, rt):
    """The first traced frame at or after retrace `rt`."""
    for ln in trace:
        if ln["rt"] >= rt:
            return ln
    return trace[-1] if trace else None


def first_rt(trace, pred, after=0):
    for ln in trace:
        if ln["rt"] >= after and pred(ln):
            return ln["rt"]
    return None


def scene_starts(trace):
    out, prev = [], None
    for ln in trace:
        if ln["sc"] != prev:
            out.append((ln["sc"], ln["rt"]))
            prev = ln["sc"]
    return out


def presses(trace, port, button):
    """Retraces where `button` goes down on `port` (1-based) in the pads the game read."""
    out, prev = [], 0
    for ln in trace:
        b = ln["pad"][port - 1] & BTN[button]
        if b and not prev:
            out.append(ln["rt"])
        prev = b
    return out


# ------------------------------------------------------------------------------------------------
# Checks: each returns (status, detail). status is "pass", "fail" or "skip" (needs the snapshot).
# ------------------------------------------------------------------------------------------------
def needs_snap(trace):
    return any("scr" in ln for ln in trace)


class Check:
    def __init__(self, name, fn, snap=False, known=None):
        self.name, self.fn, self.snap, self.known = name, fn, snap, known

    def run(self, ctx):
        if self.snap and not needs_snap(ctx["trace"]):
            return "skip", "no Redesigned UI snapshot in this mode"
        try:
            ok, detail = self.fn(ctx)
        except Exception as e:   # a check that cannot read its state is a failed check
            return "fail", "check error: %r" % (e,)
        if ok == "skip":         # the check found it cannot judge this run
            return "skip", detail
        if self.known:   # a known bug: failing is expected (reported); passing means it is fixed
            return ("xpass" if ok else "known"), "[%s] %s" % (self.known, detail)
        return ("pass" if ok else "fail"), detail


def reaches(scene, after_scene=None):
    def fn(ctx):
        starts = scene_starts(ctx["trace"])
        names = [s for s, _ in starts]
        if after_scene:
            if after_scene not in names:
                return False, "never reached %s (scenes: %s)" % (after_scene, " ".join(names))
            names = names[names.index(after_scene):]
        return scene in names, "scenes: %s" % " ".join(names)
    return Check("reaches %s" % scene + (" after %s" % after_scene if after_scene else ""), fn)


def ends_in(scene):
    def fn(ctx):
        last = ctx["trace"][-1]["sc"] if ctx["trace"] else None
        return last == scene, "last scene %s" % last
    return Check("ends in %s" % scene, fn)


def state_at(label, rt_fn, pred, show):
    """At the retrace rt_fn(ctx) returns, `pred(line)` holds. `show(line)` describes what was there."""
    def fn(ctx):
        rt = rt_fn(ctx)
        if rt is None:
            return False, "anchor not found"
        ln = at_rt(ctx["trace"], rt)
        return bool(ln and pred(ln)), "rt %d: %s" % (rt, show(ln) if ln else "no frame")
    return Check(label, fn, snap=True)


def menu_show(ln):
    return "scene %s screen %s menu %s row %s/%s" % (ln["sc"], ln.get("scr"), ln.get("mk"), ln.get("sel"), ln.get("rows"))


def menu_is(label, rt, mk=None, sel=None, scr=None):
    def pred(ln):
        return ((mk is None or ln.get("mk") == mk) and (sel is None or ln.get("sel") == sel)
                and (scr is None or ln.get("scr") == scr))
    return state_at(label, (lambda ctx: rt) if isinstance(rt, int) else rt, pred, menu_show)


def css_show(ln):
    return " ".join("P%d %s" % (p, door_word(ln.get("p%d" % p))) for p in range(1, 5))


def door_word(d):
    if not d:
        return "?"
    return "%s%s%s" % ({0: "HMN", 1: "CPU", 3: "off"}.get(d["kind"], "k%d" % d["kind"]),
                       "" if d["char"] < 0 else ":%d" % d["char"], "*" if d["locked"] else "")


def response(label, port, button, field, limit_frames, nth=1, after_scene="02:00", door=None):
    """The `nth` press of `button` on `port` (after `after_scene` starts) changes `field` (a door
    field of door `door` or a top-level field) within `limit_frames` game frames. Detail gives the
    frames and wall milliseconds it took, and the values before and after."""
    def get(ln):
        if door:
            d = ln.get("p%d" % door)
            return d and d[field]
        return ln.get(field)

    def fn(ctx):
        tr = ctx["trace"]
        start = first_rt(tr, lambda ln: ln["sc"] == after_scene) or 0
        ps = [r for r in presses(tr, port, button) if r >= start]
        if len(ps) < nth:
            return False, "press %d of %s on P%d not seen (%d seen)" % (nth, button, port, len(ps))
        rt = ps[nth - 1]
        i0 = next(i for i, ln in enumerate(tr) if ln["rt"] >= rt)
        before = get(tr[i0 - 1]) if i0 else None
        for j in range(i0, min(len(tr), i0 + 600)):
            if get(tr[j]) != before:
                frames = j - i0
                ms = sum(ln["wall"] for ln in tr[i0 + 1:j + 1])
                ctx.setdefault("responses", []).append({"check": label, "frames": frames, "ms": round(ms, 1)})
                return frames <= limit_frames, "%d frames, %.1f ms (%s -> %s)" % (frames, ms, before, get(tr[j]))
        return False, "no change in 600 frames (stays %s)" % (before,)
    return Check(label, fn, snap=True)


def door_sequence(label, door, expect, after_scene="02:00"):
    """The door's kinds, as they change over the run, are exactly `expect` (e.g. [3, 0, 1])."""
    def fn(ctx):
        seq = []
        for ln in ctx["trace"]:
            if ln["sc"] != after_scene:
                continue
            d = ln.get("p%d" % door)
            if d and (not seq or seq[-1] != d["kind"]):
                seq.append(d["kind"])
        return seq == expect, "kinds seen: %s (want %s)" % (seq, expect)
    return Check(label, fn, snap=True)


def no_stall(limit_ms, scene=None, skip_edges=3):
    """No frame (outside the `skip_edges` frames around a scene change) takes `limit_ms` or more."""
    def fn(ctx):
        # The tool's own screenshot (--capture-sim-frame) reads the picture back on its frame: 20-40 ms
        # that a player never pays. That frame and the next are not counted.
        shots = {int(n) for n in re.findall(r"captured .* \(sim frame (\d+)\)", ctx.get("log", ""))}
        shots = {n + k for n in shots for k in (2, 3)}   # sim frame N is drawn at retrace N + 2 (sf is 0 in vanilla)
        bad = [s for s in ctx["stalls"] if s["ms"] >= limit_ms and (scene is None or s["sc"] == scene)
               and s["edge"] > skip_edges and s["rt"] > 120 and s["rt"] not in shots]
        worst = max(bad, key=lambda s: s["ms"]) if bad else None
        return not bad, ("%d frames >= %d ms, worst %.1f ms at rt %d (%s)" % (len(bad), limit_ms, worst["ms"], worst["rt"], worst["sc"])
                         if bad else "none")
    return Check("no frame >= %d ms%s" % (limit_ms, " on %s" % scene if scene else ""), fn)


# ------------------------------------------------------------------------------------------------
# Frame time analysis
# ------------------------------------------------------------------------------------------------
def frame_stats(trace, realtime):
    if not trace:
        return {}, []
    walls = [ln["wall"] for ln in trace[1:]]
    edges, prev = [], None
    for i, ln in enumerate(trace):
        if ln["sc"] != prev:
            edges.append(i)
            prev = ln["sc"]
    floor = 33.4 if realtime else 50.0
    stalls = []
    for i, ln in enumerate(trace[1:], 1):
        if ln["wall"] >= floor:
            edge = min(abs(i - e) for e in edges)
            stalls.append({"rt": ln["rt"], "f": ln["f"], "sf": ln.get("sf"), "sc": ln["sc"], "ms": ln["wall"], "sim": ln["sim"], "edge": edge})
    q = sorted(walls)
    stats = {"frames": len(walls), "median_ms": round(statistics.median(walls), 2) if walls else 0,
             "p99_ms": round(q[int(len(q) * 0.99) - 1], 2) if len(q) > 100 else (round(q[-1], 2) if q else 0),
             "max_ms": round(max(walls), 1) if walls else 0,
             "over_floor": len(stalls), "over_floor_mid_scene": len([s for s in stalls if s["edge"] > 3])}
    per_scene = {}
    for ln in trace[1:]:
        per_scene.setdefault(ln["sc"], []).append(ln["wall"])
    stats["scenes"] = {sc: {"frames": len(v), "median_ms": round(statistics.median(v), 2), "max_ms": round(max(v), 1)}
                       for sc, v in per_scene.items()}
    return stats, stalls


# ------------------------------------------------------------------------------------------------
# Flows
# ------------------------------------------------------------------------------------------------
FLOWS = []


def flow(fid, desc, modes=("rui", "vanilla"), realtime=False, ctest=False):
    def deco(build):
        FLOWS.append({"id": fid, "desc": desc, "modes": modes, "realtime": realtime, "ctest": ctest, "build": build})
        return build
    return deco


# Boot: the Slippi-default boot opens on the online menu (1-P menu's Online row); B twice reaches the
# main menu. Times are retraces from boot and leave room for each menu's fade.
T_ONLINE, T_1P, T_MAIN = 300, 380, 460


def nav(s, t, keys, gap=24, port=1):
    """Presses `keys` one after another from retrace `t` in section abs; returns the next free time."""
    for k in keys:
        s.press("abs", t, k, port=port, hold=5)
        t += gap
    return t


# Signed in (--signed-in), the Slippi-default boot opens on the online menu; signed out (the default)
# it opens on the main menu. main() sets this from the flag.
BOOT_ONLINE = False


def to_main(s):
    """To the main menu; free from retrace 460 either way."""
    if BOOT_ONLINE:
        return nav(s, 300, [B, B], gap=80)   # online menu -> 1-P menu -> main menu
    return T_MAIN


def online_entry(s):
    """To the online menu (on its Unranked row); returns the first free retrace there."""
    if BOOT_ONLINE:
        return 200
    t = open_main_row(s, "1p")               # main -> 1-P
    t = nav(s, t, [DOWN, DOWN])               # 1-P: Regular, Event, Online
    return nav(s, t, [A], gap=80)


MAIN_ROWS = {"1p": 0, "vs": 1, "toy": 2, "options": 3, "data": 4}


def open_main_row(s, row, t=None):
    t = to_main(s) if t is None else t
    t = nav(s, t, [DOWN] * MAIN_ROWS[row])
    return nav(s, t, [A], gap=60)


@flow("boot_menus", "Boot (signed out: the main menu; --signed-in: the online menu, then B, B), then down through "
      "every main menu row", ctest=True)
def f_boot(mode):
    s = rc.Script()
    t = to_main(s)
    t = nav(s, t, [DOWN] * 4, gap=24)
    checks = [reaches("01:00"),
              menu_is("boot opens the %s menu" % ("online" if BOOT_ONLINE else "main"), 280,
                      mk=MK["online" if BOOT_ONLINE else "main"]),
              menu_is("main menu at retrace %d" % T_MAIN, T_MAIN - 2, mk=MK["main"]),
              menu_is("main menu row 4 (Data) after 4 downs", t + 10, mk=MK["main"], sel=4),
              no_stall(100)]
    return s, {}, [], t + 60, checks


def submenu_flow(row, mk, rows_down, desc):
    """Main menu row -> submenu, walk its rows, B back to the main menu on the same row."""
    def build(mode):
        s = rc.Script()
        t = open_main_row(s, row)
        entered = t
        t = nav(s, t, [DOWN] * rows_down)
        walked = t
        t = nav(s, t + 10, [B], gap=60)
        moves = [entered + 24 * k for k in range(rows_down)]

        def walk(ctx):
            tr = ctx["trace"]
            seen = [at_rt(tr, r + 1).get("sel") for r in moves]
            start = at_rt(tr, entered - 2).get("sel")
            steps = [b - a for a, b in zip([start] + seen[:-1], seen)]
            frames = [first_change(tr, r, key=lambda ln: ln.get("sel"))[0] for r in moves]
            return all(s and s > 0 for s in steps) and all(f is not None and f <= 1 for f in frames), (
                "rows %s -> %s, frames to move %s" % (start, seen, frames))

        checks = [menu_is("submenu opens on row 0", entered - 2, mk=MK[mk], sel=0),
                  Check("each down moves the cursor on the same or next frame", walk, snap=True),
                  menu_is("B returns to main on the same row", t, mk=MK["main"], sel=MAIN_ROWS[row]),
                  no_stall(100)]
        return s, {}, [], t + 30, checks
    return build


for _row, _mk, _n, _d in (("1p", "1p", 3, "1-P menu"), ("vs", "vs", 4, "VS menu"), ("toy", "toy", 2, "Trophies menu"),
                          ("options", "options", 4, "Options menu"), ("data", "data", 3, "Data menu")):
    flow("menu_%s" % _row, "%s: open, walk the rows, B back" % _d, ctest=(_row == "vs"))(submenu_flow(_row, _mk, _n, _d))


# ---- Character select: the slot type (door kind) list ------------------------------------------
# In VS Melee with four doors, A on a door's kind button (the HMN / CPU / N/A tab) opens the game's
# "PLAYER TYPE" list (sourceport/game/include/mu_vs_cpu_picker.inc): Human, CPU, 20XX CPU, four pro
# CPUs, Closed. The stick moves one row (held: again every 12 frames), A picks, B closes. With General
# Codes each hand starts on its own door's button at (15 * port - 31, -2.5), so P1 opens door 1's list
# with a plain A. The doors start Closed in a fresh profile.
CSS_F = 544          # the game frame (f) the VS character select starts on, this boot route, --fast
PICK_ROWS = ["Human", "CPU", "20XX CPU", "Mang0", "Cody Schwab", "Zain", "aMSa", "Closed"]


def css_entry(s):
    """Main -> VS -> Melee -> character select. The css section starts when 02:00 appears."""
    t = open_main_row(s, "vs")
    return nav(s, t, [A], gap=60)


# The VS character select (02:00) starts at retrace 545 on this route; --frames counts from boot, so a
# css-section time t needs CSS_AT + t frames (a bound: the run only ends later).
CSS_AT = 560


def tap(s, t, token, port=1, hold=3):
    s.press("css", t, token, port=port, hold=hold)


def picker_script(s):
    """P1: door 1 to Human, then door 2 to CPU, with taps 40 frames apart. Returns the css end time."""
    tap(s, 60, A)              # opens door 1's list (choice: Closed)
    tap(s, 100, DOWN)          # Closed -> Human (the list wraps)
    tap(s, 140, A)             # picks Human
    f = s.move("css", 180, 15.0, 0.0)   # the hand to door 2's button (x -31 -> -16)
    tap(s, f + 20, A)          # opens door 2's list (choice: Closed)
    tap(s, f + 60, DOWN)       # -> Human
    tap(s, f + 100, DOWN)      # -> CPU
    tap(s, f + 140, A)         # picks CPU
    tap(s, f + 180, A)         # opens door 2's list again (choice: CPU)
    s.at("css", f + 220, DOWN)   # holds down 30 frames: steps at 0, 12 and 24 (CPU -> 20XX -> Mang0 -> Cody)
    s.at("css", f + 250, "")
    tap(s, f + 290, B)         # closes the list: no change
    return f + 340


def pick_lines(ctx):
    return re.findall(r"vs cpu: (P\d) selected (.+)", ctx["log"])


def picks_are(expect):
    def fn(ctx):
        got = [" ".join(p) for p in pick_lines(ctx)]
        return got == expect, "picks logged: %s (want %s)" % (got, expect)
    return Check("picks logged: %s" % ", ".join(expect), fn)


@flow("css_rules_bar", "Character select: P1's hand on the Rules bar (0, 23.5), A opens Custom Rules over the select "
      "(the same scene), B comes back. Redesigned UI: the screen must turn to Rules (11) and back to the select (3)", ctest=True)
def f_css_rules_bar(mode):
    s = rc.Script()
    css_entry(s)
    s.press("css", 120, A)
    s.press("css", 260, B, hold=10)

    def screens(ctx):
        tr = ctx["trace"]
        c0 = first_rt(tr, lambda ln: ln["sc"] == "02:00")
        a = [r for r in presses(tr, 1, A) if c0 and r >= c0 + 100]
        if not a:
            return False, "A on the select not seen"
        n, ln = first_change(tr, a[0], key=lambda ln: ln.get("scr"))
        end = tr[-1].get("scr")
        ok = ln is not None and ln.get("scr") == 11 and n <= 2 and end == 3
        return ok, "screen after A: %s (%s frames); at the end, after B: %s" % (ln and ln.get("scr"), n, end)
    return s, {"MELEE_TEST_CSS_HAND": "0,23.5,30"}, ["--capture", "{dir}/cap.ppm", "--capture-frame", "0",
                                                     "--capture-sim-frame", str(CSS_AT + 200)], CSS_AT + 420, [
        Check("A on the Rules bar shows Rules; B shows the select again", screens, snap=True), no_stall(100)]


@flow("css_slot_types", "Character select: P1 opens door 1's PLAYER TYPE list, picks Human; moves to door 2, "
      "picks CPU; opens it again, holds down 30 frames, B closes. The 'lag, freeze, then cycles' report",
      realtime=True, ctest=True)
def f_css_slot(mode):
    s = rc.Script()
    css_entry(s)
    end = picker_script(s)
    checks = [reaches("02:00"),
              picks_are(["P1 Human", "P2 CPU"]),
              response("door 1 kind changes on the A that picks Human", 1, A, "kind", 1, nth=2, door=1),
              response("door 2 kind changes on the A that picks CPU", 1, A, "kind", 1, nth=4, door=2),
              door_sequence("door 1 goes Closed -> HMN, nothing else", 1, [3, 0]),
              door_sequence("door 2 goes Closed -> CPU; B on the reopened list changes nothing", 2, [3, 1]),
              no_stall(34, scene="02:00")]
    visual = [visible_change("the PLAYER TYPE list shows when A opens it (door 1)", 100,
                             lambda s: (tap(s, 60, A), 120), lambda s: (None, 120)),   # RUI-1, fixed in c24d2d91
              visible_change("P1's hand shows over a Closed door and moves with the stick", 100,
                             lambda s: (s.move("css", 40, 6.0, 0.0), 120), lambda s: (None, 120),
                             min_fraction=0.001)]   # RUI-2, fixed in c24d2d91 (the hand is small)
    return s, {}, [], CSS_AT + end, checks, visual


def visible_change(label, frame, with_fn, without_fn, min_fraction=0.002, known=None):
    """Two --fast runs that differ only by with_fn's input, captured on css frame `frame`: at least
    `min_fraction` of the pixels must differ, or the input did nothing a player can see."""
    return {"label": label, "frame": frame, "with": with_fn, "without": without_fn, "min": min_fraction, "known": known}


# ---- Menu tree probe -----------------------------------------------------------------------------
# One run per row: walk to it from the main menu, A, look (state and a picture 50 frames later),
# hold B, and check the way back. Paths are down-press counts per level from the main menu.
ROW_NAMES = {
    (0,): "1-P", (1,): "VS", (2,): "Trophies", (3,): "Options", (4,): "Data",
}


def state_key(ln):
    return (ln["sc"], ln.get("scr"), ln.get("mk"))


def first_change(trace, rt, key=state_key):
    """Frames from retrace rt to the first frame whose state differs from the frame before rt."""
    i0 = next((i for i, ln in enumerate(trace) if ln["rt"] >= rt), None)
    if i0 is None or i0 == 0:
        return None, None
    before = key(trace[i0 - 1])
    for j in range(i0, len(trace)):
        if key(trace[j]) != before:
            return j - i0, trace[j]
    return None, None


def probe_flow(path, label, b_hold=40, b_presses=1, wait=50, extra_checks=()):
    def build(mode):
        s = rc.Script()
        t = to_main(s)
        a_at = None
        for downs in path:
            t = nav(s, t, [DOWN] * downs)
            a_at = t
            t = nav(s, t, [A], gap=70)
        shot = a_at + wait
        t = a_at + 70
        for _ in range(b_presses):
            s.press("abs", t, B, hold=b_hold)
            t += b_hold + 80
        parent_mk = None if len(path) == 1 else "parent"

        def opened(ctx):
            n, ln = first_change(ctx["trace"], a_at)
            if n is None:
                if not needs_snap(ctx["trace"]):    # vanilla: a submenu is the same scene; only a scene change shows
                    return "skip", "no scene change, and no Redesigned UI snapshot to see a submenu"
                return False, "nothing changed after A (scene, screen, menu) - a dead row?"
            ctx["opened"] = ln
            return n <= 2, "%d frames to the first change: now %s" % (n, menu_show(ln))

        def back(ctx):
            tr = ctx["trace"]
            before = at_rt(tr, a_at - 2)
            end = tr[-1]
            if needs_snap(tr):
                ok = end["sc"] == before["sc"] and end.get("mk") == before.get("mk")
                return ok, "before A: %s; after %d x hold B: %s" % (menu_show(before), b_presses, menu_show(end))
            return end["sc"] == before["sc"], "before A: scene %s; after B: scene %s" % (before["sc"], end["sc"])

        checks = [Check("A on the row opens something within 2 frames", opened)] + (
                  [Check("hold B returns to the menu the row is on", back)] if b_presses else []) + [
                  no_stall(100)] + list(extra_checks)
        return s, {}, ["--capture", "{dir}/cap.ppm", "--capture-frame", "0", "--capture-sim-frame", str(shot - 1)], t + 20, checks
    return build


PROBES = [
    # (path, label, B presses to get back). Rows as a fresh profile has them (locked rows hidden):
    # 1-P: Regular, Event, Online, Stadium, Training. VS: Melee, Tournament, Special, Rules, Name Entry.
    # Trophies: Gallery, Lottery, Collection. Options: Rumble, Sound, Screen Display, (PC Settings,
    # skipped by the cursor), Language, Erase Data. Data: Snapshots, Archives, Sound Test, Records, Special.
    ((0, 0), "1-P > Regular Match", 1), ((0, 1), "1-P > Event Match", 1), ((0, 2), "1-P > Online", 1),
    ((0, 3), "1-P > Stadium", 1), ((0, 4), "1-P > Training", 1),
    ((1, 0), "VS > Melee", 1), ((1, 1), "VS > Tournament", 1), ((1, 2), "VS > Special Melee", 1),
    ((1, 3), "VS > Custom Rules", 1), ((1, 4), "VS > Name Entry", 1),
    ((2, 0), "Trophies > Gallery", 3), ((2, 1), "Trophies > Lottery", 1), ((2, 2), "Trophies > Collection", 1),
    ((3, 0), "Options > Rumble", 1), ((3, 1), "Options > Sound", 1), ((3, 2), "Options > Screen Display", 1),
    ((3, 3), "Options > Language", 1), ((3, 4), "Options > Erase Data", 1),
    ((4, 0), "Data > Snapshots", 1), ((4, 1), "Data > Archives (Movies)", 1), ((4, 2), "Data > Sound Test", 1),
    ((4, 3), "Data > Records", 1), ((4, 4), "Data > Special", 1),
    # second level: into the select screens and the sub-sub menus
    ((0, 0, 0), "1-P > Regular > Classic", 1), ((0, 0, 1), "1-P > Regular > Adventure", 1),
    ((0, 1, 0), "1-P > Event Match > event 1 (starts its match at once; the B check does not apply)", 0),
    ((0, 3, 0), "1-P > Stadium > Target Test", 1), ((0, 3, 1), "1-P > Stadium > Home-Run Contest", 1),
    ((0, 3, 2), "1-P > Stadium > Multi-Man Melee", 1),
    ((1, 2, 0), "VS > Special > Camera Mode", 1), ((1, 2, 1), "VS > Special > Stamina Mode", 1),
    ((4, 3, 0), "Data > Records > VS Records", 1), ((4, 3, 1), "Data > Records > Bonus Records", 1),
    ((4, 3, 2), "Data > Records > Misc Records", 1),
]
for _path, _label, _b in PROBES:
    flow("probe_" + "_".join(str(p) for p in _path), "Menu probe: %s (down presses per level %s)" % (_label, list(_path)))(
        probe_flow(_path, _label, b_presses=_b))

# The slow openings the --fast probes showed, at 60 Hz: a frame of 34 ms or more (two refreshes)
# away from a scene change is a stall a player sees.
for _path, _label in (((0, 1), "Event Match"), ((1, 3), "Custom Rules"), ((1, 4), "Name Entry"), ((1, 0), "VS Melee select")):
    flow("stall_" + _label.lower().replace(" ", "_"), "60 Hz: open %s and come back; no stall" % _label, realtime=True)(
        probe_flow(_path, _label, extra_checks=(no_stall(34),)))


# ---- A whole match: select, stage select, match, pause, quit, results ----------------------------
def scene_order(expect):
    """The scenes after boot appear in this order (other scenes may come between)."""
    def fn(ctx):
        names = [s for s, _ in scene_starts(ctx["trace"])]
        i = 0
        for n in names:
            if i < len(expect) and n == expect[i]:
                i += 1
        return i == len(expect), "scenes: %s (want in order: %s)" % (" ".join(names), " ".join(expect))
    return Check("scenes in order: %s" % " ".join(expect), fn)


def pause_response(label, nth_start, want_paused, limit=2):
    """The nth START in the match section sets the pause flag to want_paused within `limit` frames."""
    def fn(ctx):
        tr = ctx["trace"]
        m0 = first_rt(tr, lambda ln: ln["sc"] == "02:02")
        ps = [r for r in presses(tr, 1, START) if m0 and r >= m0]
        if len(ps) < nth_start:
            return False, "START %d in the match not seen (%d seen)" % (nth_start, len(ps))
        rt = ps[nth_start - 1]
        i0 = next(i for i, ln in enumerate(tr) if ln["rt"] >= rt)
        for j in range(i0, min(len(tr), i0 + 120)):
            mt = tr[j].get("mt")
            if mt and mt[1] == want_paused:
                return j - i0 <= limit, "%d frames from START to paused=%d" % (j - i0, want_paused)
        return False, "paused never became %d in 120 frames" % want_paused
    return Check(label, fn, snap=True)


@flow("match_full", "VS: both pick (Fox, Falco), START, stage select: up onto a stage (RUI), A, match: START pauses, "
      "START resumes, START + L+R+A+START quits, results: A and START on pads 1 and 2 until the character select", ctest=True)
def f_match(mode):
    s = rc.Script()
    css_entry(s)
    env = {"MELEE_TEST_CSS_CHAR": "%d,%d" % (rc.EXT["fox"], rc.EXT["falco"])}
    if mode != "rui":   # the vanilla stage cursor starts on no stage: the match goes to Battlefield
        env["MELEE_TEST_VS_STAGE"] = "31"
    rc.css_pick_both(s, mode)
    s.press("css", 170, START)
    if mode == "rui":                           # the stage cursor starts on no stage (index 30): move it up
        s.press("css", 280, UP, hold=6)
    s.press("css", 330, A)                      # stage select: the hovered stage
    s.press("match", 300, START)                 # pause
    s.press("match", 360, START)                 # resume
    s.press("match", 420, START)                 # pause again
    s.at("match", 450, "L R A START")            # quit: hold L+R+A+START
    s.at("match", 520, "")
    for k in range(7):                           # results: A and START, by turns, on both pads
        for port in (1, 2):                      # every human port confirms
            s.press("match", 640 + 50 * k, START if k % 2 else A, port=port, hold=10)
    checks = [scene_order(["02:00", "02:01", "02:02", "02:00"]) if mode == "rui" else scene_order(["02:00", "02:02", "02:00"]),
              pause_response("START pauses on the same or next frame", 1, 1),
              pause_response("START resumes", 2, 0),
              no_stall(100)]
    return s, env, [], 2400, checks


# ---- Training: select, match, the Training menu -----------------------------------------------------
@flow("training_menu", "1-P > Training (vanilla selects, as rui_capture's route): Fox vs Fox, START in the match opens "
      "the Training menu, three downs, START closes it")
def f_training(mode):
    s = rc.Script()
    env = {"MELEE_TEST_GOTO_MAJOR": "300:28", "MELEE_TEST_CSS_CHAR": str(rc.EXT["fox"]),
           "RUI_SETTING_redesigned_ui_select": "0"}
    s.press("abs", 900, A).press("abs", 1000, START)
    s.press("abs", 1200, START)
    s.press("abs", 1900, START)                  # the Training menu
    for k in range(3):
        s.press("abs", 2000 + 20 * k, DOWN)
    s.press("abs", 2120, START)                  # closes it

    def opened(ctx):
        ln = at_rt(ctx["trace"], 1960)
        return bool(ln and ln.get("mt") and ln["mt"][2] == 1), "at rt 1960: scene %s, match flags %s" % (ln["sc"], ln.get("mt"))

    def closed(ctx):
        ln = at_rt(ctx["trace"], 2200)
        return bool(ln and ln.get("mt") and ln["mt"][2] == 0), "at rt 2200: scene %s, match flags %s" % (ln["sc"], ln.get("mt"))
    checks = [reaches("1C:00"), Check("START opens the Training menu", opened, snap=True),
              Check("START closes the Training menu", closed, snap=True), no_stall(100)]
    return s, env, ["--capture", "{dir}/cap.ppm", "--capture-frame", "0", "--capture-sim-frame", "2080"], 2260, checks


# ---- Online pages (signed out by default: never a search) -------------------------------------------
@flow("online_pages", "Online menu (signed out: through 1-P > Online): Z flips the page (Slippi / YouGame), Z flips back, "
      "down walks the rows, B leaves to the 1-P menu. A on a search row is never pressed", ctest=True)
def f_online(mode):
    s = rc.Script()
    t0 = online_entry(s)
    s.press("abs", t0, Z)
    s.press("abs", t0 + 60, Z)
    t = nav(s, t0 + 120, [DOWN, DOWN])
    s.press("abs", t + 20, B)

    def page_flips(ctx):
        tr = ctx["trace"]
        a, b, c = (at_rt(tr, r).get("op") for r in (t0 - 10, t0 + 40, t0 + 100))
        frames = first_change(tr, t0, key=lambda ln: ln.get("op"))[0]
        return a != b and a == c, "page %s -> %s -> %s; %s frames to flip" % (a, b, c, frames)
    checks = [menu_is("the online menu is open", t0 - 10, mk=MK["online"]),
              Check("Z flips the online page and back", page_flips, snap=True),
              menu_is("B leaves to the 1-P menu", t + 90, mk=MK["1p"]), no_stall(100)]
    return s, {}, ["--capture", "{dir}/cap.ppm", "--capture-frame", "0", "--capture-sim-frame", str(t0 + 30)], t + 120, checks


@flow("online_signed_out_a", "Online menu, signed out: up to Ranked (row 0), A. The panel says 'Sign in to play online' "
      "and shows a dimmed 'A OPEN SIGN IN'. A must start nothing: same menu, same row, same scene. B backs out")
def f_online_signed_out(mode):
    s = rc.Script()
    t = nav(s, online_entry(s), [UP])             # from Unranked (row 1) up to Ranked (row 0)
    if not BOOT_ONLINE:                           # never press A on a search row while signed in
        s.press("abs", t + 10, A)
    s.press("abs", t + 120, B, hold=40)

    def inert(ctx):
        tr = ctx["trace"]
        if BOOT_ONLINE:
            return True, "signed in: not checked (A on Ranked would start a search)"
        before, after = at_rt(tr, t + 5), at_rt(tr, t + 100)
        same = (before["sc"], before.get("mk"), before.get("sel")) == (after["sc"], after.get("mk"), after.get("sel"))
        return same, "before A: %s; 90 frames after A: %s" % (menu_show(before), menu_show(after))
    return s, {}, ["--capture", "{dir}/cap.ppm", "--capture-frame", "0", "--capture-sim-frame", str(t + 80)], t + 260, [
        Check("signed out, A on Ranked starts nothing", inert, snap=True),
        menu_is("B leaves to the 1-P menu", t + 230, mk=MK["1p"]), no_stall(100)]


# ---- F1 PC Settings pages --------------------------------------------------------------------------
F1_TABS = ["Video", "Audio", "Game", "Controls", "Overlays", "Customize", "Gecko Codes", "Mods"]
for _tab in F1_TABS:
    def _f1(mode, tab=_tab):
        s = rc.Script()
        return s, {"MELEE_SETTINGS_TAB": tab}, ["--pc-settings-open", "--capture", "{dir}/cap.ppm", "--capture-frame", "0",
                                               "--capture-sim-frame", "400"], 460, [reaches("01:00"), no_stall(100)]
    flow("f1_" + _tab.lower().replace(" ", "_"), "F1 PC Settings opened on the %s page over the menus" % _tab)(_f1)


# ------------------------------------------------------------------------------------------------
# Running
# ------------------------------------------------------------------------------------------------
class Runner:
    def __init__(self, args, out, exe):
        self.args, self.out, self.exe = args, out, exe
        self.work = out / "_work"
        self.hd_cache = self.work / "hd-cache"

    def launch(self, d, mode, s, env_extra, extra, frames, realtime, capture=None):
        """One hidden game run in folder d; returns (exit code, game log text)."""
        if d.exists():
            shutil.rmtree(d)
        (d / "user").mkdir(parents=True)
        (d / "settings.ini").write_text(rc.settings_text(mode, self.args.res, "4:3"))
        (d / "script.txt").write_text(s.text())
        env = {k: v for k, v in os.environ.items() if not k.startswith("MELEE_TEST_")}
        env.update(env_extra)
        for kv in getattr(self.args, "env", None) or []:   # --env KEY=VALUE: extra switches for every run
            k, _, v = kv.partition("=")
            env[k] = v
        env["MELEE_TEST_FLOW_TRACE"] = "1"
        if not getattr(self.args, "signed_in", False):   # a missing sign-in file: signed out, never the player's account
            env["YOUGAME_SLIPPI_USER_JSON"] = str(d / "no-user.json")
        env["MELEE_NO_GC_ADAPTER"] = "1"
        env["MELEE_TEST_BIG_WINDOW"] = "1"
        if capture is not None:
            env["MELEE_TEST_RUI_FIXED_DT"] = "1"   # the same animation frame in both runs of a pair
        env.setdefault("MELEE_RUI_HD_CACHE_DIR", str(self.hd_cache))
        cmd = [str(self.exe), "--iso", str(self.args.iso), "--hidden", "--volume", "0", "--no-music",
               "--load-settings", "--settings-path", str(d / "settings.ini"), "--pc-settings",
               "--user-dir", str(d / "user"), "--card-dir", str(d / "card"), "--replay-dir", str(d / "replays"),
               "--log-file", str(d / "game.log"), "--window", self.args.res, "--scale", "auto", "--aspect", "4:3",
               "--rng-seed", "305419896", "--time-base", "1", "--script", str(d / "script.txt"), "--frames", str(frames)]
        if not realtime:
            cmd.insert(cmd.index("--hidden") + 1, "--fast")
        if capture is not None:
            cmd += ["--capture", str(d / "cap.ppm"), "--capture-frame", "0", "--capture-sim-frame", str(capture)]
        cmd += [x.replace("{dir}", str(d)) for x in extra]
        (d / "command.txt").write_text(subprocess.list2cmdline(cmd))
        try:
            with (d / "stdout.txt").open("w") as so:
                code = subprocess.run(cmd, cwd=ROOT, env=env, stdout=so, stderr=subprocess.STDOUT, timeout=self.args.timeout,
                                      creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0)).returncode
        except subprocess.TimeoutExpired:
            code = "timeout"
        log = (d / "game.log").read_text(errors="replace") if (d / "game.log").is_file() else ""
        return code, log

    def visual(self, fl, mode, k, v):
        """A visible_change pair: returns a check result dict."""
        imgs = {}
        for side in ("with", "without"):
            s = rc.Script()
            css_entry(s)
            _, end = v[side](s)
            d = self.work / mode / ("%s_v%d_%s" % (fl["id"], k, side))
            code, log = self.launch(d, mode, s, {}, [], CSS_F + max(end, v["frame"]) + 10, False, capture=CSS_F + v["frame"])
            tr = parse_trace(log)
            start = next((ln["f"] for ln in tr if ln["sc"] == "02:00"), None)
            if start not in (CSS_F, CSS_F + 1):
                return {"check": v["label"], "status": "fail",
                        "detail": "character select started on frame %s, not %d: update CSS_F" % (start, CSS_F)}
            caps = sorted(d.glob("cap*.ppm"))
            if not caps:
                return {"check": v["label"], "status": "fail", "detail": "no capture (exit %s, %s)" % (code, d)}
            imgs[side] = Image.open(caps[0]).convert("RGB")
        diff = ImageChops.difference(imgs["with"], imgs["without"]).convert("L").point(lambda p: 255 if p > 24 else 0)
        frac = sum(1 for p in diff.getdata() if p) / float(diff.width * diff.height)
        vis = self.out / "visual"
        vis.mkdir(exist_ok=True)
        name = "%s_%s_%d" % (mode, fl["id"], k)
        w, h = imgs["with"].size
        sheet = Image.new("RGB", (w * 3, h + 40), (20, 20, 20))
        draw = ImageDraw.Draw(sheet)
        for i, (lbl, im) in enumerate((("WITH the input", imgs["with"]), ("WITHOUT the input", imgs["without"]),
                                       ("DIFFERENCE (white = changed)", diff.convert("RGB")))):
            sheet.paste(im, (i * w, 40))
            draw.text((i * w + 10, 10), "%s: %s" % (mode, lbl), fill=(255, 255, 255), font=rc.font(22))
        sheet = sheet.resize((sheet.width // 2, sheet.height // 2))
        sheet.save(vis / (name + ".png"))
        ok = frac >= v["min"]
        status = "pass" if ok else "fail"
        if v.get("known"):
            status = "xpass" if ok else "known"
        return {"check": v["label"], "status": status,
                "detail": "%s%.3f%% of pixels change (need %.3f%%), sheet visual/%s.png" % (
                    "[%s] " % v["known"] if v.get("known") else "", 100 * frac, 100 * v["min"], name)}

    def run(self, fl, mode):
        res = fl["build"](mode)
        s, env_extra, extra, frames, checks = res[:5]
        visual = res[5] if len(res) > 5 else []
        realtime = fl["realtime"] and not self.args.fast_all
        d = self.work / mode / fl["id"]
        t0 = time.monotonic()
        code, log = self.launch(d, mode, s, env_extra, extra, frames, realtime)
        trace = parse_trace(log)
        stats, stalls = frame_stats(trace, realtime)
        shot = None
        caps = sorted(d.glob("cap*.ppm"))
        if caps:
            (self.out / "shots").mkdir(exist_ok=True)
            shot = "shots/%s_%s.png" % (mode, fl["id"])
            Image.open(caps[0]).convert("RGB").save(self.out / shot)
        ctx = {"trace": trace, "stalls": stalls, "mode": mode, "log": log}
        results = []
        if not trace:
            results.append({"check": "game ran and traced frames", "status": "fail",
                            "detail": "exit %s, no flow lines (see %s)" % (code, d / "game.log")})
        else:
            for c in checks:
                st, detail = c.run(ctx)
                results.append({"check": c.name, "status": st, "detail": detail})
        if code not in (0, "0") and trace:
            results.append({"check": "game exits cleanly", "status": "fail", "detail": "exit %s" % code})
        if not self.args.no_visual:
            for k, v in enumerate(visual):
                results.append(self.visual(fl, mode, k, v))
        return {"flow": fl["id"], "mode": mode, "desc": fl["desc"], "exit": code, "seconds": round(time.monotonic() - t0, 1),
                "realtime": realtime, "frames": frames, "stats": stats,
                "stalls": sorted(stalls, key=lambda x: -x["ms"])[:12], "checks": results,
                "responses": ctx.get("responses", []), "dir": str(d.relative_to(self.out)),
                "scenes": [sc for sc, _ in scene_starts(trace)], "shot": shot}


def write_report(out, runs):
    (out / "report.json").write_text(json.dumps(runs, indent=1))
    lines = ["# Flow audit", "",
             "Status: PASS, FAIL, SKIP (needs the Redesigned UI snapshot), KNOWN (a listed bug, still there),",
             "XPASS (a listed bug no longer shows: remove its marker).", "",
             "| Flow | Mode | Pass | Fail | Known | XPass | Skip | Median ms | Max ms | Slow frames mid-scene |",
             "|---|---|---|---|---|---|---|---|---|---|"]
    for r in runs:
        n = {k: sum(1 for c in r["checks"] if c["status"] == k) for k in ("pass", "fail", "known", "xpass", "skip")}
        st = r["stats"] or {}
        lines.append("| %s | %s%s | %d | %d | %d | %d | %d | %s | %s | %s |" % (
            r["flow"], r["mode"], " (60 Hz)" if r["realtime"] else "", n["pass"], n["fail"], n["known"], n["xpass"], n["skip"],
            st.get("median_ms", "-"), st.get("max_ms", "-"), st.get("over_floor_mid_scene", "-")))
    for r in runs:
        lines += ["", "## %s (%s)" % (r["flow"], r["mode"]), "", r["desc"], ""] + (
            ["![%s, %s: the screen after the input](%s)" % (r["flow"], r["mode"], r["shot"]), ""] if r.get("shot") else []) + [
                  "Exit %s, %s s, run folder `%s`. Scenes: %s." % (r["exit"], r["seconds"], r["dir"], " ".join(r.get("scenes", []))), ""]
        for c in r["checks"]:
            lines.append("- **%s** %s: %s" % (c["status"].upper(), c["check"], c["detail"]))
        if r["stalls"]:
            lines += ["", "Slowest frames (wall ms, scene, retrace, frames from a scene change):", ""]
            lines += ["- %.1f ms on %s at rt %d (game thread %.1f ms, %d frames from a scene change)" %
                      (s["ms"], s["sc"], s["rt"], s["sim"], s["edge"]) for s in r["stalls"]]
    (out / "report.md").write_text("\n".join(lines) + "\n", encoding="utf-8")
    cells = [("%s %s" % (r["mode"], r["flow"]), out / r["shot"]) for r in runs if r.get("shot")]
    if cells:   # one labelled sheet of every flow's picture (the screen after its input)
        rc.label_sheet(cells, 6, 320, "flow_audit: the screen after each flow's input (label: mode, flow id)",
                       out / "shots_sheet.png")


SAMPLE = """\
flow: f=10 rt=11 wall=16.70 sim=12.00 sc=02:00 pad=0000,0000 sf=9 scr=3 mk=0 sel=0 rows=0 op=0 on=0 css=1 p1=3,-1,1,1,0,0,00 p2=3,-1,1,1,0,0,00 p3=3,-1,1,1,0,0,00 p4=3,-1,1,1,0,0,00 sss=0,0,0 mt=0,0,0
flow: f=11 rt=12 wall=16.60 sim=12.00 sc=02:00 pad=0100,0000 sf=10 scr=3 mk=0 sel=0 rows=0 op=0 on=0 css=1 p1=3,-1,1,1,0,0,00 p2=3,-1,1,1,0,0,00 p3=3,-1,1,1,0,0,00 p4=3,-1,1,1,0,0,00 sss=0,0,0 mt=0,0,0
flow: f=12 rt=13 wall=90.00 sim=80.00 sc=02:00 pad=0100,0000 sf=11 scr=3 mk=0 sel=0 rows=0 op=0 on=0 css=1 p1=0,-1,0,1,0,0,00 p2=3,-1,1,1,0,0,00 p3=3,-1,1,1,0,0,00 p4=3,-1,1,1,0,0,00 sss=0,0,0 mt=0,0,0
flow: f=13 rt=14 wall=16.70 sim=12.00 sc=02:00 pad=0000,0000 sf=12 scr=3 mk=0 sel=0 rows=0 op=0 on=0 css=1 p1=0,-1,0,1,0,0,00 p2=3,-1,1,1,0,0,00 p3=3,-1,1,1,0,0,00 p4=3,-1,1,1,0,0,00 sss=0,0,0 mt=0,0,0
"""


def self_test():
    """The parser, the press finder and three checks on fixed sample lines (no game, for ctest)."""
    tr = parse_trace(SAMPLE * 1)
    _, stalls = frame_stats(tr, True)
    for ln in tr:
        ln["rt"] += 200   # past the boot window no_stall ignores
    for s in stalls:
        s["rt"] += 200
    ctx = {"trace": tr, "stalls": stalls, "mode": "rui", "log": "[game] vs cpu: P1 selected Human\n"}
    want = [
        (len(tr) == 4 and tr[2]["p1"]["kind"] == 0 and tr[0]["mt"] == [0, 0, 0] and tr[1]["pad"] == (0x100, 0), "parse"),
        (presses(tr, 1, A) == [212], "presses"),
        (response("r", 1, A, "kind", 1, door=1).run(ctx)[0] == "pass", "response"),
        (door_sequence("d", 1, [3, 0]).run(ctx)[0] == "pass", "door_sequence"),
        (no_stall(34, skip_edges=1).run(ctx)[0] == "fail" and no_stall(34).run(ctx)[0] == "pass", "no_stall: finds the 90 ms frame, skips scene edges"),
        (no_stall(34, skip_edges=1).run(dict(ctx, log="captured x/cap.ppm (sim frame 211)\n"))[0] == "pass",
         "no_stall: skips the tool's own screenshot frame"),
        (picks_are(["P1 Human"]).run(ctx)[0] == "pass", "picks_are"),
        (Check("k", lambda c: (False, ""), known="X").run(ctx)[0] == "known", "known bug status"),
    ]
    bad = [name for ok, name in want if not ok]
    print("flow_audit self-test: %s" % ("ok" if not bad else "FAILED: " + ", ".join(bad)))
    return 1 if bad else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--flows", default="", help="comma-separated flow ids or prefixes")
    ap.add_argument("--rui", choices=("on", "off", "both"), default="both")
    ap.add_argument("--ctest", action="store_true", help="the unattended set; exit 1 on any failed check")
    ap.add_argument("--list", action="store_true")
    ap.add_argument("--out")
    ap.add_argument("--exe")
    ap.add_argument("--iso")
    ap.add_argument("--res", default="1280x960")
    ap.add_argument("--jobs", type=int, default=3)
    ap.add_argument("--timeout", type=int, default=240)
    ap.add_argument("--fast-all", action="store_true", help="run the 60 Hz flows unthrottled too")
    ap.add_argument("--no-visual", action="store_true", help="skip the screenshot-pair checks")
    ap.add_argument("--signed-in", action="store_true", help="let runs use this PC's Slippi sign-in (never searches)")
    ap.add_argument("--env", action="append", metavar="KEY=VALUE",
                    help="an extra environment switch for every run (MELEE_TEST_* too), e.g. MELEE_TEST_SLOW_FRAME_MS=30")
    ap.add_argument("--self-test", action="store_true", help="test the trace parser and checks on sample lines (no game)")
    args = ap.parse_args()
    if args.self_test:
        return self_test()
    global BOOT_ONLINE
    BOOT_ONLINE = args.signed_in
    if args.list:
        for f in FLOWS:
            print("%-22s %s%s%s" % (f["id"], f["desc"], " [60 Hz]" if f["realtime"] else "", " [ctest]" if f["ctest"] else ""))
        return 0
    exe = Path(args.exe) if args.exe else next((p for p in rc.EXE_CANDIDATES if p.is_file()), None)
    if not exe or not exe.is_file():
        print("flow_audit: no melee_source.exe (build-host-full/port/Release); pass --exe")
        return 77 if args.ctest else 2
    if not (exe.parent / "melee_game.dll").is_file():
        print("flow_audit: no melee_game.dll beside %s (copy it from build-sourceport-gcc)" % exe)
        return 77 if args.ctest else 2
    iso = args.iso or find_iso()
    if not iso:
        print("flow_audit: no Melee ISO (--iso or MELEE_ISO)")
        return 77 if args.ctest else 2
    args.iso = iso
    want = [w for w in args.flows.split(",") if w]
    flows = [f for f in FLOWS if (not want or any(f["id"].startswith(w) for w in want)) and (not args.ctest or f["ctest"])]
    modes = ["rui", "vanilla"] if args.rui == "both" else [MODES[args.rui]]
    out = Path(args.out) if args.out else ROOT / "captures/flow" / datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
    out.mkdir(parents=True, exist_ok=True)
    exe = rc.snapshot_bin(exe, out / "_bin")
    runner = Runner(args, out, exe)
    jobs = [(f, m) for f in flows for m in modes if m in f["modes"]]
    print("flow_audit: %d runs -> %s" % (len(jobs), out))
    runs = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as ex:
        for r in ex.map(lambda j: runner.run(*j), jobs):
            fails = [c for c in r["checks"] if c["status"] in ("fail", "xpass", "known")]
            print("  %-20s %-8s %s  max %s ms%s" % (r["flow"], r["mode"], "FAIL" if any(c["status"] == "fail" for c in fails) else "ok",
                  (r["stats"] or {}).get("max_ms", "-"), "".join("\n      - %s: %s" % (c["check"], c["detail"]) for c in fails)))
            runs.append(r)
    write_report(out, runs)
    print("flow_audit: report %s" % (out / "report.md"))
    return 1 if any(c["status"] == "fail" for r in runs for c in r["checks"]) else 0


if __name__ == "__main__":
    sys.exit(main())
