#!/usr/bin/env python3
"""The live 3D fighter's import list is the rule (docs/redesigned-ui/live-3d.md section 5, rule 11).

shim/mu_live3d.c may link against exactly the symbols in shim/mu_live3d.imports: the HSD, GX and OS
calls it uses, the shim's own helpers, and the few game symbols the rule names. Any other undefined
symbol in its object (a Fighter_, Player_, Stage_, Item_, effect, sound, random-number or lbDvd call,
say) fails the build. Run by the melee_game target before it links:

    check_live3d_imports.py --nm <nm> --object <mu_live3d.c.obj> --list <mu_live3d.imports>

A symbol on the list that the object no longer uses is only reported: the list may be trimmed by hand.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import subprocess
import sys
from pathlib import Path


def read_list(path):
    names = set()
    for line in Path(path).read_text(encoding="utf-8").splitlines():
        line = line.split("#", 1)[0].strip()
        if line:
            names.add(line)
    return names


def undefined_symbols(nm, obj):
    out = subprocess.run([nm, "-u", str(obj)], capture_output=True, text=True, check=True).stdout
    names = set()
    for line in out.splitlines():
        parts = line.split()
        if parts:
            name = parts[-1]
            # PE/COFF objects from MinGW have no leading underscore on x64; strip one if a toolchain adds it.
            names.add(name)
    return names


def check(undefined, allowed):
    """Returns (extra, unused): symbols outside the list, and listed symbols the object does not use."""
    # One leading underscore at most (a toolchain's prefix): "__assert" is not "assert" (review P10).
    extra = sorted(name for name in undefined if name not in allowed and
                   not (name.startswith("_") and name[1:] in allowed))
    unused = sorted(name for name in allowed if name not in undefined and "_" + name not in undefined)
    return extra, unused


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--nm", required=True)
    ap.add_argument("--object", required=True)
    ap.add_argument("--list", required=True)
    a = ap.parse_args(argv)
    extra, unused = check(undefined_symbols(a.nm, a.object), read_list(a.list))
    for name in unused:
        print("check_live3d_imports: listed but not used: %s" % name)
    if extra:
        print("check_live3d_imports: %s links against symbols outside %s (live-3d.md 5.11):" % (a.object, a.list),
              file=sys.stderr)
        for name in extra:
            print("  %s" % name, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
