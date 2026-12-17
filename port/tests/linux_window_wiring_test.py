"""Linux window attention alerts stay on the SDL video thread."""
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


class LinuxWindowWiring(unittest.TestCase):
    def setUp(self):
        self.sdl = source("port/linux/window_sdl.inl")

    def test_match_alert_is_queued_to_the_video_thread(self):
        self.assertIn("std::atomic<bool> g_match_alert_pending{false};", self.sdl)
        alert = body(self.sdl, "void window_match_alert()")
        self.assertIn("g_match_alert_pending.store(true);", alert)
        self.assertNotIn("SDL_FlashWindow", alert)
        self.assertNotIn("SDL_RaiseWindow", alert)
        pump = body(self.sdl, "void window_pump()")
        self.assertIn("g_match_alert_pending.exchange(false)", pump)

    def test_match_alert_flashes_and_optionally_raises_visible_unfocused_window(self):
        pump = body(self.sdl, "void window_pump()")
        self.assertIn("SDL_WINDOW_INPUT_FOCUS", pump)
        self.assertIn("SDL_WINDOW_SHOWN", pump)
        self.assertIn("SDL_FlashWindow(sdl_window(), SDL_FLASH_UNTIL_FOCUSED)", pump)
        self.assertIn("if (!g_match_to_front)", pump)
        self.assertIn("SDL_WINDOW_MINIMIZED", pump)
        self.assertIn("SDL_RestoreWindow(sdl_window());", pump)
        self.assertIn("SDL_RaiseWindow(sdl_window());", pump)
        self.assertLess(pump.index("SDL_FlashWindow"), pump.index("if (!g_match_to_front)"))

    def test_embedded_game_never_alerts_the_host_window(self):
        pump = body(self.sdl, "void window_pump()")
        self.assertIn("if (!g_x11_embed) {", pump)
        self.assertLess(pump.index("if (!g_x11_embed) {"), pump.index("SDL_FlashWindow"))


if __name__ == "__main__":
    unittest.main()
