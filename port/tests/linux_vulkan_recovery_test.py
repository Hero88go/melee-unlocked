"""Linux Vulkan startup recovery covers the whole backend start and tells the player what happens next."""
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[2]


def source(name):
    return (ROOT / name).read_text(encoding="utf-8-sig")


def body(text, marker):
    start = text.index("{", text.index(marker))
    depth = 1
    end = start + 1
    while depth:
        depth += (text[end] == "{") - (text[end] == "}")
        end += 1
    return text[start + 1:end - 1]


class LinuxVulkanRecovery(unittest.TestCase):
    def test_startup_marker_is_written_before_any_vulkan_driver_work(self):
        vulkan = source("port/runtime/gx/gx_vulkan.cpp")
        ctor = body(vulkan, "VulkanBackend(const VulkanWindow&")
        self.assertIn("const int failed = vulkan_failed_starts();", ctor)
        self.assertIn("std::ofstream(marker", ctor)
        self.assertLess(ctor.index("const int failed = vulkan_failed_starts();"), ctor.index("create_instance();"))
        self.assertLess(ctor.index("std::ofstream(marker"), ctor.index("create_instance();"))
        create_device = body(vulkan, "void create_device()")
        self.assertNotIn("vulkan_failed_starts", create_device)
        self.assertNotIn("startup.pending", create_device)

    def test_device_loss_still_counts_as_a_failed_start(self):
        vulkan = source("port/runtime/gx/gx_vulkan.cpp")
        lost = body(vulkan, "if (submitted == VK_ERROR_DEVICE_LOST)")
        self.assertIn('std::ofstream(shader_cache_dir() / "startup.pending", std::ios::binary) << 2;', lost)
        self.assertIn("the next start uses the default renderer", lost)

    def test_retrying_vulkan_after_a_crash_clears_the_suspect_cache(self):
        vulkan = source("port/runtime/gx/gx_vulkan.cpp")
        forget = body(vulkan, "void vulkan_forget_failed_starts() {\n")
        self.assertIn("vulkan_failed_starts() > 0", forget)
        self.assertIn("clear_shader_cache_files()", forget)
        ctor = body(vulkan, "VulkanBackend(const VulkanWindow&")
        self.assertIn("clear_shader_cache_files();", ctor)
        self.assertIn('it->path().filename() != "prewarm.lock"', body(vulkan, "void clear_shader_cache_files()"))

    def test_linux_vulkan_failure_message_matches_the_automatic_recovery(self):
        linux = source("port/linux/full/gx_backend_linux.cpp")
        self.assertIn("the next start uses OpenGL automatically", linux)
        self.assertIn("Settings > Video > Graphics backend", linux)
        self.assertNotIn("delete the line \\\"backend vulkan\\\"", linux)

    def test_linux_logs_name_opengl_instead_of_direct3d(self):
        main = source("port/app/main.cpp")
        prepare = body(main, "static void prepare_render_backend(")
        self.assertIn('constexpr const char* fallback_renderer = "OpenGL";', prepare)
        self.assertGreaterEqual(prepare.count("starting on %s"), 2)
        self.assertGreaterEqual(prepare.count("fallback_renderer"), 4)
        self.assertIn('const char* saved_backend = gfx.api == gx::RenderApi::Vulkan ? "Vulkan" : "OpenGL";', main)


if __name__ == "__main__":
    unittest.main()
