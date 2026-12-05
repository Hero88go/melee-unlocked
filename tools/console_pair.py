#!/usr/bin/env python3
# Two hidden Source Port copies in one Friends console session over 127.0.0.1, and what they agree on.
# SPDX-License-Identifier: GPL-2.0-or-later
"""Starts two hidden melee_source.exe processes on this machine, joins them into one two-seat Friends
console session over a loopback link (MELEE_TEST_CONSOLE_LOOPBACK, port/runtime/hle/
yougame_console_loopback.h), plays the same route at both seats from their own --script (seat A
is port 1, seat B port 2) and compares what the two processes logged.

    python tools/console_pair.py                      # decision14, control and negative
    python tools/console_pair.py --case decision14    # one case
    python tools/console_pair.py --case decision14 --rollback 1 --fast --out captures/console-pair-rb

Cases (docs/testing/console-pair.md):
  decision14  seat A with the Redesigned UI, its menus, select and live fighters on; seat B with the
              whole Redesigned UI off (DIRECTION.md decision 14: both get the vanilla select).
  control     both seats with the whole Redesigned UI off.
  negative    decision14 with MELEE_TEST_RUI_IGNORE_SESSION=1 at seat A: seat A keeps its own select
              in the session (the fault decision 14 fixes). The rig must report a divergence.

The route: the session boots both seats into VS character select, P1 moves its hand onto Fox and P2
onto Falco with the stick (vanilla geometry) and both press A, P1 presses START, P1's cursor climbs
the stage select pressing A until a stage is picked, and the match runs at least --match-frames.

Every seat writes one row per session frame (MELEE_TEST_CONSOLE_PAIR_LOG): the engine's state digest
and hashes of all game memory (main memory, the image's data and bss, minus the snapshot exclusions
and the process-local words of PROCESS_LOCAL). A case PASSes when both seats established the
session; no desync, refusal or start failure is logged; every menu frame (character select, stage
select, loading) is identical in all four columns; every match frame has the same digest, data and
bss (lockstep matches, the default; with --rollback 1 a match row is a presented, possibly predicted
frame, so only the engine's digests decide there); the engine's own digests agree; the route reached the stage select and match frame
--match-frames on the same stage; the character select's hit boxes were the vanilla table at both
seats (MELEE_TEST_RUI_BOUNDS_LOG, never "redesigned"); no live fighter was drawn (no 0xF9 token, no
live3d entry with on=1); and the Redesigned overlay drew at a seat exactly when its settings say so.
Main memory during the match is reported, not gated: an unused word of some effect joints differs
between seats in every pair, the control included (docs/testing/console-pair.md). The negative case
PASSes when the rig catches the fault: menu frames that differ, or a desync. When rows differ, the
case runs again with block dumps at its first differing frames and the summary names the memory
(the library's symbol for data and bss). The summary goes to <out>/summary.json. Nothing leaves
127.0.0.1.
"""
import argparse
import bisect
import csv
import json
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DEFAULT_EXE = ROOT / "build-host-full/port/Release/melee_source.exe"
DEFAULT_OUT = ROOT / "captures/console-pair"
LAUNCHER_INI = Path(os.environ.get("LOCALAPPDATA", "")) / "MeleeUnlocked/launcher.ini"

# Vanilla character select (mncharsel.c): each hand starts on its door's HMN button at
# (15 * index - 31, -2.5) and hit-tests the hand itself; it moves 0.0002 * (s^2 - 200) a frame (stick at most 80).
HAND_START = {1: (-31.0, -2.5), 2: (-16.0, -2.5)}
ICON_CENTER = {"fox": (-20.9, 9.5), "falco": (-27.2, 9.5)}
PICK = {1: "fox", 2: "falco"}


def stick_steps(delta):
    """Per-frame stick values that move a select hand by `delta` world units along one axis."""
    step = lambda s: 0.0002 * (s * s - 200)  # noqa: E731
    out, left = [], abs(delta)
    while left >= step(80):
        out.append(80)
        left -= step(80)
    if left > 0.006:
        out.append(max(15, min(80, round((left / 0.0002 + 200) ** 0.5))))
    sign = 1 if delta >= 0 else -1
    return [sign * s for s in out]


class Script:
    """A host input script (port/runtime/host/window.cpp input_load_script). 'css' counts retraces from
    the first VS character select frame (and carries on through the stage select); 'match' counts from
    the match's first frame. Each seat's own pad is p=1, whatever its session port."""

    def __init__(self):
        self.rows = {"css": [], "match": []}

    def at(self, section, frame, tokens=""):
        self.rows[section].append((frame, tokens))
        return self

    def press(self, section, frame, tokens, hold=6):
        return self.at(section, frame, tokens).at(section, frame + hold, "")

    def move(self, section, frame, dx, dy):
        for axis, delta in (("sx", dx), ("sy", dy)):
            for s in stick_steps(delta):
                self.at(section, frame, "%s=%d" % (axis, s))
                frame += 1
        self.at(section, frame, "")
        return frame + 2

    def text(self):
        lines = ["# generated by tools/console_pair.py", "1", "@scene 2:0"]
        lines += [("%d %s" % r).rstrip() for r in sorted(self.rows["css"])]
        lines.append("@matchrt")
        lines += [("%d %s" % r).rstrip() for r in sorted(self.rows["match"])]
        return "\n".join(lines) + "\n"


def seat_script(port, args):
    s = Script()
    hx, hy = HAND_START[port]
    tx, ty = ICON_CENTER[PICK[port]]
    f = s.move("css", args.pick_at, tx - hx, ty - hy)
    s.press("css", f + 4, "A")
    if port == 1:
        s.press("css", args.start_at, "START")
        # The stage select (P1's cursor, which starts at (0, -13)): climb in small steps, pressing A after
        # each, until A lands on a stage. A pick ends the select; later rows only reach the loading screen.
        f = args.sss_at
        for _ in range(args.sss_steps):
            s.at("css", f, "sy=60").at("css", f + 2, "")
            s.press("css", f + 4, "A", hold=3)
            f += 10
    # The match: both fighters move so the state changes every frame.
    s.at("match", 0, "")
    if port == 1:
        for k in range(40):
            s.at("match", 30 + 40 * k, "sx=70").at("match", 50 + 40 * k, "sx=-70")
            s.press("match", 45 + 40 * k, "A", hold=3)
    else:
        for k in range(40):
            s.press("match", 40 + 30 * k, "cy=-127" if k % 2 else "B", hold=4)
    return s.text()


SETTINGS_OFF = {"redesigned_ui": 0, "redesigned_ui_hud": 0, "redesigned_ui_pause": 0, "redesigned_ui_menus": 0,
                "redesigned_ui_select": 0, "redesigned_ui_live3d": 0}
SETTINGS_SELECT_ON = {"redesigned_ui": 1, "redesigned_ui_hud": 0, "redesigned_ui_pause": 0, "redesigned_ui_menus": 1,
                      "redesigned_ui_select": 1, "redesigned_ui_live3d": 1}


def settings_text(rui):
    base = {"backend": "d3d12", "vsync": 0, "fps": 60, "window": "1280x720", "scale": 0, "fullscreen": 0,
            "showfps": 0, "pathtracing": 0, "dlss": 0, "framegen": 0, "widescreen": 0, "truewidescreen": 0,
            "overlaystyle": 0}
    base.update(rui)
    return "".join("%s %s\n" % kv for kv in base.items())


CASES = {
    "decision14": {"A": SETTINGS_SELECT_ON, "B": SETTINGS_OFF, "env_A": {}, "expect": "agree"},
    "control": {"A": SETTINGS_OFF, "B": SETTINGS_OFF, "env_A": {}, "expect": "agree"},
    "negative": {"A": SETTINGS_SELECT_ON, "B": SETTINGS_OFF, "env_A": {"MELEE_TEST_RUI_IGNORE_SESSION": "1"},
                 "expect": "diverge"},
}

LINE_PATTERNS = {
    "session": re.compile(r"console: session (\S+) port (\d) of (\d) delay (\d+)"),
    "barrier": re.compile(r"console: frame 0 barrier passed"),
    "hash": re.compile(r"console: hash (\d+) ([0-9a-f]{16})"),
    "desync": re.compile(r"console: desync at frame (\d+).*"),
    "ended": re.compile(r"console: session ended: (.*)"),
    "start_failure": re.compile(r"console: local play after start failure: (.*)"),
    "loopback": re.compile(r"console: loopback seat (\d) on 127\.0\.0\.1:(\d+), other seat on 127\.0\.0\.1:(\d+)"),
    "bounds": re.compile(r"rui: css bounds (\S+) hash=([0-9A-F]{8})"),
    "live3d_enter": re.compile(r"live3d: enter on=(\d)"),
    "token": re.compile(r"gx: live 3D token 0xF9 seen.*"),
    "refused": re.compile(r".*(refused|mixed seat settings|rollback setting differs).*", re.I),
    "crash": re.compile(r".*(game crash|^CRASH:|exception at).*"),
    "stage": re.compile(r"\[bgm\] stage (\d+)"),
}


def read_log(path):
    r = {"session": None, "barrier": False, "hashes": {}, "desync": [], "ended": [], "start_failure": [],
         "loopback": None, "bounds": [], "live3d_enter": [], "token": [], "refused": [], "crash": [], "stage": []}
    try:
        lines = path.read_text(errors="replace").splitlines()
    except OSError:
        return r
    for line in lines:
        for key, rx in LINE_PATTERNS.items():
            m = rx.search(line)
            if not m:
                continue
            if key == "session":
                r["session"] = {"id": m.group(1), "port": int(m.group(2)), "ports": int(m.group(3)),
                                "delay": int(m.group(4))}
            elif key == "barrier":
                r["barrier"] = True
            elif key == "hash":
                r["hashes"][int(m.group(1))] = m.group(2)
            elif key == "loopback":
                r["loopback"] = {"seat": int(m.group(1)), "local": int(m.group(2)), "peer": int(m.group(3))}
            elif key == "bounds":
                r["bounds"].append({"what": m.group(1), "hash": m.group(2)})
            elif key in ("live3d_enter", "stage"):
                r[key].append(int(m.group(1)))
            elif key in ("ended", "start_failure"):
                r[key].append(m.group(1).strip())
            else:
                r[key].append(line.strip())
    return r


def read_rows(path):
    try:
        with path.open(newline="") as f:
            return {int(row["frame"]): row for row in csv.DictReader(f)}
    except (OSError, KeyError, ValueError):
        return {}


def overlay_lines(path):
    """(frames the Redesigned overlay drew, live fighter copies it counted): MELEE_TEST_RUI_BUDGET lines."""
    try:
        text = path.read_text(errors="replace")
    except OSError:
        return 0, 0
    return len(re.findall(r"^rui-budget ", text, re.M)), sum(int(t) for t in re.findall(r"rui-budget .*? l3tok=(\d+)", text))


def run_case(name, case, args, iso, exe, out):
    d = out / name
    if d.exists():
        shutil.rmtree(d)
    seats = {"A": 1, "B": 2}
    udp = {"A": args.base_port, "B": args.base_port + 1}
    procs = {}
    started = time.time()
    for seat, port in seats.items():
        sd = d / seat
        for sub in ("user", "card", "replays", "data"):
            (sd / sub).mkdir(parents=True, exist_ok=True)
        (sd / "settings.ini").write_text(settings_text(case[seat]))
        (sd / "script.txt").write_text(seat_script(port, args))
        env = {k: v for k, v in os.environ.items() if not k.startswith("MELEE_TEST_") and not k.startswith("YOUGAME_")}
        env.update({
            "MELEE_NO_GC_ADAPTER": "1",
            "YOUGAME_DATA": str(sd / "data"),   # the session's card folder: console/<id>/card
            "MELEE_TEST_CONSOLE_LOOPBACK": "%d,%d,%d" % (port, udp[seat], udp["B" if seat == "A" else "A"]),
            "MELEE_TEST_CONSOLE_PAIR_LOG": str(sd / "pair.csv"),
            "MELEE_TEST_CONSOLE_PAIR_MEM": str(args.mem_every),
            "MELEE_TEST_RUI_BOUNDS_LOG": "1",
            "MELEE_TEST_LIVE3D_LOG": "1",
            "MELEE_TEST_RUI_BUDGET": "1",
            "MELEE_TEST_RUI_FIXED_DT": "1",
        })
        env["MELEE_CONSOLE_ROLLBACK"] = str(args.rollback)
        if args.skip:
            env["MELEE_TEST_CONSOLE_PAIR_SKIP"] = args.skip
        if args.dump:
            env["MELEE_TEST_CONSOLE_PAIR_DUMP"] = args.dump
            if args.raw:
                env["MELEE_TEST_CONSOLE_PAIR_RAW"] = args.raw
        if seat == "A":
            env.update(case["env_A"])
        cmd = [str(exe), "--iso", str(iso), "--hidden", "--volume", "0", "--no-music",
               "--load-settings", "--settings-path", str(sd / "settings.ini"), "--pc-settings",
               "--user-dir", str(sd / "user"), "--card-dir", str(sd / "card"), "--replay-dir", str(sd / "replays"),
               "--log-file", str(sd / "game.log"), "--script", str(sd / "script.txt"), "--frames", str(args.frames)]
        if args.fast:
            cmd.append("--fast")
        (sd / "command.txt").write_text(subprocess.list2cmdline(cmd) + "\n" +
                                        "\n".join("%s=%s" % (k, v) for k, v in sorted(env.items())
                                                  if k.startswith(("MELEE_", "YOUGAME_"))) + "\n")
        so = (sd / "stdout.txt").open("w")
        procs[seat] = (subprocess.Popen(cmd, cwd=ROOT, env=env, stdout=so, stderr=subprocess.STDOUT,
                                        creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0)), so)
        if seat == "A":
            time.sleep(args.stagger)
    codes = {}
    deadline = started + args.timeout
    for seat, (p, so) in procs.items():
        try:
            codes[seat] = p.wait(timeout=max(1, deadline - time.time()))
        except subprocess.TimeoutExpired:
            p.kill()   # only the processes this tool started
            p.wait()
            codes[seat] = "timeout"
        so.close()
    seconds = round(time.time() - started, 1)
    return analyse(name, case, d, codes, seconds, args)


MENU = "menus"     # every frame outside a match: the select screens, the stage select, loading
MATCH = "match"    # match frames (match_frame > 0)


def phase(row):
    return MATCH if int(row["match_frame"]) > 0 else MENU


def compare_rows(rows, common):
    """Per phase: frames compared, frames differing per column and the first difference of each."""
    out = {}
    for ph in (MENU, MATCH):
        frames = [f for f in common if phase(rows["A"][f]) == ph]
        diff = {k: 0 for k in ("digest", "mem1", "data", "bss")}
        first = {k: None for k in diff}
        hashed = 0
        for f in frames:
            a, b = rows["A"][f], rows["B"][f]
            hashed += a["mem1"] != "-" and b["mem1"] != "-"
            for key in diff:
                if a[key] != b[key]:
                    diff[key] += 1
                    if first[key] is None:
                        first[key] = {"frame": f, "scene": "%s:%s" % (a["scene_major"], a["scene"]),
                                      "match_frame": int(a["match_frame"]), "A": a[key], "B": b[key]}
        out[ph] = {"frames": len(frames), "memory_hashed": hashed, "differing": diff, "first": first}
    return out


def analyse(name, case, d, codes, seconds, args):
    logs = {s: read_log(d / s / "game.log") for s in ("A", "B")}
    rows = {s: read_rows(d / s / "pair.csv") for s in ("A", "B")}
    overlay = {s: overlay_lines(d / s / "stdout.txt") for s in ("A", "B")}
    tokens = {s: len(logs[s]["token"]) + overlay[s][1] for s in ("A", "B")}
    common = sorted(set(rows["A"]) & set(rows["B"]))
    phases = compare_rows(rows, common)
    scenes = []
    max_match = 0
    for f in common:
        r = rows["A"][f]
        sc = "%s:%s" % (r["scene_major"], r["scene"])
        if not scenes or scenes[-1]["scene"] != sc:
            scenes.append({"scene": sc, "first_frame": f})
        max_match = max(max_match, int(r["match_frame"]))
    stage = {s: logs[s]["stage"] for s in ("A", "B")}
    hashes = {s: logs[s]["hashes"] for s in ("A", "B")}
    hash_frames = sorted(set(hashes["A"]) & set(hashes["B"]))
    hash_mismatch = [f for f in hash_frames if hashes["A"][f] != hashes["B"][f]]
    # A session end is expected only at the end of the run, when the first seat to finish closes it.
    bad_end = {s: [e for e in logs[s]["ended"] if not e.startswith("loopback: the other seat closed") and
                   e != "window closed"] for s in ("A", "B")}
    bounds = {s: logs[s]["bounds"] for s in ("A", "B")}
    vanilla = {s: [b["hash"] for b in bounds[s] if b["what"] == "vanilla-saved"] for s in ("A", "B")}
    redesigned = {s: [b for b in bounds[s] if b["what"] == "redesigned"] for s in ("A", "B")}
    menu, match = phases[MENU], phases[MATCH]
    checks = {
        "session_established": all(logs[s]["barrier"] and logs[s]["session"] for s in ("A", "B")),
        "no_start_failure": not any(logs[s]["start_failure"] for s in ("A", "B")),
        "no_desync_logged": not any(logs[s]["desync"] for s in ("A", "B")),
        "no_refusal_logged": not any(logs[s]["refused"] for s in ("A", "B")),
        "no_crash": not any(logs[s]["crash"] for s in ("A", "B")) and all(codes[s] != "timeout" for s in ("A", "B")),
        "no_unexpected_session_end": not any(bad_end[s] for s in ("A", "B")),
        # Menus are lockstep in every session: each frame's digest and all of memory must match.
        "menu_frames_identical": menu["frames"] > 0 and not any(menu["differing"].values()),
        # Match frames: the digest, the image's data and bss. Main memory is reported, not gated (see doc).
        "match_digest_identical": match["frames"] > 0 and not match["differing"]["digest"],
        "match_data_bss_identical": match["frames"] > 0 and not match["differing"]["data"] and not match["differing"]["bss"],
        "engine_hashes_identical": bool(hash_frames) and not hash_mismatch,
        "reached_stage_select": any(sc["scene"] == "2:1" for sc in scenes),
        "reached_match_frames": max_match >= args.match_frames,
        "vanilla_hit_boxes_both": bool(vanilla["A"]) and vanilla["A"] == vanilla["B"] and len(set(vanilla["A"])) == 1,
        "no_redesigned_bounds": not redesigned["A"] and not redesigned["B"],
        "no_live3d_token": tokens["A"] == 0 and tokens["B"] == 0,
        "live3d_never_on": not any(logs[s]["live3d_enter"] and max(logs[s]["live3d_enter"]) for s in ("A", "B")),
        # Each seat ran with its own settings: the Redesigned overlay drew where it is on, and only there.
        "settings_took_effect": all((overlay[s][0] > 0) == bool(case[s]["redesigned_ui"]) for s in ("A", "B")),
        "same_stage_both": bool(stage["A"]) and stage["A"] == stage["B"],
    }
    if args.rollback:
        # With rollback a match frame's row is what the seat presented, possibly on a predicted input, so
        # two healthy seats can differ until the correction. The engine's digests are of corrected
        # frames: they decide; the presented rows are reported only.
        del checks["match_digest_identical"], checks["match_data_bss_identical"]
    any_difference = (any(menu["differing"].values()) or bool(hash_mismatch) or
                      (not args.rollback and match["differing"]["digest"]))
    if case["expect"] == "agree":
        passed = all(checks.values())
    else:
        # The rig must catch the fault: menu frames that differ, a match digest that differs, or a desync.
        checks = {"session_established": checks["session_established"],
                  "divergence_detected": bool(any_difference) or not checks["no_desync_logged"],
                  "menu_frames_differ": any(menu["differing"].values()),
                  "desync_logged": not checks["no_desync_logged"],
                  "redesigned_bounds_at_A": bool(redesigned["A"])}
        passed = checks["session_established"] and checks["divergence_detected"]
    return {
        "case": name, "expect": case["expect"], "pass": passed, "seconds": seconds, "exit_codes": codes,
        "checks": checks,
        "frames": {"A": len(rows["A"]), "B": len(rows["B"]), "common": len(common),
                   "last_common": common[-1] if common else -1, "max_match_frame": max_match},
        "menus": menu, "match": match,
        "engine_hashes": {"compared": len(hash_frames), "mismatched": hash_mismatch[:10]},
        "scenes": scenes, "stage_kind": stage,
        "hit_boxes": {s: bounds[s] for s in ("A", "B")},
        "live3d": {s: {"enter_on": logs[s]["live3d_enter"], "tokens": tokens[s]} for s in ("A", "B")},
        "redesigned_overlay_frames": {s: overlay[s][0] for s in ("A", "B")},
        "desync": {s: logs[s]["desync"] for s in ("A", "B")},
        "refused": {s: logs[s]["refused"][:5] for s in ("A", "B")},
        "session_end": {s: logs[s]["ended"] for s in ("A", "B")},
        "session": {s: logs[s]["session"] for s in ("A", "B")},
        "loopback": {s: logs[s]["loopback"] for s in ("A", "B")},
        "rollback": args.rollback,
        "settings": {s: case[s] for s in ("A", "B")}, "env_A": case["env_A"],
        "dir": str(d),
    }


# ------------------------------------------------------------------------------------------------
# The library's symbols: process-local state to leave out of the memory hash, and names for addresses
# ------------------------------------------------------------------------------------------------
# Words that hold this process's own pointers (the C runtime's atexit table, module handle, thread
# key list and section table, and the Doubles boot's saved stack context), not game state. The
# snapshot exclusions leave most host state out already; these are the ones they do not.
PROCESS_LOCAL = ("__proc_attached", "atexit_table", "hmod_libgcc", "obj", "the_secs", "maxSections", "was_init.0",
                 "__mingwthr_cs", "__mingwthr_cs_init", "key_dtor_list", "doubles_boot_context")


def find_nm():
    for name in ("nm", "x86_64-w64-mingw32-nm"):
        path = shutil.which(name)
        if path:
            return path
    for path in Path(os.environ.get("LOCALAPPDATA", "")).glob(
            "Microsoft/WinGet/Packages/BrechtSanders.WinLibs*/mingw64/bin/nm.exe"):
        return str(path)
    return None


def library_symbols(dll):
    """[(address, name)] sorted, from nm; [] without nm."""
    nm = find_nm()
    if not nm or not dll.is_file():
        return []
    try:
        text = subprocess.run([nm, "-n", str(dll)], capture_output=True, text=True, timeout=120).stdout
    except (OSError, subprocess.SubprocessError):
        return []
    out = []
    for line in text.splitlines():
        parts = line.split()
        if len(parts) == 3 and not parts[2].startswith("."):
            try:
                out.append((int(parts[0], 16), parts[2]))
            except ValueError:
                pass
    return sorted(set(out))


def skip_ranges(symbols):
    """'lo-hi,...' for PROCESS_LOCAL: each symbol up to the next symbol at a higher address."""
    ranges = []
    for i, (addr, name) in enumerate(symbols):
        if name not in PROCESS_LOCAL:
            continue
        nxt = next((a for a, _ in symbols[i + 1:] if a > addr), addr + 8)
        ranges.append((addr, min(nxt, addr + 4096)))
    return ",".join("%x-%x" % r for r in ranges)


def symbol_at(symbols, address):
    i = bisect.bisect_right([a for a, _ in symbols], address) - 1
    return "%s+0x%x" % (symbols[i][1], address - symbols[i][0]) if i >= 0 else None


def localize(name, case, args, iso, exe, out, result, symbols):
    """Runs the case again with block dumps at its first differing frames; returns where they differ."""
    frames = sorted({v["frame"] for ph in (MENU, MATCH) for v in result[ph]["first"].values() if v})
    if not frames:
        return None
    local = argparse.Namespace(**vars(args))
    local.dump = ",".join(str(f) for f in frames[:4])
    local.raw = ""
    run_case(name + "-localize", case, local, iso, exe, out)
    found = {}
    d = out / (name + "-localize")
    for f in frames[:4]:
        tables = []
        for seat in ("A", "B"):
            table = {}
            try:
                for line in (d / seat / ("pair.csv.%d.blocks" % f)).read_text().splitlines():
                    region, addr, size, h = line.split()
                    table[(region, int(addr, 16))] = h
            except OSError:
                table = None
            tables.append(table)
        if None in tables:
            continue
        diff = sorted(k for k in tables[0] if k in tables[1] and tables[0][k] != tables[1][k])
        found[str(f)] = [{"region": r, "address": "%x" % a, "symbol": symbol_at(symbols, a) if r != "mem1" else None}
                         for r, a in diff[:24]]
    return found


def launcher_iso():
    try:
        for line in LAUNCHER_INI.read_text(errors="replace").splitlines():
            if line.startswith("iso="):
                return line[4:]
    except OSError:
        pass
    return None


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--exe", default=str(DEFAULT_EXE))
    ap.add_argument("--iso", help="the NTSC 1.02 disc (default: tools/melee_iso.py's)")
    ap.add_argument("--case", choices=sorted(CASES) + ["all"], default="all")
    ap.add_argument("--out", default=str(DEFAULT_OUT))
    ap.add_argument("--frames", type=int, default=1500, help="retraces each copy runs before it exits")
    ap.add_argument("--match-frames", type=int, default=600, help="match frames the route must reach")
    ap.add_argument("--mem-every", type=int, default=1, help="hash all game memory every n-th frame (0: never)")
    ap.add_argument("--base-port", type=int, default=47310, help="UDP: seat A binds here, seat B on the next")
    ap.add_argument("--pick-at", type=int, default=60, help="css frame the hands start moving")
    ap.add_argument("--start-at", type=int, default=240, help="css frame P1 presses START")
    ap.add_argument("--sss-at", type=int, default=420, help="css frame the stage select climb starts")
    ap.add_argument("--sss-steps", type=int, default=16)
    ap.add_argument("--stagger", type=float, default=1.0, help="seconds between the two launches")
    ap.add_argument("--timeout", type=float, default=600)
    ap.add_argument("--rollback", type=int, choices=(0, 1), default=0,
                    help="MELEE_CONSOLE_ROLLBACK at both seats (default 0: lockstep matches, every frame confirmed)")
    ap.add_argument("--raw", default="", help="with --dump: <hex address>:<bytes> written raw (MELEE_TEST_CONSOLE_PAIR_RAW)")
    ap.add_argument("--dump", default="", help="frames whose memory blocks both seats write (MELEE_TEST_CONSOLE_PAIR_DUMP)")
    ap.add_argument("--fast", action="store_true", help="pass --fast (uncapped frame rate) to both copies")
    ap.add_argument("--no-localize", action="store_true",
                    help="do not run a case again to find where its first differing frames differ")
    args = ap.parse_args()

    sys.path.insert(0, str(ROOT / "tools"))
    from melee_iso import require_iso   # noqa: E402
    iso = Path(require_iso(args.iso))
    exe = Path(args.exe)
    if not exe.is_file():
        sys.exit("missing %s" % exe)
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    iso_before = launcher_iso()
    symbols = library_symbols(exe.parent / "melee_game.dll")
    args.skip = skip_ranges(symbols)
    if not args.skip:
        print("no nm or no library symbols: the C runtime's own words stay in the bss hash")
    names = sorted(CASES) if args.case == "all" else [args.case]
    order = [n for n in ("decision14", "control", "negative") if n in names]
    results = []
    started = time.time()
    for name in order:
        print("== %s" % name, flush=True)
        r = run_case(name, CASES[name], args, iso, exe, out)
        differs = any(v for ph in (MENU, MATCH) for v in r[ph]["differing"].values())
        if differs and not args.no_localize and not args.dump:
            r["where"] = localize(name, CASES[name], args, iso, exe, out, r, symbols)
        results.append(r)
        print("   %s in %.0f s: %s" % ("PASS" if r["pass"] else "FAIL", r["seconds"],
                                       ", ".join("%s=%s" % kv for kv in r["checks"].items())), flush=True)
    summary = {"pass": all(r["pass"] for r in results), "seconds": round(time.time() - started, 1),
               "exe": str(exe), "iso": str(iso), "skipped_process_local": args.skip,
               "launcher_iso_unchanged": launcher_iso() == iso_before, "cases": results}
    (out / "summary.json").write_text(json.dumps(summary, indent=2))
    print("summary: %s (%s)" % (out / "summary.json", "PASS" if summary["pass"] else "FAIL"))
    return 0 if summary["pass"] else 1


if __name__ == "__main__":
    sys.exit(main())
