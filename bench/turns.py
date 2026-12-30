#!/usr/bin/env python3
"""Compares two builds of Cex in turns, so other work on the Mac changes the times of both. A release needs this test: its
signature and its hardened runtime are different from those of a local build.

Each round has one sample of each build, in random order. Directly before a sample, the same build does the same work without a
count, as in bench.py and warm.py. The result is the median of the differences in the same round. The random choices of a
bootstrap give its interval of 95 %: if the interval contains zero, the test shows no difference.

Usage: turns.py --out results.json [--rounds N] OLD.app NEW.app
"""
import argparse, json, os, random, re, socket, statistics, subprocess, tempfile, time

ROOT = os.environ.get("HEX_BENCH_ROOT", "/tmp/hexbench")
ENV = dict(os.environ, CEX_HOME=f"{ROOT}/home/cex", CEX_MODEL=f"{ROOT}/home/rust/models/parakeet-unified-en-0.6b-Q8_0.gguf")
CLIPS = {f"{s} s of audio": f"{ROOT}/corpus/clip-{s}s.wav" for s in ("2.5", "11.8", "58.8")}

def program(app): return f"{app}/Contents/MacOS/cex"

def command(*words):
    """A new process, from its start to its end."""
    def run(app):
        null = os.open(os.devnull, os.O_RDWR)
        start = time.perf_counter_ns()
        pid = os.posix_spawn(program(app), [program(app), *words], ENV, file_actions=[(os.POSIX_SPAWN_DUP2, null, fd) for fd in (0, 1, 2)])
        _, status, _ = os.wait4(pid, 0)
        end = time.perf_counter_ns()
        os.close(null)
        if status: raise SystemExit(f"exit status {status}: {app} {words}")
        return (end - start) / 1e6
    return run

def request(line):
    """A request to the daemon with the model in memory, from the request to the complete answer."""
    def run(app):
        start = time.perf_counter_ns()
        with socket.socket(socket.AF_UNIX) as s:
            s.settimeout(30); s.connect(sockets[app]); s.sendall(line.encode() + b"\n")
            answer = b"".join(iter(lambda: s.recv(65536), b""))
        if not answer.startswith(b"ok"): raise SystemExit(f"{app}: {answer.decode()}")
        return (time.perf_counter_ns() - start) / 1e6
    return run

def compare(name, run):
    times = {app: [] for app in apps}
    for _ in range(a.rounds + 2):  # The first two rounds do not count.
        for app in random.sample(apps, 2):
            run(app); time.sleep(0.01); times[app].append(run(app))
    old, new = (t[2:] for t in times.values())
    differences = [y - x for x, y in zip(old, new)]
    medians = sorted(statistics.median(random.choices(differences, k=len(differences))) for _ in range(2000))
    r = results[name] = dict(old_ms=statistics.median(old), new_ms=statistics.median(new), difference_ms=statistics.median(differences), low_ms=medians[50], high_ms=medians[-51])
    print(f"{name:32} {r['old_ms']:7.2f} ms {r['new_ms']:7.2f} ms   difference {r['difference_ms']:+.2f} ms ({r['low_ms']:+.2f} to {r['high_ms']:+.2f})", flush=True)

def describe(app):
    said = subprocess.run(["codesign", "-dv", app], capture_output=True, text=True).stderr
    return dict(version=subprocess.check_output([program(app), "--version"], text=True).split()[1], signature=re.search(r"flags=\w+\((\w+)\)", said)[1])

ap = argparse.ArgumentParser()
ap.add_argument("--out", required=True); ap.add_argument("--rounds", type=int, default=60); ap.add_argument("apps", nargs=2)
a = ap.parse_args()
apps, results, sockets, daemons = [os.path.abspath(app) for app in a.apps], {}, {}, []
for name, clip in CLIPS.items(): compare(f"Transcribe {name}", command("transcribe", clip))
compare("History search with results", command("history", "--search", "cache key"))
compare("History search without results", command("history", "--search", "zzyzx"))
compare("Start of the command line", command("--version"))
try:
    for app in apps:
        home = tempfile.mkdtemp(prefix="turns-", dir="/tmp")
        sockets[app] = f"{home}/s"
        daemons.append(subprocess.Popen([program(app), "--headless-daemon", "--preload", "--socket", sockets[app]], env=dict(ENV, CEX_HOME=home),
                                        stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL))
        while not os.path.exists(sockets[app]):
            if daemons[-1].poll() is not None: raise SystemExit(f"the daemon of {app} does not start")
            time.sleep(0.05)
    for name, clip in CLIPS.items(): compare(f"Loaded model, {name}", request(f"transcribe {clip}"))
finally:
    for d in daemons: d.terminate(); d.wait(10)
json.dump(dict(old=describe(apps[0]), new=describe(apps[1]), rounds=a.rounds, tests=results), open(a.out, "w"), indent=1)
