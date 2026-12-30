"""A Pro AI that is out in teams takes a teammate's stock: Start from an online seat, the stock rule's own question
for a CPU slot in VS Mode. Only with two or more to share, never in a free-for-all, and the wait outlives rollbacks."""
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[2]


class ProTakesStockTest(unittest.TestCase):
    def setUp(self):
        self.shim = (ROOT / 'sourceport/game/shim/mu_practice_cpu.c').read_text(encoding='utf-8')
        self.patch = (ROOT / 'sourceport/patches/melee-native.patch').read_text(encoding='utf-8', errors='replace')

    def body(self, start):
        return self.shim.split(start, 1)[1].split('\n}\n', 1)[0]

    def test_only_a_stock_a_teammate_can_spare(self):
        rule = self.body('static int proai_stock_to_take(int port)\n{')
        self.assertIn('if (!gm_8016B168() || mu_teams_ffa_rule()) return 0;', rule)
        self.assertIn('Player_GetStocks(port) != 0) return 0;', rule)
        self.assertIn('Player_GetTeam(k) == Player_GetTeam(port)', rule)
        self.assertIn('Player_GetStocks(k) > 1', rule)

    def test_the_online_seat_presses_start_alone(self):
        pad = self.body('int mu_proai_seat_pad(int port, int pro, PADStatus* out)\n{')
        self.assertIn('out->button = 0x1000;', pad)
        self.assertIn('& 0x0F7Fu', pad)                      # the model itself still never presses Start
        self.assertIn('now - out_since[port] - PROAI_OUT_WAIT', pad)   # frames of the match, not pads sent
        self.assertLess(pad.index('proai_stock_to_take(port)'), pad.index('Player_GetEntity(port)'))

    def test_the_cpu_slot_is_asked_after_replays_and_free_for_all(self):
        local = self.body('int mu_proai_takes_stock(int port)\n{')
        self.assertIn('!vs_pro_allowed()', local)            # never online, never in a replay
        ffa = self.patch.index('+        if (mu_teams_ffa_rule()) {')
        replay = self.patch.index('+            var_r0_2 = mu_replay_stock_steal(temp_r3_2);')
        ask = self.patch.index('+        } else if (mu_proai_takes_stock(i)) {')
        self.assertTrue(ffa < replay < ask)


if __name__ == '__main__':
    unittest.main()
