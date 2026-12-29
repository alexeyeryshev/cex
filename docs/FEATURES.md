# Features

Cex has the features of Hex 4.0.0-beta.23 for macOS. Each document below has tables with three facts for each feature: how it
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
- A release that Apple notarized. macOS asks for the permissions again after each build without a certificate.
- The capture features that Hex 4 got after beta.23. For example, beta.26 of 29 December takes the previous area again and puts
  other pictures into a screenshot. It also keeps private copies of captures, and it can add a wallpaper around a window.

## Compared with Hex 3.9.1

Hex 3.9.1 is the stable release in Rust, and Hex 4 does not have all of its features. A list with 349 features of 3.9.1 for macOS
gives these numbers. The list comes from the source of the three apps, and not from a test with real devices.

| Features of Hex 3.9.1 | Number | Hex 4 beta.23: complete, a part | Cex: complete, a part |
| --- | ---: | ---: | ---: |
| On the normal pages and in the command line | 224 | 106, 41 | 138, 33 |
| Labs, which are off at the start | 125 | 57, 18 | 57, 18 |
| **Together** | **349** | **163, 59** | **195, 51** |

Cex has these features of 3.9.1. Hex 4.0.0-beta.23 does not have them, or has only a part of them:

- **Dictation:** the question before a cancel, Return in a hold, the clean-up with the language "Auto", shortcuts with Secure
  Input, and no invented lines such as "Subtitles by …".
- **Microphone:** it closes while nobody uses the Mac, and the one of a headset closes 20 s after a dictation. With a closed lid,
  Cex uses another one. A microphone that gives only zeros opens again.
- **macOS 27.3:** the new permission for apps that press keys, with the steps for the user.
- **Meetings:** a meeting that a crash ended gets its transcript at the next start. A silent side gives a warning. Each app and
  each website has a rule. There are more call services, more rows in the menu, and switches for the reminder and the capsule.
- **Command line:** `status`, `start`, `quit`, `restart`, `paste-last`, `launch-at-login`, `logs`, and filters for lists.

Cex and Hex 4 do not have these features of 3.9.1:

- **App:** 13 languages for the window, a small guide beside the settings of macOS, "What's new", `hex://` links, and profiles for a
  company.
- **Text:** the rewrite by a model of OpenCode or Apple, a page with all steps of the text, Chinese scripts, and "Dictate without
  processing". Hex 3.9.1 learns a word that the user corrects. Cex only suggests it.
- **Speech models:** Apple Speech, a comparison of models, a search, and a model file from another folder in the settings.
- **History:** one list with the captures, a selection of more than one entry, and the 24-hour clock.
- **Meetings:** summaries by a model, live chapters, and controls for the import and for the folder.
- **Annotations:** a recording of one area, one window, or an iPhone, and OpenCode on another computer.
- **Local API:** other programs cannot send sound to the speech model or use the microphone of the app.
- **Sounds:** sliders for the sound effects and for the lower volume of other apps.
