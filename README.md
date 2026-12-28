# Cex

Cex is a C++26 port of the core of [Hex](https://github.com/anomalyco/hex), a local voice dictation app for macOS.
It answers one question: how fast is C++ next to the Rust and Blood versions of Hex?

Cex transcribes audio files, searches the dictation history, and runs as a menu-bar app (hold Left Option to dictate).
It does not have the other functions of Hex: settings, the recording indicator, meetings, other models, clean-up, or updates.

## Results

The first two columns are from [the post of 26 December 2026](https://x.com/kitlangton/status/2136945304448733466).
The other columns are measurements on one Apple M5 Pro (18 cores, 64 GB, macOS 27.3) with the public releases
Hex 3.9.1 (Rust) and Hex 4.0.0-beta.11 (Blood). Each time is the median of a new process, from start to exit.

| | Post: Rust | Post: Blood | Rust | Blood | **Cex** |
|---|---:|---:|---:|---:|---:|
| Transcribe 2.5 s of audio | – | – | 524 ms | 68.3 ms | **39.6 ms** |
| Transcribe 11.8 s of audio | 529.3 ms | 132.9 ms | 526 ms | 85.5 ms | **54.7 ms** |
| Transcribe 58.8 s of audio | 831.3 ms | 246.0 ms | 956 ms | 172.5 ms | **145.3 ms** |
| Peak memory, 11.8 s of audio | – | – | 234 MB | **164 MB** | 171 MB |
| History search, with results | 103.3 ms | 16.8 ms | 88.5 ms | 17.8 ms | **2.6 ms** |
| History search, no results | 104.2 ms | 10.9 ms | 79.2 ms | 12.3 ms | **2.8 ms** |
| Idle app: memory | 46.4 MB | 21.9 MB | 37.9 MB | (1) | **15.8 MB** (2) |
| Idle app: peak at start | 187.2 MB | 22.1 MB | 128.6 MB | (1) | **16.2 MB** (2) |
| Idle app: threads | 28–29 | 9–10 | 28 | (1) | **6** (2) |
| App bundle | 125.4 MB | 23.4 MB | 123.0 MB | 25.6 MB | **7.8 MB** (2) |
| Executable files | 124.1 MB | 13.9 MB | 119.2 MB | 16.1 MB | **3.8 MB** (2) |
| DMG | 49.8 MB | 13.1 MB | 49.8 MB | 10.3 MB | **1.9 MB** (2) |
| Update ZIP | 48.9 MB | 12.2 MB | 48.9 MB | – | **2.7 MB** (2) |
| Linked system libraries | 70 | 32 | 69 | 32 | **11** (2) |
| Release build | 351 s | 54 s | – | – | 1.6 s (3) |

1. Not valid on this Mac. Without its macOS permissions, Blood Hex opens the settings window, which uses 64–71 MB.
2. Not a fair comparison. Cex has only a small part of the functions of Hex.
3. Not a fair comparison. This is a local build on 18 cores, and the speech engine is already compiled. The post gives
   the time of the macOS CI job.

Read the table with these limits:

- **The language is not the cause of the difference between Blood and Cex.** Both link the same prebuilt speech engine
  (transcribe.cpp, in C++ and Metal). Its GPU encoder uses 20 of the 55 ms for the 11.8 s clip, and 88 of the 145 ms for
  the 58.8 s clip. Cex is faster because of its startup order, its decoder, and its history format. Blood Hex could use
  the same methods.
- Cex uses more CPU time than Blood Hex: 120 ms and 77 ms for the 58.8 s clip. Its decoder uses four threads.
- The post does not name its computer, audio, or history data. The [Hex page](https://anoma.ly/hex/blood/) names an Apple
  M5 Max. Compare the ratios, not the times.
- The history has 10,000 entries from the generator in the Hex repository. Cex and Blood Hex return the same entries.
  Rust Hex does a fuzzy ranked search, which is more work.

### Accuracy

All versions use the model Parakeet Unified EN 0.6B (Q8_0). The test data is Mini LibriSpeech `dev-clean-2`:
1,089 recordings of human speech, 122 minutes.

| | Word error rate | Files with different words than the stock engine |
|---|---:|---:|
| Stock engine | 1.817% | – |
| Cex | 1.817% | 0 (15 with different punctuation) |
| Blood Hex | 1.832% | 9 |

On the first 60 files, all three and Rust Hex have the same rate, 1.995%.

## Why it is fast

- **Startup.** The Metal device starts on its own thread while the engine reads the model file. The kernel maps the
  weights for the GPU while the engine copies the decoder weights. Another thread reads the audio and computes the
  spectrogram. See `src/engine/cold_start.cpp`.
- **Device lookup.** `MTLCopyAllDevices` returns the GPU 10 ms faster than `MTLCreateSystemDefaultDevice`.
- **Decoder.** NEON dot products run directly on the Q8_0 weights, on four threads that spin only during a decode.
  It is about 7 times faster than the decoder of the engine. See `src/engine/decoder.cpp` and `src/engine/q8.hpp`.
- **History.** One append-only file holds each entry with a search key: lower case, no diacritics. A search maps the
  file and scans the keys with NEON. There is no database to open. See `src/history.hpp`.
- **Small command line.** `cex` links only libc++ at launch. It loads the engine only for a transcription.
- **No teardown.** The process exits without destructors, because the kernel releases the memory faster.

## Build and use

You need an Apple silicon Mac and the Xcode command line tools. The build targets macOS 15 or later; the tests ran only
on macOS 27.3. `make` downloads the pinned engine build one time and checks its SHA-256.

```sh
make -j                                    # makes build/Cex.app
alias cex=$PWD/build/Cex.app/Contents/MacOS/cex
cex transcribe recording.wav               # WAV, AIFF, M4A, FLAC, CAF, and others
cex import-hex                             # copies the history of an installed Hex; does not change Hex
cex history --search "cache key"
cex app                                    # hold Left Option, speak, and release
```

Cex uses the model that Hex downloaded: `~/Library/Application Support/hex/models/parakeet-unified-en-0.6b-Q8_0.gguf`.
Set `CEX_MODEL` to use another path, and `CEX_HOME` to use another data folder.

The app asks for the Microphone, Input Monitoring, and Accessibility permissions. **No test covers the shortcut, the
microphone, or the paste function**, because they need these permissions. The local signature changes with each build,
so macOS asks again after a build.

## Test

```sh
make test                                  # unit tests with the address, undefined-behavior, and thread sanitizers
python3 tests/compare_history.py           # search results against Blood Hex (needs bench/setup.sh)
make build/test/batch
python3 -I tests/accuracy.py               # shows how to compare transcripts on human speech
```

## Repeat the benchmark

```sh
make -j && bench/setup.sh                  # downloads both Hex releases to /tmp/hexbench; needs an installed Hex
python3 bench/bench.py --impl rust,blood,cex --rounds 20 --out results.json
python3 bench/idle.py --impl rust,cex --out idle.json
```

`bench/results` has the raw data. `baseline*.json` is from before the port. `final-*.json` is the source of the table.
