#!/usr/bin/env python3
"""Measures a complete release build of Cex in a new folder. The speech engine is a prebuilt archive, as in the CI of Hex.

Usage: build.py --out results.json [--folder build/bench] [--idle PERCENT]     The folder must not exist. With `--idle 80`, the
build starts when the fast cores are idle for 80 % or more.
"""
import argparse, json, os, resource, subprocess, sys, time
import quiet

ap = argparse.ArgumentParser()
ap.add_argument("--out", required=True)
ap.add_argument("--folder", default="build/bench")
ap.add_argument("--idle", type=float, default=0)
a = ap.parse_args()
root = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
if os.path.exists(os.path.join(root, a.folder)): sys.exit(f"{a.folder} exists; select a new folder")
free, started = quiet.wait(a.idle), time.monotonic()
subprocess.run(["make", f"-j{os.cpu_count()}", f"OUT={a.folder}", "app"], cwd=root, check=True, stdout=subprocess.DEVNULL)
wall, used = time.monotonic() - started, resource.getrusage(resource.RUSAGE_CHILDREN)
lines = sum(sum(1 for _ in open(os.path.join(d, f), errors="replace"))
            for d, _, names in os.walk(os.path.join(root, "src")) for f in names if f.endswith((".cpp", ".mm", ".hpp", ".h")))
result = dict(idle=free, cex=dict(wall_s=wall, cpu_s=used.ru_utime + used.ru_stime, cores=os.cpu_count(), lines=lines))
print(json.dumps(result, default=lambda x: round(x, 1)))
json.dump(result, open(a.out, "w"), indent=1)
