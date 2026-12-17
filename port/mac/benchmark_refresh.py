"""Summarize a Mac replay rendering log without emitting account or filesystem data."""
import argparse
import filecmp
import re
import statistics
from pathlib import Path


def summarize(log):
    readings = re.findall(r"^display: (\d+) fps .*?sim (\d+) Hz", log, re.M)
    intervals = re.findall(r"interval median ([\d.]+) ms, p99 ([\d.]+)", log)
    if not readings or not intervals or "game returned 0" not in log:
        raise ValueError("Expected a completed replay with at least one display and pacing report")
    print("Renderer FPS samples:", ", ".join(fps for fps, _ in readings))
    print("Simulation Hz samples:", ", ".join(hz for _, hz in readings))
    print("Median interval per reporting window (ms):", ", ".join(m for m, _ in intervals))
    print("99th percentile per window (ms):", ", ".join(p for _, p in intervals))
    # The renderer also prints individual slow frames. Include only periodic samples.
    samples = []
    for line in log.splitlines():
        if not line.startswith("glcost:"):
            continue
        fields = dict(re.findall(r"(\w+)=([\d.]+)", line))
        if int(fields.get("match", 0)) > 60 and int(fields["seq"]) % 60 == 0:
            samples.append(fields)
    if samples:
        for key in ("buffers", "draw", "total"):
            value = statistics.median(float(row[key]) for row in samples)
            print(f"Median {key} time ({len(samples)} periodic samples): {value:.3f} ms")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("logs", nargs="+", type=Path)
    parser.add_argument("--frames", nargs=2, type=Path, metavar=("CONTROL", "TEST"),
                        help="Require matching PPM captures of the same simulation frame")
    args = parser.parse_args()
    for i, path in enumerate(args.logs, 1):
        print(f"Run {i}")
        summarize(path.read_text(errors="replace"))

    if args.frames:
        for image in args.frames:
            with image.open("rb") as stream:
                if stream.read(2) != b"P6" or image.stat().st_size < 16:
                    parser.error("Expected binary PPM captures")
        if not filecmp.cmp(*args.frames, shallow=False):
            parser.error("Frame captures differ")
        print("Frame captures match byte for byte.")
