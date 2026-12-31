"""The Z panel on a player's own door: the game moves the cursor over its rows (mu_slippi_menu.c) and the program draws them
(chat_overlay.cpp). 12-08 to 1.1.23 the program drew "Sit out & watch" over the last setting's row, so a press on it flipped
Wall Jump, or buzzed. Both must count the same rows, and the last one must sit the player out."""
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[2]


class PanelRowsTest(unittest.TestCase):
    def setUp(self):
        self.game = (ROOT / 'sourceport/game/shim/mu_slippi_menu.c').read_text(encoding='utf-8')
        self.host = (ROOT / 'port/runtime/gx/chat_overlay.cpp').read_text(encoding='utf-8')

    def test_same_rows_and_the_last_sits_out(self):
        drawn = re.search(r'const int row_count = f\.own_room_options \? (\d+) : (\d+), shown = 5;', self.host)
        moved = re.search(r'lobby\.menu_kind == 1 \? \(personal \? (\d+) : (\d+)\)', self.game)
        sits = re.search(r'lobby\.menu_own && lobby\.menu_row == \(personal \? (\d+) : (\d+)\)\)', self.game)
        self.assertTrue(drawn and moved and sits)
        self.assertEqual(drawn.groups(), moved.groups())
        self.assertEqual([int(n) - 1 for n in moved.groups()], [int(n) for n in sits.groups()])
        body = self.game[sits.end():].split('else if (lobby.menu_own)', 1)[0]
        self.assertIn('MU_LOBBY_OP_SIT_OUT', body)

    def test_every_setting_has_its_own_row(self):
        labels = self.host.split('const char* const labels[] = {', 1)[1].split('};', 1)[0]
        for name in ('"Profile"', '"Rumble"', '"Rivals Wall Jump"', '"Sit out & watch"'):
            self.assertIn(name, labels)
        self.assertIn('const int item = r == row_count - 1 ? 8 : r;', self.host)   # the last row is label 8, the others their own


if __name__ == '__main__':
    unittest.main()
