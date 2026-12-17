"""The release file manifest the updater uses to remove files a newer release no longer ships."""
import hashlib
import json
from pathlib import Path

NAME = 'release-manifest.json'


def _check_path(relative):
    if not relative or relative.startswith('/') or '\\' in relative or len(relative) > 900 or (len(relative) > 1 and relative[1] == ':'):
        raise SystemExit(f'release file name the updater cannot use safely: {relative!r}')
    parts = relative.split('/')
    if any(part in ('', '.', '..') for part in parts):
        raise SystemExit(f'release file path the updater cannot use safely: {relative!r}')
    if any(ord(c) < 32 or ord(c) == 127 or c in '"*?<>|' for c in relative):
        raise SystemExit(f'release file name the updater cannot use safely: {relative!r}')


def write_release_manifest(folder):
    """Write folder/release-manifest.json and return how many shipped files it names.

    Every regular file in the archive is listed except crash symbols (*.dbg, which are not archived)
    and the manifest itself. Paths are POSIX-style relative paths, so the Windows and Linux updaters
    read the same file.
    """
    folder = Path(folder)
    rows = []
    for path in sorted((p for p in folder.rglob('*') if p.is_file() or p.is_symlink()), key=lambda p: p.relative_to(folder).as_posix()):
        relative = path.relative_to(folder).as_posix()
        if relative == NAME or path.suffix == '.dbg':
            continue
        if path.is_symlink():
            raise SystemExit(f'symlink in the release folder; ship its target instead: {path}')
        _check_path(relative)
        digest = hashlib.sha256()
        with path.open('rb') as data:
            for piece in iter(lambda: data.read(1024 * 1024), b''):
                digest.update(piece)
        rows.append({'path': relative, 'size': path.stat().st_size, 'sha256': digest.hexdigest()})
    payload = {'format': 1, 'files': rows}
    (folder / NAME).write_text(json.dumps(payload, separators=(',', ':'), ensure_ascii=True) + '\n', encoding='ascii')
    return len(rows)
