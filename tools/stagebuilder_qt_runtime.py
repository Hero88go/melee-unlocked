#!/usr/bin/env python3
"""Puts the Qt launcher's runtime beside it, for the Stage Builder's Linux zips.

  tools/stagebuilder_qt_runtime.py <folder with MeleeUnlocked and melee_source*>

The zips replace the player's MeleeUnlocked with the Qt launcher (port/linux/launcher/qt) that carries the
"Enable Custom Stages" button. An install whose own launcher is the older ImGui one has no Qt in lib/, so the Qt launcher
would not start there. This bundles what tools/package_linux_release.py bundles (the same helpers): every
non-system library the launcher, its Qt plugins and the zip's melee_source need, the plugins in lib/qt/plugins,
qt.conf and Qt's LGPL text, then checks they all resolve inside lib/. Every one is bundled, not only the ones the
install lacks: an install built elsewhere has other versions (Bob's Debian install had no ICU 74, which Qt needs, and
the zip had left ICU out because melee_source needs it too), and these are the versions the zip's programs were built
against.
"""
import importlib.util
import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def load_packager():
    sys.path.insert(0, str(ROOT / 'tools'))   # its own imports (build_content_release) sit beside it
    spec = importlib.util.spec_from_file_location('package_linux_release', ROOT / 'tools' / 'package_linux_release.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def main():
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    folder = Path(sys.argv[1]).resolve()
    launcher = folder / 'MeleeUnlocked'
    hosts = sorted(folder.glob('melee_source*'))
    if not launcher.is_file() or not hosts:
        raise SystemExit(f'{folder}: needs MeleeUnlocked and melee_source (or melee_source_compat)')
    pkg = load_packager()
    qt = pkg.qt_version(launcher)
    if not qt:
        print('qt runtime: the launcher does not use Qt (ImGui front end); nothing to add')
        return
    plugins = pkg.bundle_qt_plugins(folder)   # lib/qt/plugins and qt.conf
    lib = folder / 'lib'
    wanted = {}
    for binary in (launcher, *hosts, *plugins):
        wanted.update(pkg.ldd(binary))
    copied = []
    for soname, path in sorted(wanted.items()):
        if not pkg.bundled(soname):
            continue
        if Path(os.path.realpath(path)) != (lib / soname).resolve():   # not already the bundled one
            shutil.copy2(os.path.realpath(path), lib / soname)
        os.chmod(lib / soname, 0o755)
        pkg.run('patchelf', '--set-rpath', '$ORIGIN', lib / soname)
        copied.append(soname)
    for path in plugins:
        pkg.run('patchelf', '--set-rpath', '$ORIGIN/../../..', path)
    licenses = folder / 'licenses'
    licenses.mkdir(exist_ok=True)
    lgpl = next((p for p in (Path('/usr/share/common-licenses/LGPL-3'),
                             *sorted(Path('/usr/share/doc').glob('libqt6core6*/copyright'))) if p.is_file()), None)
    if not lgpl:
        raise SystemExit("missing Qt's license text (/usr/share/common-licenses/LGPL-3)")
    shutil.copyfile(lgpl, licenses / 'qt-LGPL-3.0.txt')
    os.chmod(licenses / 'qt-LGPL-3.0.txt', 0o644)
    (licenses / 'NOTICE-qt.txt').write_text(
        f'Qt {qt} (LGPL-3.0-only), the launcher\'s toolkit, linked dynamically: its libraries are the libQt6*.so files\n'
        f'in lib/ and its plugins are in lib/qt/plugins/; licenses/qt-LGPL-3.0.txt.\n', encoding='utf-8')
    # Prove it, as the packager does: the launcher's and the plugins' own Qt dependencies resolve inside lib/.
    env = {k: v for k, v in os.environ.items() if k != 'LD_LIBRARY_PATH'}
    wrong = []
    for binary in (launcher, *hosts, *plugins, *(lib / s for s in copied)):
        out = subprocess.run(['ldd', str(binary)], capture_output=True, text=True, env=env).stdout
        dynamic = subprocess.run(['readelf', '-d', str(binary)], capture_output=True, text=True).stdout
        needed = {line.split('[', 1)[1].split(']', 1)[0] for line in dynamic.splitlines() if '(NEEDED)' in line}
        for soname, where in pkg.ldd_text(out).items():
            if soname not in needed:   # what a binary's RUNPATH serves: its own dependencies (as the packager checks)
                continue
            # Anything but the system's own (glibc, X11, GL, sound) must come from lib/, never from the build host.
            if pkg.bundled(soname) and where != 'not found' and Path(where).resolve() != (lib / soname).resolve():
                wrong.append(f'{binary.name}: {soname} -> {where}')
            if where == 'not found':
                wrong.append(f'{binary.name}: {soname} not found')
    if wrong:
        raise SystemExit('the Qt runtime does not resolve inside lib/:\n  ' + '\n  '.join(wrong[:20]))
    print(f'qt runtime: Qt {qt}, {len(copied)} libraries and {len(plugins)} plugins beside the launcher and melee_source')


if __name__ == '__main__':
    main()
