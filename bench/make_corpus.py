#!/usr/bin/env python3
"""Creates the benchmark corpus: two exact-length WAV clips and a 10,000-entry history.

The history uses the algorithm of `perf/seeds/history.ts` in anomalyco/hex.
Usage: make_corpus.py OUT_DIR
"""
import json, os, subprocess, sys, time

OUT = sys.argv[1]
APPS = ["Slack", "Firefox", "WezTerm", "Zed", "Mail", "Notion"]
WORDS = ("the deploy failed because cache key changed so let's move standup to ten thirty tomorrow "
         "thanks for sending this over I'll review it today and follow up with comments please check "
         "build logs before merging").split(" ")
SPEECH = (
    "The deploy failed because the cache key changed, so let's move the standup to ten thirty tomorrow. "
    "Thanks for sending this over. I will review it today and follow up with comments. "
    "Please check the build logs before merging, because the last release had a problem with the installer. "
    "We measured the start time on three machines, and the second one was much slower than the others. "
    "The team wants a smaller download, a faster launch, and a lower memory footprint. "
    "After lunch, we can compare the results and decide which change goes into the next version. "
    "The new search returns the most recent notes first, and it ignores the difference between upper and lower case. "
    "If the network is not available, the application keeps the recording and tries again later. "
    "The microphone opens when you hold the key, and it closes when you release the key. "
    "I also want to update the documentation, because the old screenshots show the previous design. "
    "Finally, remember to thank the people who tested the beta and sent us their reports. "
    "They found four serious problems, and we fixed all of them before the weekend. "
)

def sentence(seed):
    words = [WORDS[(seed * 7 + i * 13) % len(WORDS)] for i in range(8 + seed % 24)]
    text = " ".join(words)
    return text[0].upper() + text[1:] + "."

def history(path, n=10_000):
    now = int(time.time() * 1000)
    entries = [dict(id=i, timestamp_ms=now - (n - i + 1) * 60_000, kind="dictation",
                    raw_text=sentence(i), final_text=sentence(i), application=APPS[i % len(APPS)],
                    audio_ms=4200, inference_ms=180, total_ms=640, model="Parakeet Unified English")
               for i in range(1, n + 1)]
    with open(path, "w") as f:
        json.dump(dict(version=1, next_id=n + 1, entries=entries), f, separators=(",", ":"), ensure_ascii=False)

os.makedirs(OUT, exist_ok=True)
aiff = os.path.join(OUT, "speech.aiff")
subprocess.run(["say", "-v", "Samantha", "-o", aiff, SPEECH * 2], check=True)
for name, sec in (("clip-2.5s", 2.5), ("clip-11.8s", 11.8), ("clip-58.8s", 58.8)):
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", aiff, "-t", str(sec), "-ac", "1", "-ar", "16000",
                    "-c:a", "pcm_s16le", os.path.join(OUT, name + ".wav")], check=True)
history(os.path.join(OUT, "history.json"))
