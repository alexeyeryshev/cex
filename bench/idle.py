#!/usr/bin/env python3
"""Measures the menu-bar app at rest: memory, peak memory at the start, threads, CPU time, and wake-ups.

Each app has its own data folder with these settings: the microphone is closed between dictations, and the first start is done.
All apps get the library granted.mm, so they behave as with their permissions, and none opens a window. The copies of the
official apps in ROOT/*/idle have a local signature, because the original signature does not permit such a library.
Each app shows its icon in the menu bar and in the Dock, as after its installation. The script asks macOS for this and stops if the
apps differ. The apps run at the same time. After SETTLE seconds, the script reads `proc_pid_rusage` two times with WATCH seconds
between them, and then it stops these processes only.
Usage: idle.py --out results.json [--impl rust,blood,cex] [--runs 3] [--model]      --model also loads the speech model.
"""
import argparse, ctypes, json, os, pathlib, signal, statistics, struct, subprocess, time

HERE = pathlib.Path(__file__).resolve().parent
ROOT = os.environ.get("HEX_BENCH_ROOT", "/tmp/hexbench")
CEX = os.environ.get("CEX_APP", str(HERE.parent / "build/Cex.app/Contents/MacOS/cex-app"))
LIBRARY = HERE.parent / "build/idle/granted.dylib"
SETTLE, WATCH = 8.0, 5.0
ap = argparse.ArgumentParser()
ap.add_argument("--out", required=True); ap.add_argument("--impl", default="rust,blood,cex"); ap.add_argument("--runs", type=int, default=3)
ap.add_argument("--model", action="store_true")
a = ap.parse_args()

LIBRARY.parent.mkdir(parents=True, exist_ok=True)
subprocess.run(["xcrun", "clang++", "-std=c++26", "-O2", "-fobjc-arc", "-dynamiclib", HERE / "granted.mm", "-o", LIBRARY,
                *(word for name in ("AppKit", "CoreAudio", "AudioToolbox", "IOKit") for word in ("-framework", name))], check=True)
no_model = [] if a.model else ["--no-model"]
APPS = dict(
    rust=[f"{ROOT}/rust/idle/Hex.app/Contents/MacOS/hex", "app", "--hidden"],
    blood=[f"{ROOT}/blood/idle/Hex.app/Contents/MacOS/blood-hex", *no_model, "--db", f"{ROOT}/home/blood-app/history.sqlite", "--socket", f"{ROOT}/home/blood-app/ctl.sock"],
    cex=[CEX, "--hidden", "--no-hotkey", *no_model])
ENV = dict(os.environ, DYLD_INSERT_LIBRARIES=str(LIBRARY), HEX_APPLICATION_SUPPORT_DIR=f"{ROOT}/home/rust-app", HEX_DISABLE_UPDATES="1",
           BLOOD_HEX_HOME=f"{ROOT}/home/blood-app", CEX_HOME=f"{ROOT}/home/cex-app")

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

def in_dock(pid):
    said = subprocess.run(["lsappinfo", "info", "-only", "ApplicationType", str(pid)], capture_output=True, text=True).stdout
    return 'type="Foreground"' in said

def measure(names):
    running = {app: subprocess.Popen(APPS[app], env=ENV, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True) for app in names}
    try:
        time.sleep(SETTLE)
        for app, p in running.items():
            if p.poll() is not None: raise SystemExit(f"{app} stopped early with status {p.returncode}: {p.stderr.read()}")
        hidden = [app for app, p in running.items() if not in_dock(p.pid)]
        if hidden: raise SystemExit(f"no Dock icon: {', '.join(hidden)}. The comparison is not fair: look at `show_dock_icon` in the settings")
        before = {app: usage(p.pid) for app, p in running.items()}
        time.sleep(WATCH)
        now = {app: usage(p.pid) for app, p in running.items()}
        return {app: dict(footprint_mb=now[app]["footprint_mb"], peak_mb=now[app]["peak_mb"], threads=threads(p.pid), start_cpu_ms=before[app]["cpu_ms"],
                          cpu_ms_per_s=(now[app]["cpu_ms"] - before[app]["cpu_ms"]) / WATCH, wakeups_per_s=(now[app]["wakeups"] - before[app]["wakeups"]) / WATCH)
                for app, p in running.items()}
    finally:
        for p in running.values(): p.send_signal(signal.SIGTERM)
        for app, p in running.items():
            try: _, said = p.communicate(timeout=4)
            except subprocess.TimeoutExpired: p.kill(); _, said = p.communicate()
            if "granted: a window" in said: raise SystemExit(f"{app} opened a window, so its numbers are not valid")

results = {app: [] for app in a.impl.split(",")}
for _ in range(a.runs):
    for app, values in measure(results).items():
        results[app].append(values)
        print(app, {k: round(v, 2) for k, v in values.items()}, flush=True)
json.dump({app: dict(runs=runs, **{k: statistics.median(r[k] for r in runs) for k in runs[0]}) for app, runs in results.items()}, open(a.out, "w"), indent=1)
