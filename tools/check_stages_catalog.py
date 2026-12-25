#!/usr/bin/env python3
# The curated custom stages the launchers' Custom stages page offers (stages-catalog.json) and the files it names
# (stages/<id>.sbstage). Both launchers download a stage from this repository's main branch into
# Mods/StageBuilder/imports, and the release packagers put every listed stage there already.
#
#   check_stages_catalog.py                 check the catalog against stages/ (CI)
#   check_stages_catalog.py --update        rewrite each entry's sha256 and size from its file
#   check_stages_catalog.py --add <id> [--host battlefield]
#                                           list stages/<id>.sbstage, its name, author, host and description read
#                                           from the file's meta.json when it has one
#   check_stages_catalog.py --install <folder>
#                                           copy the catalog and every listed stage into a release folder
#                                           (StageBuilder/stages-catalog.json, Mods/StageBuilder/imports/<id>.sbstage)
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
import hashlib
import json
import re
import shutil
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CATALOG = ROOT / 'stages-catalog.json'
ID = re.compile(r'^[a-z0-9_-]{1,64}$')
MAX_SIZE = 8 << 20          # the launchers refuse anything larger (launcher_stage_catalog.h kMaxSize)
TEXT_LIMITS = {'name': 64, 'author': 64, 'description': 300}


def load(path=CATALOG):
    return json.loads(path.read_text(encoding='utf-8'))


def save(data, path=CATALOG):
    path.write_text(json.dumps(data, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')


def check(data, root=ROOT):
    """Every problem with the catalog, as lines; empty when it is good."""
    errors = []
    if data.get('version') != 1:
        errors.append('version must be 1')
    stages = data.get('stages')
    if not isinstance(stages, list):
        return errors + ['stages must be a list']
    seen = set()
    for i, s in enumerate(stages):
        where = f'stages[{i}]'
        if not isinstance(s, dict):
            errors.append(f'{where}: not an object')
            continue
        sid = s.get('id', '')
        where = f'stage {sid or i}'
        if not isinstance(sid, str) or not ID.match(sid):
            errors.append(f'{where}: id must be 1-64 of a-z 0-9 _ -')
            continue
        if sid in seen:
            errors.append(f'{where}: listed twice')
        seen.add(sid)
        for key, limit in TEXT_LIMITS.items():
            value = s.get(key)
            if key != 'description' or value is not None:
                if not isinstance(value, str) or not value.strip() or len(value) > limit or '\n' in value:
                    errors.append(f'{where}: {key} must be one line of 1-{limit} characters')
        if not isinstance(s.get('host'), str) or not ID.match(s.get('host', '')):
            errors.append(f'{where}: host must be a stage id such as battlefield or final_destination')
        if s.get('file') != f'stages/{sid}.sbstage':
            errors.append(f'{where}: file must be stages/{sid}.sbstage')
            continue
        f = root / s['file']
        if not f.is_file():
            errors.append(f'{where}: {s["file"]} is missing')
            continue
        blob = f.read_bytes()
        if len(blob) > MAX_SIZE:
            errors.append(f'{where}: larger than {MAX_SIZE} bytes')
        if s.get('size') != len(blob):
            errors.append(f'{where}: size is {s.get("size")}, the file has {len(blob)} (run with --update)')
        if s.get('sha256') != hashlib.sha256(blob).hexdigest():
            errors.append(f'{where}: sha256 does not match the file (run with --update)')
    return errors


def update(data, root=ROOT):
    for s in data.get('stages', []):
        f = root / s.get('file', '')
        if f.is_file():
            blob = f.read_bytes()
            s['sha256'] = hashlib.sha256(blob).hexdigest()
            s['size'] = len(blob)


def meta(path):
    """The meta.json of a zipped .sbstage, or {}."""
    try:
        with zipfile.ZipFile(path) as z:
            for name in z.namelist():
                if name.rsplit('/', 1)[-1] == 'meta.json':
                    return json.loads(z.read(name).decode('utf-8'))
    except (zipfile.BadZipFile, ValueError, KeyError):
        pass
    return {}


def add(data, sid, host, root=ROOT):
    path = root / 'stages' / f'{sid}.sbstage'
    if not path.is_file():
        raise SystemExit(f'{path} is missing')
    m = meta(path)
    entry = {
        'id': sid,
        'name': str(m.get('name') or sid.replace('_', ' ').title())[:TEXT_LIMITS['name']],
        'author': str(m.get('author') or 'Unknown')[:TEXT_LIMITS['author']],
        'host': host or str(m.get('host') or 'battlefield'),
        'description': ' '.join(str(m.get('description') or '').split())[:TEXT_LIMITS['description']],
        'file': f'stages/{sid}.sbstage',
    }
    if not entry['description']:
        del entry['description']
    data['stages'] = [s for s in data.get('stages', []) if s.get('id') != sid] + [entry]
    update(data, root)


def install(folder, root=ROOT, catalog=CATALOG):
    """Copies the catalog and its stages into a release folder. Returns how many stages."""
    data = load(catalog)
    errors = check(data, root)
    if errors:
        raise SystemExit('stages-catalog.json: ' + '; '.join(errors))
    (folder / 'StageBuilder').mkdir(parents=True, exist_ok=True)
    shutil.copy2(catalog, folder / 'StageBuilder' / 'stages-catalog.json')
    imports = folder / 'Mods' / 'StageBuilder' / 'imports'
    imports.mkdir(parents=True, exist_ok=True)
    for s in data['stages']:
        shutil.copy2(root / s['file'], imports / f'{s["id"]}.sbstage')
    return len(data['stages'])


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--update', action='store_true')
    ap.add_argument('--add', metavar='ID')
    ap.add_argument('--host', help='default: the host in the file\'s meta.json, else battlefield')
    ap.add_argument('--install', type=Path, metavar='FOLDER')
    args = ap.parse_args()
    if args.install:
        print(f'{install(args.install)} custom stages in {args.install}')
        return 0
    data = load()
    if args.add:
        add(data, args.add, args.host)
    if args.add or args.update:
        update(data)
        save(data)
    errors = check(data)
    for e in errors:
        print(f'stages-catalog.json: {e}', file=sys.stderr)
    if not errors:
        print(f'stages-catalog.json: {len(data["stages"])} stages, all match their files')
    return 1 if errors else 0


if __name__ == '__main__':
    sys.exit(main())
