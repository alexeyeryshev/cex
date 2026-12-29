#!/usr/bin/env python3
"""Measures the size of each app with the same method for all: bundle, Mach-O files, ZIP, DMG, and system libraries.

The ZIP comes from `ditto`, as in the build script of Hex. The DMG is an LZMA image (ULMO) with the app and a link to
/Applications, as in the Hex releases. Its size changes by up to 3 % from run to run, so the smallest of three images counts.
The libraries are the system libraries that the Mach-O files name in `otool -L`.

Usage: size.py --out results.json [--impl rust,blood,cex]
"""
import argparse, json, os, re, subprocess, sys, tempfile

ROOT = os.environ.get("HEX_BENCH_ROOT", "/tmp/hexbench")
HERE = os.path.dirname(os.path.abspath(__file__))
APP = dict(rust=f"{ROOT}/rust/x/Hex.app", blood=f"{ROOT}/blood/x/Hex.app", cex=os.path.join(HERE, "..", "build", "Cex.app"))
MAGIC = (b"\xcf\xfa\xed\xfe", b"\xca\xfe\xba\xbe")

def sh(*argv): return subprocess.run(argv, check=True, capture_output=True, text=True).stdout

def measure(app):
    files = [p for d, _, names in os.walk(app) for n in names if not os.path.islink(p := os.path.join(d, n))]
    code = [p for p in files if open(p, "rb").read(4) in MAGIC]
    libs = {m for p in code for m in re.findall(r"^\t(/(?:usr/lib|System)\S+)", sh("otool", "-L", p), re.M)}
    with tempfile.TemporaryDirectory(dir="/tmp") as t:
        os.makedirs(f"{t}/dmg")
        sh("cp", "-cR", app, f"{t}/dmg/")
        os.symlink("/Applications", f"{t}/dmg/Applications")
        images = [f"{t}/{n}.dmg" for n in range(3)]
        for image in images: sh("hdiutil", "create", "-quiet", "-fs", "APFS", "-format", "ULMO", "-volname", "App", "-srcfolder", f"{t}/dmg", image)
        sh("ditto", "-c", "-k", "--sequesterRsrc", "--keepParent", app, f"{t}/a.zip")
        return dict(bundle_mb=sum(map(os.path.getsize, files)) / 1e6, code_mb=sum(map(os.path.getsize, code)) / 1e6,
                    dmg_mb=min(map(os.path.getsize, images)) / 1e6, zip_mb=os.path.getsize(f"{t}/a.zip") / 1e6, system_libraries=len(libs), libraries=sorted(libs))

ap = argparse.ArgumentParser()
ap.add_argument("--out", required=True); ap.add_argument("--impl", default="rust,blood,cex")
a = ap.parse_args()
res = {i: measure(APP[i]) for i in a.impl.split(",")}
for i, r in res.items(): print(i, {k: round(v, 1) for k, v in r.items() if k != "libraries"})
json.dump(res, open(a.out, "w"), indent=1)
