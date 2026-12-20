#!/usr/bin/env python3
"""Build the iPhone guest from this checkout without a desktop build."""
import argparse
import os
from pathlib import Path
import subprocess
import sys

here = Path(__file__).resolve().parent
root = here.parents[2]
out = root / 'build-ios/native'
sys.path.insert(0, str(root / 'tools'))
import snapshot_audio_ranges


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--jobs', type=int, default=6)
    args = parser.parse_args()
    b = root / 'build-ios/game'
    out.mkdir(parents=True, exist_ok=True)

    def run(*cmd):
        subprocess.run(cmd, cwd=root, check=True)

    if not (root / 'sourceport/extern/melee/.git').exists():
        run('git', 'submodule', 'update', '--init', '--depth', '1', 'sourceport/extern/melee')
    run(sys.executable, 'tools/prepare_native_sources.py')
    run('cmake', '-S', 'sourceport/game', '-B', b, '-G', 'Ninja',
        '-DCMAKE_TOOLCHAIN_FILE=' + str(root / 'sourceport/cmake/linux-aarch64.cmake'),
        '-DCMAKE_C_FLAGS=-DMU_IOS=1 -fno-unwind-tables -fno-asynchronous-unwind-tables -I"' +
        str(root / 'sourceport/game/axnative') + '"')
    cache = (b / 'CMakeCache.txt').read_text().splitlines()
    gcc = next(line.split('=', 1)[1] for line in cache if line.startswith('MU_AARCH64_GCC:'))
    ld = subprocess.check_output([gcc, '-print-prog-name=ld'], text=True).strip()
    # Ninja builds the generated headers, event objects and SDK math as well.
    # Stop before the Linux shared-library link and preserve the game's link order.
    link = next(s for s in (b / 'build.ninja').read_text().splitlines()
                if s.startswith('build melee_game.so:'))
    objects = link.split(' |')[0].split()[3:]
    if len(objects) < 1000 or any(not x.endswith('.o') for x in objects):
        raise SystemExit('Incomplete native source manifest')
    run('ninja', '-C', b, '-j', str(args.jobs), *objects)
    compiled = [b / x for x in objects]
    libgcc = subprocess.check_output([gcc,'-print-libgcc-file-name'],text=True).strip()
    linkmap=out/'guest.ldmap'
    guest=out/'guest.o.tmp'
    subprocess.run([ld,'-r','-T',here/'layout.ld','-Map',linkmap,'-o',guest,*compiled,libgcc],check=True)
    # This relocatable object has a separate zero-based address for each
    # section. Retain the section together with each Mac snapshot exclusion.
    with linkmap.open() as source:
        ranges=list(snapshot_audio_ranges.audio_ranges(source,0))
    missing=set(snapshot_audio_ranges.FILES)-{r[3] for r in ranges}
    if missing:
        raise SystemExit('Missing sound rollback exclusions: '+', '.join(sorted(missing)))
    header=out/'ios_sound_ranges.h'
    header.write_text(''.join(f'{{{str(section=="bss").lower()}, {offset}, {size}}}, // {name}\n'
                              for offset,size,section,name in ranges))
    os.replace(guest,out/'guest.o')
    print('Sound snapshot exclusions:',len(ranges),'ranges,',sum(r[1] for r in ranges),'bytes')
    print('Built',len(objects),'objects in',out/'guest.o')

if __name__ == '__main__':
    main()
