"""Linux launcher process and report wiring."""
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[2]


def source(path):
    return (ROOT / path).read_text(encoding="utf-8-sig").replace("\r\n", "\n")


def body(text, marker):
    start = text.index("{", text.index(marker))
    depth = 1
    end = start + 1
    while depth:
        depth += (text[end] == "{") - (text[end] == "}")
        end += 1
    return text[start + 1:end - 1]


class LinuxLauncherWiring(unittest.TestCase):
    def test_running_anywhere_matches_the_install_tree_not_only_its_top_folder(self):
        core = source("port/linux/launcher/core/launcher_core.cpp")
        running = body(core, "bool running_anywhere(bool same_folder)")
        self.assertIn("std::string root = folder.string();", running)
        self.assertIn("root.back() != '/'", running)
        self.assertIn("exe.string().rfind(root, 0) == 0", running)
        self.assertNotIn("exe.parent_path() == folder", running)

    def test_send_report_collects_the_same_diagnostics_as_windows(self):
        core = source("port/linux/launcher/core/launcher_core.cpp")
        send = body(core, "void send_report(const std::string& note)")
        self.assertIn("launcher::crash::newest_game_dir", send)
        self.assertIn("replay_roots()", send)
        self.assertIn("launcher::crash::collect_logs(game_dir, g_dir, replay_dirs,", send)
        self.assertIn("crash_newer_than_launch(game_dir + \"/melee_port_crash.txt\")", send)
        self.assertIn("std::thread([note, beta = g_lobby_beta]", send)
        self.assertIn("launcher::beta::mark_note(beta, note)", send)
        self.assertIn('files.emplace_back("note.txt", std::vector<uint8_t>(marked_note.begin(), marked_note.end()))', send)
        self.assertNotIn("launcher::crash::collect(g_dir, g_dir)", send)

    def test_send_report_uses_the_shared_relay_post_not_an_external_curl(self):
        core = source("port/linux/launcher/core/launcher_core.cpp")
        send = body(core, "void send_report(const std::string& note)")
        self.assertIn('#include "crash_relay_post.h"', core)
        self.assertIn("launcher::crash::relay_post(", send)
        self.assertNotIn('"curl"', send)
        self.assertNotIn("kCrashRelayUrl", send)

    def test_newest_game_dir_uses_the_platform_path_separator(self):
        crash = source("port/app/launcher_crash_zip.h")
        newest = body(crash, "inline std::string newest_game_dir(")
        self.assertIn('dir + kPathSep + "melee_port.log"', newest)
        self.assertNotIn('dir + "\\\\melee_port.log"', newest)

    def test_prewarm_cache_launch_is_disc_free_and_records_stderr(self):
        core = source("port/linux/launcher/core/launcher_core.cpp")
        prewarm = body(core, "void prewarm_cache() {\n")
        self.assertIn('"--prewarm-only"', prewarm)
        self.assertIn('"--settings-path"', prewarm)
        self.assertIn('"/melee_port_prewarm.stderr.log"', core)
        self.assertIn("std::thread([argv]", prewarm)
        self.assertIn("g_prewarming.store(true)", prewarm)
        self.assertNotIn('"--iso"', prewarm)

    def test_prewarm_cache_is_exposed_to_the_qt_play_page(self):
        header = source("port/linux/launcher/core/launcher_core.h")
        page = source("port/linux/launcher/qt/pages/GamePage.cpp")
        window = source("port/linux/launcher/qt/MainWindow.cpp")
        self.assertIn("void prewarm_cache();", header)
        self.assertIn("bool prewarming_cache();", header)
        self.assertIn("G_PREWARM", page)
        self.assertIn("Warm graphics cache", page)
        self.assertIn("!s.playing && !s.prewarming", page)
        self.assertIn("g.prewarming = core::game::prewarming_cache();", window)
        self.assertIn("case pages::G_PREWARM: core::game::prewarm_cache(); break;", window)

    def test_prewarm_diagnostics_are_collected_and_not_dropped_by_the_allowlist(self):
        crash = source("port/app/launcher_crash_zip.h")
        self.assertIn('{"melee_port_prewarm.log", true, 256 * 1024}', crash)
        self.assertIn('{"melee_port_prewarm.stderr.log", true, 128 * 1024}', crash)
        allowlist = body(crash, "inline std::vector<uint8_t> capped_zip(")
        self.assertIn('f.first == "melee_port_prewarm.log"', allowlist)
        self.assertIn('f.first == "melee_port_prewarm.stderr.log"', allowlist)


if __name__ == "__main__":
    unittest.main()
