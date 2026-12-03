#!/usr/bin/env python3
"""Builds, signs, checks and uploads the Mac release as a draft GitHub release.

    python3 port/mac/release_mac.py --iso path/to/melee.iso
    python3 port/mac/release_mac.py --iso <iso> --identity "Developer ID Application: ..." --notarize PROFILE

For each architecture (arm64, then x86_64: the two builds share build-mac-full/gen, so never at once) it
runs port/mac/build_all.sh, which rebuilds only what changed since the last run, so the apps always match
HEAD. Then it copies the app to build-mac-release/<version>/<arch>/, signs it with sign_app.py
(hardened runtime, ad hoc unless --identity is given), verifies the signature, zips it as
MeleeUnlocked-<version>-macos-<arch>.zip, unzips that zip again and runs the smoke test on the unzipped
copy with a throwaway home folder. Last, it writes SHA256SUMS and the release notes and creates a draft
release on the repository behind `origin` (tag mac-v<version> by default), which you publish yourself.

The disc is only read to build: build_all.sh and package_full.py keep it, and anything made from it,
out of the app.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import hashlib
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'port/mac'))
import sign_app  # noqa: E402

APPS = {'arm64': ROOT / 'build-mac-full-arm64-squad/MeleeUnlocked.app',
        'x86_64': ROOT / 'build-mac-full-squad/MeleeUnlocked.app'}
WHO = {'arm64': 'Apple silicon Macs (M1 and later), native',
       'x86_64': 'Intel Macs (also runs on Apple silicon under Rosetta)'}


def run(*cmd, **kw):
    print('+', ' '.join(str(c) for c in cmd), flush=True)
    return subprocess.run([str(c) for c in cmd], check=True, **kw)


def out(*cmd):
    return subprocess.run([str(c) for c in cmd], check=True, capture_output=True, text=True, cwd=ROOT).stdout.strip()


def repo_of_origin():
    url = out('git', 'remote', 'get-url', 'origin')
    m = re.search(r'github\.com[:/]([^/]+/[^/]+?)(?:\.git)?$', url)
    if not m:
        raise SystemExit(f'origin ({url}) is not a GitHub repository; pass --repo')
    return m.group(1)


def preconditions(upload):
    dirty = out('git', 'status', '--porcelain', '--untracked-files=no', '--ignore-submodules=dirty')
    if dirty:
        raise SystemExit(f'Commit or stash these first, so the release matches a commit:\n{dirty}')
    if upload:
        sha = out('git', 'rev-parse', 'HEAD')
        if not any(b.startswith('origin/') for b in out('git', 'branch', '-r', '--contains', sha).split()):
            raise SystemExit(f'HEAD ({sha[:10]}) is not on origin yet: push it first')


def smoke(app, iso):
    """The smoke test (port/mac/README.md), on a throwaway home so no real profile or Slippi login is touched."""
    with tempfile.TemporaryDirectory(prefix='mu-release-smoke-') as tmp:
        tmp = Path(tmp)
        env = dict(os.environ, SDL_AUDIODRIVER='dummy', HOME=str(tmp / 'home'))
        for name in ('DATA', 'CONFIG', 'CACHE', 'STATE'):
            env[f'XDG_{name}_HOME'] = str(tmp / name.lower())
        for d in ('home', 'data', 'config', 'cache', 'state', 'user'):
            (tmp / d).mkdir()
        exe = app / 'Contents/MacOS/MeleeUnlocked'
        r = subprocess.run([str(exe), '--iso', str(iso), '--headless', '--frames', '600', '--volume', '0',
                            '--user-dir', str(tmp / 'user')], env=env, capture_output=True, text=True, timeout=600)
        log = r.stdout + r.stderr
        for f in (tmp / 'user').rglob('melee_port.log'):
            log += f.read_text(errors='replace')
        if r.returncode != 0 or 'canary sites 0' not in log:
            print(log[-4000:])
            raise SystemExit(f'Smoke test failed for {app} (exit {r.returncode})')
        print(f'smoke test passed: {app}', flush=True)


def sha256(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for chunk in iter(lambda: f.read(1 << 20), b''):
            h.update(chunk)
    return h.hexdigest()


def notes(version, archs, adhoc):
    lines = [f'Melee Unlocked {version} for macOS, built from the same game version as the Windows and Linux',
             'releases. Bring your own Melee NTSC 1.02 disc image: the app asks for it the first time it opens.', '',
             '## Download', '']
    for arch in archs:
        lines.append(f'- `MeleeUnlocked-{version}-macos-{arch}.zip`: {WHO[arch]}')
    lines += ['', 'Needs macOS 15 or later. Unzip it and move **MeleeUnlocked.app** to Applications.', '']
    if adhoc:
        lines += ['## First start', '',
                  'This build is not notarized by Apple yet, so macOS stops it the first time:', '',
                  '1. Double-click MeleeUnlocked.app and close the warning.',
                  '2. Open System Settings > Privacy & Security, scroll down, and click **Open Anyway** next to',
                  '   MeleeUnlocked.',
                  '3. Open the app again and confirm. Later starts open normally.', '',
                  'Or in Terminal: `xattr -dr com.apple.quarantine /Applications/MeleeUnlocked.app`', '']
    lines += ['## GameCube adapter', '',
              'Wii U mode works with [GCAdapterDriver](https://github.com/secretkeysio/GCAdapterDriver) installed,',
              'as for Slippi Dolphin. Only one program can use the adapter, so close Dolphin first.', '',
              '## Checks', '', '`SHA256SUMS` lists each zip\'s SHA-256.', '']
    return '\n'.join(lines)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--iso', type=Path, required=True, help='Melee NTSC 1.02 disc, to build and for the smoke test')
    ap.add_argument('--arch', action='append', choices=list(APPS), help='only this architecture (repeatable)')
    ap.add_argument('--identity', default='-', help='Developer ID Application identity (default: ad hoc)')
    ap.add_argument('--notarize', metavar='PROFILE', help='notarytool keychain profile; needs --identity')
    ap.add_argument('--repo', help='owner/name for the release (default: the origin remote)')
    ap.add_argument('--tag', help='release tag (default: mac-v<VERSION>)')
    ap.add_argument('--skip-build', action='store_true', help='use the apps as they are (for testing this script)')
    ap.add_argument('--no-upload', action='store_true', help='make and check the zips, but create no release')
    args = ap.parse_args()
    if args.notarize and args.identity == '-':
        raise SystemExit('notarization needs a Developer ID Application identity (--identity)')
    iso = args.iso.resolve()
    if not iso.is_file():
        raise SystemExit(f'No disc at {iso}')
    archs = args.arch or ['arm64', 'x86_64']
    version = (ROOT / 'VERSION').read_text().strip()
    tag = args.tag or f'mac-v{version}'
    upload = not args.no_upload
    repo = (args.repo or repo_of_origin()) if upload else None
    preconditions(upload)
    sha = out('git', 'rev-parse', 'HEAD')

    dist = ROOT / 'build-mac-release' / version
    shutil.rmtree(dist, ignore_errors=True)
    dist.mkdir(parents=True)
    zips = []
    for arch in archs:
        if not args.skip_build:
            run(ROOT / 'port/mac/build_all.sh', '--arch', arch, iso, cwd=ROOT)
        built = APPS[arch]
        if not (built / 'Contents/Info.plist').is_file():
            raise SystemExit(f'No app at {built}: run port/mac/build_all.sh --arch {arch} <iso>')
        app = dist / arch / 'MeleeUnlocked.app'
        app.parent.mkdir()
        run('ditto', built, app)
        sign_app.sign(app, args.identity)
        if args.notarize:
            sign_app.notarize(app, args.notarize)
        run('codesign', '--verify', '--deep', '--strict', '--verbose=2', app)
        z = dist / f'MeleeUnlocked-{version}-macos-{arch}.zip'
        run('ditto', '-c', '-k', '--sequesterRsrc', '--keepParent', app, z)
        with tempfile.TemporaryDirectory(prefix='mu-release-unzip-') as tmp:
            run('ditto', '-x', '-k', z, tmp)
            unzipped = Path(tmp) / 'MeleeUnlocked.app'
            run('codesign', '--verify', '--deep', '--strict', unzipped)
            smoke(unzipped, iso)
        zips.append(z)

    sums = dist / 'SHA256SUMS'
    sums.write_text(''.join(f'{sha256(z)}  {z.name}\n' for z in zips))
    notes_file = dist / 'NOTES.md'
    notes_file.write_text(notes(version, archs, args.identity == '-'))
    print(f'\nMade in {dist}:', *[p.name for p in zips], sums.name, notes_file.name, sep='\n  ')
    if not upload:
        return 0

    env = dict(os.environ)
    owner = repo.split('/')[0]
    token = subprocess.run(['gh', 'auth', 'token', '--user', owner], capture_output=True, text=True)
    if token.returncode == 0 and token.stdout.strip():
        env['GH_TOKEN'] = token.stdout.strip()   # gh may be signed in to several accounts; use the repo owner's
    run('gh', 'release', 'create', tag, '--draft', '--target', sha, '-R', repo,
        '--title', f'Melee Unlocked {version} for macOS', '--notes-file', notes_file, *zips, sums, env=env)
    print(f'\nDraft release {tag} created on {repo}. Look it over on GitHub and publish it there.')
    return 0


if __name__ == '__main__':
    sys.exit(main())
