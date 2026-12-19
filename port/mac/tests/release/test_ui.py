"""Guard wiring that a hidden update probe cannot exercise by clicking a window."""
# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import unittest

LAUNCHER = Path(__file__).resolve().parents[2]/'launcher'
QT = LAUNCHER.parents[1]/'linux/launcher/qt'


class NativePresentation(unittest.TestCase):
    def test_both_styles_share_the_same_presenters(self):
        source = (LAUNCHER/'App.swift').read_text()
        shared = source.split('struct StyleRoot: View {', 1)[1].split('struct ContentView:', 1)[0]
        self.assertIn('BrawlRoot()', shared)
        self.assertIn('ContentView()', shared)
        for key in ('showCrashPrompt', 'showUpdatePrompt', 'showWhatsNew'):
            self.assertEqual(shared.count('isPresented: $store.'+key), 1)
        self.assertIn('Core.act("update_install")', shared)
        self.assertIn('Core.act("auto_update", ["b": true])', shared)
        self.assertIn('Button(L("Not now"), role: .cancel) {}', shared)
        self.assertIn('Core.act("auto_update", ["b": $0])', (LAUNCHER/'Pages.swift').read_text())

    def test_hidden_capture_never_orders_a_window(self):
        capture = (LAUNCHER/'App.swift').read_text().split('enum Screenshots {', 1)[1]
        self.assertIn('setActivationPolicy(.prohibited)', capture)
        self.assertIn('precondition(!window.isVisible)', capture)
        self.assertNotIn('MELEE_LAUNCHER_TEST_VISIBLE', capture)
        for action in ('orderFront', 'orderWindow', 'makeKeyAndOrderFront', '.activate('):
            self.assertNotIn(action, capture)

    def test_hidden_capture_cannot_start_qt(self):
        main = (LAUNCHER/'main.swift').read_text()
        self.assertIn('let captureFlags = ["--screenshot-pages", "--tag-frames"]', main)
        self.assertRegex(main, r'if !capturing && !arguments.contains\("--mac-style"\) && '
                               r'!arguments.contains\("--brawl-native"\) &&\s+iniSaysWindowsStyle\(\) '
                               r'\{ startWindowsStyle\(\) \}')

    def test_first_lobby_asks_before_creating(self):
        for file in ('LobbyViews.swift', 'BrawlNative.swift'):
            native = (LAUNCHER/file).read_text()
            self.assertIn('CreateRoomButton()', native)
            self.assertNotIn('Core.act("create_room",', native)
        qt = (QT/'MainWindow.cpp').read_text()
        self.assertIn('case skin::A_CREATE:\n#ifdef __APPLE__\n      dialogs::create_room(this);', qt)
        self.assertEqual(qt.count('if (!ready_to_play(this)) break;'), 2)

    def test_room_dispatch_preserves_identity_and_mode(self):
        native = (LAUNCHER/'LobbyViews.swift').read_text()
        self.assertIn('Core.act("room_join", ["s": r["code"].s, "mode": r["native_mode"].s, "b": r["in_game"].b])', native)
        chat = (LAUNCHER/'ChatViews.swift').read_text()
        self.assertIn('for row in RoomRow.list(store.lobby["rooms"].a)', chat)
        self.assertIn('RoomButton(r: room)', chat)
        self.assertEqual(sum(p.read_text().count('Core.act("room_join"') for p in LAUNCHER.glob('*.swift')), 1)
        qt = (QT/'MainWindow.cpp').read_text()
        self.assertIn('core::yglobby::join_room(s.lobby.rooms[size_t(arg)])', qt)
        core = (QT.parent/'core/yglobby_core.cpp').read_text()
        route = core.split('void join_room(const Room& shown)', 1)[1].split('#else', 1)[0]
        self.assertIn('mac_room::select(current().rooms, shown, &room)', route)
        self.assertIn('yg::watch(in::wide(room.code))', route)
        self.assertIn('join_party_code(room.code,', route)
        self.assertIn('join_text(room.code)', route)
        self.assertIn('if (yg::room_locked(code))', core)

    def test_qt_first_run_and_update_controls(self):
        dialogs = (QT/'Dialogs.cpp').read_text()
        self.assertIn('#ifndef __APPLE__\n  } else if (desktop_entry::offer_due())', dialogs)
        self.assertIn('QApplication::activeModalWidget()', dialogs)
        self.assertIn('automatic->setChecked(core::versions::auto_update())', dialogs)
        window = (QT/'MainWindow.cpp').read_text()
        self.assertIn('case pages::G_AUTO_UPDATE: core::versions::set_auto_update(!core::versions::auto_update())', window)
        self.assertIn('swift_chat::settings(&dialog)', window)
        model = (LAUNCHER/'Core.swift').read_text()
        self.assertIn('if app["options"]["lobby_beta"].b, let l = take("lobby", &lobbyText)', model)

    def test_translation_requires_a_public_line_choice(self):
        source = (LAUNCHER/'ChatViews.swift').read_text()
        public = source.split('struct ChatLineView: View', 1)[1].split('struct LineHead: View', 1)[0]
        self.assertIn('Button(L("Translate")) { translation.select(line, in: store.lobby) }', public)
        self.assertIn('get: { !translation.text.isEmpty }', public)
        self.assertIn('text: translation.text)', public)
        self.assertEqual(source.count('.translationPresentation('), 1)
        self.assertEqual(source.count('translation.select('), 1)
        self.assertNotIn('.translationTask(', source)
        private = source.split('struct PartyFeed: View', 1)[1].split('struct Composer:', 1)[0]
        self.assertNotIn('translation', private)

    def test_party_banner_and_live_filters(self):
        lobby = (LAUNCHER/'LobbyViews.swift').read_text()
        self.assertIn('InviteBanner()', lobby)
        self.assertIn('if !rail { InviteBanner(compact: true) }', (LAUNCHER/'Embed.swift').read_text())
        self.assertIn('guard !SettingsStore.shared.muteInvites,', lobby)
        self.assertIn('PartyInvitation.latest(store.lobby, answered: store.answeredInvites)?.key == invite.key', lobby)
        self.assertIn('if accepting { join(invite.key.code, invite.name) }', lobby)
        self.assertIn('Core.act("party_code", ["s": code, "from": name])', lobby)
        self.assertIn('live = Self.matches(l, category: category, search: search)', lobby)
        window = (QT/'MainWindow.cpp').read_text()
        self.assertIn('if (s.nav == 1) canvas_->filter_matches(s.lobby)', window)
        self.assertIn('core::yglobby::watch(s.lobby.live[size_t(arg)].code)', window)


if __name__ == '__main__':
    unittest.main()
