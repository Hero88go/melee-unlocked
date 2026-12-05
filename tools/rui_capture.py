#!/usr/bin/env python3
"""Hands-off screenshot harness for the optional Redesigned UI.

Launches the built Source Port hidden (no window, no real mouse or keyboard), drives every reachable
UI surface with scripted pad input and the game's own test hooks, and writes one PNG per surface
plus a labelled contact sheet, filmstrips for motion bursts and an index (JSON and Markdown).

    python tools/rui_capture.py                       # Redesigned UI on and vanilla, every surface
    python tools/rui_capture.py --rui on --surfaces css_p1_hover,pause
    python tools/rui_capture.py --list                # what can be captured
    python tools/rui_capture.py --compare captures/rui/A captures/rui/B   # before/after sheet

Everything runs from a private copy of the executable folder, a temporary settings file and a
scratch user/card/replay folder, so the player's port-settings.ini, saves and replays are never
touched and a rebuild can run while the harness works. See docs/rui-capture.md.
"""
import argparse
import concurrent.futures
import datetime
import json
import math
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

try:
    from PIL import Image, ImageChops, ImageDraw, ImageFont
except ImportError:   # pragma: no cover
    raise SystemExit("rui_capture needs Pillow: python -m pip install pillow")

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from melee_iso import find_iso  # noqa: E402

EXE_CANDIDATES = [
    ROOT / "build-host-full/port/Release/melee_source.exe",
    ROOT / "build-review/port/Release/melee_source.exe",
    ROOT / "build-sourceport/port/Release/melee_source.exe",
]
MODES = {"on": "rui", "off": "vanilla"}

# ------------------------------------------------------------------------------------------------
# Redesigned CSS geometry (port/runtime/abi/mu_redesigned_ui.h). The game hit-tests the puck/tip,
# which sits at hand + (2.7, -2.0); the hand is what a script moves or MELEE_TEST_CSS_HAND pins.
# ------------------------------------------------------------------------------------------------
TIP = (2.7, -2.0)
WX0, WX1, WY0, WY1 = -32.3, 28.7, -24.0, 23.0
GRID_L, GRID_R, GRID_T, GRID_B = -22.235, 18.635, -9.242, -17.091
RAIL_L, RAIL_W = 0.1235, 0.7530
NAMEPLATE_NY = 0.5 * (0.608 + 0.652)
RUI_SLOTS = [0, 1, 2, 3, 4, 5, 6, 7, 19, 18, 20, 21, 22, 9, 10, 11, 12, 13, 14, 16, 15, 17, 8, 23, 24, 25]
ICON = {"fox": 10, "falco": 9}           # Melee CSSIcon indices
EXT = {"fox": 2, "falco": 20}            # external character ids (MELEE_TEST_CSS_CHAR)


def own_css_geometry(mode):
    """The redesigned select once hit-tested its own layout (the helpers above). Since 2c0cec7b the
    game hit-tests its vanilla icons and door zones in both modes, and the redesigned select draws
    the hand so the arrow tip sits over what the game hits. So scripts steer with vanilla numbers."""
    return False


def nx_to_wx(nx): return WX0 + nx * (WX1 - WX0)
def ny_to_wy(ny): return WY1 - ny * (WY1 - WY0)
def tip_to_hand(x, y): return (x - TIP[0], y - TIP[1])


def rui_icon_center(icon):
    slot = RUI_SLOTS.index(icon)
    row, col = divmod(slot, 13)
    cw, rh = (GRID_R - GRID_L) / 13, (GRID_T - GRID_B) / 2
    return (GRID_L + (col + 0.5) * cw, GRID_T - (row + 0.5) * rh)


def rui_door_zone(door, zone, doors=4):
    """Hand position over a door nameplate zone: 'toggle' (HMN/CPU/off), 'tag' (name tag or CPU level)."""
    gap = 0.016
    w = (RAIL_W - 3 * gap) / 4 if doors >= 4 else 0.3415
    x0 = RAIL_L + door * (w + gap)
    nx = x0 + w * {"toggle": 0.14, "tag": 0.54, "team": 0.90}[zone]
    return tip_to_hand(nx_to_wx(nx), ny_to_wy(NAMEPLATE_NY))


def rui_header(which):
    nx = {"teams": 0.5 * (0.215 + 0.440), "rules": 0.5 * (0.540 + 0.815), "back": 0.865}[which]
    return tip_to_hand(nx_to_wx(nx), ny_to_wy(0.5 * (0.040 + 0.115)))


# Vanilla select (mncharsel.c): icons hit-test the hand directly; Melee Unlocked's General Codes
# start each hand on its door's HMN button at (15 * port - 31, -2.5).
VANILLA_ICON_CENTER = {"falco": (-27.2, 9.5), "fox": (-20.9, 9.5)}
VANILLA_TOGGLE = lambda port: (15.0 * port - 31.0, -2.2)  # noqa: E731
VANILLA_HEADER = {"teams": (-30.0, 23.5), "rules": (0.0, 23.5)}


def stick_steps(delta):
    """Per-frame stick values that move a CSS hand by `delta` world units along one axis.
    mncharsel.c moves the hand 0.0002 * (s^2 - 200) per frame; HSD clamps the stick to 80."""
    step = lambda s: 0.0002 * (s * s - 200)  # noqa: E731
    out, left = [], abs(delta)
    while left >= step(80):
        out.append(80)
        left -= step(80)
    if left > 0.006:
        out.append(max(15, min(80, round(math.sqrt(left / 0.0002 + 200)))))
    sign = 1 if delta >= 0 else -1
    return [sign * s for s in out]


class Script:
    """Builds a host input script (port/runtime/host/window.cpp input_load_script).

    Sections: 'abs' (retraces from boot, until the CSS appears), 'css' (retraces since the VS character
    select first appeared, carried through stage select and match), 'match' (retraces since the match
    started, still counting while paused)."""

    def __init__(self):
        self.entries = {"abs": [], "css": [], "match": []}

    def at(self, section, frame, tokens="", port=1):
        self.entries[section].append((frame, port, tokens))
        return self

    def press(self, section, frame, tokens, port=1, hold=6):
        self.at(section, frame, tokens, port)
        return self.at(section, frame + hold, "", port)

    def move(self, section, frame, dx, dy, port=1):
        """Moves a CSS hand by (dx, dy) world units starting at `frame`; returns the first free frame."""
        for axis, delta in (("sx", dx), ("sy", dy)):
            for s in stick_steps(delta):
                self.at(section, frame, "%s=%d" % (axis, s), port)
                frame += 1
        self.at(section, frame, "", port)
        return frame + 2

    def text(self):
        lines = ["# generated by tools/rui_capture.py", "1"]   # never empty: an empty script fails to load
        heads = {"abs": None, "css": "@scene 2:0", "match": "@matchrt"}
        for section in ("abs", "css", "match"):
            rows = self.entries[section]
            if not rows:
                continue
            if heads[section]:
                if section == "match" and not self.entries["css"]:
                    lines.append("@scene 2:0")
                lines.append(heads[section])
            for frame, port, tokens in sorted(rows, key=lambda r: (r[0], r[1])):
                lines.append(("%d %s %s" % (frame, tokens, "p=%d" % port if port != 1 else "")).rstrip())
        return "\n".join(lines) + "\n"


# ------------------------------------------------------------------------------------------------
# Routes: one input script + test environment each. Shots that share a route share one probe run.
# Frame numbers for the menus come from the Slippi-default boot (online menu at boot, B twice to
# the main menu); later screens are timed from the scene they belong to, so they stay correct when
# the menus before them take a different number of frames.
# ------------------------------------------------------------------------------------------------
DOWN = "sy=-127"


def boot_to_main(s):
    s.press("abs", 300, "B").press("abs", 380, "B")       # online menu -> 1-P menu -> main menu
    return s


def main_menu_pick(s, downs, a_at):
    boot_to_main(s)
    for i in range(downs):
        s.press("abs", 460 + 20 * i, DOWN)
    return s.press("abs", a_at, "A")


def to_vs_css(s):
    return main_menu_pick(s, 1, 500).press("abs", 580, "A")   # VS Mode -> Melee -> character select


def css_pick_both(s, mode, start=100):
    """P1 (pinned on Fox) and P2 (placed on Falco by MELEE_TEST_CSS_CHAR) both lock in."""
    if own_css_geometry(mode):   # the CSS_CHAR hand sits on the icon centre; the puck is the tip
        f1 = s.move("css", start, -TIP[0], -TIP[1])
        s.press("css", f1 + 2, "A")
        nxt = s.move("css", start, -TIP[0], -TIP[1], port=2)
        s.press("css", nxt + 2, "A", port=2)
    else:
        s.press("css", start, "A")
        s.press("css", start, "A", port=2)
    return s


def p1_pin(mode, what):
    """MELEE_TEST_CSS_HAND / MELEE_TEST_CSS_CHAR settings for P1 by mode."""
    if what in ICON:
        if own_css_geometry(mode):
            x, y = tip_to_hand(*rui_icon_center(ICON[what]))
            return {"MELEE_TEST_CSS_HAND": "%.3f,%.3f" % (x, y)}
        return {"MELEE_TEST_CSS_CHAR": str(EXT[what])}
    if what == "p1_tag":
        x, y = rui_door_zone(0, "tag") if own_css_geometry(mode) else (-25.0, -19.5)
    else:
        x, y = rui_header(what) if own_css_geometry(mode) else VANILLA_HEADER[what]
    return {"MELEE_TEST_CSS_HAND": "%.3f,%.3f,30" % (x, y)}


def route_boot(mode, variant):
    s = Script()
    env, args = {}, []
    if variant == "online_z":
        s.press("abs", 200, "Z")
    elif variant == "menu_1p":
        s.press("abs", 300, "B")
    elif variant == "main":
        boot_to_main(s)
    elif variant == "vs":
        main_menu_pick(s, 1, 500)
    elif variant == "trophies":
        main_menu_pick(s, 2, 520)
    elif variant == "options":
        main_menu_pick(s, 3, 540)
    elif variant == "data":
        main_menu_pick(s, 4, 560)
    elif variant == "title":
        boot_to_main(s).press("abs", 460, "B")
    elif variant == "title_start":   # START on the title at frame 700: the plate flies into the main menu
        boot_to_main(s).press("abs", 460, "B").press("abs", 700, "START")
    elif variant.startswith(("title_screen_", "title_go_")):
        # One start screen (MELEE_TEST_RUI_TITLE): back to the title at 760, so the screen's art (HD
        # stills, busts, the 1920 x 1080 stage renders) is in by its visit; title_go_ also presses START
        # at 1000 (four seconds of the screen: its entrance, the beats and a fighter or stage change).
        code = variant.split("_", 2)[2]
        env["MELEE_TEST_RUI_TITLE"] = code
        boot_to_main(s).press("abs", 760, "B")
        if variant.startswith("title_go_"):
            s.press("abs", 1000, "START")
        return s, env, args, 1100
    elif variant in ("f1", "f1_video"):
        args = ["--pc-settings-open"]
        if variant == "f1_video":
            env["MELEE_SETTINGS_TAB"] = "Video"
    return s, env, args, 700


def route_css(mode, variant):
    s = to_vs_css(Script())
    env, args = {}, []
    if variant in ("hover", "lock"):
        env.update(p1_pin(mode, "fox"))
        if variant == "lock":
            s.press("css", 120, "A")
    elif variant in ("hover_z", "hover_x", "lock_x"):
        # P1 on Fox presses Z (the footer's NAME) or X (COSTUME) at 120; lock_x locks in first.
        env.update(p1_pin(mode, "fox"))
        if variant == "lock_x":
            s.press("css", 100, "A")
        s.press("css", 120, "Z" if variant == "hover_z" else "X")
    elif variant == "teams":
        env.update(p1_pin(mode, "teams"))
        s.press("css", 100, "A")
    elif variant == "nametag":
        # P1 picks Fox first (a door only shows a name tag once it is in use), then the hand is
        # pinned over P1's name tag box from frame 90 of the visit and A opens the list.
        env["MELEE_TEST_CSS_CHAR"] = str(EXT["fox"])
        if own_css_geometry(mode):
            f = s.move("css", 40, -TIP[0], -TIP[1])
            s.press("css", f + 2, "A")
        else:
            s.press("css", 40, "A")
        x, y = rui_door_zone(0, "tag") if own_css_geometry(mode) else (-25.0, -19.5)
        env["MELEE_TEST_CSS_HAND"] = "%.3f,%.3f,90" % (x, y)
        env["MELEE_TEST_NAMETAGS"] = "3"
        s.press("css", 110, "A")
    elif variant == "rules":
        env.update(p1_pin(mode, "rules"))
        s.press("css", 100, "A")
    elif variant == "cpu":
        # P1 locks Fox; P2 starts on Falco, switches its door to CPU, drops the CPU puck on Falco,
        # then grabs its CPU level slider.
        env.update(p1_pin(mode, "fox"))
        env["MELEE_TEST_CSS_CHAR"] = ("-," if own_css_geometry(mode) else "%d," % EXT["fox"]) + str(EXT["falco"])
        s.press("css", 90, "A")
        if own_css_geometry(mode):
            start = rui_icon_center(ICON["falco"])
            toggle, slider = rui_door_zone(1, "toggle"), rui_door_zone(1, "tag")
            pick = tip_to_hand(*start)
        else:
            start = VANILLA_ICON_CENTER["falco"]
            toggle, pick = VANILLA_TOGGLE(1), VANILLA_ICON_CENTER["falco"]
            slider = (toggle[0] + 4.0, -14.0)
        f = s.move("css", 100, toggle[0] - start[0], toggle[1] - start[1], port=2)
        s.press("css", f, "A", port=2)
        f = s.move("css", f + 10, pick[0] - toggle[0], pick[1] - toggle[1], port=2)
        s.press("css", f, "A", port=2)
        f = s.move("css", f + 10, slider[0] - pick[0], slider[1] - pick[1], port=2)
        env["RUI_CAPTURE_CPU_PLACED_AT"] = str(f - 4)     # bookkeeping only (read back below)
        s.press("css", f + 20, "A", port=2)
        env["RUI_CAPTURE_SLIDER_AT"] = str(f + 20)
    elif variant == "cpu_by_p1":
        # One controller (the owner's flow): P1 locks Fox, then its hand is held on P2's HMN/CPU
        # toggle. A opens the player-type list (include/mu_vs_cpu_picker.inc) on "Closed" (P2 is
        # N/A); two D-pad downs wrap to "CPU"; A picks it. Each step must show on its own frame.
        env["MELEE_TEST_CSS_CHAR"] = str(EXT["fox"])
        s.press("css", 90, "A")
        toggle = VANILLA_TOGGLE(1)
        env["MELEE_TEST_CSS_HAND"] = "%.3f,%.3f,130" % toggle
        env["RUI_CAPTURE_TOGGLE_HOVER_AT"] = "150"
        s.press("css", 160, "A")
        env["RUI_CAPTURE_TOGGLE_ONE_AT"] = "172"
        s.press("css", 180, "DD")
        s.press("css", 192, "DD")
        env["RUI_CAPTURE_TOGGLE_ROW_AT"] = "204"
        s.press("css", 210, "A")
        env["RUI_CAPTURE_TOGGLE_TWO_AT"] = "224"
    return s, env, args, 1100


def route_sss(mode, variant):
    s = to_vs_css(Script())
    env = {"MELEE_TEST_CSS_CHAR": "%d,%d" % (EXT["fox"], EXT["falco"])}
    css_pick_both(s, mode)
    s.press("css", 170, "START")
    # The stage select starts about 1 s after START; inputs below count from the select's own start
    # via the css section (the probe reports exactly where 02:01 begins).
    if variant == "strike":
        s.press("css", 330, "X")
    elif variant == "confirm":
        s.press("css", 330, "A")
    return s, env, [], 1100


# --match forces the players where the VS rules are finalised (gmvsmelee.c); the select screen still
# runs. P1 and P2 stay humans driven by the script; P3 and P4 join as level 9 CPUs.
# The legibility matrix of DIRECTION.md 6.10: the brightest, the busiest and the darkest stages
# (external stage ids, as MELEE_TEST_VS_STAGE takes them).
STAGE_VARIANTS = {"fod": 2, "ys": 8, "ps": 3, "fd": 32, "brinstar": 6, "dl": 28}
MATCH_FOUR = "31:%d:%d:9/c9:15/c9" % (EXT["fox"], EXT["falco"])
MATCH_CPU4 = "31:%d/c9:%d/c9:9/c9:15/c9" % (EXT["fox"], EXT["falco"])


def css_teams_then_pick(s, mode, start=100):
    """Both hands start on their fighters (MELEE_TEST_CSS_CHAR); both lock in, then P1 walks up to the
    SINGLES / TEAMS tab and turns Teams on. Returns the first free frame."""
    tip = (-TIP[0], -TIP[1]) if own_css_geometry(mode) else (0.0, 0.0)
    f1 = s.move("css", start, tip[0], tip[1])
    s.press("css", f1 + 2, "A")
    f2 = s.move("css", start, tip[0], tip[1], port=2)
    s.press("css", f2 + 2, "A", port=2)
    fox = rui_icon_center(ICON["fox"]) if own_css_geometry(mode) else VANILLA_ICON_CENTER["fox"]
    here = tip_to_hand(*fox) if own_css_geometry(mode) else fox
    tab = rui_header("teams") if own_css_geometry(mode) else VANILLA_HEADER["teams"]
    f = s.move("css", f1 + 14, tab[0] - here[0], tab[1] - here[1])
    s.press("css", f + 2, "A")
    # Teams puts both on red; P2 cycles its door's team to blue so START is accepted.
    if own_css_geometry(mode):
        falco = rui_icon_center(ICON["falco"])
        here2 = tip_to_hand(*falco)
        zone = rui_door_zone(1, "team")
        f2 = s.move("css", f + 12, zone[0] - here2[0], zone[1] - here2[1], port=2)
        s.press("css", f2 + 2, "A", port=2)
        f = max(f, f2)
    return f + 20


# Display-only snapshot overrides (MELEE_TEST_RUI_SNAP, port/runtime/gx/redesigned_ui.cpp) for states a
# scripted match cannot reach on demand. The game runs as usual; only the overlay's copy changes.
OVERRIDES = {
    "three_digit": "dmg=104,187",
    "five_stocks": "stocks=5,5",
    "many_stocks": "stocks=7,12",
    "nana": "nana=37",
    "hide_pct": "hide_pct=1",
    "stamina": "stamina=150;dmg=38,119",
    "hours": "timer=3725;hours=1",
    "count_up": "timer=95;up=1",
    "nicknames": "names=MARIGOLD,ROOK;nick=1",
    "set_score": "set=1,1,3",
    "banner_game": "banner=game;winner=1;stocks=0,2",
    "banner_complete": "banner=complete",
    "banner_failure": "banner=failure",
    "banner_sudden": "banner=sudden",
    "pause_none": "pauser=-1",
    "pause_cpu": "pauser=2",
    "pause_zretry": "zretry=1;pflags=1",
    "pause_camlock": "pflags=3",
    "pause_104": "dmg=104,187",
    "fade": "fade=1",
    "banner_game_p1": "banner=game;winner=0;stocks=2,0",
    "banner_game_cpu": "banner=game;winner=2;stocks=0,0,2,0",
    "banner_game_team": "banner=game;wteam=1",
    "banner_time": "banner=time",
    "banner_go": "banner=go",
    # HUD size: Standard / Compact pairs (the compact-HUD spec's mockup values, invented names).
    "size_2p": "names=ACE,RIVAL;dmg=64,103;stocks=4,3;hits=1:15@290",
    "size_4p": "dmg=13,143,7,79;stocks=4,2,4,1;hits=0:13@290",
    "size_teams": "names=ACE,RIVAL,PUFF,SAGE;dmg=52,0,187,87;stocks=3,4,1,2;hits=3:9@290",
    # In-match notifications pushed on the overlay's 200th match frame (tone|title|body|prompt@frame).
    "size_toasts": "toast=p2|SAGE IS ONLINE||1@200/warn|CONNECTION UNSTABLE|142 ms|0@200",
    # The band banners forced in mid-match (review round 4, F16): their entrance timed on every aspect.
    "banner_complete_at": "banner=complete;banner_at=300",
    "banner_failure_at": "banner=failure;banner_at=300",
    "banner_sudden_at": "banner=sudden;banner_at=300",
}
MATRIX_DAMAGE = (0, 60, 120, 180)


def route_match(mode, variant):
    """`variant` is a base and optional '+' modifiers: 'pause' (START at 420; 'p2pause' by P2), 'cols'
    (the Classic columns layout),
    'close' (START again at 560), 'zheld' (P1 holds Z in the pause), 'reduced' / 'off' (Motion),
    'ov:<key>' (an OVERRIDES entry). Bases: hud, results, columns, four, teams, cpu4[_<stage>],
    low_time, <stage>, idle (nobody moves: the 8:00 timer ends in a tie, then Sudden Death), walkoff /
    walkoff_l (P2 runs off the right edge / P1 off the left edge and falls),
    fakehits (idle, with +3, +24 and a +5 +7 pair drawn on Falco's plate), offhuman (P2 runs off the
    right edge and falls), mx4_<stage>_<pct> / mx2_<stage>_<pct> (four idle humans / the 1v1 console
    with every plate at <pct>)."""
    parts = variant.split("+")
    base, mods = parts[0], set(parts[1:])
    if base == "pause":
        base, mods = "hud", mods | {"pause"}
    if base == "reduced":
        base, mods = "hud", mods | {"reduced"}
    s = to_vs_css(Script())
    # Both hands start on their fighters (MELEE_TEST_CSS_CHAR): the Redesigned roster's grid moved
    # (three rows), so a pinned P1 hand from the old two-row geometry no longer lands on Fox.
    env = {"MELEE_TEST_CSS_CHAR": "%d,%d" % (EXT["fox"], EXT["falco"])}
    env["MELEE_TEST_VS_STAGE"] = "31"            # Battlefield, no stage select
    args, snap = [], []
    start_at = 170
    mx = re.fullmatch(r"mx([24])_([a-z]+)_(\d+)", base)
    stage = STAGE_VARIANTS.get(mx.group(2) if mx else base.replace("cpu4_", ""))
    for m in mods:
        if m.startswith("stg_"):   # any base on another stage: '+stg_ys'
            stage = STAGE_VARIANTS[m[4:]]
    if stage is None and os.environ.get("RUI_CAPTURE_STAGE"):   # --stage: every match route
        stage = STAGE_VARIANTS[os.environ["RUI_CAPTURE_STAGE"]]
    if stage is not None:
        env["MELEE_TEST_VS_STAGE"] = str(stage)
    if base == "teams":
        env.pop("MELEE_TEST_CSS_HAND", None)
        env["MELEE_TEST_CSS_CHAR"] = "%d,%d" % (EXT["fox"], EXT["falco"])
        start_at = max(170, css_teams_then_pick(s, mode))
    else:
        css_pick_both(s, mode)
    if base in ("four", "teams"):
        args = ["--match", MATCH_FOUR.replace("31:", "%s:" % env["MELEE_TEST_VS_STAGE"], 1)]
    elif base.startswith("cpu4"):
        args = ["--match", MATCH_CPU4.replace("31:", "%s:" % env["MELEE_TEST_VS_STAGE"], 1)]
    elif base == "walkoff4" or (mx and mx.group(1) == "4"):
        # P3 and P4 join as humans too (no CPU grey anywhere), all four standing still.
        args = ["--match", "%s:%d:%d:9:15" % (env["MELEE_TEST_VS_STAGE"], EXT["fox"], EXT["falco"])]
    if mx:
        snap.append("dmg=" + ",".join([mx.group(3)] * 4))
    if base == "columns" or "cols" in mods:
        env["RUI_SETTING_redesigned_ui_hud_layout"] = "1"
    if "centre" in mods:
        env["RUI_SETTING_redesigned_ui_hud_layout"] = "0"
    if "compact" in mods:   # HUD size: Compact (every HUD shot gets a Compact twin)
        env["RUI_SETTING_redesigned_ui_hud_size"] = "1"
    if "reduced" in mods:
        env["RUI_SETTING_redesigned_ui_motion"] = "1"
    if "off" in mods:
        env["RUI_SETTING_redesigned_ui_motion"] = "2"
    s.press("css", start_at, "START")
    idle = base in ("idle", "fakehits", "offhuman", "walkoff", "walkoff_l", "walkoff4", "offtop") or mx is not None
    if not idle:
        # Both drop through their side platforms; Falco walks left into Fox, who keeps down-smashing
        # (it hits on both sides). The match section counts from GO.
        s.press("match", 20, "sy=-80", hold=4).press("match", 20, "sy=-80", port=2, hold=4)
        s.at("match", 60, "sx=-50", port=2).at("match", 260, "", port=2)
        for k in range(12):
            s.press("match", 60 + 25 * k, "cy=-127", hold=4)
    if base == "offhuman":
        # Falco dashes right, jumps twice off the edge and drifts out past the side of the frame.
        s.at("match", 30, "sx=127", port=2)
        s.at("match", 60, "sx=127 Y", port=2).at("match", 64, "sx=127", port=2)
        s.at("match", 80, "sx=127 Y", port=2).at("match", 84, "sx=127", port=2)
        s.at("match", 200, "", port=2)
    if base == "walkoff":
        # Falco runs right and off the edge without jumping, then falls past the bottom right of the
        # frame (HUD fade behind P2's plate; the lens on the bottom edge over P2's plate).
        s.at("match", 30, "sx=127", port=2).at("match", 150, "", port=2)
    if base == "walkoff4":
        # Four idle humans; P4 runs off the right edge and falls behind its own column plate.
        s.at("match", 30, "sx=127", port=4).at("match", 150, "", port=4)
    if base == "offtop":
        # Fox and Falco dash toward the middle, then Fox jumps twice and Fire Foxes straight up out
        # of the top of the frame over its centre: the lens on the top edge, against the timer
        # (review round 3, H26).
        s.at("match", 10, "sx=127").at("match", 26, "")
        s.at("match", 10, "sx=-127", port=2).at("match", 22, "", port=2)
        s.press("match", 44, "Y", hold=4).press("match", 58, "Y", hold=4)
        s.at("match", 68, "sy=127 B").at("match", 72, "sy=127").at("match", 160, "")
    if base == "walkoff_l":
        # Fox runs left off the edge and falls past the bottom left (P1's plate in columns).
        s.at("match", 30, "sx=-127").at("match", 150, "")
    if base == "fakehits":
        snap.append("hits=1:3@360,1:24@480,1:5@600,1:7@630")
    if "pause" in mods or base == "results":
        s.press("match", 420, "START", port=2 if "p2pause" in mods else 1)
    if "zheld" in mods:
        s.at("match", 480, "Z")
    if "close" in mods:
        s.press("match", 560, "START")
    if base == "results":
        s.at("match", 470, "L R A START").at("match", 520)
    for m in mods:
        if m.startswith("ov:"):
            snap.append(OVERRIDES[m[3:]])
    if snap:
        env["MELEE_TEST_RUI_SNAP"] = ";".join(snap)
    frames = 31500 if base in ("low_time", "cpu4", "idle") else 9000 if base.startswith("cpu4_") else 1800
    return s, env, args, frames


def route_training(mode, variant):
    """Training mode, reached with MELEE_TEST_GOTO_MAJOR (0x1C) from the boot, through the vanilla
    select screens (the Redesigned select is turned off for this route): P1 picks Fox, then the CPU's
    Fox, START, the default stage, then START in the match opens the Training menu and the cursor
    moves down three rows."""
    s = Script()
    env = {"MELEE_TEST_GOTO_MAJOR": "300:28", "MELEE_TEST_CSS_CHAR": str(EXT["fox"]),
           "RUI_SETTING_redesigned_ui_select": "0"}
    s.press("abs", 900, "A").press("abs", 1000, "START")   # P1 puts down the coin it holds; both doors hold Fox
    s.press("abs", 1200, "START")          # the stage under the cursor
    if variant == "live":
        return s, env, [], 2100            # the match itself, nobody paused (H20: live plates)
    s.press("abs", 1900, "START")          # the Training menu
    m = re.fullmatch(r"vals_(\d)", variant)
    if m:
        # The vanilla reference (review round 2, ruling 1): the cursor walks down to raw row r of
        # gm_1884.c (row 5 is skipped by the game) and right is pressed every TRAINING_STEP frames
        # through every value the row has; one still per value. Damage steps one at a time, so its
        # row also goes left from 0 (to 999).
        raw = int(m.group(1))
        downs = raw if raw < 5 else raw - 1
        for k in range(downs):
            s.press("abs", TRAINING_T0 + 20 * k, DOWN, hold=4)
        f = TRAINING_T0 + 20 * downs + 40
        tok = "sx=-127" if raw == 4 else "sx=127"
        presses = TRAINING_VALUES[raw] - 1
        for k in range(presses):
            s.press("abs", f + TRAINING_STEP * k, tok, hold=4)
        return s, env, [], f + TRAINING_STEP * (presses + 1) + 60
    for k in range(3):
        s.press("abs", 2000 + 20 * k, DOWN)
    return s, env, [], 2300


# The vanilla Training menu (gm_1884.c fn_801891F4): values per raw row, and the pacing of the
# reference route. Row 4 (damage) is 0..999; its reference walks 0 -> 999 -> 998 -> 997.
TRAINING_T0, TRAINING_STEP = 2000, 24
TRAINING_VALUES = {0: 6, 1: 30, 2: 3, 3: 6, 4: 4, 6: 3}
TRAINING_ROW_NAMES = {0: "speed", 1: "item", 2: "cpus", 3: "cpu_action", 4: "damage", 6: "camera"}


def training_value_frame(raw, k):
    """The boot frame of the still showing value k of raw row r (the k-th press has settled)."""
    downs = raw if raw < 5 else raw - 1
    first = TRAINING_T0 + 20 * downs + 40
    return first - 12 if k == 0 else first + TRAINING_STEP * (k - 1) + 16


ROUTES = {"boot": route_boot, "css": route_css, "sss": route_sss, "match": route_match, "training": route_training}

# anchor: 'abs' (boot frame) or a scene 'MM:mm' (first time it is entered), '+MM:mm' (first scene
# change after that scene), 'env:NAME' (a frame recorded by the route relative to 02:00).
SHOTS = [
    # name, state, route, variant, anchor, offset, kind, description
    ("online_menu", "", "boot", "online", "abs", 240, "still", "Online menu at boot (Slippi page, offline)"),
    ("online_menu", "yougame", "boot", "online_z", "abs", 260, "still", "Online menu after Z (other page)"),
    ("menu_1p", "", "boot", "menu_1p", "abs", 370, "still", "1-P Mode submenu (B from the online menu)"),
    ("main_menu", "", "boot", "main", "abs", 450, "still", "Main menu, 1-P Mode highlighted"),
    ("menu_vs", "", "boot", "vs", "abs", 570, "still", "VS Mode submenu"),
    ("menu_trophies", "", "boot", "trophies", "abs", 600, "still", "Trophies submenu"),
    ("menu_options", "", "boot", "options", "abs", 620, "still", "Options submenu"),
    ("menu_data", "", "boot", "data", "abs", 640, "still", "Data submenu"),
    ("title", "", "boot", "title", "abs", 620, "still", "Title screen (B from the main menu)"),
    ("title_enter", "", "boot", "title", "abs", 461, "burst", "Title entrance from its first frame (B from the main menu)"),
    ("title_start", "", "boot", "title_start", "abs", 698, "burst", "Title: START (frame 700), the plate flies into the main menu"),
] + [
    # The start screens (title round 4), each forced with MELEE_TEST_RUI_TITLE: idle 3 s after the title
    # comes back (B at 760), its entrance, and START at 1000 into the main menu.
    shot for code, name in (("A", "Round 2"), ("B", "Classic"), ("C4a", "Blade cut"), ("C5a", "Challenger"),
                            ("D", "Roster wall"), ("E", "Now on stage"))
    for shot in (
        ("title_screen", code, "boot", "title_screen_" + code, "abs", 940, "still", "Start screen %s (%s), idle 3 s" % (code, name)),
        ("title_screen_enter", code, "boot", "title_screen_" + code, "abs", 761, "burst", "Start screen %s (%s): entrance" % (code, name)),
        ("title_screen_start", code, "boot", "title_go_" + code, "abs", 998, "burst", "Start screen %s (%s): START into the main menu" % (code, name)),
    )
] + [
    ("burst_menu", "main_to_vs", "boot", "vs", "abs", 496, "burst", "Main menu -> VS Mode transition"),
    ("settings_f1", "", "boot", "f1", "abs", 240, "still", "F1 PC Settings overlay (home) over the online menu"),
    ("settings_f1", "video", "boot", "f1_video", "abs", 240, "still", "F1 PC Settings overlay, Video page"),
    ("settings_window", "", None, None, None, 0, "window", "Standalone settings window (launcher), MELEE_TEST_SETTINGS_SHOT"),
    ("css", "empty", "css", "empty", "02:00", 120, "still", "VS character select, nobody picked"),
    ("burst_css", "enter", "css", "empty", "02:00", 0, "burst", "VS Mode -> character select entry"),
    ("css", "p1_hover", "css", "hover", "02:00", 110, "still", "P1 hovering Fox"),
    ("css", "p1_locked", "css", "lock", "02:00", 180, "still", "P1 locked on Fox"),
    ("css", "p1_z", "css", "hover_z", "02:00", 180, "still", "P1 hovering Fox presses Z (NAME)"),
    ("burst_css", "p1_x", "css", "hover_x", "02:00", 116, "burst", "P1 hovering Fox presses X (COSTUME)"),
    ("css", "p1_x_1s", "css", "hover_x", "02:00", 180, "still", "P1 hovering Fox, 1 s after X (COSTUME)"),
    ("css", "p1_x_2s", "css", "hover_x", "02:00", 240, "still", "P1 hovering Fox, 2 s after X (COSTUME)"),
    ("css", "p1_x_10s", "css", "hover_x", "02:00", 720, "still", "P1 hovering Fox, 10 s after X (COSTUME)"),
    ("burst_css", "p1_lock_x", "css", "lock_x", "02:00", 116, "burst", "P1 locked on Fox presses X (COSTUME)"),
    ("burst_css", "lockin", "css", "lock", "02:00", 116, "burst", "P1 lock-in on Fox"),
    ("css", "cpu_p2", "css", "cpu", "env:RUI_CAPTURE_CPU_PLACED_AT", 0, "still", "P1 Fox locked, P2 switched to CPU on Falco"),
    ("css", "cpu_slider", "css", "cpu", "env:RUI_CAPTURE_SLIDER_AT", 12, "still", "P2 CPU level slider grabbed"),
    ("css", "toggle_hover", "css", "cpu_by_p1", "env:RUI_CAPTURE_TOGGLE_HOVER_AT", 0, "still", "P1 Fox locked, P1's arrow on P2's N/A toggle"),
    ("css", "toggle_list", "css", "cpu_by_p1", "env:RUI_CAPTURE_TOGGLE_ONE_AT", 0, "still", "A on P2's toggle: the player-type list opens on Closed"),
    ("css", "toggle_row", "css", "cpu_by_p1", "env:RUI_CAPTURE_TOGGLE_ROW_AT", 0, "still", "Two D-pad downs: the list highlights CPU"),
    ("css", "toggle_cpu", "css", "cpu_by_p1", "env:RUI_CAPTURE_TOGGLE_TWO_AT", 0, "still", "A picks CPU: P2 is a CPU, the list is closed"),
    ("css", "teams", "css", "teams", "02:00", 160, "still", "Teams toggled from the header"),
    ("css", "rules", "css", "rules", "02:00", 160, "still", "Rules header pressed"),
    ("css", "nametag", "css", "nametag", "02:00", 150, "still", "P1 name tag dropdown (3 seeded tags)"),
    ("sss", "hover", "sss", "hover", "02:01", 90, "still", "Stage select, default cursor"),
    ("burst_sss", "enter", "sss", "hover", "02:01", 0, "burst", "Character select -> stage select"),
    ("sss", "strike", "sss", "strike", "02:01", 150, "still", "Stage select after X (strike) on the hovered stage"),
    ("sss", "confirm", "sss", "confirm", "02:01", 172, "still", "Stage chosen with A: confirm / loading transition"),
    ("burst_sss", "confirm", "sss", "confirm", "02:01", 152, "burst", "Stage confirm -> loading"),
    ("match", "ready", "match", "hud", "02:02", 30, "still", "Match intro (Ready)"),
    ("burst_match", "go", "match", "hud", "ev:banner=4", -2, "burst", "Ready -> GO (GO's first frame is f0)"),
    ("hud", "early", "match", "hud", "02:02", 200, "still", "In-match HUD, early"),
    ("hud", "damage", "match", "hud", "02:02", 320, "still", "In-match HUD after Fox's down-smashes hit Falco"),
    ("hud", "low_time", "match", "low_time", "02:02", 28500, "still", "In-match HUD, about 7 s left on the 8:00 timer"),
    ("pause", "", "match", "pause", "02:02", 620, "still", "Pause menu"),
    ("burst_pause", "open", "match", "pause", "ev:pause", -2, "burst", "Pause open"),
    ("results", "", "match", "results", "+02:02", 150, "still", "Game end / results after L+R+A+Start"),
    # Main Stage P1 match states (DIRECTION.md 6.9-6.11).
    ("hud", "columns", "match", "columns", "02:02", 320, "still", "1v1 HUD with the Classic columns setting"),
    ("hud", "four", "match", "four", "02:02", 320, "still", "Four-player free-for-all HUD (P3, P4 level 9 CPUs via --match)"),
    ("hud", "teams", "match", "teams", "02:02", 320, "still", "Teams HUD (Teams turned on by P2 at the select screen)"),
    ("hud", "cpu4_mid", "match", "cpu4", "02:02", 7200, "still", "Four level 9 CPUs, two minutes in (stock losses)"),
    ("hud", "cpu4_late", "match", "cpu4", "+02:02", -400, "still", "Four level 9 CPUs, shortly before the last KO"),
    ("banner", "game", "match", "cpu4", "ev:banner=5", 40, "still", "GAME! with the winner's underline"),
    ("burst_banner", "game", "match", "cpu4", "ev:banner=5", -2, "burst", "GAME! in (its first frame is f0)"),
    ("banner", "time", "match", "low_time", "ev:banner=1", 40, "still", "TIME! after the 8:00 timer runs out"),
    ("burst_match", "go_reduced", "match", "reduced", "ev:banner=4", -2, "burst", "Ready -> GO with Motion: Reduced"),
    ("burst_hud", "hit", "match", "hud", "ev:hit=1", -2, "burst", "Hit feedback on Falco's plate (punch, shake, delta chip)"),
    ("stage_fod", "hit", "match", "fod", "02:02", 320, "still", "1v1 HUD on Fountain of Dreams after the first hits"),
    ("stage_fod", "cpu4", "match", "cpu4_fod", "02:02", 3600, "still", "Four level 9 CPUs on Fountain of Dreams, one minute in"),
    ("stage_fod", "cpu4_late", "match", "cpu4_fod", "02:02", 7800, "still", "Four level 9 CPUs on Fountain of Dreams, two minutes in"),
    ("stage_ys", "hit", "match", "ys", "02:02", 320, "still", "1v1 HUD on Yoshi's Story after the first hits"),
    ("stage_ys", "cpu4", "match", "cpu4_ys", "02:02", 3600, "still", "Four level 9 CPUs on Yoshi's Story, one minute in"),
    ("stage_ys", "cpu4_late", "match", "cpu4_ys", "02:02", 7800, "still", "Four level 9 CPUs on Yoshi's Story, two minutes in"),
    ("stage_ps", "hit", "match", "ps", "02:02", 320, "still", "1v1 HUD on Pokemon Stadium after the first hits"),
    ("stage_ps", "cpu4", "match", "cpu4_ps", "02:02", 3600, "still", "Four level 9 CPUs on Pokemon Stadium, one minute in"),
    ("stage_ps", "cpu4_late", "match", "cpu4_ps", "02:02", 7800, "still", "Four level 9 CPUs on Pokemon Stadium, two minutes in"),
    ("stage_fd", "hit", "match", "fd", "02:02", 320, "still", "1v1 HUD on Final Destination after the first hits"),
    ("stage_fd", "cpu4", "match", "cpu4_fd", "02:02", 3600, "still", "Four level 9 CPUs on Final Destination, one minute in"),
    ("stage_fd", "cpu4_late", "match", "cpu4_fd", "02:02", 7800, "still", "Four level 9 CPUs on Final Destination, two minutes in"),
    ("stage_brinstar", "hit", "match", "brinstar", "02:02", 320, "still", "1v1 HUD on Brinstar after the first hits"),
    ("stage_brinstar", "cpu4", "match", "cpu4_brinstar", "02:02", 3600, "still", "Four level 9 CPUs on Brinstar, one minute in"),
    ("stage_brinstar", "cpu4_late", "match", "cpu4_brinstar", "02:02", 7800, "still", "Four level 9 CPUs on Brinstar, two minutes in"),
    ("stage_dl", "hit", "match", "dl", "02:02", 320, "still", "1v1 HUD on Dream Land after the first hits"),
    ("stage_dl", "cpu4", "match", "cpu4_dl", "02:02", 3600, "still", "Four level 9 CPUs on Dream Land, one minute in"),
    ("stage_dl", "cpu4_late", "match", "cpu4_dl", "02:02", 7800, "still", "Four level 9 CPUs on Dream Land, two minutes in"),
]
# Review round 1 (docs/redesigned-ui/reviews/round1.md section 5).
SHOTS += [
    # Motion at 60 Hz: every burst starts two frames before its trigger (f0).
    ("burst_match", "ready", "match", "hud", "ev:banner=3", -2, "burst", "READY in: tracking close, ticks riding the word"),
    ("burst_match", "go_out", "match", "hud", "ev:banner=4", 16, "burst", "GO! holding and leaving (f18 to f53 of GO)"),
    ("burst_match", "go_off", "match", "hud+off", "ev:banner=4", -2, "burst", "Ready -> GO with Motion: Off"),
    ("burst_banner", "time", "match", "low_time", "ev:banner=1", -2, "burst", "TIME! in"),
    ("burst_banner", "sudden", "match", "idle", "ev:banner=2", -2, "burst", "SUDDEN DEATH in (a 4-stock tie at time-out)"),
    ("burst_hud", "hit_small", "match", "fakehits", "ev:hit=1#1", -2, "burst", "A +3 hit (drawn on the overlay's copy)"),
    ("burst_hud", "hit_large", "match", "fakehits", "ev:hit=1#2", -2, "burst", "A +24 hit"),
    ("burst_hud", "hit_double", "match", "fakehits", "ev:hit=1#3", -2, "burst", "+5 then +7 half a second later: the chip accumulates"),
    ("burst_hud", "hit_reduced", "match", "fakehits+reduced", "ev:hit=1#2", -2, "burst", "The +24 hit with Motion: Reduced"),
    ("burst_hud", "hit_off", "match", "fakehits+off", "ev:hit=1#2", -2, "burst", "The +24 hit with Motion: Off"),
    ("burst_hud", "stock", "match", "cpu4", "ev:stock", -2, "burst", "First stock loss (split, slash, icons closing)"),
    ("burst_hud", "stock_reduced", "match", "cpu4+reduced", "ev:stock", -2, "burst", "First stock loss with Motion: Reduced"),
    ("burst_hud", "stock_off", "match", "cpu4+off", "ev:stock", -2, "burst", "First stock loss with Motion: Off"),
    ("burst_hud", "last_stock", "match", "cpu4", "ev:last", -2, "burst", "Down to the last stock: the cap and LAST STOCK"),
    ("burst_hud", "eliminated", "match", "cpu4", "ev:elim", -2, "burst", "Elimination"),
    ("burst_hud", "timer_60", "match", "low_time", "ev:t<=59", -2, "burst", "Timer crossing 60 s"),
    ("burst_hud", "timer_10", "match", "low_time", "ev:t<=9", -2, "burst", "Timer crossing 10 s with the per-second tick"),
    ("burst_pause", "close", "match", "pause+close", "ev:unpause", -2, "burst", "Pause close (100 ms)"),
    ("pause", "training", "training", "menu", "ev:tp", 200, "still", "The Training pause menu, cursor on the CPU row"),
    ("burst_pause", "training_cursor", "training", "menu", "ev:tp", 96, "burst", "The Training menu cursor moving down two rows (plate on spring-ui)"),
    ("burst_pause", "training_open", "training", "menu", "ev:tp", -2, "burst", "Training menu open, then the cursor moving down"),
    ("burst_hud", "offscreen", "match", "cpu4_fod", "ev:off>=30", -2, "burst", "A fighter leaving the screen: one mark, the lens with our ring"),
    ("burst_pause", "open_reduced", "match", "pause+reduced", "ev:pause", -2, "burst", "Pause open with Motion: Reduced"),
    ("burst_pause", "open_off", "match", "pause+off", "ev:pause", -2, "burst", "Pause open with Motion: Off"),
    # Stills.
    ("banner", "sudden", "match", "idle", "ev:banner=2", 40, "still", "SUDDEN DEATH in game (a 4-stock tie at time-out)"),
    ("banner", "game_ov", "match", "hud+ov:banner_game", "02:02", 320, "still", "GAME! drawn over a live frame (forced banner, P2 the winner)"),
    ("banner", "complete_ov", "match", "hud+ov:banner_complete", "02:02", 320, "still", "COMPLETE drawn over a live frame (forced banner)"),
    ("banner", "failure_ov", "match", "hud+ov:banner_failure", "02:02", 320, "still", "FAILURE drawn over a live frame (forced banner)"),
    ("banner", "sudden_ov", "match", "hud+ov:banner_sudden", "02:02", 320, "still", "SUDDEN DEATH drawn over a live frame (forced banner)"),
    ("hud", "three_digit", "match", "hud+ov:three_digit", "02:02", 320, "still", "Console at 104% and 187%"),
    ("hud", "five_stocks", "match", "hud+ov:five_stocks", "02:02", 320, "still", "Five stocks each"),
    ("hud", "many_stocks", "match", "hud+ov:many_stocks", "02:02", 320, "still", "More than five stocks (7 and 12)"),
    ("hud", "nana", "match", "hud+ov:nana", "02:02", 320, "still", "Nana percent beside P1's tag"),
    ("hud", "hide_pct", "match", "hud+ov:hide_pct", "02:02", 320, "still", "Hide percents"),
    ("hud", "stamina", "match", "hud+ov:stamina", "02:02", 320, "still", "Stamina, 150 HP start"),
    ("hud", "hours", "match", "hud+ov:hours", "02:02", 320, "still", "Timer with hours"),
    ("hud", "count_up", "match", "hud+ov:count_up", "02:02", 320, "still", "Counting-up timer"),
    ("hud", "nicknames", "match", "hud+ov:nicknames", "02:02", 320, "still", "Nickname tags on the plates and over the fighters"),
    ("hud", "set_score", "match", "hud+ov:set_score", "02:02", 320, "still", "Set score 1-1 in a best of 3"),
    ("hud", "offscreen_human", "match", "offhuman", "ev:off>=12", 8, "still", "A human (P2) off screen: the lens with our ring and chip"),
    ("stage_fod", "offscreen", "match", "cpu4_fod", "ev:off>=30", 12, "still", "Four CPUs on Fountain of Dreams, one off screen"),
    ("stage_brinstar", "offscreen", "match", "cpu4_brinstar", "ev:off>=30", 12, "still", "Four CPUs on Brinstar, one off screen"),
    ("pause", "none", "match", "pause+ov:pause_none", "ev:pause", 40, "still", "Pause with no pauser known (paper edge)"),
    ("pause", "p2", "match", "pause+p2pause", "ev:pause", 40, "still", "P2 paused"),
    ("pause", "cpu", "match", "four+pause+ov:pause_cpu", "ev:pause", 40, "still", "Four players, a CPU (P3) as the pauser"),
    ("pause", "teams", "match", "teams+pause", "ev:pause", 40, "still", "Teams, paused"),
    ("pause", "zretry", "match", "pause+ov:pause_zretry", "ev:pause", 40, "still", "A mode where Z retries"),
    ("pause", "camlock", "match", "pause+ov:pause_camlock", "ev:pause", 40, "still", "Camera locked (no Camera row)"),
    ("pause", "zheld", "match", "pause+zheld", "ev:pause", 90, "still", "Z held in the pause: everything hidden"),
    ("pause", "four", "match", "four+pause", "ev:pause", 40, "still", "Four players, paused"),
    ("pause", "columns", "match", "columns+pause", "ev:pause", 40, "still", "Classic columns, paused"),
    ("pause", "p1_104", "match", "pause+ov:pause_104", "ev:pause", 40, "still", "P1 at 104% under the blade's edge"),
    ("pause", "fod", "match", "fod+pause", "ev:pause", 40, "still", "Paused on Fountain of Dreams (bright)"),
]
# Review round 2 (docs/redesigned-ui/reviews/round2.md section 6).
SHOTS += [
    ("burst_hud", "fade_in", "match", "walkoff4+ov:fade", "ev:fade", -2, "burst", "HUD fade: P4 falls behind its own column plate (35% within fast)"),
    ("burst_hud", "fade_out", "match", "walkoff4+ov:fade", "ev:unfade", -12, "burst", "HUD fade: the plate back to full within fast"),
    ("burst_hud", "stock_console", "match", "walkoff", "ev:stock", -2, "burst", "Stock loss in the 1v1 console: the outermost icon splits, nothing moves"),
    ("burst_hud", "stock_columns", "match", "walkoff+cols", "ev:stock", -2, "burst", "Stock loss in the Classic columns"),
    ("burst_hud", "walkoff_pre", "match", "walkoff4+ov:fade", "ev:off>=12", -40, "burst", "P4 falling past its plate before the lens"),
    ("hud", "lens_plate", "match", "walkoff", "ev:off>=12", 8, "still", "A human (P2) below the bottom edge over P2's plate: lens under the plate"),
    ("burst_hud", "lens_plate", "match", "walkoff", "ev:off>=12", -2, "burst", "The lens arriving on the bottom edge over P2's plate"),
    ("stage_fod", "nana", "match", "fod+ov:nana", "02:02", 320, "still", "Nana percent on Fountain of Dreams (the label's outline on a bright floor)"),
    ("hud", "lens_top", "match", "offtop", "ev:off>=6", 4, "still", "Fox above the top of the frame near its centre: the lens clear of the timer (H26)"),
    ("burst_hud", "lens_top", "match", "offtop", "ev:off>=6", -2, "burst", "The lens arriving on the top edge near the timer"),
    ("hud", "lens_four", "match", "walkoff4", "ev:off>=12", 8, "still", "Four players: P4 below the bottom edge, its lens clear of the plates (H26)"),
    ("burst_hud", "lens_four", "match", "walkoff4", "ev:off>=12", -2, "burst", "Four players: P4's lens arriving on the bottom edge"),
    ("burst_pause", "open_fod", "match", "fod+pause", "ev:pause", -2, "burst", "Pause open on Fountain of Dreams (words over a bright picture)"),
    ("burst_pause", "close_fod", "match", "fod+pause+close", "ev:unpause", -2, "burst", "Pause close on Fountain of Dreams"),
    ("hud", "training_live", "training", "live", "abs", 2000, "still", "Training, nobody paused: both plates live (H20)"),
    ("burst_banner", "game_reduced", "match", "cpu4+reduced", "ev:banner=5", -2, "burst", "GAME! in with Motion: Reduced"),
    ("burst_banner", "game_off", "match", "cpu4+off", "ev:banner=5", -2, "burst", "GAME! in with Motion: Off"),
    ("burst_banner", "time_reduced", "match", "low_time+reduced", "ev:banner=1", -2, "burst", "TIME! in with Motion: Reduced"),
    ("burst_banner", "time_off", "match", "low_time+off", "ev:banner=1", -2, "burst", "TIME! in with Motion: Off"),
    ("burst_banner", "sudden_reduced", "match", "idle+reduced", "ev:banner=2", -2, "burst", "SUDDEN DEATH in with Motion: Reduced"),
    ("burst_banner", "sudden_off", "match", "idle+off", "ev:banner=2", -2, "burst", "SUDDEN DEATH in with Motion: Off"),
    ("banner", "game_p1_ov", "match", "hud+ov:banner_game_p1", "02:02", 320, "still", "GAME! won by P1: underline and the P1 chip (forced banner)"),
    ("banner", "game_cpu_ov", "match", "four+ov:banner_game_cpu", "02:02", 320, "still", "GAME! won by a CPU (P3): the CP3 chip (forced banner)"),
    ("banner", "game_team_ov", "match", "teams+ov:banner_game_team", "02:02", 320, "still", "GAME! won by the blue team (forced banner)"),
    ("banner", "game_fd_ov", "match", "fd+ov:banner_game_p1", "02:02", 320, "still", "GAME! on Final Destination (forced banner, P1)"),
]
# HUD size (Standard / Compact, compact-HUD spec): each layout once per size.
for _size, _mod in (("std", ""), ("compact", "+compact")):
    SHOTS += [
        ("size_%s" % _size, "2p_columns", "match", "hud+ov:size_2p" + _mod, "02:02", 320, "still", "HUD size %s: 1v1, Columns" % _size),
        ("size_%s" % _size, "4p_columns", "match", "four+ov:size_4p" + _mod, "02:02", 320, "still", "HUD size %s: four players, Columns" % _size),
        ("size_%s" % _size, "2p_centre", "match", "hud+centre+ov:size_2p" + _mod, "02:02", 320, "still", "HUD size %s: 1v1, Centre" % _size),
        ("size_%s" % _size, "4p_teams", "match", "teams+ov:size_teams" + _mod, "02:02", 320, "still", "HUD size %s: teams" % _size),
        ("size_%s" % _size, "toast_4p", "match", "four+ov:size_4p+ov:size_toasts" + _mod, "02:02", 320, "still", "HUD size %s: two notifications in a four-player match" % _size),
        ("size_%s" % _size, "toast_2p", "match", "hud+ov:size_2p+ov:size_toasts" + _mod, "02:02", 320, "still", "HUD size %s: two notifications in a 1v1" % _size),
    ]
# Review round 4 (docs/redesigned-ui/reviews/round4.md, F16): COMPLETE, FAILURE and SUDDEN DEATH forced
# 300 frames into a match, so the frame a band is first drawn on is timed in every aspect set. The still
# runs another variant ('+r2' changes nothing), which adds a probe run.
for _key, _b, _name in (("complete", 6, "COMPLETE"), ("failure", 7, "FAILURE"), ("sudden", 2, "SUDDEN DEATH")):
    SHOTS += [
        ("burst_banner", "%s_at" % _key, "match", "hud+ov:banner_%s_at" % _key, "ev:banner=%d" % _b, -2, "burst",
         "%s in, forced 300 frames into the match" % _name),
        ("banner", "%s_at" % _key, "match", "hud+ov:banner_%s_at+r2" % _key, "ev:banner=%d" % _b, 40, "still",
         "%s at rest, forced 300 frames into the match" % _name),
    ]
# The vanilla Training menu, one still per value of every row (review round 2, ruling 1). Run with
# --rui off; the wording of the Redesigned Training pause is transcribed from these.
for _raw, _n in TRAINING_VALUES.items():
    for _k in range(_n):
        SHOTS.append(("train_ref", "%s_%02d" % (TRAINING_ROW_NAMES[_raw], _k), "training", "vals_%d" % _raw, "abs",
                      training_value_frame(_raw, _k), "still", "Vanilla Training menu: %s, value %d" % (TRAINING_ROW_NAMES[_raw], _k)))
# The legibility matrix (6.10): six stages by 0 / 60 / 120 / 180%, four idle humans and the console.
for _stage in STAGE_VARIANTS:
    for _pct in MATRIX_DAMAGE:
        SHOTS.append(("mx4_%s" % _stage, str(_pct), "match", "mx4_%s_%d" % (_stage, _pct), "02:02", 300, "still",
                      "Four humans on %s, every plate at %d%%" % (_stage, _pct)))
        SHOTS.append(("mx2_%s" % _stage, str(_pct), "match", "mx2_%s_%d" % (_stage, _pct), "02:02", 300, "still",
                      "The 1v1 console on %s, both plates at %d%%" % (_stage, _pct)))
LONG_ROUTES = ("cpu4", "low_time", "idle")
DEFAULT_SKIP = {shot_id_ for shot_id_ in []}


def _long(shot):
    return shot[2] == "match" and shot[3].split("+")[0].startswith(LONG_ROUTES)


def shot_id(shot):
    return shot[0] + ("_" + shot[1] if shot[1] else "")


DEFAULT_SKIP = {shot_id(s_) for s_ in SHOTS if _long(s_) or s_[0] == "train_ref"}   # long matches and the vanilla reference


# ------------------------------------------------------------------------------------------------
# Running the game
# ------------------------------------------------------------------------------------------------
def settings_text(mode, res, aspect, backend="d3d12"):
    """`aspect`: '4:3' (gutters on a wide window), '16:9' (True widescreen 16:9) or 'fit' (True
    widescreen widened to the window's own shape: 16:10, 21:9)."""
    on = mode == "rui"
    return "\n".join([
        "backend %s" % backend, "vsync 0", "fps 60", "window %s" % res, "scale 0",
        "fullscreen 0", "showfps 0", "pathtracing 0", "dlss 0", "framegen 0",
        "widescreen 0", "truewidescreen %d" % (1 if aspect in ("16:9", "fit") else 0),
        "truewsaspect %d" % (3 if aspect == "fit" else 0),
        "overlaystyle %d" % (8 if on else 0),
        "redesigned_ui %d" % on, "redesigned_ui_hud 1", "redesigned_ui_pause 1",
        "redesigned_ui_menus 1", "redesigned_ui_select 1",
        # The harness picks its own aspect and theme: the Redesigned UI's one-time defaults
        # (16:9, its F1 theme; apply_redesigned_ui_defaults) must not replace them.
        "redesigned_ui_defaults 1", ""])


def snapshot_bin(exe, dest):
    """Copies the executable folder (minus build by-products) so a rebuild can run meanwhile."""
    dest.mkdir(parents=True, exist_ok=True)
    for item in exe.parent.iterdir():
        if item.suffix.lower() in (".lib", ".map", ".exp", ".pdb", ".ilk") or item.name.endswith("_test.exe"):
            continue
        if item.suffix.lower() == ".exe" and item.name != exe.name:
            continue
        if item.is_dir():
            shutil.copytree(item, dest / item.name, dirs_exist_ok=True)
        else:
            shutil.copy2(item, dest / item.name)
    # Vulkan compiles its shaders with DXC (gx_vulkan.cpp); a build tree without the packaging step
    # lacks it, and the game would quietly fall back to Direct3D 12.
    for dll in ("dxcompiler.dll", "dxil.dll"):
        src = ROOT / "port/third_party/dxc/bin" / dll
        if not (dest / dll).is_file() and src.is_file():
            shutil.copy2(src, dest / dll)
    return dest / exe.name


SCENE_RE = re.compile(r"scene: major ([0-9A-Fa-f]{2}) minor ([0-9A-Fa-f]{2}) \(frame (\d+)\)")
# One line per overlay frame with MELEE_TEST_RUI_BUDGET=1 (port/runtime/gx/redesigned_ui.cpp).
BUDGET_RE = re.compile(r"rui-budget seq=(\d+) screen=(\d+) banner=(\d+) bf=(\d+) paused=(\d+) tp=(\d+) t=(-?\d+) "
                       r"off=(\d+) dmg=(-?\d+),(-?\d+),(-?\d+),(-?\d+) stk=(-?\d+),(-?\d+),(-?\d+),(-?\d+) "
                       r"us=([\d.]+)(?: \w+=\S+)*? vtx=(-?\d+)(?: fd=(\d+))?")


def budget_lines(text):
    out = []
    for m in BUDGET_RE.finditer(text):
        g = m.groups()
        out.append({"seq": int(g[0]), "screen": int(g[1]), "banner": int(g[2]), "bf": int(g[3]), "paused": int(g[4]),
                    "tp": int(g[5]), "t": int(g[6]), "off": int(g[7]), "dmg": [int(v) for v in g[8:12]],
                    "stk": [int(v) for v in g[12:16]], "us": float(g[16]), "vtx": int(g[17]),
                    "fd": int(g[18] or 0)})
    return out


def find_event(lines, spec):
    """The simulation frame where an overlay event first happens (the k-th time with '#k'):
    banner=N, hit=P (port P's damage rises), stock / last / elim (any port loses a stock, reaches
    its last, has none left), pause / unpause, t<=N (timer at or under N s), off (an off-screen mark)."""
    spec, _, k = spec.partition("#")
    want = int(k) if k else 1
    name, arg = spec, None
    for op in ("<=", ">=", "="):
        if op in spec:
            name, arg = spec.split(op, 1)
            break
    seen, prev = 0, None
    # Before the first match frame nothing is up: READY on the match's first frame is an onset too.
    rest = {"banner": 0, "paused": 0, "tp": 0, "t": 1 << 30, "off": 0, "fd": 0, "dmg": [-1] * 4, "stk": [-1] * 4}
    for ln in lines:
        if ln["screen"] != 5:
            prev = None
            continue
        if prev is None:
            prev = rest
        hit = False
        if prev is not None:
            if name == "banner":
                hit = ln["banner"] == int(arg) and prev["banner"] != int(arg)
            elif name == "hit":
                p = int(arg)
                hit = prev["dmg"][p] >= 0 and ln["dmg"][p] > prev["dmg"][p]
            elif name == "stock":
                hit = any(0 < b < a for a, b in zip(prev["stk"], ln["stk"]) if a > 0)
            elif name == "last":
                hit = any(a > 1 and b == 1 for a, b in zip(prev["stk"], ln["stk"]))
            elif name == "elim":
                hit = any(a >= 1 and b == 0 for a, b in zip(prev["stk"], ln["stk"]))
            elif name == "pause":
                hit = ln["paused"] == 1 and prev["paused"] == 0
            elif name == "fade":
                hit = ln["fd"] != 0 and prev.get("fd", 0) == 0
            elif name == "unfade":
                hit = ln["fd"] == 0 and prev.get("fd", 0) != 0
            elif name == "tp":
                hit = ln["tp"] == 1 and prev["tp"] == 0
            elif name == "unpause":
                hit = ln["paused"] == 0 and prev["paused"] == 1
            elif name == "t":
                hit = 0 <= ln["t"] <= int(arg) < prev["t"]
            elif name == "off":
                # off>=N: a mark that stays up for at least N frames (a lens flicking on for a frame
                # or two as a fighter crosses the edge is not the state to show).
                hit = ln["off"] != 0 and prev["off"] == 0
                if hit and arg:
                    i = lines.index(ln)
                    run = lines[i:i + int(arg)]
                    hit = len(run) == int(arg) and all(r["off"] != 0 for r in run)
        if hit:
            seen += 1
            if seen == want:
                return ln["seq"]
        prev = ln
    return None


def budget_summary(lines, first, last):
    """Overlay CPU time and vertices over the frames [first, last] (the captured ones)."""
    sel = [ln for ln in lines if first <= ln["seq"] <= last]
    if not sel:
        return None
    us = [ln["us"] for ln in sel]
    vtx = [ln["vtx"] for ln in sel]
    # Match frames only (screen 5): a burst that starts on the stage select also holds its last frame.
    match_us = [ln["us"] for ln in sel if ln["screen"] == 5]
    return {"frames": len(sel), "ms_mean": round(sum(us) / len(us) / 1000.0, 3), "ms_max": round(max(us) / 1000.0, 3),
            "ms_match_max": round(max(match_us) / 1000.0, 3) if match_us else None,
            "vtx_mean": round(sum(vtx) / len(vtx)), "vtx_max": max(vtx)}


def scenes(log_text):
    return [("%s:%s" % (a.upper(), b.upper()), int(f)) for a, b, f in SCENE_RE.findall(log_text)]


class Runner:
    def __init__(self, args, out, exe):
        self.args, self.out, self.exe = args, out, exe
        self.work = out / "_work"
        self.work.mkdir(parents=True, exist_ok=True)
        self.hd_cache = self.work / "hd-cache"
        # --package: run from the copied release folder, as a player's double-click does, so the
        # package's own ui_sources/, Sys and shadercache are what the game finds (not the repo's).
        self.cwd = exe.parent if args.package else ROOT

    def run(self, tag, mode, route, variant, frames, capture=None):
        """One hidden game run; returns (log text, scene list, run folder)."""
        script, env_extra, extra, _ = ROUTES[route](mode, variant)
        d = self.work / mode / re.sub(r"[^A-Za-z0-9_.-]", "_", tag)
        if d.exists():
            shutil.rmtree(d)
        (d / "user").mkdir(parents=True)
        extra_settings = ["%s %s" % (k[len("RUI_SETTING_"):], v) for k, v in env_extra.items() if k.startswith("RUI_SETTING_")]
        if self.args.msaa:
            extra_settings.append("msaa %d" % self.args.msaa)
        extra_settings += [kv.replace("=", " ", 1) for kv in self.args.setting]   # --setting, last: it wins
        (d / "settings.ini").write_text(settings_text(mode, self.args.res, self.args.aspect, self.args.backend) + "\n".join(extra_settings) + "\n")
        (d / "script.txt").write_text(script.text())
        env = os.environ.copy()
        for k in list(env):
            if k.startswith("MELEE_TEST_") or k in ("MELEE_SETTINGS_TAB",):
                del env[k]
        env.update({k: v for k, v in env_extra.items() if not k.startswith(("RUI_CAPTURE_", "RUI_SETTING_"))})
        env["MELEE_TEST_RUI_FIXED_DT"] = "1"
        env["MELEE_NO_GC_ADAPTER"] = "1"
        env["MELEE_TEST_BIG_WINDOW"] = "1"   # the exact client size: the back buffer and the overlay agree
        env["MELEE_TEST_RUI_BUDGET"] = "1"   # per-frame overlay cost and events (bursts anchor on them)
        # The HD art cache: the harness's own (warm across its runs), never the player's
        # %LOCALAPPDATA%\MeleeUnlocked\Cache, unless MELEE_RUI_HD_CACHE_DIR names one.
        env.setdefault("MELEE_RUI_HD_CACHE_DIR", str(self.hd_cache))
        cmd = [str(self.exe), "--iso", str(self.args.iso), "--hidden", "--fast", "--volume", "0", "--no-music",
               "--load-settings", "--settings-path", str(d / "settings.ini"), "--pc-settings",
               "--user-dir", str(d / "user"), "--card-dir", str(d / "card"), "--replay-dir", str(d / "replays"),
               "--log-file", str(d / "game.log"), "--window", self.args.res, "--scale", "auto",
               "--rng-seed", "305419896", "--time-base", "1",
               "--script", str(d / "script.txt"), "--frames", str(frames)]
        cmd += ([] if self.args.aspect == "auto" else ["--aspect", "4:3"] if self.args.aspect == "4:3" else
                ["--widescreen"] if self.args.aspect == "slippi" else
                ["--true-widescreen=fit"] if self.args.aspect == "fit" else ["--true-widescreen=16:9"])
        cmd += extra
        if self.args.backend == "vulkan":
            # Vulkan keeps a start marker in its shader cache folder (two unfinished starts and the game
            # falls back to Direct3D 12). Parallel runs sharing the default ./shadercache read each
            # other's markers, so each run gets its own.
            # --shader-cache DIR (with --jobs 1): every run builds into one cache, as a packaging warm
            # run does (tools/vk_warm_cache.py). --vk-seed DIR: each run starts from a release's shipped
            # Vulkan cache (its SPIR-V and recipes), as a player's first session does.
            cache = Path(self.args.shader_cache).resolve() if self.args.shader_cache else d / "shadercache"
            if self.args.vk_seed and not self.args.shader_cache:
                seed, vk = Path(self.args.vk_seed), cache / "vulkan-v1"
                vk.mkdir(parents=True, exist_ok=True)
                for spv in seed.glob("*.spv"):
                    shutil.copy2(spv, vk / spv.name)
                shipped = seed / "vk_recipes.shipped.bin"
                shutil.copy2(shipped if shipped.is_file() else seed / "vk_recipes.bin", vk / "vk_recipes.shipped.bin")
            cmd += ["--shader-cache", str(cache)]
        if capture:
            cmd += ["--capture", str(d / "cap.ppm"), "--capture-frame", "0", "--capture-sim-frame", str(capture[0])]
            if capture[1] > 1:
                cmd += ["--capture-burst", str(capture[1])]
        (d / "command.txt").write_text(subprocess.list2cmdline(cmd))
        t0 = time.monotonic()
        try:
            with (d / "stdout.txt").open("w") as so:
                code = subprocess.run(cmd, cwd=self.cwd, env=env, stdout=so, stderr=subprocess.STDOUT,
                                      timeout=self.args.timeout, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0)).returncode
        except subprocess.TimeoutExpired:
            code = "timeout"
        log = (d / "game.log").read_text(errors="replace") if (d / "game.log").is_file() else ""
        out = (d / "stdout.txt").read_text(errors="replace") if (d / "stdout.txt").is_file() else ""
        lines = budget_lines(out) or budget_lines(log)
        return {"code": code, "log": log, "scenes": scenes(log), "dir": d, "seconds": round(time.monotonic() - t0, 1),
                "env": env_extra, "budget": lines}

    def settings_window(self, mode, png):
        d = self.work / mode / "settings_window"
        d.mkdir(parents=True, exist_ok=True)
        (d / "settings.ini").write_text(settings_text(mode, self.args.res, self.args.aspect) +
                                        "".join(kv.replace("=", " ", 1) + "\n" for kv in self.args.setting))
        env = {k: v for k, v in os.environ.items() if not k.startswith("MELEE_TEST_")}
        env["MELEE_TEST_SETTINGS_SHOT"] = str(d / "shot.bmp")
        cmd = [str(self.exe), "--settings-window", "--settings-path", str(d / "settings.ini"),
               "--log-file", str(d / "settings.log")]
        try:
            code = subprocess.run(cmd, cwd=self.cwd, env=env, timeout=60, stdout=subprocess.DEVNULL,
                                  stderr=subprocess.DEVNULL, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0)).returncode
        except subprocess.TimeoutExpired:
            code = "timeout"
        if (d / "shot.bmp").is_file():
            with Image.open(d / "shot.bmp") as im:
                im.convert("RGB").save(png)
            return True, code
        return False, code


def resolve_anchor(anchor, offset, probe):
    sc = probe["scenes"]
    if anchor == "abs":
        return offset
    if anchor.startswith("ev:"):
        at = find_event(probe.get("budget", []), anchor[3:])
        return None if at is None else at + offset
    if anchor.startswith("env:"):
        base = next((f for s, f in sc if s == "02:00"), None)
        rel = probe["env"].get(anchor[4:])
        return None if base is None or rel is None else base + int(rel) + offset
    after = anchor.startswith("+")
    key = anchor.lstrip("+")
    for i, (s, f) in enumerate(sc):
        if s == key:
            if not after:
                return f + offset
            return sc[i + 1][1] + offset if i + 1 < len(sc) else None
    return None


# ------------------------------------------------------------------------------------------------
# Images
# ------------------------------------------------------------------------------------------------
def font(size):
    for name in ("segoeui.ttf", "arial.ttf", "DejaVuSans.ttf"):
        try:
            return ImageFont.truetype(name, size)
        except OSError:
            continue
    return ImageFont.load_default()


def thumb(path, w):
    with Image.open(path) as im:
        im = im.convert("RGB")
        return im.resize((w, max(1, round(im.height * w / im.width))), Image.LANCZOS)


def label_sheet(cells, cols, cell_w, title, dest):
    """cells: list of (label, path or None). Writes a labelled grid."""
    f, ft = font(15), font(22)
    imgs = [(lab, thumb(p, cell_w) if p and Path(p).is_file() else None) for lab, p in cells]
    cell_h = max([im.height for _, im in imgs if im] or [round(cell_w * 0.75)])
    lab_h, pad = 24, 10
    rows = (len(imgs) + cols - 1) // cols
    sheet = Image.new("RGB", (cols * (cell_w + pad) + pad, 44 + rows * (cell_h + lab_h + pad) + pad), (16, 18, 24))
    d = ImageDraw.Draw(sheet)
    d.text((pad, 10), title, fill=(240, 240, 245), font=ft)
    for i, (lab, im) in enumerate(imgs):
        x = pad + (i % cols) * (cell_w + pad)
        y = 44 + (i // cols) * (cell_h + lab_h + pad)
        d.text((x, y + 3), lab, fill=(200, 210, 230), font=f)
        if im:
            sheet.paste(im, (x, y + lab_h))
        else:
            d.rectangle([x, y + lab_h, x + cell_w - 1, y + lab_h + cell_h - 1], outline=(120, 60, 60))
            d.text((x + 10, y + lab_h + 10), "missing", fill=(220, 120, 120), font=f)
    sheet.save(dest)


def filmstrip(frames, dest, gif=None, width=320, labels=None, per_row=12):
    """Frames in rows of `per_row` (60 Hz: one row is 200 ms), each labelled (f0 = the trigger)."""
    ims = [thumb(p, width) for p in frames]
    if not ims:
        return
    f = font(14)
    rows = (len(ims) + per_row - 1) // per_row
    cols = min(per_row, len(ims))
    cell_h = ims[0].height + 22
    strip = Image.new("RGB", (cols * (width + 4) + 4, rows * cell_h + 4), (16, 18, 24))
    d = ImageDraw.Draw(strip)
    for i, im in enumerate(ims):
        x, y = 4 + (i % per_row) * (width + 4), 4 + (i // per_row) * cell_h
        strip.paste(im, (x, y + 18))
        lab = labels[i] if labels else Path(frames[i]).stem.split("_")[-1]
        d.text((x + 4, y + 1), lab, fill=(255, 214, 10) if lab == "f0" else (220, 220, 230), font=f)
    strip.save(dest)
    if gif:
        full = [Image.open(p).convert("RGB").resize((960, round(960 * ims[0].height / width))) for p in frames]
        full[0].save(gif, save_all=True, append_images=full[1:], duration=17, loop=0)


# ------------------------------------------------------------------------------------------------
# Compare
# ------------------------------------------------------------------------------------------------
def compare(a, b, out):
    a, b = Path(a), Path(b)
    out = Path(out) if out else b / ("compare_vs_" + a.name)
    out.mkdir(parents=True, exist_ok=True)
    rows, report = [], []
    names = sorted({p.relative_to(a).as_posix() for p in a.rglob("*.png")
                    if "_work" not in p.parts and "frames" not in p.parts and "compare" not in p.name and "sheet" not in p.name
                    and "filmstrip" not in p.name})
    for rel in names:
        pa, pb = a / rel, b / rel
        if not pb.is_file():
            report.append({"file": rel, "status": "missing in B"})
            continue
        with Image.open(pa) as ia, Image.open(pb) as ib:
            ia, ib = ia.convert("RGB"), ib.convert("RGB")
            if ia.size != ib.size:
                ib = ib.resize(ia.size)
            diff = ImageChops.difference(ia, ib)
            gray = diff.convert("L")
            hist = gray.histogram()
            changed = sum(hist[16:]) / (ia.width * ia.height)
            heat = Image.merge("RGB", (gray.point(lambda v: min(255, v * 4)), gray.point(lambda v: 0), gray.point(lambda v: 0)))
            w = 640
            h = round(ia.height * w / ia.width)
            row = Image.new("RGB", (3 * w + 16, h), (16, 18, 24))
            for k, im in enumerate((ia, ib, Image.blend(ia, heat, 0.6))):
                row.paste(im.resize((w, h)), (k * (w + 8), 0))
            dest = out / rel.replace("/", "__")
            row.save(dest)
            rows.append(("%s  (%.2f%% px changed)" % (rel, 100 * changed), dest))
            report.append({"file": rel, "changed_fraction": round(changed, 5), "sheet": dest.name})
    label_sheet(rows, 1, 3 * 640 + 16, "A: %s | B: %s | diff over A" % (a, b), out / "compare_sheet.png")
    (out / "compare.json").write_text(json.dumps(report, indent=2))
    print("compare: %d images, sheet %s" % (len(rows), out / "compare_sheet.png"))
    for r in report:
        if r.get("changed_fraction", 0) > 0.002 or "status" in r:
            print("  %-40s %s" % (r["file"], r.get("status") or "%.2f%% changed" % (100 * r["changed_fraction"])))


# ------------------------------------------------------------------------------------------------
def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", type=Path, help="output folder (default captures/rui/<timestamp>)")
    ap.add_argument("--surfaces", help="comma-separated shot ids or prefixes (see --list); default all but slow ones")
    ap.add_argument("--all", action="store_true", help="include slow shots (hud_low_time)")
    ap.add_argument("--rui", choices=["on", "off", "both"], default="both")
    ap.add_argument("--res", default="1920x1080")
    ap.add_argument("--aspect", choices=["4:3", "16:9", "fit", "slippi", "auto"], default="4:3",
                    help="4:3 gutters, True widescreen 16:9, 'fit' (True widescreen at the window's shape), "
                         "'slippi' (the Slippi 16:9 code, --widescreen), or 'auto' (a new player's default: "
                         "Melee's own 73:60 picture, narrower than 4:3)")
    ap.add_argument("--backend", choices=["d3d12", "vulkan", "d3d11"], default="d3d12",
                    help="graphics backend of the captured runs (the overlay's dynamic fonts need each one)")
    ap.add_argument("--stage", choices=sorted(STAGE_VARIANTS),
                    help="play every match route on this stage instead of Battlefield (e.g. ys, dl, fod)")
    ap.add_argument("--msaa", type=int, choices=[1, 2, 4, 8], help="multisampling of the captured runs (default: the settings' own)")
    ap.add_argument("--shader-cache", help="Vulkan: one shader cache folder for every run (use with --jobs 1)")
    ap.add_argument("--vk-seed", help="Vulkan: seed each run's cache from this folder (*.spv and vk_recipes[.shipped].bin)")
    ap.add_argument("--exe", type=Path)
    ap.add_argument("--setting", action="append", default=[], metavar="KEY=VALUE",
                    help="add a settings line to every run, after the harness's own (it wins); repeatable")
    ap.add_argument("--package", action="store_true",
                    help="--exe is in a release folder: run from its copy (cwd there) so the package's own assets are used")
    ap.add_argument("--iso", type=Path)
    ap.add_argument("--jobs", type=int, default=max(2, min(10, (os.cpu_count() or 4) // 2)))
    ap.add_argument("--timeout", type=int, default=300, help="seconds per game run")
    ap.add_argument("--burst", default="36:1", help="burst frames:step (default 36 frames at 60 Hz, every frame kept)")
    ap.add_argument("--no-gif", action="store_true")
    ap.add_argument("--keep-work", action="store_true", help="keep per-run logs, scripts and raw PPMs")
    ap.add_argument("--list", action="store_true")
    ap.add_argument("--compare", nargs=2, metavar=("A", "B"))
    args = ap.parse_args()

    if args.list:
        for sh in SHOTS:
            print("%-26s %-6s %s%s" % (shot_id(sh), sh[6], sh[7], "  (slow, opt-in)" if shot_id(sh) in DEFAULT_SKIP else ""))
        return 0
    if args.compare:
        compare(args.compare[0], args.compare[1], args.out)
        return 0
    if args.stage:
        os.environ["RUI_CAPTURE_STAGE"] = args.stage
    if not re.fullmatch(r"\d{3,5}x\d{3,5}", args.res):
        ap.error("--res must look like 1920x1080")
    exe = args.exe or next((p for p in EXE_CANDIDATES if p.is_file()), None)
    if not exe or not Path(exe).is_file():
        ap.error("melee_source.exe not found; build it (docs/build-source-port.md) or pass --exe")
    exe = Path(exe).resolve()
    args.iso = find_iso(args.iso)
    if not args.iso:
        ap.error("cannot find the Melee ISO; pass --iso or set MELEE_ISO")
    gcc_dll = ROOT / "build-sourceport-gcc/melee_game.dll"
    if gcc_dll.is_file() and (exe.parent / "melee_game.dll").is_file() and \
            gcc_dll.stat().st_mtime > (exe.parent / "melee_game.dll").stat().st_mtime + 1:
        print("warning: build-sourceport-gcc/melee_game.dll is newer than the one beside %s (copy it over)" % exe.name)

    stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
    out = (args.out or ROOT / "captures/rui" / stamp).resolve()
    out.mkdir(parents=True, exist_ok=True)
    burst_n, burst_step = (int(v) for v in args.burst.split(":"))

    wanted = [s for s in SHOTS]
    if args.surfaces:
        keys = [k.strip() for k in args.surfaces.split(",") if k.strip()]
        wanted = [s for s in SHOTS if any(shot_id(s) == k or shot_id(s).startswith(k) for k in keys)]
        if not wanted:
            ap.error("no shot matches --surfaces (see --list)")
    elif not args.all:
        wanted = [s for s in SHOTS if shot_id(s) not in DEFAULT_SKIP]
    else:
        wanted = [s for s in SHOTS if s[0] != "train_ref"]   # the vanilla reference only by name
    modes = ["rui", "vanilla"] if args.rui == "both" else [MODES[args.rui]]

    t_start = time.monotonic()
    print("rui_capture: %d shots x %s -> %s" % (len(wanted), "/".join(modes), out))
    print("  exe %s (built %s)" % (exe, datetime.datetime.fromtimestamp(exe.stat().st_mtime).strftime("%Y-%m-%d %H:%M")))
    bin_exe = snapshot_bin(exe, out / "_bin")
    runner = Runner(args, out, bin_exe)

    # Pass 1: one probe per (mode, route, variant) for the scene timeline.
    probes_needed = sorted({(m, s[2], s[3]) for m in modes for s in wanted if s[2]})
    probes = {}
    with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
        futs = {}
        for m, route, variant in probes_needed:
            frames = ROUTES[route](m, variant)[3]
            futs[pool.submit(runner.run, "probe_%s_%s" % (route, variant), m, route, variant, frames)] = (m, route, variant)
        for fu in concurrent.futures.as_completed(futs):
            probes[futs[fu]] = fu.result()
    print("  probes: %d runs in %.0f s" % (len(probes), time.monotonic() - t_start))

    # Pass 2: the captures.
    jobs = []
    for m in modes:
        (out / m).mkdir(exist_ok=True)
        for sh in wanted:
            jobs.append((m, sh))
    records = []

    def capture(m, sh):
        sid = shot_id(sh)
        name, state, route, variant, anchor, offset, kind, desc = sh
        rec = {"id": sid, "mode": m, "surface": name, "state": state, "kind": kind, "description": desc}
        if kind == "window":
            ok, code = runner.settings_window(m, out / m / (sid + ".png"))
            rec.update(file="%s/%s.png" % (m, sid) if ok else None, exit=code)
            if not ok:
                rec["why"] = "settings window shot not written"
            return rec
        probe = probes[(m, route, variant)]
        frame = resolve_anchor(anchor, offset, probe)
        rec.update(route="%s/%s" % (route, variant), anchor=anchor, offset=offset, probe_scenes=probe["scenes"])
        if frame is None:
            rec.update(file=None, why="anchor %s never reached in the probe run (scenes %s)" % (anchor, probe["scenes"]))
            return rec
        count = burst_n if kind == "burst" else 1
        r = runner.run(sid, m, route, variant, frame + count + 20, (frame, count))
        rec.update(sim_frame=frame, exit=r["code"], seconds=r["seconds"])
        rec["budget"] = budget_summary(r.get("budget", []), frame, frame + max(count, 20))
        if r["scenes"][:len(probe["scenes"])] != probe["scenes"][:len(r["scenes"])]:
            rec["warning"] = "scene timing differs from the probe: %s" % r["scenes"]
        scene_now = [s for s, f in r["scenes"] if f <= frame]
        rec["scene_at_capture"] = scene_now[-1] if scene_now else None
        if kind == "still":
            ppm = r["dir"] / "cap.ppm"
            if ppm.is_file():
                with Image.open(ppm) as im:
                    im.convert("RGB").save(out / m / (sid + ".png"))
                rec["file"] = "%s/%s.png" % (m, sid)
            else:
                rec.update(file=None, why="no capture written (exit %s)" % r["code"])
        else:
            raw = sorted(r["dir"].glob("cap_*.ppm"))
            keep = raw[::burst_step]
            fdir = out / m / "frames" / sid
            fdir.mkdir(parents=True, exist_ok=True)
            pngs = []
            for i, p in enumerate(keep):
                dest = fdir / ("%s_%02d.png" % (sid, i))
                with Image.open(p) as im:
                    im.convert("RGB").save(dest)
                pngs.append(dest)
            if pngs:
                labels = None
                if anchor.startswith("ev:"):
                    labels = ["f%d" % (offset + i * burst_step) for i in range(len(pngs))]
                filmstrip(pngs, out / m / (sid + ".png"), None if args.no_gif else out / m / (sid + ".gif"), labels=labels)
                rec.update(file="%s/%s.png" % (m, sid), frames=[p.relative_to(out).as_posix() for p in pngs],
                           gif=None if args.no_gif else "%s/%s.gif" % (m, sid), spacing_frames=burst_step)
            else:
                rec.update(file=None, why="burst wrote no frames (exit %s)" % r["code"])
        if not args.keep_work:
            for p in r["dir"].glob("*.ppm"):
                p.unlink()
        return rec

    with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
        futs = [pool.submit(capture, m, sh) for m, sh in jobs]
        for fu in concurrent.futures.as_completed(futs):
            rec = fu.result()
            records.append(rec)
            print("  %-8s %-26s %s" % (rec["mode"], rec["id"], rec.get("file") or "MISSED: " + rec.get("why", "?")))

    order = {shot_id(s): i for i, s in enumerate(SHOTS)}
    records.sort(key=lambda r: (order[r["id"]], r["mode"]))
    wall = time.monotonic() - t_start

    # Sheets: still shots side by side per mode; bursts on their own sheet.
    stills = [s for s in wanted if s[6] != "burst"]
    cells = []
    for sh in stills:
        for m in modes:
            f = out / m / (shot_id(sh) + ".png")
            cells.append(("%s  [%s]" % (shot_id(sh), m), f if f.is_file() else None))
    label_sheet(cells, 2 * len(modes) if len(modes) > 1 else 4, 480,
                "Redesigned UI captures  %s  %s %s" % (stamp, args.res, args.aspect), out / "contact_sheet.png")
    bursts = [s for s in wanted if s[6] == "burst"]
    if bursts:
        cells = [("%s  [%s]" % (shot_id(s), m), out / m / (shot_id(s) + ".png")) for s in bursts for m in modes]
        label_sheet(cells, 1, 1900, "Motion bursts (%s)" % ("60 Hz, every frame" if burst_step == 1 else
                                                             "every %d frames" % burst_step), out / "bursts_sheet.png")
    # Principle 3 is judged in grayscale.
    if (out / "contact_sheet.png").is_file():
        with Image.open(out / "contact_sheet.png") as im:
            im.convert("L").save(out / "contact_sheet_gray.png")
    # The legibility matrix: stages down, damage across, one sheet per layout.
    for kind, title in (("mx4", "four idle humans"), ("mx2", "the 1v1 console")):
        for m in modes:
            cells = []
            for stg in STAGE_VARIANTS:
                for pct in MATRIX_DAMAGE:
                    f = out / m / ("%s_%s_%d.png" % (kind, stg, pct))
                    cells.append(("%s  %d%%" % (stg, pct), f if f.is_file() else None))
            if any(c[1] for c in cells):
                label_sheet(cells, len(MATRIX_DAMAGE), 600, "Legibility matrix: %s, 0 / 60 / 120 / 180%%" % title,
                            out / ("matrix_%s_%s.png" % ("four" if kind == "mx4" else "console", m)))

    index = {"generated": stamp, "exe": str(exe), "exe_built": datetime.datetime.fromtimestamp(exe.stat().st_mtime).isoformat(),
             "iso": "(user's disc, read-only)", "res": args.res, "aspect": args.aspect, "modes": modes,
             "wall_seconds": round(wall, 1), "contact_sheet": "contact_sheet.png",
             "bursts_sheet": "bursts_sheet.png" if bursts else None, "shots": records}
    for r in records:
        r.pop("probe_scenes", None)
    (out / "index.json").write_text(json.dumps(index, indent=2))
    md = ["# Redesigned UI captures %s" % stamp, "",
          "Resolution %s, aspect %s, modes %s, %.0f s wall. Contact sheet: `contact_sheet.png`%s." %
          (args.res, args.aspect, ", ".join(modes), wall, ", bursts: `bursts_sheet.png`" if bursts else ""), "",
          "Budget (DIRECTION.md section 5): overlay CPU time and vertices over the captured frames (and 20 after a still).",
          "Targets: match HUD under 0.15 ms and 3k vertices; any screen under 0.5 ms and 15k.", "",
          "Match max: the largest over the match frames only (a burst that starts on the stage select also holds that frame).", "",
          "| shot | mode | file | state shown | ms mean / max | match max | vertices mean / max | notes |",
          "|---|---|---|---|---|---|---|---|"]
    for r in records:
        b = r.get("budget")
        md.append("| %s | %s | %s | %s | %s | %s | %s | %s |" % (
            r["id"], r["mode"], "`%s`" % r["file"] if r.get("file") else "missed", r["description"],
            "%.3f / %.3f" % (b["ms_mean"], b["ms_max"]) if b else "",
            "%.3f" % b["ms_match_max"] if b and b.get("ms_match_max") is not None else "",
            "%d / %d" % (b["vtx_mean"], b["vtx_max"]) if b else "",
            r.get("why") or r.get("warning") or ("sim frame %s, scene %s" % (r.get("sim_frame"), r.get("scene_at_capture"))
                                                 if r.get("sim_frame") is not None else "")))
    (out / "index.md").write_text("\n".join(md) + "\n", encoding="utf-8")
    # Every frame of every run (DIRECTION.md section 9; review round 4, F19), linked from index.md.
    try:
        import rui_measure
        b = rui_measure.budget_report(out)
        rui_measure.link_index(out)
        print("budget: %d runs, %d match frames, %d scored event frames -> %s" %
              (b["runs"], b["match_frames"], len(b["scored"]), out / "budget.md"))
    except Exception as e:   # the captures stand without it
        print("budget report failed: %s" % e)
    if not args.keep_work:
        shutil.rmtree(out / "_bin", ignore_errors=True)
    got = sum(1 for r in records if r.get("file"))
    print("done: %d/%d captured in %.0f s -> %s" % (got, len(records), wall, out))
    return 0 if got == len(records) else 1


if __name__ == "__main__":
    raise SystemExit(main())
