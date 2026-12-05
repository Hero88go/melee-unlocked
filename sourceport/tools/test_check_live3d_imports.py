#!/usr/bin/env python3
"""Unit test for check_live3d_imports.py (live-3d.md section 5, rule 11), and the checked-in list
itself: no simulation entry point may ever be on it.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import re
import sys
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import check_live3d_imports as c  # noqa: E402

LIST = HERE.parent / "game" / "shim" / "mu_live3d.imports"
# Rule 1 and 2 of section 5: what the module must never call, by prefix.
FORBIDDEN = re.compile(r"^(Fighter_|Player_|Stage_|Ground_|Camera_|Item_|it_|ef[A-Z_]|efLib_|efAsync_|lbAudioAx_|"
                       r"HSD_Rand[^S]|HSD_Randi|HSD_Randf|lbDvd_|lbArchive_|gm_.*Rand|ftCo_|ftCommon_)")


class CheckTest(unittest.TestCase):
    def test_extra_symbol_fails(self):
        extra, unused = c.check({"HSD_JObjAnimAll", "Player_GetPlayerSlotType"}, {"HSD_JObjAnimAll"})
        self.assertEqual(extra, ["Player_GetPlayerSlotType"])
        self.assertEqual(unused, [])

    def test_one_leading_underscore_at_most(self):
        extra, _ = c.check({"_GXCopyTex", "__assert"}, {"GXCopyTex", "assert"})
        self.assertEqual(extra, ["__assert"])

    def test_unused_is_only_reported(self):
        extra, unused = c.check({"HSD_JObjAnimAll"}, {"HSD_JObjAnimAll", "GXCopyTex"})
        self.assertEqual(extra, [])
        self.assertEqual(unused, ["GXCopyTex"])

    def test_list_has_no_simulation_entry_point(self):
        names = c.read_list(LIST)
        self.assertIn("ftParts_8007487C", names)
        self.assertIn("HSD_RandSeedPtr", names)   # read, and restored if changed (rule 2)
        bad = sorted(n for n in names if FORBIDDEN.match(n))
        self.assertEqual(bad, [], "simulation symbols on the live 3D allow-list")


if __name__ == "__main__":
    unittest.main()
