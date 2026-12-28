# Features

Cex has the features of Hex 4.0.0-beta.12 for macOS. Each document below has tables with three facts for each feature: how it
behaves, its state, and who or what checked it. "Not run" means that the code is complete, but that nobody used it with a real
screen, device, or permission.

| Part | Contents | Document |
| --- | --- | --- |
| Dictation | Shortcuts, the recording, live words, modes, the paste, Return, the stop phrase | [dictation](features/dictation.md) |
| Speech | Speech models, downloads, languages, microphones, the engine | [speech](features/speech.md) |
| Text | Clean-up, spoken commands and symbols, numbers, vocabulary, replacements, snippets | [text](features/text.md) |
| Vocabulary, modes, and scripts | Their pages, import and export, TypeScript | [modes](features/modes.md) |
| HUD and appearance | The floating pill, its looks and motions, themes, app icons | [hud](features/hud.md) |
| Main window and menu | General, History, Labs, the quick find, all shortcuts, the menu bar | [window](features/window.md) |
| First-run guide | Permissions, the model, and a practice | [onboarding](features/onboarding.md) |
| Captures | Screenshots, the editor, text recognition, pins, the Captures page | [capture](features/capture.md) |
| Screen recordings | The recorder, the camera, the editor for movies | [recording](features/recording.md) |
| Annotations and voice control | Annotations by voice and pen, their way to a coding agent, commands by voice | [annotate](features/annotate.md) |
| Meetings | The recording, the transcript, speakers, the library, the MCP server | [meetings](features/meetings.md) |
| Meetings page and calls | The page, the detection of calls, the calendar, the capsule | [meetings-ui](features/meetings-ui.md) |
| System | Sounds, other audio, permissions, the login item, the picker for older texts | [system](features/system.md) |
| Command line, API, updates, import | All commands, the control socket, the local API, updates, files, the data of Hex | [net](features/net.md) |

[ARCHITECTURE.md](ARCHITECTURE.md) describes the modules and the rules of the code.

## Not in Cex

- Linux and Windows. Hex 4 also runs there.
- A way to read the page of a browser with AppleScript. Cex reads it with the Accessibility functions of macOS.
- Decorators in the scripts of the user. `enum`, `namespace`, and parameter properties do not work in Hex 4 either.
- A release server for updates. The updater works, but `Info.plist` contains no address.
- A signature of Apple. macOS asks for the permissions again after each local build.
