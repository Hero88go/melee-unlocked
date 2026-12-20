"""Run two muted copies of the native game and check every common finalized frame."""
from pathlib import Path
import os
import re
import secrets
import subprocess
import sys

device, directory, disc, service = sys.argv[1:]
out = Path(directory)
base = 30000 + secrets.randbelow(20000)
args = [[str(base)], [str(base)]]
if service == "yougame":
    output = subprocess.check_output(["port/ios/test-yougame-pair.sh", device], text=True, timeout=60)
    print(output, flush=True)
    routes = re.findall(r"^ROUTE ([01]) (\d+) 127\.0\.0\.1:(\d+)$", output, re.M)
    if len(routes) != 2 or {r[0] for r in routes} != {"0", "1"}:
        sys.exit("missing authenticated room routes")
    for seat, local, remote in routes:
        args[int(seat)] = [local, remote]
    if args[0] != args[1][::-1] or not all(30000 <= int(v) < 50000 for v in args[0]):
        sys.exit("invalid room routes")
elif service != "slippi":
    sys.exit("choose slippi or yougame")
barrier = out / ("finish-" + secrets.token_hex(8))
children = []
results = []
reports = []
for seat in range(2):
    card = out / str(seat) / "Card A"
    card.mkdir(exist_ok=True, parents=True)
    with (out / f"{seat}.log").open("wb") as log:
        children.append(subprocess.Popen(["xcrun", "simctl", "spawn", device, out / "duel",
            disc, card, str(seat), *args[seat], barrier], stdout=log, stderr=subprocess.STDOUT))
try:
    codes = [p.wait(timeout=110) for p in children]
finally:
    for child in children:
        if child.poll() is None:
            child.kill()
            child.wait()
    for seat in range(2):
        Path(str(barrier) + str(seat)).unlink(missing_ok=True)
if any(codes):
    sys.exit(f"game processes returned {codes}")
for seat in range(2):
    log = (out / f"{seat}.log").read_text(errors="replace")
    rewinds = re.findall(r"^REWIND (\d+)$", log, re.M)
    if (os.getenv("MU_DUEL_STRESS") == "1" and not rewinds) or "host refused command" in log:
        sys.exit(f"rollback diagnostics failed for seat {seat}")
    print(f"Seat {seat} verified {len(rewinds)} forced rewinds")
    report = re.findall(r"^RESULT (\d+) (\d+) (\d+)$", log, re.M)
    if len(report) != 1 or report[0][2] != "1":
        sys.exit(f"expected one timed finish for player {seat}, received {report}")
    reports.append(report[0])
    frames = {}
    for num, value in re.findall(r"^FINAL (\d+) ([0-9a-f]{8})$", log, re.M):
        frame = int(num)
        if frames.setdefault(frame, value) != value:
            sys.exit(f"changed finalized frame {frame} for player {seat}")
    results.append(frames)
if reports[0] != reports[1]:
    sys.exit(f"mismatched results {reports}")
print("PASS: same timed finish, frame count and winner", reports[0])
shared = sorted(results[0].keys() & results[1].keys())
for frame in shared:
    if results[0][frame] != results[1][frame]:
        sys.exit(f"game state differs at frame {frame}")
if len(shared) < 300 or len(set(results[0].values())) < 100:
    sys.exit(f"insufficient shared checksums ({len(shared)})")
print(f"PASS: {len(shared)} matching finalized game checksums, frames {shared[0]} to {shared[-1]}")
