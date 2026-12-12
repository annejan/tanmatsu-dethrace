#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Compares two bench runs (port/dr_bench.c, docs/bench.md).
#
#   python3 tools/bench_compare.py A B
#
# A and B are bench_frames.csv files (the frames of a run) or bench.txt
# files (the summary lines; the last line of each is used).
#
# CSV: the pictures (the hash of each frame, the chain) and the times. The
# frames of two runs with the same options are the same scene, so the
# times are compared frame by frame: for each phase, the median of
# B's time / A's time over the frames of both, and the middle half of
# those ratios. Frames with a loop on the clock (more than 400 reads: a
# recovery's palette fade) are left out of the times, as in the summary.
#
# Exit code: 0 when the hash chains are the same, 1 when they differ, 2 on
# a usage error.

import csv
import re
import statistics
import sys

SPIN_READS = 400  # port/dr_bench.c
PHASES = (("o", "outside"), ("c", "cockpit"))


def read_csv(path):
    with open(path, newline="") as f:
        rows = list(csv.DictReader(f))
    frames = {}
    for r in rows:
        frames[int(r["frame"])] = {
            "phase": r["phase"],
            "us": int(r["us"]) - int(r["hash_us"]),
            "reads": int(r.get("reads", 0)),
            "hash": r["hash"],
            "chain": r["chain"],
        }
    return frames


def quantile(values, q):
    v = sorted(values)
    if not v:
        return float("nan")
    i = q * (len(v) - 1)
    lo = int(i)
    hi = min(lo + 1, len(v) - 1)
    return v[lo] + (v[hi] - v[lo]) * (i - lo)


def compare_csv(a_path, b_path):
    a = read_csv(a_path)
    b = read_csv(b_path)
    common = sorted(set(a) & set(b))
    print(f"frames: A {len(a)}, B {len(b)}, both {len(common)}")
    if len(a) != len(b):
        print("  not the same number of frames: a run ended early, or other options")

    # The pictures.
    differ = [k for k in common if a[k]["hash"] != b[k]["hash"]]
    chain_first = next((k for k in common if a[k]["chain"] != b[k]["chain"]), None)
    last = common[-1] if common else None
    same = last is not None and chain_first is None and len(a) == len(b)
    if same:
        print(f"pictures: the same, hash chain {a[last]['chain']} over {len(common)} frames")
    else:
        if chain_first is None:
            print("pictures: the same in the frames of both, but the runs have different lengths")
        else:
            print(f"pictures: DIFFER from frame {chain_first} on ({len(differ)} frames differ)")
            print(f"  first frame that differs: {differ[0] if differ else chain_first}"
                  f" (phase {a[chain_first]['phase']}); A hash {a[chain_first]['hash']}, B hash {b[chain_first]['hash']}")
            print(f"  chain at the end: A {a[last]['chain']}, B {b[last]['chain']}")

    # The times, frame by frame.
    print("times (B / A, frame by frame; < 1: B is faster):")
    for code, name in PHASES + (("oc", "both"),):
        pairs = [(a[k]["us"], b[k]["us"]) for k in common
                 if a[k]["phase"] in code and b[k]["phase"] in code
                 and a[k]["reads"] <= SPIN_READS and b[k]["reads"] <= SPIN_READS
                 and a[k]["us"] > 0 and b[k]["us"] > 0]
        if not pairs:
            print(f"  {name}: no frames")
            continue
        ratios = [y / x for x, y in pairs]
        ta = sum(x for x, _ in pairs)
        tb = sum(y for _, y in pairs)
        print(f"  {name}: {len(pairs)} frames, median {statistics.median(ratios):.4f}, middle half "
              f"{quantile(ratios, 0.25):.4f} to {quantile(ratios, 0.75):.4f}; "
              f"A {len(pairs) * 1e6 / ta:.2f} fps, B {len(pairs) * 1e6 / tb:.2f} fps")
    return 0 if same else 1


def read_summary(path):
    with open(path) as f:
        lines = [line for line in f if line.startswith("bench ")]
    if not lines:
        raise SystemExit(f"bench_compare.py: no summary line in {path}")
    line = lines[-1]
    chain = re.search(r"hash chain ([0-9a-f]{8}) over (\d+) frames", line)
    fps = dict(re.findall(r"(outside|cockpit) \d+ frames [\d.]+ s ([\d.]+) fps", line))
    head = line.split(":", 1)[0]
    return {"chain": chain.group(1) if chain else None, "frames": chain.group(2) if chain else None,
            "fps": fps, "head": head, "status": line.rstrip().rsplit("; ", 1)[-1]}


def compare_txt(a_path, b_path):
    a = read_summary(a_path)
    b = read_summary(b_path)
    if a["head"].split(" ", 2)[2:] != b["head"].split(" ", 2)[2:]:
        print(f"options differ:\n  A {a['head']}\n  B {b['head']}")
    print(f"status: A {a['status']}; B {b['status']}")
    for _, name in PHASES:
        fa, fb = a["fps"].get(name), b["fps"].get(name)
        if fa and fb:
            print(f"{name}: A {fa} fps, B {fb} fps, B / A {float(fb) / float(fa):.4f}")
    same = a["chain"] is not None and a["chain"] == b["chain"] and a["frames"] == b["frames"]
    print(f"hash chain: A {a['chain']} over {a['frames']} frames, B {b['chain']} over {b['frames']} frames: "
          + ("the same" if same else "DIFFER (compare the CSV files for the first frame)"))
    return 0 if same else 1


def main(argv):
    if len(argv) != 3:
        print("usage: python3 tools/bench_compare.py A B  (bench_frames.csv or bench.txt)", file=sys.stderr)
        return 2
    if argv[1].endswith(".csv") and argv[2].endswith(".csv"):
        return compare_csv(argv[1], argv[2])
    return compare_txt(argv[1], argv[2])


if __name__ == "__main__":
    sys.exit(main(sys.argv))
