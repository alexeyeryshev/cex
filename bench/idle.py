#!/usr/bin/env python3
"""Measures the menu-bar app at rest: memory, peak memory at the start, threads, CPU time, and wake-ups.

Starts each app without a window and with an isolated data folder. It waits SETTLE seconds, reads `proc_pid_rusage` two
times with WATCH seconds between them, and then stops that process only.

The blood values are valid only if macOS gave Hex its permissions. If not, it opens its settings window.
Usage: idle.py --out results.json [--impl rust,blood,cex] [--runs 3] [--model]      --model also loads the speech model.
"""
import argparse, ctypes, json, os, signal, statistics, struct, subprocess, time

ROOT = os.environ.get("HEX_BENCH_ROOT", "/tmp/hexbench")
HERE = os.path.dirname(os.path.abspath(__file__))
CEX = os.environ.get("CEX_APP", os.path.join(HERE, "..", "build", "Cex.app", "Contents", "MacOS", "cex-app"))
SETTLE, WATCH = 8.0, 5.0
ap = argparse.ArgumentParser()
ap.add_argument("--out", required=True); ap.add_argument("--impl", default="rust,cex"); ap.add_argument("--runs", type=int, default=3)
ap.add_argument("--model", action="store_true")
a = ap.parse_args()

no_model = [] if a.model else ["--no-model"]
APPS = dict(
    rust=[f"{ROOT}/rust/x/Hex.app/Contents/MacOS/hex", "app", "--hidden"],
    blood=[f"{ROOT}/blood/x/Hex.app/Contents/MacOS/blood-hex", *no_model, "--hotkey", "cmd-shift-2x", "--db", f"{ROOT}/home/blood-app/history.sqlite", "--socket", f"{ROOT}/home/blood-app/ctl.sock"],
    cex=[CEX, "--hidden", "--no-hotkey", *no_model])
ENV = dict(os.environ, HEX_APPLICATION_SUPPORT_DIR=f"{ROOT}/home/rust-app", HEX_DISABLE_UPDATES="1", BLOOD_HEX_HOME=f"{ROOT}/home/blood-app", CEX_HOME=f"{ROOT}/home/cex-app")

libc = ctypes.CDLL("/usr/lib/libSystem.B.dylib")
base = (ctypes.c_uint32 * 2)()
libc.mach_timebase_info(base)

def usage(pid):
    buf = ctypes.create_string_buffer(1024)
    if libc.proc_pid_rusage(pid, 4, buf): raise OSError("proc_pid_rusage")
    f = struct.unpack_from("<16s36Q", buf.raw)[1:]  # rusage_info_v4: a UUID of 16 bytes, and then uint64 fields.
    return dict(cpu_ms=(f[0] + f[1]) * base[0] / base[1] / 1e6, wakeups=f[2] + f[3], footprint_mb=f[7] / 1e6, peak_mb=f[28] / 1e6)

def threads(pid):
    buf = ctypes.create_string_buffer(96)  # struct proc_taskinfo: 6 uint64, and then int32. Number 9 of them is pti_threadnum.
    if libc.proc_pidinfo(pid, 4, ctypes.c_uint64(0), buf, 96) != 96: raise OSError("proc_pidinfo")
    return struct.unpack_from("<6Q12i", buf.raw)[6 + 9]

def measure(app):
    p = subprocess.Popen(APPS[app], env=ENV, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        time.sleep(SETTLE)
        if p.poll() is not None: raise SystemExit(f"{app} stopped early with status {p.returncode}")
        before = usage(p.pid)
        time.sleep(WATCH)
        now = usage(p.pid)
        return dict(footprint_mb=now["footprint_mb"], peak_mb=now["peak_mb"], threads=threads(p.pid), start_cpu_ms=before["cpu_ms"],
                    cpu_ms_per_s=(now["cpu_ms"] - before["cpu_ms"]) / WATCH, wakeups_per_s=(now["wakeups"] - before["wakeups"]) / WATCH)
    finally:
        if p.poll() is None:
            p.send_signal(signal.SIGTERM)
            try: p.wait(4)
            except subprocess.TimeoutExpired: p.kill(); p.wait()

results = {app: [] for app in a.impl.split(",")}
for _ in range(a.runs):
    for app, runs in results.items():
        runs.append(measure(app))
        print(app, {k: round(v, 2) for k, v in runs[-1].items()}, flush=True)
json.dump({app: dict(runs=runs, **{k: statistics.median(r[k] for r in runs) for k in runs[0]}) for app, runs in results.items()}, open(a.out, "w"), indent=1)
