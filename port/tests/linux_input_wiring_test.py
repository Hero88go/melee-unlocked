"""Linux SDL input reaches chat before the game's shortcuts and bindings."""
from pathlib import Path
import re
import shutil
import subprocess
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


class LinuxInputWiring(unittest.TestCase):
    def setUp(self):
        self.sdl = source("port/linux/window_sdl.inl")
        self.window = source("port/runtime/host/window.cpp")

    def test_chat_event_contract(self):
        chat = body(self.sdl, "bool chat_sdl_event(const SDL_Event& e)")
        self.assertIn("if (e.type == SDL_KEYDOWN)", chat)
        self.assertIn("const int vk = vk_from_scancode(e.key.keysym.scancode);", chat)
        self.assertIn("shift && vk == VK_RETURN && !chat::keyboard_open()", chat)
        self.assertIn("g_key_bindings.vk[i] == vk", chat)
        self.assertIn("SDL_GetClipboardText()", chat)
        self.assertIn("chat::paste(utf8);", chat)
        self.assertIn("return chat::key_down(vk, shift, ctrl, alt, bound);", chat)
        self.assertIn("if (e.type == SDL_TEXTINPUT)", chat)
        self.assertIn("wire::next_code_point(text, i)", chat)
        self.assertIn("chat::char_in((uint32_t)cp)", chat)

    def test_chat_precedes_game_shortcuts_and_imgui(self):
        handle = body(self.sdl, "void handle_event(const SDL_Event& e)")
        chat = handle.index("chat_sdl_event(e)")
        for later in ("g_box_escape.key", "g_overlay_key.tab", "g_practice_toggle.store(true)",
                      "g_on_message && g_on_message", "set_key(vk_from_scancode"):
            self.assertLess(chat, handle.index(later))
        self.assertIn("(e.type == SDL_KEYDOWN || e.type == SDL_TEXTINPUT)", handle)

    def test_text_input_is_enabled_for_the_window_lifetime(self):
        create = body(self.sdl, "void* window_create(int w, int h, const wchar_t* title, bool visible)")
        destroy = body(self.sdl, "void window_destroy()")
        self.assertIn("SDL_StartTextInput();", create)
        self.assertIn("SDL_StopTextInput();", destroy)
        self.assertLess(create.index("g_hwnd = window;"), create.index("SDL_StartTextInput();"))
        self.assertLess(destroy.index("SDL_StopTextInput();"), destroy.index("SDL_DestroyWindow"))

    def test_shared_window_has_the_utf8_decoder_available(self):
        self.assertIn('#include "chat_wire.h"', self.window)
        self.assertIn('#include "chat.h"', self.window)
        self.assertLess(self.window.index('#include "chat.h"'), self.window.index('#include "chat_wire.h"'))

    def test_every_offered_push_to_talk_key_can_fire(self):
        voice = source("port/linux/full/voice_device_sdl.cpp")
        key_down = body(voice, "bool key_down(int key)")
        self.assertIn("key == 0x14", key_down)
        self.assertIn("SDL_SCANCODE_CAPSLOCK", key_down)
        self.assertIn("key == 0xA4", key_down)
        self.assertIn("SDL_SCANCODE_LALT", key_down)
        self.assertIn("key == 0x05", key_down)
        self.assertIn("key == 0x06", key_down)
        self.assertIn("SDL_BUTTON_X1", key_down)
        self.assertIn("SDL_BUTTON_X2", key_down)
        self.assertIn("SDL_GetMouseState", key_down)

    def test_controller_udev_rules_cover_the_dedicated_readers(self):
        rules = source("port/linux/51-melee-unlocked-gc-adapter.rules")
        for product in ("0337", "2069", "2073"):
            self.assertIn(f'ATTRS{{idVendor}}=="057e", ATTRS{{idProduct}}=="{product.lower()}", TAG+="uaccess"', rules)
        self.assertIn('ATTRS{idVendor}=="2e8a", ATTRS{idProduct}=="102b", TAG+="uaccess"', rules)
        for product in ("05C4", "09CC", "0BA0", "0CE6", "0DF2"):
            self.assertIn(f'KERNELS=="000[35]:054C:{product}.*", TAG+="uaccess"', rules)
        for product in ("200[67]", "2009", "2017", "2069", "2073"):
            self.assertIn(f'KERNELS=="000[35]:057E:{product}.*", TAG+="uaccess"', rules)
        for pattern in ("0003:121D:1112", "0003:10C4:82C0", "0003:2E8A:000A", "0003:2E8A:010A",
                        "0003:1B4F:9204", "0003:1B4F:9206", "0003:2341:8036", "0003:2A03:8037"):
            self.assertIn(f'KERNELS=="{pattern}.*", TAG+="uaccess"', rules)
        # udevadm verify exists since systemd v254: probe the binary's own command list rather
        # than its presence, so an older systemd skips the optional validation instead of
        # failing it. (Cannot probe "verify --help": the error output echoes the word verify.)
        udevadm = shutil.which("udevadm")
        if udevadm:
            probe = subprocess.run([udevadm, "--help"], capture_output=True, text=True)
            if re.search(r"(?m)^\s*verify\b", probe.stdout):
                checked = subprocess.run([udevadm, "verify", str(ROOT / "port/linux/51-melee-unlocked-gc-adapter.rules")],
                                         capture_output=True, text=True)
                self.assertEqual(checked.returncode, 0, checked.stdout + checked.stderr)

    def test_controller_udev_docs_and_apprun_agree(self):
        readme = " ".join(source("tools/package_linux_release.py").split())
        apprun = source("port/linux/appimage/AppRun")
        root_readme = " ".join(source("README.md").split())
        self.assertIn("common Arduino/RP2040 box-controller firmware", readme)
        self.assertIn("only the high-fidelity HID reader depends on these rules", readme)
        self.assertIn("common Arduino/RP2040 box controllers", root_readme)
        self.assertIn("HayBox, pico-rectangle/Frame1, GP2040-CE", root_readme)
        self.assertIn("need permission once", root_readme)
        self.assertIn('rules="$PAYLOAD/51-melee-unlocked-gc-adapter.rules"', apprun)
        self.assertIn("neither pkexec nor sudo is available", apprun)
        self.assertIn("administrator authentication failed or was cancelled", apprun)
        self.assertIn("udevadm control --reload-rules", apprun)
        self.assertIn("udevadm trigger --subsystem-match=usb --attr-match=idVendor=057e", apprun)
        self.assertIn("udevadm trigger --subsystem-match=usb --attr-match=idVendor=2e8a", apprun)
        self.assertIn("udevadm trigger --subsystem-match=hidraw", apprun)


if __name__ == "__main__":
    unittest.main()
