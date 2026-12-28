#!/usr/bin/env python3
"""Compares `cex history --search` with Blood Hex on the same 10,000 dictations.

Both must return the same dictations in the same order. Usage: compare_history.py [QUERIES]
Environment: HEX_BENCH_ROOT (default /tmp/hexbench).
"""
import json, os, random, re, subprocess, sys

ROOT = os.environ.get("HEX_BENCH_ROOT", "/tmp/hexbench")
CEX = os.environ.get("CEX_BIN", os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "build/Cex.app/Contents/MacOS/cex"))
BLOOD = f"{ROOT}/blood/x/Hex.app/Contents/MacOS/blood-hex"
ENV = dict(os.environ, BLOOD_HEX_HOME=f"{ROOT}/home/blood", CEX_HOME=f"{ROOT}/home/cex")

def cex(q):
    out = subprocess.run([CEX, "history", "--search", q, "--json"], env=ENV, capture_output=True, text=True, check=True).stdout
    return [(e["id"], e["app"], e["text"]) for e in json.loads(out)]

def blood(q):
    out = subprocess.run([BLOOD, "--history", q, "--db", f"{ROOT}/home/blood/history.sqlite"], env=ENV, capture_output=True, text=True, check=True).stdout
    return [(int(m[1]), m[2], m[3]) for m in re.finditer(r"^  #(\d+) \[(.*?)\] \d+w \S+ \| (.*)$", out, re.M)]

r = random.Random(3)
entries = json.load(open(f"{ROOT}/corpus/history.json"))["entries"]
words = sorted({w.strip(".,").lower() for e in entries for w in e["final_text"].split()} | {e["application"] for e in entries})
queries = ["cache key", "zzyzx", "CACHE KEY", "cache-key", "  cache   key ", "let's", "lets", "it's", "\"cache key\"", "cache*", "key:cache", "a_b", "é", "firefox 7", "thirty.", "10:30", "cache AND key", "NOT cache", "(cache)", "-key", "deploy OR zzyzx"]
while len(queries) < int(sys.argv[1] if len(sys.argv) > 1 else 300):
    q = [r.choice(words) for _ in range(r.randint(1, 5))]
    queries.append(r.choice([" ", ", ", "-"]).join(w[:r.randint(1, len(w))] if r.random() < .5 else w for w in q))
bad = hits = 0
for q in queries:
    a, b = cex(q), blood(q)
    hits += bool(b)
    if a != b:
        bad += 1
        print(f"DIFFERENT {q!r}: cex {len(a)} {[x[0] for x in a[:5]]}, blood {len(b)} {[x[0] for x in b[:5]]}")
print(f"{len(queries)} queries ({hits} with results), {len(words)} words, {bad} different")
sys.exit(bad != 0)
