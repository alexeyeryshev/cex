#!/usr/bin/env python3
"""Measures the menu-bar app at rest: physical footprint, lifetime peak, and threads.

Starts each app hidden, with an isolated data folder and no model, waits SETTLE seconds,
reads `proc_pid_rusage` and `proc_pidinfo`, and then stops that process only.
The blood values are valid only if macOS gave Blood Hex its permissions. If not, it opens its settings window.
Usage: idle.py --out results.json [--impl rust,blood,cex] [--runs 3]
"""
import argparse, ctypes, json, os, signal, statistics, struct, subprocess, time

ROOT = os.environ.get("HEX_BENCH_ROOT", "/tmp/hexbench")
HERE = os.path.dirname(os.path.abspath(__file__))
B = f"{ROOT}/blood/x/Hex.app/Contents/MacOS/blood-hex"
APPS = dict(
    rust=[f"{ROOT}/rust/x/Hex.app/Contents/MacOS/hex", "app", "--hidden"],
    blood=[B, "--no-model", "--hotkey", "cmd-shift-2x", "--db", f"{ROOT}/home/blood-app/history.sqlite", "--socket", f"{ROOT}/home/blood-app/ctl.sock"],
    cex=[os.environ.get("CEX_BIN", os.path.join(HERE, "..", "build", "Cex.app", "Contents", "MacOS", "cex-app")), "--no-hotkey"])
ENV = dict(os.environ, HEX_APPLICATION_SUPPORT_DIR=f"{ROOT}/home/rust-app", HEX_DISABLE_UPDATES="1",
           BLOOD_HEX_HOME=f"{ROOT}/home/blood-app", CEX_HOME=f"{ROOT}/home/cex-app")
SETTLE = 9.0
libc = ctypes.CDLL("/usr/lib/libSystem.B.dylib")

def rusage(pid):
    buf = ctypes.create_string_buffer(1024)
    if libc.proc_pid_rusage(pid, 4, buf): raise OSError("proc_pid_rusage")
    f = struct.unpack_from("<16s36Q", buf.raw)[1:]  # rusage_info_v4: 16-byte UUID, then uint64 fields.
    return dict(footprint_mb=f[7] / 1e6, peak_mb=f[28] / 1e6)

def threads(pid):
    buf = ctypes.create_string_buffer(96)  # struct proc_taskinfo; pti_threadnum is int32 number 9 after 6 uint64.
    if libc.proc_pidinfo(pid, 4, ctypes.c_uint64(0), buf, 96) != 96: raise OSError("proc_pidinfo")
    return struct.unpack_from("<6Q12i", buf.raw)[6 + 9]

ap = argparse.ArgumentParser()
ap.add_argument("--out", required=True); ap.add_argument("--impl", default="rust,blood"); ap.add_argument("--runs", type=int, default=3)
a = ap.parse_args()
res = {i: [] for i in a.impl.split(",")}
for _ in range(a.runs):
    for i in res:
        p = subprocess.Popen(APPS[i], env=ENV, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            time.sleep(SETTLE)
            if p.poll() is not None: raise SystemExit(f"{i} stopped early with status {p.returncode}")
            m = dict(rusage(p.pid), threads=threads(p.pid)); res[i].append(m); print(i, m, flush=True)
        finally:
            if p.poll() is None:
                p.send_signal(signal.SIGTERM)
                try: p.wait(4)
                except subprocess.TimeoutExpired: p.kill(); p.wait()
json.dump({i: dict(runs=r, **{k: statistics.median(x[k] for x in r) for k in r[0]}) for i, r in res.items()}, open(a.out, "w"), indent=1)
