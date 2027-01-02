"""Custom stages and their recordings: a stage never reads a hitbox the game has not placed yet, and a replay recorded
with 1.1.17 to 1.1.24 is handed to the stage code of then (sourceport/game/mexstages/stagebuilder_v1)."""
from pathlib import Path
import re
import unittest

STAGES = Path(__file__).resolve().parents[2] / "sourceport/game/mexstages"


def read(name):
    return (STAGES / name).read_text(encoding="utf-8")


class Recordings(unittest.TestCase):
    def test_a_hitbox_counts_once_it_is_placed(self):
        code = read("stagebuilder/mu_gr_stagebuilder.c")
        loop = code[code.index("sn->hitbox_count = 0;"):code.index("sn->slot = sb_fighter_slot(fp);")]
        self.assertIn("hc->state != HitCapsule_Disabled && hc->state != HitCapsule_Enabled", loop)

    def test_an_older_recording_gets_its_own_stage_code(self):
        code = read("stagebuilder/mu_gr_stagebuilder.c")
        attach = code[code.index("static void sb_attach_common("):]
        hand_over = attach[:attach.index("GObj_Create(")]
        self.assertIn("if (s_play_path[0] && s_play_legacy) {", hand_over)
        self.assertLess(hand_over.index("sb1_play_begin(s_play_path);"), hand_over.index("sb1_attach_runtime_host("))
        replay = read("stagebuilder_fork/sb_replay.c")
        self.assertIn("const int first = info[SB_RP_AT + 2] == 1;", replay)
        self.assertLess(replay.index("sb_play_begin(path);"), replay.index("sb_play_legacy(first);"))

    def test_the_two_copies_share_no_name(self):
        names = dict(re.findall(r"^#define (sb_\w+) (sb1_\w+)$", read("stagebuilder_v1/sb_v1_names.h"), re.M))
        self.assertGreater(len(names), 40)
        for file in ("gr_stagebuilder.c", "mu_gr_stagebuilder.c", "sb_editor.c", "sb_live_pool.c"):
            code = read("stagebuilder_v1/" + file)
            self.assertTrue(code.startswith('#include "sb_v1_names.h"\n'), file)
            self.assertNotIn("\nconst MuGrStage ", code)   # one stage called Stage Builder, the present one
            for name in re.findall(r"^(?:void|int|bool|float|uint8_t|uint16_t|uint32_t|const char\*) (sb_(?!crt_)\w+)\([^;]*\) \{", code, re.M):
                self.assertIn(name, names, file)


if __name__ == "__main__":
    unittest.main()
