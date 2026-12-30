# Measurements

This document has all measurements of Cex and of the two public versions of Hex, with their conditions and limits.

| Program | Version | Language |
| --- | --- | --- |
| Rust Hex | Hex 3.9.1 | Rust |
| Blood Hex | Hex 4.0.0-beta.23 | Blood |
| Cex | 0.3.0 for the times, 0.4.1 for the memory at rest, and the release 0.4.3 for the sizes | C++26 |

The computer is one Apple M5 Pro with 18 cores, 64 GB, and macOS 27.3. The speech engine of Cex 0.4.3 is the same as in 0.3.0,
byte for byte. [The release](#the-release) has a test with both in turns.

## All results

The first two columns are from [the post of 26 December 2026](https://x.com/kitlangton/status/2136945304448733466). The other
columns are our own measurements with the public releases. Each time is the median of a new process, from its start to its end,
except where the row says "loaded model". The best number of our own measurements is bold.

<!-- results -->
|  | Post: Rust | Post: Blood | Rust | Blood | Cex |
| --- | ---: | ---: | ---: | ---: | ---: |
| Transcribe 2.5 s of audio | – | – | 502 ms | 80.1 ms | **45.3 ms** |
| Transcribe 11.8 s of audio | 529.3 ms | 132.9 ms | 608 ms | 94.3 ms | **59.4 ms** |
| Transcribe 58.8 s of audio | 831.3 ms | 246.0 ms | 1022 ms | 181.6 ms | **134.9 ms** |
| Peak memory, 11.8 s of audio | – | – | 232 MB | 164 MB | **139 MB** |
| Loaded model, 2.5 s of audio (1) | – | – | – | 15.3 ms | **13.0 ms** |
| Loaded model, 11.8 s of audio (1) | – | – | – | 29.2 ms | **25.5 ms** |
| Loaded model, 58.8 s of audio (1) | – | – | – | 109.6 ms | **104.7 ms** |
| Loaded model, memory (1) | – | – | – | 191 MB | **169 MB** |
| History search with results | 103.3 ms | 16.8 ms | 88.2 ms | 17.3 ms | **2.5 ms** |
| History search without results | 104.2 ms | 10.9 ms | 82.3 ms | 13.0 ms | **3.4 ms** |
| Start of the command line (`--version`) | – | – | 9.7 ms | 11.5 ms | **2.7 ms** |
| Idle app, memory (2) | 46.4 MB | 21.9 MB | 36.0 MB | 22.8 MB | **18.9 MB** |
| Idle app, peak at the start (2) | 187.2 MB | 22.1 MB | 129 MB | 23.2 MB | **19.9 MB** |
| Idle app, threads (2) | 28–29 | 9–10 | 28 | 10 | **6** |
| App bundle | 125.4 MB | 23.4 MB | 123 MB | 25.9 MB | **16.5 MB** |
| Executable files | 124.1 MB | 13.9 MB | 120 MB | 17.1 MB | **10.7 MB** |
| DMG | 49.8 MB | 13.1 MB | 37.0 MB | 10.6 MB | **5.9 MB** |
| Update ZIP | 48.9 MB | 12.2 MB | 48.9 MB | 13.5 MB | **7.7 MB** |
| Linked system libraries | 70 | 32 | 71 | **32** | 34 |
| Release build (3) | 351 s | 54 s | – | – | 52 s |
<!-- /results -->

1. A daemon with the model in memory gets the path of a WAV file and sends the text. Rust Hex has no such daemon.
2. The app shows its icons in the menu bar and in the Dock, as after its installation. It has no model, no window, and a closed
   microphone. An app without its macOS permissions opens a window. So a small library, `bench/granted.mm`, tells each of the
   three apps that it has them.
3. The number of Cex is a local build on 18 cores, with other work on the Mac. The numbers of the post are the time of the macOS
   job in the CI of Hex. In both, the speech engine is already compiled.

The picture in the README has only the rows with a number of our own for all three.

### Conditions

- Other programs used two to six of the 18 cores during the tests of 29 December. So a time counts only if most of the six fast
  cores were free directly before and after it.
- The load also changes the factors. Without other work, on 28 December, Cex was 10.1 times faster than Rust Hex and 1.5 times
  faster than Blood Hex for 11.8 s of audio, and 48 and 9 times faster for a search with results. Those tests had Hex
  4.0.0-beta.12 and Cex 0.2. A test with the old and the new versions in turns showed no difference.
- The memory at rest changes with the state of macOS. Two tests on 29 December gave 36.0 and 38.4 MB for Rust Hex, and 22.8 and
  27.9 MB for Blood Hex. So only numbers of the same test are comparable, and the table has one test for all three.
- The times and the memory are from a local build of Cex, and those of Hex are from the releases. This makes no difference: see
  [the release](#the-release).
- The icon in the menu bar needs about 8 MB of the memory of Cex. These are data of macOS, which it loads for each app with such
  an icon.
- The Dock can still show the old icon of an app after an update. So Cex gives its icon to the Dock itself until the next login.
  This needs 3 MB, and the table includes it. After the next login, Cex needs 16.2 MB (`bench/results/idle-login.json`).

### Limits

- **The language is not the main reason for the difference between Blood and Cex.** Both use the same speech engine
  (transcribe.cpp, in C++ and Metal), and its work on the GPU is the largest part of a long transcription. Cex is faster at
  the start because of the order of its work, its decoder, and its history format. Blood Hex could use the same methods.
- With a loaded model, the two are almost equal. Directly after other work, Cex is 0 to 5 ms faster. After a pause, Blood Hex is
  1 to 4 ms faster.
- Cex uses more CPU time than Blood Hex for long audio, because its decoder uses four threads.
- The post does not name its computer, audio, or history data. The [Hex page](https://anoma.ly/hex/blood/) names an Apple
  M5 Max. Compare the ratios, not the times.
- The history has 10,000 entries from the generator in the Hex repository. Cex and Blood Hex return the same entries.
  Rust Hex does a fuzzy ranked search, which is more work.

## The release

The app in the disk image has a certificate and the hardened runtime of macOS, as both Hex apps. Its machine code is the same as
in a local build. `bench/turns.py` ran this app and the Cex of the times above in turns, 60 rounds for each row, with other work
on the Mac. So compare the two columns only with each other:

<!-- release -->
|  | Local build of 0.3.0 | Release 0.4.3 | Difference | Interval of 95 % |
| --- | ---: | ---: | ---: | ---: |
| Transcribe 2.5 s of audio | 55.3 ms | 55.4 ms | +0.59 ms | −2.19 to +2.27 ms |
| Transcribe 11.8 s of audio | 76.7 ms | 77.0 ms | +0.47 ms | −0.75 to +1.33 ms |
| Transcribe 58.8 s of audio | 183.4 ms | 183.8 ms | +0.62 ms | −1.38 to +3.27 ms |
| History search with results | 2.3 ms | 2.3 ms | +0.03 ms | −0.02 to +0.07 ms |
| History search without results | 2.8 ms | 2.8 ms | +0.06 ms | +0.02 to +0.10 ms |
| Start of the command line | 2.1 ms | 2.1 ms | +0.03 ms | −0.02 to +0.10 ms |
| Loaded model, 2.5 s of audio | 12.3 ms | 12.3 ms | +0.07 ms | −0.13 to +0.20 ms |
| Loaded model, 11.8 s of audio | 30.4 ms | 30.1 ms | 0.00 ms | −0.36 to +0.58 ms |
| Loaded model, 58.8 s of audio | 130.3 ms | 130.7 ms | +0.04 ms | −1.99 to +1.13 ms |
<!-- /release -->

The other values are also equal. In a test at the same time, the release needs 17.3 MB at rest, and a local build needs 17.4 MB. A
script of the user with a loop of five million steps needs 148 ms in both.

## After a pause

In the tables above, the computer is awake: each program ran one time directly before the measurement. A person makes a pause, and
then the processor and the GPU are slow at first. This test needs a Mac without other work, so its numbers are from 28 December:

<!-- rest -->
| After one second without work | Rust | Blood | Cex |
| --- | ---: | ---: | ---: |
| New process, 2.5 s of audio | 572 ms | 116.9 ms | **83.2 ms** |
| New process, 11.8 s of audio | 567 ms | 133.5 ms | **102.0 ms** |
| New process, 58.8 s of audio | 995 ms | 222 ms | **194.4 ms** |
| Loaded model, 2.5 s of audio (1) | – | **30.3 ms** | 31.4 ms |
| Loaded model, 11.8 s of audio (1) | – | **49.5 ms** | 50.2 ms |
| Loaded model, 58.8 s of audio (1) | – | **141.3 ms** | 145.1 ms |
<!-- /rest -->

## From the key to the paste

This is the time that the user feels. `bench/latency.mm` runs the complete dictation of the app with the speech model and the
clean-up model. Only the ends are fake: the microphone plays a file in real time, and the paste goes to an app that does not
exist. Each time is a median. The program has the code of Cex 0.4.3 and the signature of a release.

<!-- dictation -->
| Speech | The last word ends | The recording goes on for | Then the work needs | Release to ⌘V |
| --- | ---: | ---: | ---: | ---: |
| 2.4 s | 200 ms before the release | 50.5 ms | 0.8 ms | **51.2 ms** |
| 2.4 s | 100 ms before the release | 50.5 ms | 0.7 ms | **51.3 ms** |
| 2.4 s | at the release | 123.3 ms | 0.7 ms | **124.0 ms** |
| 2.4 s | 100 ms after the release | 185.5 ms | 0.8 ms | **186.3 ms** |
| 11.8 s | 200 ms before the release | 50.6 ms | 0.6 ms | **51.4 ms** |
| 11.8 s | 100 ms before the release | 50.8 ms | 0.6 ms | **51.3 ms** |
| 11.8 s | at the release | 124.3 ms | 0.5 ms | **124.8 ms** |
| 58.8 s | 100 ms before the release | 50.3 ms | 0.7 ms | **51.6 ms** |
<!-- /dictation -->

People release the key before their last word ends, so the recording goes on for a moment, as in Hex 4. The work after it is
short for each length, because the two models work before the recording ends. There is no number of Hex for the same test,
because its app needs permissions and a real microphone. The README of Hex 4 names a median of 96 ms for Blood and 105 ms for
Rust from the end of the recording to the paste, from logs of real use.

## Accuracy

All versions use the model Parakeet Unified EN 0.6B (Q8_0). The test data is Mini LibriSpeech `dev-clean-2`: 1,089 recordings
of human speech, 122 minutes. Cex and the engine alone have the same words in each file.

<!-- accuracy -->
|  | Files | Word error rate | Files with other words than the engine | Files with another text |
| --- | ---: | ---: | ---: | ---: |
| The engine without the code of Cex | 1,089 | 1.817 % | 0 | 0 |
| Cex | 1,089 | 1.817 % | 0 | 15 |
| Blood Hex | 1,089 | 1.832 % | 9 | 105 |
| Rust Hex | 1,089 | 1.832 % | 22 | 337 |
<!-- /accuracy -->

## Repeat the benchmark

```sh
make -j8 && bench/setup.sh                 # downloads both Hex releases to /tmp/hexbench; needs an installed Hex
python3 bench/bench.py --impl rust,blood,cex --out bench/results/final.json
python3 bench/bench.py --impl rust,blood,cex --rest 1 --rounds 20 --case transcribe-2.5s,transcribe-11.8s,transcribe-58.8s \
    --out bench/results/rest.json
python3 bench/warm.py --out bench/results/warm.json
python3 bench/warm.py --rest 1 --out bench/results/warm-rest.json
python3 bench/idle.py --out bench/results/idle.json
python3 bench/size.py --out bench/results/size.json
python3 bench/build.py --out bench/results/build.json
python3 bench/turns.py --out bench/results/turns.json OLD.app NEW.app    # compares two builds of Cex
make -j8 build/test/latency && build/test/latency > bench/results/latency.json
python3 tests/compare_history.py           # compares the results of 300 searches with Blood Hex
make -j8 build/test/batch                  # the test of the accuracy needs this program
python3 -I tests/accuracy.py               # shows how to compare transcripts on human speech
python3 bench/table.py                     # writes the tables of this document and of the README
python3 bench/poster/poster.py             # makes docs/pictures/numbers.jpg from the same data
bench/poster/icon.sh                       # draws the app icon "Grail" with a small path tracer
```

Other work on the Mac changes the times, and also the factors. With `--idle 80`, `bench.py` and `warm.py` count a sample only if the
fast cores were idle for 80 % of the time directly before and after it.

`bench/results` has the raw data. The files `quiet-*.json`, `rest.json`, and `warm-rest.json` are from 28 December. The files
`baseline*.json` are from before the C++ code. The files `final-*.json` are from the first version of Cex, which had only the
core.

The pictures of the pages come from `cex --headless-render`, with sample data and without a window. The titles of the Holy theme
and the picture with the numbers use the font Cinzel.
