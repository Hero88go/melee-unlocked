"""Static contract checks shared by the launcher, updater and release packager."""
import importlib.util
from pathlib import Path
import sys
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]


class ReleaseIntegrationTests(unittest.TestCase):
    def read(self, relative):
        return (ROOT / relative).read_text(encoding="utf-8-sig")

    def test_one_archive_per_release(self):
        package = self.read("tools/package_release.py")
        updater = self.read("port/runtime/host/updater.cpp")
        # Since 0.7.0 a release is one -win64.zip. The updater keeps the old DLSS5-Experimental
        # name only as a fallback for a release that has no -win64.zip.
        self.assertIn('zip_folder(args.out / f"{name}-win64.zip")', package)
        self.assertIn('"-win64.zip"', updater)
        self.assertIn("DLSS5-Experimental.zip", updater)

    def test_source_port_is_offered_only_when_installed(self):
        package = self.read("tools/package_release.py")
        launcher = self.read("port/app/launcher.cpp")
        self.assertIn("--source-exe", package)
        self.assertIn("--source-dll", package)
        self.assertIn("melee_source.exe", launcher)
        self.assertIn("Source Port (not installed)", launcher)
        self.assertIn("melee_game.snapexcl", package)

    def test_release_carries_yougame_spec(self):
        import json
        spec = json.loads(self.read("port/yougame/yougame-native.json"))
        self.assertTrue(spec["disc"])
        self.assertIn("{disc}", spec["args"])
        self.assertEqual(spec["net"], "yougame")
        for packager in ("tools/package_release.py", "tools/package_linux_release.py"):
            text = self.read(packager)
            self.assertIn("port/yougame/yougame-native.json", text)
            self.assertIn("yougame-native.json')", text.replace('"', "'"))

    def test_appimage_is_documented_as_optional_not_a_promised_asset(self):
        readme = " ".join(self.read("README.md").split())
        linux_notes = " ".join(self.read("port/linux/README.txt").split())
        self.assertIn("The tar.gz is the supported Linux release download", readme)
        self.assertIn("The AppImage is experimental and is not attached to every release", readme)
        self.assertIn("when one is not listed, use the tar.gz", readme)
        self.assertNotIn("AppImage` instead", readme)
        self.assertIn("whether that optional single-file download is attached is a release-page decision", linux_notes)
        self.assertIn("the tar.gz is required (the updater downloads it)", linux_notes)

    def test_release_manifest_is_shipped_and_used_for_pruning(self):
        updater = self.read("port/runtime/host/updater.cpp")
        for packager, archive_line in (("tools/package_release.py", "zip_folder(args.out / f\"{name}-win64.zip\")"),
                                       ("tools/package_linux_release.py", "with tarfile.open(archive, 'w:gz', compresslevel=9) as tar:")):
            text = self.read(packager)
            self.assertIn("from release_manifest import write_release_manifest", text)
            self.assertIn("write_release_manifest(folder)", text)
            self.assertLess(text.index("write_release_manifest(folder)"), text.index(archive_line),
                            packager + " writes the manifest before archiving")
        self.assertIn("obsolete_release_files_in(directory, new_root)", updater)
        self.assertIn("install_script_sh(dir, GetCurrentProcessId(), install_processes(dir), relaunch_command(), true, prune)", updater)
        self.assertIn("install_script(batch_dir, GetCurrentProcessId(), install_processes(dir), relaunch, true, prune)", updater)
        self.assertIn("file_sha256(current, file.size) == file.sha256", updater)
        self.assertIn("user_tree_path(file.path)", updater)
        self.assertIn("!path_within(parent, canonical_root)", updater)

        if str(ROOT / "tools") not in sys.path:
            sys.path.insert(0, str(ROOT / "tools"))
        spec = importlib.util.spec_from_file_location("release_manifest", ROOT / "tools/release_manifest.py")
        tool = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(tool)
        import hashlib, json
        with tempfile.TemporaryDirectory() as scratch:
            folder = Path(scratch)
            (folder / "lib").mkdir()
            (folder / "lib/libtest.so").write_bytes(b"library")
            (folder / "melee_game.dbg").write_bytes(b"symbols")
            self.assertEqual(tool.write_release_manifest(folder), 1)
            manifest = json.loads((folder / "release-manifest.json").read_text(encoding="ascii"))
            self.assertEqual(manifest["format"], 1)
            self.assertEqual(manifest["files"], [{
                "path": "lib/libtest.so",
                "size": 7,
                "sha256": hashlib.sha256(b"library").hexdigest(),
            }])
            # The control-character rejection itself is platform-independent; the newline-in-a-name
            # filesystem fixture is not, because Windows cannot create such a file at all.
            with self.assertRaises(SystemExit):
                tool._check_path("bad\nname")
            try:
                (folder / "bad\nname").write_bytes(b"x")
            except OSError:
                pass   # Windows: the name cannot exist, so it can never ship either
            else:
                with self.assertRaises(SystemExit):
                    tool.write_release_manifest(folder)

    def test_linux_vulkan_cache_is_required_unless_explicitly_skipped(self):
        package = self.read("tools/package_linux_release.py")
        self.assertIn("--skip-vulkan-cache", package)
        self.assertIn("run tools/vk_warm_cache.py with this build", package)
        self.assertIn("if not vulkan_cache and not args.skip_vulkan_cache", package)
        self.assertLess(package.index("vulkan_cache = ship_vulkan_cache"), package.index("raise SystemExit('the warmed Vulkan shader cache is missing"))

        if str(ROOT / "tools") not in sys.path:
            sys.path.insert(0, str(ROOT / "tools"))
        spec = importlib.util.spec_from_file_location("package_linux_release", ROOT / "tools/package_linux_release.py")
        tool = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(tool)
        with tempfile.TemporaryDirectory() as scratch:
            source = Path(scratch) / "source"
            target = Path(scratch) / "target"
            source.mkdir()
            self.assertEqual(tool.ship_vulkan_cache(source, target), 0)
            (source / "vk_recipes.bin").write_bytes(b"recipes")
            self.assertEqual(tool.ship_vulkan_cache(source, target), 0)
            self.assertFalse(target.exists())
            (source / "vs-test.spv").write_bytes(b"spirv")
            self.assertEqual(tool.ship_vulkan_cache(source, target), 1)
            self.assertEqual((target / "vk_recipes.shipped.bin").read_bytes(), b"recipes")
            self.assertEqual((target / "vs-test.spv").read_bytes(), b"spirv")
            self.assertFalse((target / "vk_recipes.bin").exists())


if __name__ == "__main__":
    unittest.main()
