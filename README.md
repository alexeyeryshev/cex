# Cex

Cex is a local voice dictation app for the Mac, in C++26. You hold a key, speak, and release the key, and the text is in the
app that you use. No audio leaves the Mac.

Cex has the features of [Hex 4](https://github.com/anomalyco/hex), the version of Hex in the language Blood. The code is new:
it is not a translation. The project answers one question: how fast and how small is the same app in modern C++, next to the
Rust and Blood versions of Hex?

| | |
|---|---|
| ![The General page](docs/pictures/general.png) | ![The Appearance page](docs/pictures/appearance.png) |
| ![The History page](docs/pictures/history.png) | ![The Meetings page](docs/pictures/meetings.png) |

`cex --headless-render` made these pictures, with sample data and without a window.

## Results

The first two columns are from [the post of 26 December 2026](https://x.com/kitlangton/status/2136945304448733466).
The other columns are measurements on one Apple M5 Pro (18 cores, 64 GB, macOS 27.3) with the public releases Hex 3.9.1 (Rust)
and Hex 4.0.0-beta.12 (Blood). Each time is the median of a new process, from its start to its end, except where the row says
"loaded model".

<!-- results -->
|  | Post: Rust | Post: Blood | Rust | Blood | Cex |
| --- | ---: | ---: | ---: | ---: | ---: |
| Transcribe 2.5 s of audio | – | – | 568 ms | 66.9 ms | **42.7 ms** |
| Transcribe 11.8 s of audio | 529.3 ms | 132.9 ms | 535 ms | 79.1 ms | **52.7 ms** |
| Transcribe 58.8 s of audio | 831.3 ms | 246.0 ms | 951 ms | 165.0 ms | **135.5 ms** |
| Peak memory, 11.8 s of audio | – | – | 231 MB | 164 MB | **139 MB** |
| Loaded model, 2.5 s of audio (1) | – | – | – | 13.6 ms | **11.7 ms** |
| Loaded model, 11.8 s of audio (1) | – | – | – | 26.6 ms | **23.2 ms** |
| Loaded model, 58.8 s of audio (1) | – | – | – | **101.4 ms** | **101.4 ms** |
| Loaded model, memory (1) | – | – | – | 191 MB | **167 MB** |
| History search with results | 103.3 ms | 16.8 ms | 81.2 ms | 15.6 ms | **1.7 ms** |
| History search without results | 104.2 ms | 10.9 ms | 69.8 ms | 10.4 ms | **2.2 ms** |
| Start of the command line (`--version`) | – | – | 7.2 ms | 8.1 ms | **1.5 ms** |
| Idle app, memory (2) | 46.4 MB | 21.9 MB | 35.4 MB | – | **14.1 MB** |
| Idle app, peak at the start (2) | 187.2 MB | 22.1 MB | 128 MB | – | **14.3 MB** |
| Idle app, threads (2) | 28–29 | 9–10 | 28 | – | **6** |
| App bundle | 125.4 MB | 23.4 MB | 123 MB | 25.7 MB | **15.6 MB** |
| Executable files | 124.1 MB | 13.9 MB | 120 MB | 16.8 MB | **10.1 MB** |
| DMG | 49.8 MB | 13.1 MB | 37.1 MB | 10.4 MB | **5.4 MB** |
| Update ZIP | 48.9 MB | 12.2 MB | 48.9 MB | 13.4 MB | **7.2 MB** |
| Linked system libraries | 70 | 32 | 71 | **32** | 33 |
| Release build (3) | 351 s | 54 s | – | – | 35 s |
<!-- /results -->

Notes for the table:

1. A daemon with the model in memory gets the path of a WAV file and sends the text. Rust Hex has no such daemon.
2. The app runs in the menu bar, without a model and without a window. Without its macOS permissions, Blood Hex opens the
   settings window, so its value on this Mac is not valid.
3. The number of Cex is a local build on 18 cores. The numbers of the post are the time of the macOS job in the CI of Hex. In
   both, the speech engine is already compiled.

In this table, the computer is awake: each program ran one time directly before the measurement. A person makes a pause, and
then the processor and the GPU are slow at first:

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

Read the tables with these limits:

- **The language is not the main reason for the difference between Blood and Cex.** Both use the same speech engine
  (transcribe.cpp, in C++ and Metal), and its work on the GPU is the largest part of a long transcription. Cex is faster at
  the start because of the order of its work, its decoder, and its history format. Blood Hex could use the same methods.
- With a loaded model, the two are almost equal. Directly after other work, Cex is 0 to 3 ms faster. After a pause, Blood Hex is
  1 to 4 ms faster.
- Cex uses more CPU time than Blood Hex for long audio, because its decoder uses four threads.
- The post does not name its computer, audio, or history data. The [Hex page](https://anoma.ly/hex/blood/) names an Apple
  M5 Max. Compare the ratios, not the times.
- The history has 10,000 entries from the generator in the Hex repository. Cex and Blood Hex return the same entries.
  Rust Hex does a fuzzy ranked search, which is more work.

### From the key to the paste

This is the time that the user feels. `bench/latency.mm` runs the complete dictation of the app with the speech model and the
clean-up model. Only the ends are fake: the microphone plays a file in real time, and the paste goes to an app that does not
exist. Each time is a median.

<!-- dictation -->
| Speech | The last word ends | The recording goes on for | Then the work needs | Release to ⌘V |
| --- | ---: | ---: | ---: | ---: |
| 2.4 s | 200 ms before the release | 50.5 ms | 0.9 ms | **51.4 ms** |
| 2.4 s | 100 ms before the release | 80.4 ms | 1.0 ms | **81.5 ms** |
| 2.4 s | at the release | 160.8 ms | 1.1 ms | **161.9 ms** |
| 2.4 s | 100 ms after the release | 185.7 ms | 1.1 ms | **186.5 ms** |
| 11.8 s | 200 ms before the release | 50.8 ms | 12.2 ms | **63.1 ms** |
| 11.8 s | 100 ms before the release | 80.6 ms | 1.1 ms | **81.8 ms** |
| 11.8 s | at the release | 160.6 ms | 1.2 ms | **161.8 ms** |
| 58.8 s | 100 ms before the release | 80.4 ms | 0.8 ms | **81.3 ms** |
<!-- /dictation -->

People release the key before their last word ends, so the recording goes on for a moment, as in Hex 4. The work after it is
short for each length, because the two models work before the recording ends. There is no number of Hex for the same test,
because its app needs permissions and a real microphone. The README of Hex 4 names a median of 96 ms for Blood and 105 ms for
Rust from the end of the recording to the paste, from logs of real use.

### Accuracy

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

## Features

[docs/FEATURES.md](docs/FEATURES.md) has each feature with its state, and it says who or what checked it.

- **Dictation:** hold, tap, or double tap a shortcut; live words in a floating pill; clean-up of the speech with a small model;
  spoken commands, symbols, a vocabulary, replacements, snippets, and modes for apps and websites; your own scripts in
  TypeScript.
- **History:** search, play, transcribe again, undo, and a picker to paste an older text.
- **Meetings:** finds calls, records the microphone and the sound of the Mac, names the speakers, and exports Markdown. An MCP
  server gives the transcripts to an agent.
- **Captures:** screenshots with an editor, text recognition, screen recordings with a camera, a cut, and an export, and
  annotations by voice and pen that go to a coding agent.
- **Command line and API:** all data without the app, a control socket, and a local HTTP API with a token.
- **App:** a first-run guide, 22 speech models, five app icons, two themes, an import from Hex 3 and Hex 4, and updates.

## Build and use

You need an Apple silicon Mac and the Xcode command line tools. The build targets macOS 15 or later; the tests ran only on
macOS 27.3. `make` downloads the pinned speech engine one time and checks its SHA-256.

```sh
make -j                                    # makes build/Cex.app
open build/Cex.app                         # the guide shows the first steps
alias cex=$PWD/build/Cex.app/Contents/MacOS/cex
cex transcribe recording.wav               # WAV, MP3, M4A, FLAC, MP4, and others
cex import-hex                             # copies the data of an installed Hex; does not change Hex
cex history "cache key"
cex --help
```

Cex can use the models that Hex downloaded. `CEX_MODEL` selects another model, and `CEX_HOME` selects another data folder.

The app asks for the permissions Microphone, Accessibility, and Input Monitoring, and later for Screen Recording and Calendar.
The local signature changes with each build, so macOS asks again after a build. `make SIGN="NAME OF YOUR CERTIFICATE"` prevents
this.

## What nobody tested

The tests run without windows, without permissions, and without real devices. They use a fake keyboard, microphone, screen, and
paste target. So nobody saw these parts work on a real Mac yet:

- the shortcuts, the microphone, and the paste into another app
- the windows on a screen, with real clicks
- captures and recordings of a real screen, a camera, and the sound of a call
- VoiceOver, more than one display, and other models than Parakeet Unified

Each document in `docs/features` lists the exact points.

## How it is made

[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) describes the modules and the rules.

- **C++26 with the tools of Apple:** coroutines for all work that waits, `std::expected` for errors, ranges, `std::format`,
  concepts, and designated initializers. Smart pointers and handles own all memory: each `new` goes directly into one of them,
  or into the callback of a C function. Objective-C++ is only in the files that talk to a macOS framework.
- **One dependency:** the speech engine. Cex has its own user interface toolkit, JSON, HTTP server, TypeScript stripper, and
  update code, and it uses the frameworks of macOS for the rest.
- **Nothing polls.** The idle app waits for events. Windows, models, and Metal devices start on first use and go away after it.
  Only for three minutes after a dictation, the app wakes up one time in each second to keep the model in the memory of the
  GPU. The engine alone does this 200 times in each second.

Why it is fast:

- **Start.** The Metal device starts on its own thread while the engine reads the model file. The kernel maps the weights for
  the GPU while the engine copies the weights of the decoder. Another thread reads the audio and computes the spectrogram.
  See `src/engine/cold_start.cpp`.
- **Device.** `MTLCopyAllDevices` returns the GPU 10 ms faster than `MTLCreateSystemDefaultDevice`.
- **Spectrogram.** vDSP works on blocks of 32 frames, on all cores. One minute of audio needs 0.5 ms. See `src/engine/mel.cpp`.
- **Decoder.** NEON dot products run on the Q8_0 weights, on four threads that wait actively only during a decode. It is about
  7 times faster than the decoder of the engine. See `src/engine/decoder.cpp`.
- **Dictation.** The speech model reads the audio while you speak. After the release, the recording goes on for a moment. In
  this moment, the speech model reads the last words, and the clean-up model reads the text.
- **History.** One file with all entries. A search maps the file and scans it with NEON. There is no database to open. See
  `src/store/history.hpp`.
- **Small command line.** `cex` links five libraries and starts in 2 ms. It becomes a larger program only for the commands that
  need more.

## Test

```sh
make -j test                               # unit tests with the address and undefined-behavior sanitizers
make -j test SAN=thread                    # the same with the thread sanitizer
make -j test-app                           # the complete app from the outside, without a window
python3 tests/compare_history.py           # search results against Blood Hex; needs bench/setup.sh
make build/test/batch
python3 -I tests/accuracy.py               # shows how to compare transcripts on human speech
```

## Repeat the benchmark

```sh
make -j && bench/setup.sh                  # downloads both Hex releases to /tmp/hexbench; needs an installed Hex
python3 bench/bench.py --impl rust,blood,cex --out bench/results/final.json
python3 bench/bench.py --impl rust,blood,cex --rest 1 --rounds 20 --case transcribe-2.5s,transcribe-11.8s,transcribe-58.8s \
    --out bench/results/rest.json
python3 bench/warm.py --out bench/results/warm.json
python3 bench/warm.py --rest 1 --out bench/results/warm-rest.json
python3 bench/idle.py --impl rust,cex --out bench/results/idle.json
python3 bench/size.py --out bench/results/size.json
python3 bench/build.py --out bench/results/build.json
make -j build/test/latency && build/test/latency > bench/results/latency.json
python3 bench/table.py                     # writes the tables of this file
```

`bench/results` has the raw data. The files `baseline*.json` are from before the C++ code. The files `final-*.json` are from the
first version of Cex, which had only the core.

## License

The files of this repository that come from other projects are in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
