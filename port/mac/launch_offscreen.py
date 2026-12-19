"""Render Mac launcher pages without showing windows. Pass --app to test an extracted universal ZIP."""
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile
import threading

import check_full as check
from build_full import QT, ARCH
from launch_online import fake_site, check_profile, environment

LOOPBACK = '''(version 1)
(allow default)
(deny network*)
(allow network-bind network-inbound (local ip "localhost:*"))
(allow network-outbound (remote ip "localhost:*"))'''
PAGES = {'play', 'spectate', 'game', 'replays', 'mods', 'build'}


def records(work, style):
    if style == 'qt':
        result = json.loads((work/'summary.json').read_text())
        if result['platform'] != 'offscreen' or not result['ok'] or not result['yougame']['signed_in']:
            raise RuntimeError('Expected a successful offscreen run with the local fixture')
        if {row['name'] for row in result['pages']} != PAGES:
            raise RuntimeError('Missing launcher page')
        expected = [f'{p}@{scale}' for p in PAGES for scale in ('1x', '2x', 'screen')]
    else:
        expected = sorted(PAGES | {'report'})
    captures = {}
    for name in sorted(expected):
        src = (work/f'{name}.png').read_bytes()
        if len(src) < 4096 or not src.startswith(b'\x89PNG\r\n\x1a\n') or not src.endswith(b'IEND\xaeB\x60\x82'):
            raise RuntimeError(f'Invalid capture for {name}')
        width, height = struct.unpack_from('>II', src, 16)
        if width < 640 or height < 360:
            raise RuntimeError(f'Unexpected capture size for {name}')
        captures[name] = dict(width=width, height=height, sha256=hashlib.sha256(src).hexdigest())
    # Two output scales can legitimately coincide. Different pages must be distinct.
    for suffix in (('@1x', '@2x', '@screen') if style == 'qt' else ('',)):
        if len({captures[p+suffix]['sha256'] for p in PAGES}) != len(PAGES):
            raise RuntimeError('Two pages rendered the same content')
    (work/'captures.json').write_text(json.dumps(captures, indent=2)+'\n')
    return captures


def capture(app, style, saved_disc=None):
    label = f'extracted-{style}-{ARCH}' if app else 'qt-offscreen-'+ARCH
    if saved_disc:
        saved_disc = saved_disc.resolve(strict=True)
        if style == 'qt' or not saved_disc.is_file() or {'Desktop', 'Downloads', 'Documents'}.intersection(saved_disc.parts):
            raise ValueError('Use a native style and a safe local ISO')
        label += '-saved'
    work, _, _ = check.isolation(label)
    with tempfile.TemporaryDirectory() as temp, fake_site.Server(('127.0.0.1', 0), fake_site.Handler) as server:
        home = Path(temp)
        if saved_disc:
            ini = home/'Library/Application Support/Melee Unlocked/launcher.ini'
            ini.parent.mkdir(parents=True)
            ini.write_text(f'iso={saved_disc}\n')
        fake_site.STATE = fake_site.State(None)
        fake_site.STATE.log = lambda **fields: None
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            _, env = environment(home, server.server_address)
            env.update(MELEE_LAUNCHER_TEST_SIGNIN='1', ROSETTA_ADVERTISE_AVX='1', CFFIXED_USER_HOME=str(home))
            macos = app/'Contents/MacOS' if app else check.build_dir()
            if style == 'qt':
                if app:
                    plugins = app/'Contents/PlugIns/platforms'
                else:
                    plugins = home/'platforms'
                    plugins.mkdir()
                    shutil.copy2(QT/'plugins/platforms/libqoffscreen.dylib', plugins)
                if not (plugins/'libqoffscreen.dylib').is_file():
                    raise RuntimeError('Missing offscreen platform')
                env.update(QT_QPA_PLATFORM='offscreen', QT_QPA_PLATFORM_PLUGIN_PATH=str(plugins))
                cmd = [macos/'MeleeUnlockedQt', '-platform', 'offscreen', '--screenshot-pages', work]
            else:
                flag = '--mac-style' if style == 'mac' else '--brawl-native'
                cmd = [macos/'MeleeUnlockedLauncher', flag, '--screenshot-pages', work]
            cmd = ['/usr/bin/sandbox-exec', '-p', LOOPBACK, '/usr/bin/arch', '-'+ARCH, *cmd]
            with (work/'launcher.log').open('wb') as out:
                subprocess.run(cmd, cwd=home, env=env, stdout=out, stderr=subprocess.STDOUT, check=True, timeout=180)
            check_profile(home)
            for path in [work/'launcher.log', *home.rglob('*.log')]:
                if b'slippi: logged in as' in path.read_bytes():
                    raise RuntimeError('Unexpected login in test profile')
            if style != 'qt':
                expected = 'play' if saved_disc else 'game'
                if f'Initial launcher page: {expected}' not in (work/'launcher.log').read_text(errors='replace').splitlines():
                    raise RuntimeError(f'Expected native launcher to open on {expected}')
            rendered = records(work, style)
            print(ARCH, 'PASS', style, len(rendered), 'offscreen page captures', flush=True)
            return rendered
        finally:
            server.shutdown()
            thread.join(timeout=5)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--app', type=Path)
    parser.add_argument('--style', choices=['qt', 'mac', 'brawl'])
    parser.add_argument('--saved-disc', type=Path, help='Check native startup with a valid saved ISO')
    args = parser.parse_args()
    if args.saved_disc and args.style not in ('mac', 'brawl'):
        parser.error('--saved-disc requires --style mac or brawl')
    if args.app:
        check.use_universal(args.app, ARCH)
    elif args.style not in (None, 'qt'):
        parser.error('Native styles require --app')
    outputs = {}
    for style in ([args.style] if args.style else (['qt', 'mac', 'brawl'] if args.app else ['qt'])):
        outputs[style] = capture(args.app.resolve() if args.app else None, style, args.saved_disc)
    if 'mac' in outputs and 'brawl' in outputs and outputs['mac']['play'] == outputs['brawl']['play']:
        raise RuntimeError('The native styles produced identical play pages')


if __name__ == '__main__':
    main()
