#!/usr/bin/env python3
"""Compares transcripts on human speech: Cex, the stock engine, Blood Hex, and Rust Hex.

Uses Mini LibriSpeech dev-clean-2 (https://www.openslr.org/31/) or a folder with the same layout.
Run it with `python3 -I`, because it reads downloaded files. The runs are independent of each other.

Usage: accuracy.py run IMPL SPEECH_DIR WORK_DIR [FILES]   IMPL: stock, cex, cex-cli, blood, rust
       accuracy.py report WORK_DIR [OUT.json]
  stock    the engine with its own mel and decoder, which is the reference
  cex      one loaded model for all files, as in the app
  cex-cli  one new process for each file, as in `cex transcribe`
Environment: HEX_BENCH_ROOT (default /tmp/hexbench).
"""
import glob, json, os, re, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.environ.get("HEX_BENCH_ROOT", "/tmp/hexbench")
MODEL = f"{ROOT}/home/rust/models/parakeet-unified-en-0.6b-Q8_0.gguf"
CLI = dict(rust=[f"{ROOT}/rust/x/Hex.app/Contents/MacOS/hex", "transcribe"],
           blood=[f"{ROOT}/blood/x/Hex.app/Contents/MacOS/blood-hex", "--transcribe-wav"],
           **{"cex-cli": [f"{HERE}/../build/Cex.app/Contents/MacOS/cex", "transcribe"]})
ENV = dict(os.environ, HEX_APPLICATION_SUPPORT_DIR=f"{ROOT}/home/rust", HEX_DISABLE_UPDATES="1",
           BLOOD_HEX_HOME=f"{ROOT}/home/blood", BLOOD_HEX_MODEL=MODEL, CEX_MODEL=MODEL)
ENV.pop("CEX_STOCK", None)

def run(impl, speech, work, count=None):
    truth = {}
    for t in sorted(glob.glob(f"{speech}/**/*.trans.txt", recursive=True)):
        for line in open(t):
            name, text = line.rstrip("\n").split(" ", 1)
            truth[f"{os.path.dirname(t)}/{name}.flac"] = text
    files = sorted(truth)[:int(count) if count else None]
    os.makedirs(work, exist_ok=True)
    wavs = []
    for f in files:
        wavs.append(f"{work}/{os.path.basename(f)[:-5]}.wav")
        if not os.path.exists(wavs[-1]):
            part = f"{wavs[-1]}.{os.getpid()}"
            subprocess.run(["afconvert", "-f", "WAVE", "-d", "LEI16@16000", "-c", "1", f, part], check=True)
            os.rename(part, wavs[-1])
    if impl in CLI:
        texts = []
        for w in wavs:
            p = subprocess.run([*CLI[impl], w], env=ENV, capture_output=True, text=True, check=True)
            texts.append(re.search(r"(?m)^transcript: ?(.*)$", p.stdout + p.stderr)[1] if impl == "blood" else p.stdout.strip())
    else:
        env = ENV | ({"CEX_STOCK": "1"} if impl == "stock" else {})
        out = subprocess.run([f"{HERE}/../build/test/batch", MODEL], input="\n".join(wavs) + "\n", env=env, capture_output=True, text=True, check=True).stdout
        rows = [json.loads(line) for line in out.splitlines()]
        assert len(rows) == len(wavs) and all(r["ok"] for r in rows)
        texts = [r["text"] for r in rows]
    json.dump([dict(file=os.path.basename(f), truth=truth[f], text=t) for f, t in zip(files, texts)], open(f"{work}/out-{impl}.json", "w"))

def words(s): return re.sub(r"[^a-z0-9' ]", " ", s.lower().replace("’", "'")).split()
def edits(a, b):
    row = list(range(len(b) + 1))
    for i, x in enumerate(a, 1):
        last, row[0] = row[0], i
        for j, y in enumerate(b, 1): last, row[j] = row[j], min(row[j] + 1, row[j - 1] + 1, last + (x != y))
    return row[-1]

def report(work, out=None):
    runs = {p.split("/out-")[1][:-5]: {r["file"]: r for r in json.load(open(p))} for p in sorted(glob.glob(f"{work}/out-*.json"))}
    stock, results = runs["stock"], {}
    print(f"{'':9} files  word error rate (stock engine, same files)  files with other words / other text than the stock engine")
    for name, rows in runs.items():
        rate = lambda side: 100 * sum(edits(words(r["truth"]), words(side[f]["text"])) for f, r in rows.items()) / sum(len(words(r["truth"])) for r in rows.values())
        differ = lambda key: sum(key(r["text"]) != key(stock[f]["text"]) for f, r in rows.items())
        results[name] = dict(files=len(rows), error_rate=rate(rows), stock_error_rate=rate(stock), other_words=differ(words), other_text=differ(str.split))
        print(f"{name:9} {len(rows):5}  {rate(rows):.3f}% ({rate(stock):.3f}%)  {differ(words)} / {differ(str.split)}")
    if out: json.dump(results, open(out, "w"), indent=1)

if len(sys.argv) in (5, 6) and sys.argv[1] == "run": run(*sys.argv[2:])
elif len(sys.argv) in (3, 4) and sys.argv[1] == "report": report(*sys.argv[2:])
else: sys.exit(__doc__)
