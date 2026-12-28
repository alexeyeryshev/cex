# Architecture

Cex has the feature set of Hex 4. The code is new C++26, with Objective-C++ only where a macOS framework needs it.

## Programs

| Program | Contents |
| --- | --- |
| `cex` | The commands that must start in 2 ms: the history, the settings, a short recording, and requests to the app. It links no graphics framework. |
| `cex-tools` | All other commands. `cex` becomes this program when the user calls one of them. |
| `cex-app` | The menu-bar app and its windows. |
| `libcexengine.dylib` | Speech recognition. The programs load it when they need it for the first time. |

## Modules

A module is a folder in `src/`. `src/modules.mk` lists the modules that each module can use. The build makes one static
library for each module, so a program contains only the parts that it uses.

- A module depends on the modules below it, and never on `app`.
- A module gets the objects that it needs in its constructor. There are no global objects.
- `src/app` makes all objects and connects them.

## Rules

- **The state of the app belongs to the main thread.** Slow work runs on another thread and brings its result back:
  `co_await background()`, then `co_await main_thread()`. An object that starts such work owns an `Alive` token.
- **Nothing polls.** The app waits for events, for signals, and for timers with a purpose. An idle app has no wake-ups. For
  three minutes after a dictation, it has one in each second, which keeps the model in the memory of the GPU.
- **Nothing starts early.** A window, a model, a Metal device, or a framework starts on first use. When a window closes,
  it frees its memory.
- **Errors are values.** A function that can fail returns `Result<T>`. A message says what failed and why.
- **Ownership is visible.** Members and `std::unique_ptr` own; references do not own. A handle such as `Subscription`,
  `Timer`, `Window`, or `Microphone::Listener` stops its work in the destructor.
- **A cancel is a `std::stop_token`,** or the destructor of the handle.
- **Data is described one time.** `kFields<T>` and `kNames<E>` give the JSON form, the settings file, and the command line.
- **Data from outside is not safe.** Check the sizes, the paths, and the text of files, sockets, and other apps.
- **Views are functions of the state.** They run after an event or a change, not all the time. See `src/ui/ui.hpp`.
- **Privacy:** never log what the user says, types, or sees.

## Data of the user

All data is in `~/Library/Application Support/cex`, or in the folder of `$CEX_HOME`.

- **The settings** are a JSON file with the values that differ from the defaults. A damaged file gets a copy, and values of a
  newer version stay in the file. If Cex cannot read the file, it does not write it.
- **The history** is one file that grows at its end. The recordings are WAV files next to it. If Cex cannot read the
  history, it gives the file another name and starts a new one.
- **Old data goes away only if Cex can read how long the user wants to keep it.**

## Tests

`tests/unit/NAME.cpp` tests the module `NAME` with the address and undefined-behavior sanitizers: `make test-NAME`. A view
is tested without a window: `ui::Stage` sends events to it, finds controls by their VoiceOver label, and saves pictures.
A test does not open a window, use the microphone, ask for a permission, change the clipboard, or play a sound.
