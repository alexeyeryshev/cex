<p align="center">
  <img src="resources/icons/grail.png" width="184" alt="The app icon of Cex: a gold cup with jewels, and a hexagon of light above it">
</p>

<h1 align="center">Cex</h1>

<p align="center">
  <b>A clone of <a href="https://github.com/anomalyco/hex">Hex</a> in C++26, made for one comparison.</b><br>
  How fast and how small is the same dictation app in modern C++, compared with its Rust and Blood versions?
</p>

<p align="center">
  <a href="#the-same-app-in-rust-blood-and-c"><b>Comparison</b></a> &nbsp;·&nbsp;
  <a href="#what-it-does">Features</a> &nbsp;·&nbsp;
  <a href="#install">Install</a> &nbsp;·&nbsp;
  <a href="#why-it-is-fast">Why it is fast</a> &nbsp;·&nbsp;
  <a href="docs/BENCHMARKS.md">All measurements</a>
</p>

## The same app in Rust, Blood, and C++

[Hex](https://github.com/anomalyco/hex) is a voice dictation app with two public versions: Hex 3 in Rust, and Hex 4 in the
language Blood. [The post of 26 December 2026](https://x.com/kitlangton/status/2136945304448733466) compares these two. Cex adds
C++ to this comparison: it has the features of Hex 4 and uses the same speech model, but its code is new. So this is one app in
three languages.

**On macOS, Cex has more features than Hex 4.0.0-beta.23, the Blood version in this comparison.** Of the 349 features of
Hex 3.9.1, Cex has 195 completely, and this Blood version has 163. For example, Cex knows more call services, finishes the
transcript of a meeting after a crash, and has commands such as `cex logs`. The newer beta.26 adds screenshot features that Cex
does not have yet. [docs/FEATURES.md](docs/FEATURES.md#compared-with-hex-391) has the differences.

<p align="center">
  <a href="docs/BENCHMARKS.md"><img src="docs/pictures/numbers.jpg" width="760" alt="A table with the numbers of Rust Hex, Blood Hex, and Cex, and with the factors. The text below the picture has the same numbers."></a>
</p>

<details>
<summary><b>The same numbers as text</b></summary>

<!-- short -->
|  | Rust | Blood | Cex | Cex vs Rust | Cex vs Blood |
| --- | ---: | ---: | ---: | ---: | ---: |
| App bundle | 123 MB | 25.9 MB | **16.5 MB** | 7.5× | 1.6× |
| Executable code | 120 MB | 17.1 MB | **10.7 MB** | 11.2× | 1.6× |
| DMG | 37.0 MB | 10.6 MB | **5.9 MB** | 6.3× | 1.8× |
| Update ZIP | 48.9 MB | 13.5 MB | **7.7 MB** | 6.4× | 1.8× |
| Linked libraries | 71 | 32 | **34** | 2.1× | 0.9× |
| Idle memory | 36.0 MB | 22.8 MB | **18.9 MB** | 1.9× | 1.2× |
| Peak memory at start | 129 MB | 23.2 MB | **19.9 MB** | 6.5× | 1.2× |
| Idle threads | 28 | 10 | **6** | 4.7× | 1.7× |
| Transcribe 11.8 s | 608 ms | 94.3 ms | **59.4 ms** | 10.2× | 1.6× |
| Transcribe 58.8 s | 1022 ms | 181.6 ms | **134.9 ms** | 7.6× | 1.3× |
| Search, hit | 88.2 ms | 17.3 ms | **2.5 ms** | 35.1× | 6.9× |
| Search, miss | 82.3 ms | 13.0 ms | **3.4 ms** | 24.0× | 3.8× |
| Word error rate | 1.83 % | 1.83 % | **1.82 %** | 1.0× | 1.0× |
<!-- /short -->

</details>

Each row is the same test for all three on one Mac with an M5 Pro: Hex 3.9.1, Hex 4.0.0-beta.23, and Cex 0.4. A factor says how
many times smaller or faster Cex is.

- **The times are for complete commands.** Each command starts, loads the model, writes the text, and ends. In the running app,
  the model is already in memory, and the difference is smaller: for 11.8 s of speech, Blood Hex needs 29 ms and Cex 26 ms.
- **The language is not the main reason for the difference between Blood and Cex.** Both use the same speech engine on the GPU.
  Cex is faster because of its start, its decoder, and its history file. Blood Hex could use the same methods.
- **The words are the same.** The word error rates come from 1,089 recordings of human speech.
- **From the key to the paste, Cex needs 51 ms** if your last word ends 100 ms before you release the key.

[docs/BENCHMARKS.md](docs/BENCHMARKS.md) has all results beside the numbers of the post. It also has their conditions and limits,
and the commands that repeat them.

## What it does

Cex does the same as Hex. Hold a key, speak, and release the key: the text is in the app that you use. The speech model runs on
your Mac, and no audio leaves it.

<p align="center">
  <img src="docs/pictures/pill.png" width="588" alt="A dark pill with a gold rim shows the words while the user speaks">
</p>

The pictures show "Holy", the theme that Cex adds. The themes and the app icons of Hex are also in the choices.

<table>
  <tr>
    <td width="50%"><img src="docs/pictures/general.png" alt="The page General with the shortcut, the speech model, and the microphone"></td>
    <td width="50%"><img src="docs/pictures/appearance.png" alt="The page Appearance with the pill, the themes, and the app icons"></td>
  </tr>
  <tr>
    <td><img src="docs/pictures/history.png" alt="The page History with three dictations"></td>
    <td><img src="docs/pictures/meetings.png" alt="The page Meetings with a transcript"></td>
  </tr>
</table>

- **Dictation:** hold, tap, or double tap a shortcut. Live words show in a floating pill, and a small model cleans up the
  speech. There are spoken commands, a vocabulary, replacements, snippets, modes for apps and websites, and your own scripts in
  TypeScript.
- **History:** search, play, transcribe again, undo, and a picker that pastes an older text.
- **Meetings:** Cex finds calls, records the microphone and the sound of the Mac on two tracks, and exports Markdown. In a Slack
  huddle, it also finds the names of the speakers. An MCP server gives the transcripts to an agent.
- **Captures:** screenshots with an editor, text recognition, and screen recordings with a camera, a cut, and an export.
  Annotations by voice and pen go to a coding agent.
- **Command line and API:** all data without the app, a control socket, and a local HTTP API with a token.
- **App:** a first-run guide, 22 speech models, three themes, six app icons, and an import from Hex 3 and Hex 4.

[docs/FEATURES.md](docs/FEATURES.md) has each feature with its state. It also lists the differences: what Cex does not have, and
the features of Hex 3.9.1 that Cex has and Hex 4 does not.

## Install

You need an Apple silicon Mac with macOS 15 or later.

1. Download the DMG from the [latest release](https://github.com/alexeyeryshev/cex/releases/latest), and open it.
2. Move Cex to Applications.
3. Quit Hex if it runs. Both apps start with the same shortcut, so both would record and paste.
4. Open Cex. The guide shows the first steps.

The app needs two permissions: the microphone, and the right to press keys in other apps. macOS names the second one
"Accessibility", and since macOS 27.3 "System & App Protection Override": click "+", then "Recently Requested", then Cex, and
choose "Override System Protections". Captures, meetings, and the calendar ask for their permissions at the first use.

### Build it yourself

You need the Xcode command line tools with Apple clang 21. `clang --version` shows the version, and nobody tried an older one.

```sh
git clone https://github.com/alexeyeryshev/cex.git && cd cex
make -j8                           # makes build/Cex.app
cp -R build/Cex.app /Applications/
open /Applications/Cex.app
```

`make` downloads the pinned speech engine one time and checks its SHA-256.

The local signature changes with each build. So delete the old entry of Cex with "–" after a build, and give the permission
again. With `make -j8 SIGN="NAME OF YOUR CERTIFICATE"`, each build has the same identity, so macOS can keep the permission.

## Command line

```sh
alias cex=/Applications/Cex.app/Contents/MacOS/cex
cex transcribe recording.wav       # WAV, MP3, M4A, FLAC, MP4, and others
cex history "cache key"            # searches the dictations
cex import-hex                     # copies the data of an installed Hex
cex --help
```

The import does not change Hex, and Cex can use the models that Hex downloaded. `CEX_MODEL` selects another model, and
`CEX_HOME` selects another data folder.

## Why it is fast

- **Start.** The Metal device starts on its own thread while the engine reads the model file. The kernel maps the weights for
  the GPU while the engine copies the weights of the decoder. Another thread reads the audio and computes the spectrogram.
  See `src/engine/cold_start.cpp`.
- **Device.** `MTLCopyAllDevices` returns the GPU 10 ms faster than `MTLCreateSystemDefaultDevice`.
- **Spectrogram.** vDSP works on blocks of 32 frames, on all cores. One minute of audio needs 0.5 ms. See `src/engine/mel.cpp`.
- **Decoder.** NEON dot products run on the Q8_0 weights, on four threads that wait actively only during a decode. It is about
  7 times faster than the decoder of the engine. See `src/engine/decoder.cpp`.
- **Dictation.** The speech model reads the audio while you speak. After the release, the recording goes on for a moment. In
  this moment, the speech model reads the last words, and the clean-up model reads the text.
- **History.** One file has all entries. A search maps the file and scans it with NEON. There is no database to open. See
  `src/store/history.hpp`.
- **Small command line.** `cex` links five libraries and starts in 2 ms. It becomes a larger program only for the commands that
  need more.
- **Nothing polls.** The idle app waits for events. Windows, models, and Metal devices start on first use and go away after it.
  Only for three minutes after a dictation, the app wakes up one time in each second to keep the model in the memory of the
  GPU. The engine alone does this 200 times in each second.

## How it is made

[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) describes the modules and the rules.

- **C++26 with the tools of Apple:** coroutines for all work that waits, `std::expected` for errors, ranges, `std::format`,
  concepts, and designated initializers. They came with C++20 and C++23. From C++26 itself, Cex uses only the placeholder `_` and
  `= delete("reason")`. Apple clang 21 does not have reflection, contracts, or senders.
- **Memory:** smart pointers and handles own all of it. Each `new` goes directly into one of them, or into the callback of a C
  function. Objective-C++ is only in the files that talk to a macOS framework.
- **One dependency:** the speech engine, [transcribe.cpp](https://github.com/anomalyco/transcribe.cpp). Cex has its own user
  interface toolkit, JSON, HTTP server, TypeScript stripper, and update code, and it uses the frameworks of macOS for the rest.

```sh
make -j8 test                      # all unit tests, with two sanitizers
make -j8 test SAN=thread           # the same tests with the thread sanitizer
make -j8 test-app                  # the complete app, without a window
```

## What nobody tested

Cex is young. One person uses the dictation with a real microphone and real apps, on one Mac with macOS 27.3. The tests run
without windows, without permissions, and with a fake keyboard, microphone, screen, and paste target. Nobody saw these parts
work on a real Mac yet:

- captures and recordings of a real screen, a camera, and the sound of a call
- VoiceOver, more than one display, and other models than Parakeet Unified

Each document in `docs/features` lists the exact points.

## License

Cex has the [MIT license](LICENSE). Some of its files come from other projects, and
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) has their list and their licenses.

Hex gave Cex its features, and [the post of 26 December 2026](https://x.com/kitlangton/status/2136945304448733466) about its
Blood version gave the idea for the comparison.
