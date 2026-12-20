#!/bin/bash
# Test the signed-compatible native image with a publisher-supplied ISO.
# SPDX-License-Identifier: GPL-2.0-or-later
set -euo pipefail
cd "$(dirname "$0")/../.."
iso="$1"
mkdir -p build-ios/native
out="$(mktemp -d "$PWD/build-ios/native/match.XXXXXXXX")"
echo "Test logs: $out"
MU_TEST_DATA="$out" MU_TEST_RESTART=1 MU_EXPECT_VS=1 port/ios/test-engine.sh "$iso" 2250 port/ios/Tests/versus.txt >"$out/record.log" 2>&1
file="$(find "$out/Replays" -type f -name '*.slp' |sort |tail -1)"
test -s "$file"
MU_PLAYBACK="$file" build-ios/native/test-engine "$iso" "$out/Card A" 1800 >"$out/watch.log" 2>&1
python3 - "$out/record.log" "$out/watch.log" <<'PY'
from pathlib import Path
import re,sys
def read(path):
    # On final fetch the game begins scene teardown without advancing the
    # frame number. Only the last game session and actual frames are comparable.
    text=Path(path).read_text().rsplit('Image ',1)[-1].split('replay: the recording ends at frame')[0]
    rows=re.findall(r'state: retrace=\d+ scene=\d+/\d+ match_frame=(\d+) (rng=\w+ p1=.*)',text)
    return {int(n):s for n,s in rows if int(n)>0}
recorded,played=map(read,sys.argv[1:])
assert Path(sys.argv[1]).read_text().count("Recorded Slippi through frame")==2
assert len(recorded)>600 and recorded==played, (len(recorded),len(played))
assert len({s.split('p1=')[1].split(' ')[0] for s in played.values()})>=3
print(f"Restart and Slippi round trip passed. RNG and fighter states agree across {len(played)} frames.")
PY
mkdir -p "$out/rollback/Card A"
MU_TEST_ROLLBACK=1 MU_TEST_RESTART=1 MU_EXPECT_VS=1 build-ios/native/test-engine "$iso" "$out/rollback/Card A" \
    2120 port/ios/Tests/versus.txt >"$out/rollback.log" 2>&1
grep 'Seven-frame restore' "$out/rollback.log"
