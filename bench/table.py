#!/usr/bin/env python3
"""Writes the results in bench/results into the documents, between two comments with the name of the table: the table `short`
into the README, and the tables `results`, `release`, `rest`, `dictation`, and `accuracy` into docs/BENCHMARKS.md.

The numbers of the post are from https://x.com/kitlangton/status/2136945304448733466 (26 December 2026).
Usage: table.py [--print] [FOLDER]     FOLDER has final.json and rest.json (bench.py), warm.json and warm-rest.json (warm.py),
                                       idle.json, size.json, build.json, latency.json, accuracy.json, and turns.json.
                                       The default is bench/results.
"""
import json, os, re, sys

here = os.path.dirname(os.path.abspath(__file__))
args = [a for a in sys.argv[1:] if a != "--print"]
folder = args[0] if args else os.path.join(here, "results")
def load(name):
    path = os.path.join(folder, name)
    return json.load(open(path)) if os.path.exists(path) else {}
cold, warm, idle, size, build = load("final.json").get("cases", {}), load("warm.json"), load("idle.json"), load("size.json"), load("build.json")
cold_rest, warm_rest = load("rest.json").get("cases", {}), load("warm-rest.json")

def ms(x): return f"{x:.0f} ms" if x >= 200 else f"{x:.1f} ms"
def mb(x): return f"{x:.0f} MB" if x >= 100 else f"{x:.1f} MB"
def number(x): return f"{x:.0f}"
def get(data, *path):
    for p in path:
        if not isinstance(data, dict) or p not in data: return None
        data = data[p]
    return data

IMPLS = "rust", "blood", "cex"
ROWS = [  # Name, the numbers of the post for Rust and Blood, how to write our number, and where it is in the data.
    ("Transcribe 2.5 s of audio", None, None, ms, lambda i: get(cold, "transcribe-2.5s", i, "wall_ms", "median")),
    ("Transcribe 11.8 s of audio", "529.3 ms", "132.9 ms", ms, lambda i: get(cold, "transcribe-11.8s", i, "wall_ms", "median")),
    ("Transcribe 58.8 s of audio", "831.3 ms", "246.0 ms", ms, lambda i: get(cold, "transcribe-58.8s", i, "wall_ms", "median")),
    ("Peak memory, 11.8 s of audio", None, None, mb, lambda i: get(cold, "transcribe-11.8s", i, "peak_mb")),
    ("Loaded model, 2.5 s of audio (1)", None, None, ms, lambda i: get(warm, i, "2.5s", "median")),
    ("Loaded model, 11.8 s of audio (1)", None, None, ms, lambda i: get(warm, i, "11.8s", "median")),
    ("Loaded model, 58.8 s of audio (1)", None, None, ms, lambda i: get(warm, i, "58.8s", "median")),
    ("Loaded model, memory (1)", None, None, mb, lambda i: get(warm, i, "footprint_mb")),
    ("History search with results", "103.3 ms", "16.8 ms", ms, lambda i: get(cold, "history-hit", i, "wall_ms", "median")),
    ("History search without results", "104.2 ms", "10.9 ms", ms, lambda i: get(cold, "history-miss", i, "wall_ms", "median")),
    ("Start of the command line (`--version`)", None, None, ms, lambda i: get(cold, "version", i, "wall_ms", "median")),
    ("Idle app, memory (2)", "46.4 MB", "21.9 MB", mb, lambda i: get(idle, i, "footprint_mb")),
    ("Idle app, peak at the start (2)", "187.2 MB", "22.1 MB", mb, lambda i: get(idle, i, "peak_mb")),
    ("Idle app, threads (2)", "28–29", "9–10", number, lambda i: get(idle, i, "threads")),
    ("App bundle", "125.4 MB", "23.4 MB", mb, lambda i: get(size, i, "bundle_mb")),
    ("Executable files", "124.1 MB", "13.9 MB", mb, lambda i: get(size, i, "code_mb")),
    ("DMG", "49.8 MB", "13.1 MB", mb, lambda i: get(size, i, "dmg_mb")),
    ("Update ZIP", "48.9 MB", "12.2 MB", mb, lambda i: get(size, i, "zip_mb")),
    ("Linked system libraries", "70", "32", number, lambda i: get(size, i, "system_libraries")),
    ("Release build (3)", "351 s", "54 s", lambda x: f"{x:.0f} s", lambda i: get(build, i, "wall_s")),
]
SHORT = {  # The rows of the picture with their names there. poster.py has the same ones.
    "App bundle": "App bundle", "Executable files": "Executable code", "DMG": "DMG", "Update ZIP": "Update ZIP", "Linked system libraries": "Linked libraries",
    "Idle app, memory (2)": "Idle memory", "Idle app, peak at the start (2)": "Peak memory at start", "Idle app, threads (2)": "Idle threads",
    "Transcribe 11.8 s of audio": "Transcribe 11.8 s", "Transcribe 58.8 s of audio": "Transcribe 58.8 s",
    "History search with results": "Search, hit", "History search without results": "Search, miss"}
def table(head, rows): return "\n".join(["| " + " | ".join(r) + " |" for r in (head, ["---"] + ["---:"] * (len(head) - 1), *rows)])

def cells(write, find):  # The best value is bold, and so is a value that looks the same.
    values = [find(i) for i in IMPLS]
    known = [x for x in values if x is not None]
    best = write(min(known)) if len(known) > 1 else None
    return ["–" if x is None else f"**{best}**" if write(x) == best else write(x) for x in values]

def short():
    factor = lambda other, own: f"{other / own:.1f}×"
    known  = {name: (write, [find(i) for i in IMPLS]) for name, _, _, write, find in ROWS}
    rows   = [(label, *known[name]) for name, label in SHORT.items()]
    rows.append(("Word error rate", lambda x: f"{x:.2f} %", [load("accuracy.json")[i]["error_rate"] for i in IMPLS]))
    return table(["", "Rust", "Blood", "Cex", "Cex vs Rust", "Cex vs Blood"],
                 [[name, write(rust), write(blood), f"**{write(cex)}**", factor(rust, cex), factor(blood, cex)] for name, write, (rust, blood, cex) in rows])

def results():
    return table(["", "Post: Rust", "Post: Blood", "Rust", "Blood", "Cex"],
                 [[name, rust or "–", blood or "–", *cells(write, find)] for name, rust, blood, write, find in ROWS])

def release():
    data   = load("turns.json")
    signed = lambda x: f"{x:+.2f}".replace("-0.00", "0.00").replace("-", "−")
    return table(["", f"Local build of {data['old']['version']}", f"Release {data['new']['version']}", "Difference", "Interval of 95 %"],
                 [[name, ms(t["old_ms"]), ms(t["new_ms"]), signed(t["difference_ms"]) + " ms", f"{signed(t['low_ms'])} to {signed(t['high_ms'])} ms"]
                  for name, t in data["tests"].items()])

def rest():
    clips = "2.5s", "11.8s", "58.8s"
    return table(["After one second without work", "Rust", "Blood", "Cex"],
                 [[f"New process, {c[:-1]} s of audio", *cells(ms, lambda i: get(cold_rest, f"transcribe-{c}", i, "wall_ms", "median"))] for c in clips] +
                 [[f"Loaded model, {c[:-1]} s of audio (1)", *cells(ms, lambda i: get(warm_rest, i, c, "median"))] for c in clips])

def dictation():
    when = lambda ms: f"{abs(ms):.0f} ms {'before' if ms > 0 else 'after'} the release" if ms else "at the release"
    return table(["Speech", "The last word ends", "The recording goes on for", "Then the work needs", "Release to ⌘V"],
                 [[f"{t['speech_s']:.1f} s", when(t["before_ms"]), ms(t["tail_ms"]), ms(t["work_ms"]), f"**{ms(t['total_ms'])}**"] for t in load("latency.json")])

def accuracy():
    names = dict(stock="The engine without the code of Cex", cex="Cex", blood="Blood Hex", rust="Rust Hex")
    data = load("accuracy.json")
    return table(["", "Files", "Word error rate", "Files with other words than the engine", "Files with another text"],
                 [[names[i], f"{r['files']:,}", f"{r['error_rate']:.3f} %", str(r["other_words"]), str(r["other_text"])] for i in names if (r := data.get(i))])

DOCUMENTS = {"README.md": dict(short=short()), "docs/BENCHMARKS.md": dict(results=results(), release=release(), rest=rest(), dictation=dictation(), accuracy=accuracy())}
if "--print" in sys.argv: sys.exit(print("\n\n".join(part for parts in DOCUMENTS.values() for part in parts.values())))
for document, parts in DOCUMENTS.items():
    path = os.path.join(here, "..", document)
    text = open(path).read()
    for name, part in parts.items():
        text, found = re.subn(rf"(<!-- {name} -->\n).*?(<!-- /{name} -->)", lambda m: m[1] + part + "\n" + m[2], text, flags=re.S)
        if found != 1: sys.exit(f"{document} has no place for {name}")
    open(path, "w").write(text)
