"""The Linux settings panel does not offer Windows-only video and audio features."""
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[2]


def source(name):
    return (ROOT / name).read_text(encoding="utf-8-sig").replace("\r\n", "\n")


def _eval_pp(expr, defined):
    """Enough preprocessor expression evaluation for pc_settings.cpp's platform guards.

    Unknown feature expressions are treated as true. That is conservative for this audit: a row
    behind a feature flag still counts as Linux-visible unless a platform guard removes it.
    """
    expr = expr.strip()
    if expr == "0":
        return False
    if expr == "1":
        return True

    def defined_value(match):
        return "1" if match.group(1) in defined else "0"

    expr = re.sub(r"defined\s*\(\s*([A-Za-z_]\w*)\s*\)", defined_value, expr)
    expr = re.sub(r"defined\s+([A-Za-z_]\w*)", defined_value, expr)
    # Replace unknown identifiers with true, then translate the small C preprocessor operator
    # subset used in this file. This intentionally does not try to evaluate arithmetic.
    expr = re.sub(r"\b[A-Za-z_]\w*\b", "1", expr)
    expr = expr.replace("&&", " and ").replace("||", " or ")
    expr = re.sub(r"!(?!=)", " not ", expr)
    if not re.fullmatch(r"[01()\s]+(?:(?:and|or|not)[01()\s]+)*", expr):
        return True
    try:
        return bool(eval(expr, {"__builtins__": {}}, {}))
    except Exception:
        return True


def active_source(text, *, windows):
    """Return the lines active for the platform's relevant preprocessor guards."""
    defined = {"GX_PC_SETTINGS"}
    if windows:
        defined.add("_WIN32")
    else:
        defined.update({"__linux__", "MELEE_LINUX", "MELEE_LINUX_X11_EMBED"})
    stack = []  # [parent active, branch active, a condition has been taken]
    out = []

    def current_active():
        return all(branch[1] for branch in stack)

    for line in text.splitlines():
        stripped = line.strip()
        match = re.match(r"#\s*(ifdef|ifndef)\s+([A-Za-z_]\w*)", stripped)
        if match:
            parent = current_active()
            cond = match.group(2) in defined
            if match.group(1) == "ifndef":
                cond = not cond
            active = parent and cond
            stack.append([parent, active, cond])
            continue
        match = re.match(r"#\s*if\s+(.+)", stripped)
        if match:
            parent = current_active()
            cond = _eval_pp(match.group(1), defined)
            active = parent and cond
            stack.append([parent, active, cond])
            continue
        match = re.match(r"#\s*elif\s+(.+)", stripped)
        if match and stack:
            parent, _active, taken = stack[-1]
            cond = False if taken else _eval_pp(match.group(1), defined)
            active = parent and cond
            stack[-1] = [parent, active, taken or cond]
            continue
        if re.match(r"#\s*else\b", stripped):
            if stack:
                parent, _active, taken = stack[-1]
                stack[-1] = [parent, parent and not taken, True]
            continue
        if re.match(r"#\s*endif\b", stripped):
            if stack:
                stack.pop()
            continue
        if current_active():
            out.append(line)
    if stack:
        raise AssertionError(f"unbalanced preprocessor guards in pc_settings.cpp: {stack!r}")
    return "\n".join(out)


class LinuxSettingsTruthfulness(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.settings = source("port/runtime/gx/pc_settings.cpp")
        cls.linux = active_source(cls.settings, windows=False)
        cls.windows = active_source(cls.settings, windows=True)
        cls.mod_scan = source("port/runtime/host/mod_scan.cpp")
        cls.mod_scan_linux = active_source(cls.mod_scan, windows=False)
        cls.mod_scan_windows = active_source(cls.mod_scan, windows=True)

    def test_linux_display_modes_have_no_exclusive_fullscreen_row(self):
        self.assertIn('const char* displays[] = {"Window", "Borderless fullscreen"};', self.linux)
        self.assertIn("constexpr int display_count = 2;", self.linux)
        self.assertNotIn("Exclusive fullscreen (experimental)", self.linux)
        self.assertIn("(options.exclusive_fullscreen || options.fullscreen) ? 1 : 0", self.linux)
        self.assertIn("options.exclusive_fullscreen = false;", self.linux)
        self.assertIn("The Linux build has no separate exclusive fullscreen mode.", self.linux)
        self.assertIn("Exclusive fullscreen (experimental)", self.windows)

    def test_linux_hides_windows_only_video_features_with_one_explanation(self):
        for row in (
            'settings_combo("Upscaling (DLSS / XeSS / FSR)"',
            'settings_combo("Frame generation"',
            'settings_combo("NVIDIA Reflex Low Latency"',
            'settings_toggle("HDR output"',
            'settings_toggle("Path tracing"',
            'settings_toggle("Reflex flash indicator"',
        ):
            self.assertNotIn(row, self.linux, row)
        for dead_hint in (
            "Turn on HDR in Windows display settings",
            "DLSS needs Direct3D 12",
            "librashader.dll is missing",
        ):
            self.assertNotIn(dead_hint, self.linux)
        self.assertIn(
            "DLSS, XeSS, FSR, frame generation, NVIDIA Reflex, HDR and ray tracing are not available in the Linux build.",
            self.linux,
        )
        self.assertIn("Level 3, plus native resolution, no anti-aliasing or filtering.\\n", self.linux)
        # The Windows build keeps the full feature rows.
        self.assertIn('settings_combo("Upscaling (DLSS / XeSS / FSR)"', self.windows)
        self.assertIn('settings_combo("NVIDIA Reflex Low Latency"', self.windows)

    def test_copied_windows_upscaler_settings_do_not_change_linux_controls(self):
        helper = self.settings.index("static int effective_upscaler_mode")
        helper_end = self.settings.index("\n}\n", helper)
        helper_body = self.settings[helper:helper_end]
        self.assertIn("return 0;", helper_body)
        self.assertIn("effective_upscaler_mode(options) == pr.dlss", self.linux)
        self.assertIn("const int upscaler_mode = effective_upscaler_mode(options);", self.linux)

    def test_linux_backend_rows_are_named_opengl_and_vulkan(self):
        self.assertIn('const char* linux_backends[] = {"OpenGL (default)", "Vulkan (experimental)"};', self.linux)
        self.assertIn('"Graphics backend: OpenGL"', self.linux)
        self.assertIn('wanted == RenderApi::Vulkan ? settings_lang::text("Vulkan") : settings_lang::text("OpenGL")', self.linux)
        self.assertNotIn('"Direct3D 12 (default)"', self.linux)
        self.assertNotIn('settings_lang::text("Direct3D 11")', self.linux)

    def test_linux_shader_and_ambient_occlusion_text_matches_the_renderers(self):
        self.assertIn("librashader.so is missing from the game's lib folder.", self.linux)
        self.assertNotIn("librashader.dll is missing from the game folder.", self.linux)
        self.assertIn("OpenGL does not apply this; it runs when the Vulkan backend is used.", self.linux)
        self.assertIn("OpenGL has no measurement.", self.linux)
        self.assertIn("OpenGL does not report render latency; it runs when the Vulkan backend is used.", self.linux)
        self.assertNotIn("NVIDIA Reflex Low Latency (Video tab) is On", self.linux)

    def test_linux_audio_modes_are_the_two_sdl_modes(self):
        self.assertIn('const char* audio_modes[] = {"Auto (recommended)", "Low latency"};', self.linux)
        self.assertIn("constexpr int audio_mode_count = 2;", self.linux)
        self.assertIn("int linux_audio_mode = options.audio_mode == 1 ? 1 : 0;", self.linux)
        self.assertIn("options.audio_mode = linux_audio_mode;", self.linux)
        self.assertIn("Auto uses a safe 40 ms buffer; Low latency keeps your selected software buffer fixed.", self.linux)
        for row in (
            "Auto: Windows shared (recommended)",
            "WASAPI exclusive",
            "Compatibility: classic Windows output",
            'settings_begin_combo("ASIO driver"',
            'settings_combo("ASIO buffer"',
        ):
            self.assertNotIn(row, self.linux, row)
        self.assertIn("WASAPI exclusive", self.windows)

    def test_linux_audio_settings_file_migration_preserves_the_old_behavior(self):
        migration = self.settings.index("Linux SDL audio has two real output modes")
        migration_end = self.settings.index("#endif", migration)
        block = self.settings[migration:migration_end]
        self.assertIn("if (options.audio_mode == 2) { options.audio_mode = 1; options.audio_buffer_ms = 10; }", block)
        self.assertIn("else if (options.audio_mode >= 3) options.audio_mode = 0;", block)
        # The migration runs only after every line has been read, so order within the file cannot matter.
        self.assertLess(migration, self.settings.index("split_old_trigger_tables();"))

    def test_linux_audio_output_device_and_status_text_is_platform_neutral(self):
        self.assertIn('const char* default_device = "System default";', self.linux)
        self.assertIn("Used by Auto and Low latency. SDL passes the choice to the desktop audio system.", self.linux)
        self.assertIn("SDL, the audio server and the device add their own delay.", self.linux)
        self.assertIn("Output latency: %u ms buffer + %u ms device%s", self.linux)
        self.assertIn("Software target: %u ms | device queue: %u ms | period: %.1f ms", self.linux)
        for windows_text in (
            'const char* default_device = "Windows default";',
            "game to Windows mixer",
            "Windows audio period",
            "ASIO could not start",
        ):
            self.assertNotIn(windows_text, self.linux, windows_text)

    def test_linux_save_error_does_not_send_the_player_to_windows_security(self):
        self.assertIn("fix the folder's permissions.", self.linux)
        self.assertNotIn("Windows Security > Controlled folder access", self.linux)
        self.assertIn("Windows Security > Controlled folder access", self.windows)

    def test_mod_artwork_installers_run_on_linux(self):
        # The one-click installs and the patch-folder preparation work in process on Linux now;
        # nothing about them may be masked or re-guarded.
        self.assertIn("host::cosmetics::install_official_look(which, disc, mods_dir);", self.linux)
        self.assertIn('settings_widgets::InputText("Patch folder##exactlooks"', self.linux)
        self.assertIn('settings_widgets::Button("Browse...##lookpatch")', self.linux)
        self.assertIn('settings_widgets::Button(building.load() ? "Preparing..." : "Prepare mod artwork")', self.linux)
        self.assertIn("host::cosmetics::build_look_packs(folder, disc, &message);", self.linux)
        for masked in (
            "install_supported",
            "One-click installation is not available in the Linux build",
            "Preparing it from patch files is not available",
        ):
            self.assertNotIn(masked, self.linux, masked)
        self.assertIn("Prepare mod artwork", self.windows)
        self.assertNotIn("FPS boost in our test", self.linux)
        self.assertNotIn("Boost labels are based on one PC using Static Recomp", self.linux)
        self.assertNotIn("static const char* const gain[]", self.linux)
        self.assertIn("Boost labels are based on one PC using Static Recomp", self.windows)

    def test_linux_gecko_code_text_does_not_offer_the_missing_static_recomp(self):
        self.assertIn("Other PowerPC codes cannot run in the Linux build.", self.linux)
        self.assertIn("Cannot run in the Linux build: this code %s.", self.linux)
        self.assertNotIn("Other codes are PowerPC and run on the Static Recomp engine.", self.linux)
        self.assertNotIn("Codes you add on the Static Recomp engine are listed here too.", self.linux)
        self.assertNotIn("It keeps its setting for the Static Recomp.", self.linux)
        self.assertNotIn('settings_lang::widget_label("Play on the Static Recomp")', self.linux)

    def test_linux_mod_scan_messages_do_not_advertise_the_missing_static_recomp(self):
        self.assertNotIn("Plays on the Static Recomp", self.mod_scan_linux)
        self.assertNotIn("Plays on either engine", self.mod_scan_linux)
        self.assertIn("This build cannot play it.", self.mod_scan_linux)
        self.assertIn("Plays on the Source Port: launcher > Mods > Play.", self.mod_scan_linux)
        self.assertIn('constexpr const char kCacheHeader[] = "mu-scan 22-posix";', self.mod_scan_linux)
        self.assertIn('constexpr const char kCacheHeader[] = "mu-scan 22-win";', self.mod_scan_windows)
        self.assertIn("Plays on the Static Recomp", self.mod_scan_windows)

    def test_dolphin_profile_import_uses_the_linux_desktop_file_picker(self):
        self.assertIn('settings_widgets::Button("Import from Dolphin...")', self.linux)
        self.assertIn("Keyboard, Xbox, box, PlayStation and Switch Pro profiles can be read.", self.linux)
        self.assertNotIn("AppData\\\\Roaming", self.linux)
        dialog = source("port/runtime/host/dolphin_profile_dialog.cpp")
        self.assertIn("GetOpenFileNameW(&dialog)", dialog)
        self.assertIn('dialog.lpstrTitle = L"Dolphin controller profile";', dialog)
        self.assertNotIn("return {};\n#endif", dialog)
        compat = source("port/linux/compat/compat.cpp")
        self.assertIn('"zenity", "--file-selection"', compat)
        self.assertIn('"kdialog", "--title"', compat)
        self.assertIn("g_last_error = 0;", compat)

    def test_controller_names_do_not_use_windows_api_names_on_linux(self):
        self.assertIn('"Xbox controller 1"', self.linux)
        self.assertNotIn('"XInput Pad 1"', self.linux)
        self.assertIn('"box controller"', self.linux)
        self.assertIn('settings_widgets::Button("B0XX (legacy layout)")', self.linux)
        self.assertIn("HayBox and Frame1 boxes in DInput firmware mode", self.linux)
        self.assertNotIn('settings_widgets::Button("B0XX (vJoy', self.linux)
        self.assertNotIn('settings_hint("vJoy', self.linux)


if __name__ == "__main__":
    unittest.main()
