#!/usr/bin/env python3
"""tools/package_linux_appimage.py: the AppDir it lays out and port/linux/appimage/AppRun, run against a scratch
folder with stand-in programs (install, keep a newer folder, refresh an older one, keep the player's files).
appimagetool itself is not run: that needs its download."""
import importlib.util
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('package_linux_appimage', ROOT / 'tools/package_linux_appimage.py')
appimage = importlib.util.module_from_spec(spec)
spec.loader.exec_module(appimage)


@unittest.skipUnless(sys.platform == 'linux', 'AppRun is a Linux shell script')
class AppRunTest(unittest.TestCase):
    def test_appdir_and_apprun(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            release = tmp / 'MeleeUnlocked-1.2.3'
            (release / 'Replays').mkdir(parents=True)
            (release / 'MeleeUnlocked').write_text('#!/bin/sh\n')
            (release / 'melee_game.dbg').write_text('symbols')
            (release / '51-melee-unlocked-gc-adapter.rules').write_text('# rules\n')
            appdir = tmp / "it's appdir" / 'MeleeUnlocked.AppDir'
            appimage.build_appdir(release, appdir, '1.2.3')
            payload = appdir / 'usr/share/meleeunlocked'
            self.assertEqual((payload / 'VERSION').read_text().strip(), '1.2.3')
            self.assertFalse((payload / 'melee_game.dbg').exists())   # crash symbols stay out, as in the tar.gz
            self.assertTrue((payload / '51-melee-unlocked-gc-adapter.rules').is_file())
            self.assertTrue((appdir / 'meleeunlocked.png').read_bytes().startswith(b'\x89PNG'))
            desktop = (appdir / 'meleeunlocked.desktop').read_text()
            self.assertIn('Exec=MeleeUnlocked %u', desktop)
            self.assertIn('x-scheme-handler/meleeunlocked', desktop)

            fakebin = tmp / 'fake-bin'
            fakebin.mkdir()
            log = tmp / 'pkexec-args'
            (fakebin / 'pkexec').write_text('#!/bin/sh\nfor arg do printf "<%s>\\n" "$arg"; done > "$FAKE_PKEXEC_LOG"\n')
            (fakebin / 'pkexec').chmod(0o755)
            # Running this test as root must not turn into a real install: AppRun skips the helper
            # when id -u is 0, so fake id too, and stub the install/udevadm the command would run
            # in case the helper selection ever changes underneath the test.
            (fakebin / 'id').write_text('#!/bin/sh\nif [ "$1" = "-u" ]; then echo 1000; else echo "fake id: only -u is stubbed" >&2; exit 1; fi\n')
            (fakebin / 'id').chmod(0o755)
            for tool in ('install', 'udevadm'):
                (fakebin / tool).write_text('#!/bin/sh\necho "fake ' + tool + ': host mutation refused in test" >&2\nexit 1\n')
                (fakebin / tool).chmod(0o755)
            env = dict(os.environ, MELEE_UNLOCKED_HOME=str(tmp / 'home'), FAKE_PKEXEC_LOG=str(log),
                       PATH=str(fakebin) + os.pathsep + os.environ.get('PATH', ''))
            run = subprocess.run([str(appdir / 'AppRun'), '--install-udev-rules'], env=env, capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stderr)
            self.assertIn('controller rules installed', run.stderr)
            args = log.read_text().splitlines()
            self.assertEqual(args[:2], ['<sh>', '<-c>'])
            command = args[2][1:-1]
            rules = str(payload / '51-melee-unlocked-gc-adapter.rules')
            quoted = "'" + rules.replace("'", "'\\''") + "'"
            self.assertIn('install -m 644 ' + quoted + ' /etc/udev/rules.d/', command)
            self.assertIn('udevadm control --reload-rules', command)
            self.assertIn('udevadm trigger --subsystem-match=usb --attr-match=idVendor=057e', command)
            self.assertIn('udevadm trigger --subsystem-match=usb --attr-match=idVendor=2e8a', command)
            self.assertIn('udevadm trigger --subsystem-match=hidraw', command)

            appimage.check(appdir, '1.2.3')


if __name__ == '__main__':
    unittest.main()
