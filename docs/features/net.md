# Command line, local servers, updates, import, and files

The modules `src/cli`, `src/tools`, `src/net`, `src/update`, `src/migrate`, and `src/drop`. `src/app` connects them to the
window, the menu, and the dictation.

"Test" means `make test-cli`, `test-tools`, `test-net`, `test-update`, `test-migrate`, or `test-drop`. "Compared" means that a
script ran the same command with Hex 4 and with Cex on the same data. "Not run" means that the code is complete, but that
nobody ran it.

## Command line

`cex` starts in about 1.5 ms, because it has only four commands and few libraries. For all other commands it becomes the
program `cex-tools`, in the same process. Only `cex app` and the pictures use the app itself.

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| `cex transcribe FILE` | The text of an audio or video file of any length, with the language, the words, and the rules of the user. `--lang CODE` selects another language for this file, and `--json` adds the times. | done | Test for wrong words; 15 files and a file of 10 minutes by hand |
| `cex history [QUERY]` | Search, `--limit`, `--json`, `--delete ID`. Filters: `--since TIME`, `--until TIME`, `--app NAME`. `--oldest-first` starts with the oldest entry, and `--raw` also shows the text of the model. | done | Test; the search compared |
| Times | `90m`, `36h`, `3d`, `2w`, `today`, `yesterday`, `2026-12-28`, `2026-12-28 15:04`, or a time with an offset. `--until` with a day includes this day. | done | Test, also for the days that change the clock |
| `cex setting [KEY [VALUE]]` | Reads and writes one setting, or lists all. The running app reads the new value at once. On a terminal, `cex setting KEY` also shows the good values. | done | Test; compared with 305 commands |
| Rules for a value | The window, the command line, the control socket, and the import have the same rules. An error names the setting, the value, and the good values: `(expected 26\|28\|30)`. A language is `auto` or an ISO code. | done | Test; compared |
| `cex ctl COMMAND` | Sends a command to the running app. `--timeout SECONDS`, `--socket PATH`. | done | Test; by hand with the daemon |
| `--transcribe-wav FILE` | The text and one line with the time of each step. `--lang CODE`, `--stream`, `--cpu`, `--save-wav`, and `--db` for the history. Without `--lang`, the model finds the language. | done | Compared: the same texts and levels for 2.5, 11.8, and 58.8 s; the same answers for a right and a wrong language |
| `--voice-pcm MODE` | Audio on stdin, one line of JSON for each phrase. The module `listen` does the work. | done | Compared: the same lines |
| `cex vocab`, `cex modes`, `cex api` | The words, the modes, and the JSON of the local API without a server. | done | Test; compared |
| `cex vocab list`, `remove TERM` | The terms with their sounds, also with `--json`. `remove` finds a term in any case. | done | Test |
| `cex import-hex [DIR]` | See "Import". `--dry-run` changes nothing. | done | Test; compared |
| `cex meetings`, `mcp`, `scripts`, `router`, `annotate` | The commands of these modules. | done | Test for one command of each module; the rest: their own tests |
| `cex meetings copy-last` | The running app copies the transcript of the last meeting. | done | Test with a false app; the clipboard: not run |
| `--headless-daemon --socket PATH` | The speech model, the settings, the history, and the library of meetings over a control socket. `--preload` loads the model first. | done | Test without a model; compared; warm, it is as fast as Hex 4 |
| `cex app` | Starts the app. The options of the app also work without the word `app`. | done | Test up to the start of the app |
| `cex status [--json]` | The version, the process, the memory, the dictation, the meeting, the model, and the permissions of the running app. | done | Test; `tests/app.py` |
| `cex start` | Opens the app in the background, and waits until it answers. | done | Test of the words for `open`; the start itself: not run |
| `cex quit`, `cex restart` | They wait for the end of the process. During a dictation, a meeting, or a recording, they refuse without `--force`. With `--force`, the app finishes its work first. | done | Test with a false app; `quit`: `tests/app.py`; `restart` of a real app: not run |
| `cex paste-last` | Pastes the newest item, as a short press of the shortcut does. | done | Test with false parts; a real paste: not run |
| `cex launch-at-login [on\|off]` | Shows or changes the login item of macOS. | done | Test with a false login item; `tests/app.py` reads it; a change: not run |
| `cex logs [-f] [--last 1h]` | The messages of Cex in the log of macOS. `-f` waits for new ones. | done | Test of the words for `log`; by hand |
| `--headless-render`, `--headless-record` | Pictures of the app without a window (`src/app/pictures.cpp`). | done | `tests/app.py`: nine pages and one scene; all eight scenes: by hand |
| All commands | `--db PATH` selects the data folder, and `--verbose` or `-v` prints the log, at each place. `--version` or `-V`, `--help` or `-h`. The code is 1 after an error, and 2 after wrong words. The commands for the running app give 3 if it does not run. | done | Test; compared |

## Control socket

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Protocol | One line for the command, one answer, and the end of the connection. An error starts with `err `. With `framed ` before the command, the first line of the answer is `ok` or `err`. | done | Test; compared |
| One app | A lock file belongs to the running app. A second app cannot open the socket, and a socket without a lock is old. | done | Test |
| Private | Only the user can open the socket, and the server asks the kernel for the user of each client. A command has at most 4,096 bytes and 2 s. | done | Test; another user: not run |
| No waiting thread | The main queue continues the work when a socket is ready. Four clients can talk at the same time, and an answer can come later. | done | Test |
| Start of the app | The app opens the socket first, and then it starts its parts. A client that connects in this time waits, and gets its answer when the app has all commands. | done | Test; `tests/app.py` |
| Commands of all apps | `get`, `set`, `settings --json`, `scope`, `motion`, `height`, `snippets`, `history`, `delete`, `clear-history`, `stats`, `diff`, `undo`, `reload`, `state`, `state --json`, `start`, `stop`, `toggle`, `cancel`, `quit`. | done | Test |
| New commands | `status` (JSON), `paste-last`, `quit if-idle`, `launch-at-login [on\|off]`, and `meeting copy-last`. | done | Test; `tests/app.py` for `status` and `quit if-idle` |
| Commands of the app | Windows, the guide, models, captures, meetings, recordings, shaders: `src/app/commands.cpp`. | done | `tests/app.py`, without the commands that open a window |

## Local API

The switch "Local API" on the Labs page turns it on, or `cex setting local_api_enabled 1`. Hex always runs it. The port and the
secret token are in the file `local-api.json` in the data folder.

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Server | HTTP/1.1 on 127.0.0.1, with a free port. Each start makes a new token. The file goes away with the server. | done | Test |
| Protection | Each request needs the token. The `Host` header must name this Mac, so a web page cannot reach the server through a name of its own. | done | Test with damaged and hostile requests |
| Limits | 512 KB for a request, 64 headers, 2 s. A text with two meanings, such as two lengths, is an error. | done | Test |
| `GET /health`, `/capabilities` | The version and the features. | done | Test |
| `GET /dictations?q=&limit=` | The newest dictations, at most 500. | done | Test; the JSON compared |
| `GET /meetings?limit=` | The newest meetings. | done | Test |
| `POST /control` | 18 commands from a fixed list. Each one runs a command of the control socket. | done | Test |

## Updates

Cex has no release server. The keys `CexUpdateURL`, `CexUpdateTeam`, and `CexUpdateChannel` in `Info.plist` select one. Without
them the updater does nothing, and the menu and the General page do not show it.

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Decision | Release v1, the protocol of Hex: channels, a release for a part of the users, required versions, package managers. | done | Test with the vectors of Hex |
| Check | 20 s after the start, and then every 6 hours, only while the app has no work. Silent, except after a click. | done | Test |
| Download | Only HTTPS, at most 5 redirects and 200 MB. The bytes stay in memory after the check of their SHA-256. | done | Test with a local server; HTTPS and redirects: not run |
| Archive | Both lists of the ZIP file must agree. No path, link, or name can leave the bundle. | done | Test with damaged and hostile archives |
| Signature | All files, the identifier, the version, and the team must be right, before and after the exchange. | done | Test with local signatures; a notarized app: not run |
| Install | The kernel exchanges the two apps in one step. After an error the old app is back. | done | Test |
| Restart | After the click, when the app has no work. A normal quit also installs a version that is ready. | done | Test with a program in place of `open` |
| Work | A dictation with its paste, a file, a new text for an old dictation, a meeting, an annotation with its delivery, a recording of the screen, and a capture with its selection and its countdown. A waiting update looks again each second. | done | Test with a fake state; a real update: not run |
| Texts | The menu item, the row on the General page, and the notes. | done | Test |

## Import

Everything in the folders of Hex stays as it is.

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Hex 3 | `settings.json` and `history.json`: the history, words, replacements, modes, shortcuts, the settings that Cex has, and the routes for annotations. | done | Test; compared with 22 folders |
| Words of Hex 3 | The vocabulary becomes terms with their sounds. The vocabulary of a mode becomes rules of this mode, because a mode has no terms of its own. | done | Test; compared |
| More shortcuts | Up to four extra shortcuts of Hex 3 or Hex 4, if no other shortcut has the same keys. Hex 3 can keep them after the user switched them off, and then they stay in Hex. | done | Test; compared |
| Hex 4 | `history.sqlite`: the same, and snippets, commands, recordings, and all settings that Cex has. SQLite reads a copy. | done | Test with databases of different versions |
| Files of Hex 4 | The routes for annotations, annotations, screenshots, recordings of the screen, meetings, and the approval of the scripts. The result names each part with its count. | done | Test; compared |
| A folder of the user for captures | If both apps use this folder, the captures are already there, and Cex copies nothing. | done | Test |
| Second import | Adds nothing twice, and keeps what the user made in Cex. The time limits for the history and the meetings can only become longer. | done | Test; compared |
| Copies | Each file and folder is a copy-on-write clone, which needs no space on the same disk. A clone never replaces a file of Cex. | done | Test |
| Preview | "12 transcripts, 2 modes, 9 settings", before the import. | done | Test |
| Damaged files | A size limit, UTF-8, and the type of each value. The history comes in also if the settings are damaged. | done | Test |

## Transcribe files

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Start | A drop on the main window, `Transcribe Audio File…` in the menu, or `File…` on the History page. | done | Test; a real drop and the panel: not run |
| Formats | WAV, MP3, M4A, AAC, FLAC, CAF, AIFF, MP4, MOV. All channels count. | done | Test; 15 files by hand |
| Queue | 16 files. One file runs, and the next one starts after it. | done | Test |
| Long files | Pieces that end at a quiet place, at most 4 hours. The next piece decodes while the model works. | done | Test; files of 2 minutes to 2 hours with `cex` and Hex 4 |
| Silence | A piece of digital silence does not go to the model. All other pieces do, because the model hears also a very quiet voice. | done | Test; measured with `cex` |
| Empty files | An error, and not an empty text. `cex` and the daemon say "the file contains no audio", and they do not wait for the model. | done | Test; compared |
| Language and vocabulary | The model gets the language and the words of the user for each file. | done | Test with a language |
| Progress | The number of the piece, and the time that is left. | done | Test |
| Cancel | Stops the model and clears the queue. | done | Test |
| Dictation first | A dictation stops the piece. The piece starts again after it. | done | Test |
| No model | Waits for the load or for the download of a model. | done | Test |
| Result | `talk.txt` next to `talk.m4a`, or `talk 2.txt`. If the folder is read-only or temporary, the text goes to Downloads. | done | Test |
| Drop on the menu-bar icon | Hex 4 does not have it either. The call for it is `files.add(paths)`. | not done | |

## Differences from Hex 4

Command line:

- `cex` without words prints the help. The app starts with `cex app`.
- `cex transcribe` uses the language, the words, and the text rules of the user, as the app does.
- `cex setting` shows the default value and not `(unset)`. Some values have another text: `meetings_retention` is `7d` and not
  `week`, and `replacements` has only the rules of the user, without the rules from Terms. The key with the microphone is
  `Mic` and not `Key176`.
- `cex setting` alone lists all settings. Hex 4 prints an error.
- A list, such as `snippets` or `replacements`, refuses a text without a rule. Hex 4 deletes the whole list then. An empty text
  still clears it.
- Two commands in one line, or an option of another command, are an error with the code 2: `--history --cpu`. Hex 4 ignores
  the option or runs the last command.
- `share_dictation_shortcut` does not exist, because it has an effect only on Windows.
- The pictures have no `--settings-view`. `--scene list` is an error that names all scenes.
- `cex setting haptics`, `anchor`, and `typing_wpm` work. The command line of Hex 4 does not know these three.
- `cex vocab` and `cex modes` print an error where Hex 4 prints nothing, for example for a file that is not there.
- `--db` selects a folder. A path to a file selects its folder.
- `--hotkey` and `--scope` change the settings. In Hex 4 they are for one run.
- `import-hex` without a folder reads Hex 4 and Hex 3. A search for "strasse" also finds "Straße".
- A search finds the emoji that are newer than Unicode 6.1, as in Hex 4. It finds only their words in entries that an older
  version of Cex wrote.
- The daemon has no `screenshot`, `glass`, `shader-status`, and `reload-shaders`, because it does not link the user interface.
  `cex --headless-render` makes the pictures.
- The daemon gives the model 0.4 s of silence after the audio, as the dictation of both apps does. The daemon of Hex 4 does not.
  So the marks are different in 310 of 1,089 files, most often the last period. See `speech.md`.
- Some error texts are different, because one reader opens all audio formats.

Control socket and local API:

- The answer of `import-hex` is a sentence for people.
- `snippets` without a value is an error that shows the right form. In Hex 4 the command is unknown then. No list goes away.
- Two spaces between the words of a command are an error in Hex 4. Cex accepts them.
- `meeting search --json` without a word is an error. Hex 4 searches for the text "--json".
- The JSON reader is stricter in some rare cases and accepts more in others: a number such as `01` or `1.`, half of a surrogate
  pair, or a key that comes two times.

Updates:

- The app does the work of the separate helper program. So the messages about this helper do not exist.
- The status shows "Installing…" during the exchange. Hex 4 shows "Waiting for idle…".
- The archive reader is stricter: each folder must come before its files, and each file must have its rights.

Import:

- An extra shortcut with the keys of a shortcut for captures does not come in. In Hex 4 both have the same keys. Cex does not
  report the damaged extra shortcuts of a user who switched them off in Hex 3.
- A new compute device needs no message, because Cex keeps the old model if the new one does not start.
- If Cex keeps its history for a longer time than Hex, it stays so.
- If `settings.json` of Hex 3 has the same setting in a group and at the top, the value at the top counts. Hex 4 takes the first
  one. Hex 3 does not write such a file.
- Cex reads a time with a fraction in `history.json` of Hex 3. Hex 4 refuses the whole file.
- A setting with a text that Hex 4 never writes, such as `TRUE` or `+3`, comes in. Hex 4 itself takes the default for it.

Transcribe files:

- No temporary files. The pieces have the length that the model accepts (Parakeet 45 s, Cohere 32 s, Whisper 28 s), and not
  always 28 s. So the number of pieces is an estimate.
- The command line of Hex 4 makes pieces of up to 60 s. It does not give a piece below a fixed level to the model, so it loses
  the words of a very quiet voice (see "Numbers").
- Hex 4 stops a piece after a time limit. Cex has no limit.
- If a model does not start, the next try comes after a new file or another model, and not after 5 s.

## Numbers

An Apple M5 Pro with 64 GB. Other programs worked at the same time, so each time of a process is the shortest of many runs.
The times of the two servers are medians.

| What | Time |
| --- | --- |
| `/usr/bin/true`, to compare | 0.74 ms |
| `cex --version` | 1.42 ms |
| `cex history cache` in 10,000 dictations | 1.48 ms |
| `cex modes`, a command of `cex-tools` | 3.6 ms |
| `cex transcribe` with 2.5 s of audio, with the load of the model; with words of the user | 39 ms; 49 ms |
| `cex transcribe` with 10 minutes of audio | 1.11 s |
| Read of 10 minutes of audio: 16 kHz WAV; 48 kHz stereo WAV; AAC | 13 ms; 54 ms; 140 ms |
| Import of 10,000 dictations from Hex 3; a second import; the preview | 28 ms; 19 ms; 17 ms |
| The same with Hex 4 beta.23: import; a second import | 471 ms; 45 ms |
| Import of 5,000 replacements from Hex 3, without the start of `cex` | 8 ms |
| Control socket: `state`; `history` with a word | 0.02 ms; 0.04 ms |
| Local API: `/health`; 50 dictations; 500 dictations with a search | 0.08 ms; 0.19 ms; 0.79 ms |
| Update of 2.7 MB: check, unpack, and signature; exchange | 13 ms; 8 ms |

`cex` has 0.54 MB and links five libraries. `cex-tools` has 1.72 MB.

`--transcribe-wav` of both programs in turns, with the load of the model (Parakeet Unified Q8_0). The time is the least of 5 to
9 runs, and the percentage is the part of wrong words. "Many voices" is LibriSpeech, and the other files have the voice of the
Mac.

| File | Hex 4 beta.23 | Cex |
| --- | --- | --- |
| 59 s | 0.33 s | 0.31 s |
| 2 minutes | 0.59 s; 2.6 % | 0.41 s; 2.6 % |
| 10 minutes | 1.20 s; 2.6 % | 1.16 s; 2.7 % |
| 31 minutes of many voices | 3.35 s; 1.38 % | 3.27 s; 1.42 % |
| 2 hours of many voices | 13.7 s; 1.80 % | 13.0 s; 1.88 % |
| 2 minutes of speech and 10 minutes of digital silence | 0.52 s | 0.45 s |
| 2 minutes, the voice is 40 dB quieter | 22.5 % | 2.6 % |
| 2 minutes, the voice is 30 dB quieter, and a noise is as loud as the voice | 54.5 % | 8.6 % |

A command for the control socket and its answer, from another process:

| What | Daemon of Hex 4 | Cex, app without a window |
| --- | --- | --- |
| `state` after another command | 6.0 ms | 0.04 ms |
| `state` after a pause of 50 ms | 3.5 ms | 0.16 ms |
| `cex ctl state`, with the start of `cex` | | 4.0 ms |
