#!/usr/bin/env python3
"""Measures a transcription with a warm model: the time that a user waits after a dictation.

Starts each app as a daemon without a window (`--headless-daemon --socket PATH`), and sends `transcribe FILE` to it.
The time is from the request to the complete answer. It contains the read of the WAV file, the speech model, and the
text rules, but no clean-up and no paste. The two daemons run at the same time and take turns, in random order.
Memory is the physical footprint of the daemon with the loaded model, directly after a request of 11.8 s: when an app rests
for one to two seconds, macOS takes about 70 MB of the memory of the GPU away from it.

With `--rest`, there is a pause before each request, as after a recording: the GPU and the processor sleep then.
With `--idle 80`, a sample counts only if the fast cores were idle for 80 % or more directly before and after it.

Usage: warm.py --out results.json [--rounds N] [--rest SECONDS] [--idle PERCENT] [--impl blood,cex]
"""
import argparse, ctypes, json, os, random, socket, statistics, struct, subprocess, tempfile, time
import quiet

ROOT = os.environ.get("HEX_BENCH_ROOT", "/tmp/hexbench")
HERE = os.path.dirname(os.path.abspath(__file__))
MODEL = f"{ROOT}/home/rust/models/parakeet-unified-en-0.6b-Q8_0.gguf"
BIN = dict(blood=f"{ROOT}/blood/x/Hex.app/Contents/MacOS/blood-hex",
           cex=os.environ.get("CEX_BIN", os.path.join(HERE, "..", "build", "Cex.app", "Contents", "MacOS", "cex")))
libc = ctypes.CDLL("/usr/lib/libSystem.B.dylib")

def footprint_mb(pid):
    buf = ctypes.create_string_buffer(1024)
    if libc.proc_pid_rusage(pid, 4, buf): raise OSError("proc_pid_rusage")
    f = struct.unpack_from("<16s36Q", buf.raw)[1:]
    return dict(footprint_mb=f[7] / 1e6, peak_mb=f[28] / 1e6)

def ask(path, line, timeout=30):
    with socket.socket(socket.AF_UNIX) as s:
        s.settimeout(timeout)
        s.connect(path)
        s.sendall(line.encode() + b"\n")
        out = b""
        while chunk := s.recv(65536): out += chunk
        return out.decode()

ap = argparse.ArgumentParser()
ap.add_argument("--out", required=True); ap.add_argument("--impl", default="blood,cex"); ap.add_argument("--rounds", type=int, default=20)
ap.add_argument("--rest", type=float, default=0); ap.add_argument("--idle", type=float, default=0)
a = ap.parse_args()
impls, rnd, work = a.impl.split(","), random.Random(1), tempfile.mkdtemp(prefix="warm-", dir="/tmp")
apps, clips = {}, ("2.5s", "11.8s", "58.8s")
try:
    for i in impls:
        home, sock = f"{work}/{i}", f"{work}/{i}.sock"
        os.makedirs(home)
        env = dict(os.environ, BLOOD_HEX_HOME=home, BLOOD_HEX_MODEL=MODEL, CEX_HOME=home, CEX_MODEL=MODEL)
        apps[i] = (subprocess.Popen([BIN[i], "--headless-daemon", "--socket", sock], env=env, stdin=subprocess.DEVNULL,
                                    stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL), sock)
    for i, (p, sock) in apps.items():
        end = time.time() + 60
        while True:
            try: ask(sock, "state", 5); break
            except OSError:
                if time.time() > end or p.poll() is not None: raise SystemExit(f"{i}: the daemon does not answer")
                time.sleep(0.05)
        for c in clips * 2: ask(sock, f"transcribe {ROOT}/corpus/clip-{c}.wav")  # Loads the model and warms the caches.
    times, free = {i: {c: [] for c in clips} for i in impls}, []
    for _ in range(a.rounds):
        for c in clips:
            for i in rnd.sample(impls, len(impls)):
                def run():
                    if not a.rest: ask(apps[i][1], f"transcribe {ROOT}/corpus/clip-{c}.wav")  # It wakes the GPU, and it does not count.
                    t = time.perf_counter_ns()
                    r = ask(apps[i][1], f"transcribe {ROOT}/corpus/clip-{c}.wav")
                    if not r.startswith("ok"): raise SystemExit(f"{i}: {r}")
                    return (time.perf_counter_ns() - t) / 1e6
                t, f = quiet.sample(run, a.idle, a.rest); times[i][c].append(t); free.append(f)
    out = {}
    for i, t in times.items():
        ask(apps[i][1], f"transcribe {ROOT}/corpus/clip-11.8s.wav")
        out[i] = dict({c: dict(median=statistics.median(v), min=min(v)) for c, v in t.items()}, **footprint_mb(apps[i][0].pid))
finally:
    for p, _ in apps.values():
        if p.poll() is None: p.terminate()
        try: p.wait(5)
        except subprocess.TimeoutExpired: p.kill(); p.wait()
for i, r in out.items(): print(i, json.dumps(r, default=lambda x: round(x, 1)))
out["idle"] = dict(median=statistics.median(free), min=min(free))
print(f"idle {out['idle']['median']:.0f} %")
json.dump(out, open(a.out, "w"), indent=1)
