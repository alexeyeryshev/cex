#!/usr/bin/env python3
"""Interleaved cold-process benchmark for Hex implementations.

Each sample is a new process. Each round runs every implementation once, in random order,
so a change in system load affects all of them equally. The time is from posix_spawn to exit.
Peak memory is from separate runs: the `peak memory footprint` of `/usr/bin/time -l`, plus the peak of each
child process, because `hex transcribe` of Rust Hex does its work in a second process.

Usage: bench.py --out results.json [--rounds N] [--impl rust,blood,cex] [--case NAME,...]
Environment: HEX_BENCH_ROOT (default /tmp/hexbench).
"""
import argparse, ctypes, json, os, platform, random, re, statistics, struct, subprocess, time

ROOT = os.environ.get("HEX_BENCH_ROOT", "/tmp/hexbench")
HERE = os.path.dirname(os.path.abspath(__file__))
RUST = f"{ROOT}/rust/x/Hex.app/Contents/MacOS/hex"
BLOOD = f"{ROOT}/blood/x/Hex.app/Contents/MacOS/blood-hex"
CEX = os.environ.get("CEX_BIN", os.path.join(HERE, "..", "build", "Cex.app", "Contents", "MacOS", "cex"))
MODEL = f"{ROOT}/home/rust/models/parakeet-unified-en-0.6b-Q8_0.gguf"
BLOOD_DB = f"{ROOT}/home/blood/history.sqlite"
ENV = dict(os.environ, HEX_APPLICATION_SUPPORT_DIR=f"{ROOT}/home/rust", HEX_DISABLE_UPDATES="1",
           BLOOD_HEX_HOME=f"{ROOT}/home/blood", BLOOD_HEX_MODEL=MODEL,
           CEX_HOME=f"{ROOT}/home/cex", CEX_MODEL=MODEL)
HIT, MISS = "cache key", "zzyzx"

def clip(name): return f"{ROOT}/corpus/clip-{name}.wav"

CASES = {}
for sec in ("2.5s", "11.8s", "58.8s"):
    CASES[f"transcribe-{sec}"] = dict(rust=[RUST, "transcribe", clip(sec)],
                                      blood=[BLOOD, "--transcribe-wav", clip(sec)],
                                      cex=[CEX, "transcribe", clip(sec)])
for name, q in (("hit", HIT), ("miss", MISS)):
    CASES[f"history-{name}"] = dict(rust=[RUST, "history", "--search", q],
                                    blood=[BLOOD, "--history", q, "--db", BLOOD_DB],
                                    cex=[CEX, "history", "--search", q])
CASES["version"] = dict(rust=[RUST, "--version"], blood=[BLOOD, "--version"], cex=[CEX, "--version"])

def run_once(argv):
    null = os.open(os.devnull, os.O_RDWR)
    actions = [(os.POSIX_SPAWN_DUP2, null, fd) for fd in (0, 1, 2)]
    t0 = time.perf_counter_ns()
    pid = os.posix_spawn(argv[0], argv, ENV, file_actions=actions)
    _, status, ru = os.wait4(pid, 0)
    dt = (time.perf_counter_ns() - t0) / 1e6
    os.close(null)
    if status != 0:
        raise SystemExit(f"exit status {status}: {argv}")
    return dt, (ru.ru_utime + ru.ru_stime) * 1e3

libc = ctypes.CDLL("/usr/lib/libSystem.B.dylib")

def children_peak(argv):
    """Sum of the lifetime peak footprints of the child processes, in bytes. Reads them each 2 ms."""
    p = subprocess.Popen(argv, env=ENV, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    peaks, pids, info = {}, (ctypes.c_int * 64)(), ctypes.create_string_buffer(1024)
    while p.poll() is None:
        n = libc.proc_listchildpids(p.pid, pids, ctypes.sizeof(pids))
        for pid in pids[:max(n, 0)]:
            if pid > 0 and libc.proc_pid_rusage(pid, 4, info) == 0:
                peaks[pid] = max(peaks.get(pid, 0), struct.unpack_from("<16s36Q", info.raw)[1 + 28])
        time.sleep(0.002)
    return sum(peaks.values())

def peak_mb(argv):
    p = subprocess.run(["/usr/bin/time", "-l", *argv], env=ENV, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True)
    return (int(re.search(r"(\d+)\s+peak memory footprint", p.stderr).group(1)) + children_peak(argv)) / 1e6

def summary(xs):
    q = statistics.quantiles(xs, n=20)
    return dict(median=statistics.median(xs), min=min(xs), p95=q[18], n=len(xs))

ap = argparse.ArgumentParser()
ap.add_argument("--out", required=True)
ap.add_argument("--rounds", type=int, default=30)
ap.add_argument("--impl", default="rust,blood")
ap.add_argument("--case", default=",".join(CASES))
a = ap.parse_args()
impls, random_ = a.impl.split(","), random.Random(1)
out = dict(host=platform.platform(), cpu=subprocess.check_output(["sysctl", "-n", "machdep.cpu.brand_string"], text=True).strip(),
           started=time.strftime("%Y-%m-%dT%H:%M:%S%z"), load=os.getloadavg(), rounds=a.rounds, cases={})
for case in a.case.split(","):
    argvs = {i: CASES[case][i] for i in impls}
    for argv in argvs.values():  # Warm the page cache and the OS caches; not recorded.
        run_once(argv); run_once(argv)
    wall, cpu = {i: [] for i in impls}, {i: [] for i in impls}
    for _ in range(a.rounds):
        for i in random_.sample(impls, len(impls)):
            w, c = run_once(argvs[i]); wall[i].append(w); cpu[i].append(c)
    out["cases"][case] = {i: dict(wall_ms=summary(wall[i]), cpu_ms=summary(cpu[i]),
                                  peak_mb=statistics.median(peak_mb(argvs[i]) for _ in range(3)),
                                  raw_wall_ms=[round(x, 3) for x in wall[i]]) for i in impls}
    print(case, {i: f"{r['wall_ms']['median']:.1f} ms (min {r['wall_ms']['min']:.1f}), cpu {r['cpu_ms']['median']:.1f} ms, peak {r['peak_mb']:.1f} MB"
                 for i, r in out["cases"][case].items()}, flush=True)
with open(a.out, "w") as f:
    json.dump(out, f, indent=1)
