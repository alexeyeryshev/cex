# Annotations, the router, and voice control

The user speaks and draws on the live screen, and the result is a package for a coding agent. Three modules do this work:

- `src/annotate`: the capture, the ink, the glass island, the package, and the commands `cex annotate …`.
- `src/router`: the way of a package to a session of OpenCode on this Mac, and the commands `cex router …`.
- `src/listen`: the phrases for voice control, and the program `cex --voice-pcm MODE`.

`src/app` connects them with the shortcut, the menu, the Captures page, and the control socket.

"Test" means `make test-annotate`, `make test-router`, or `make test-listen`. These tests use generated frames, a fake
speech model, a clock that the test moves, and a small OpenCode server in the test. "Compared" means that both programs
got the same input and gave the same answer. "Pictures" means that a picture without a window looks the same as a
picture from the drawing code of Hex 4. "Damaged" means that all readers together got 2.7 million damaged texts, and
none of them failed with the address and undefined-behavior checks. "Not run" means that the code is complete, but that
nobody ran it: it shows a window, reads the keys of other apps, records the screen, or needs a real OpenCode server.

## The capture

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Start | The shortcut, the menu, the button on the Captures page, or the command `capture annotate`. It takes the screen with the pointer. | done | Test; a real screen: not run |
| End | A tap on the shortcut, the button "Finish", the menu, or the command. | done | Test |
| Hold the shortcut | After 250 ms, the pointer draws until the user releases the keys. | done | Test |
| No start | Captures are off, another capture runs, or the last one started or ended less than 0.4 s ago. | done | Test |
| Permission | Without the permission to record the screen, macOS asks, and the island tells the user where to give it. | done | Test with a fake permission |
| Movie | The settings of the recordings: frame rate, height, codec, scale, and the microphone track. No window of Cex is in it. | done | Test with a fake stream; ScreenCaptureKit: not run |
| Voice | Up to 10 minutes. A long gap becomes silence. If the sound ends too early, the summary tells the time. | done | Test |
| Place | The app, the title of its window, and the address of the page at the start. The address has no password and no query. | done | Test with a fake app |
| Speech to text | Each word gets the time of the capture. A model without word times gets times from the length of the words. | done | Test; real model: measured |
| Discard | It works in each phase, also while the package grows. The files go away. | done | Test for each phase |
| The recording ends too early | For example without its screen. The capture ends, and the package has all until then. | done | Test |
| Errors | One text for each cause. After an error in the last step, the files stay, and the text has their folder. | done | Test |
| Quit | The app ends the capture, and it waits until the package is complete. | done | Test of `busy`; the app: not run |

## Ink

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Draw | The pointer draws while Shift or the shortcut is down, without a button. With the pen button of the island, it draws while the mouse button is down. | done | Test; real events: not run |
| Clicks | Without the pen button, all clicks go to the app below, and the package has them. | done | Test; a real window: not run |
| Shift for a text | A capital letter or a shortcut with Shift does not draw. | done | Test |
| Laser | Option changes the ink into a laser pointer with a tail of 0.42 s. | done | Test; pictures |
| Form of the ink | Smooth, and thinner where the pointer is fast. It is gone 1.3 s after its end, but each still picture shows its own ink. | done | Test; pictures |
| Light at the edges | A red light for 1.1 s at the start of a capture. | done | Pictures; a real window: not run |
| Escape | It ends the pen mode, and the keyboard goes back to the other app. Without the pen mode, the other app gets the key. | done | Test; a real window: not run |
| Drawing in a normal recording | The same ink, which the movie shows. Escape closes it. | done | Not run |

## The island

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| States | Recording, processing, saved, sending, sent, and error. The glass springs to the size of each state, and the content dissolves into the next one. | done | Test of each size; pictures |
| Next state during a motion | The glass goes on from its size and its speed, and the old content dissolves in its middle. An open list closes together with the glass. Nothing jumps or blinks, and a part that comes or goes takes no clicks. | done | Test of each frame; pictures of the same moments |
| Light | The light of the live words on the edge of the glass: red and brighter with the voice, around the glass while the island works, and green for a moment after a delivery. | done | Test; pictures |
| Recording | The time, the voice, and the buttons "Draw", "Finish", and "Discard Recording". The last one asks, and no answer means "Keep". | done | Test; pictures |
| Saved | The words, the contact sheet, and "Copy", or "Send to" with the suggestion. | done | Test; pictures |
| List "Send to" | Search, arrow keys, Return, Shift and Return for "always", the wheel, and the switch "Always send from …". | done | Test; pictures |
| Sent | "Undo" with a ring for the time that is left, and "Always…". | done | Test; pictures |
| Editor "Always…" | The place of the rule, and a session or a folder. It saves, changes, and removes a rule. | done | Test; pictures |
| Time | A state goes away after some seconds, but not while the pointer is on it or a sheet is open. | done | Test |
| Window | It stays above the menus and the status panels of other apps, as the ink does. It does not take the focus, and it is not in captures. The user can move it. Clicks next to the glass go through. | done | Not run |
| Reduced motion | No motion of the walls, and no blur. | done | Not run |
| VoiceOver | Each control has its label, and the texts have nodes. | done | Test |

## The package

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Folder | `annotation.json`, `summary.md`, `contact-sheet.png`, `frames/`, `recording.mp4`, `audio.wav`. The names and members of `.hexannotation` 1. | done | Test, compared |
| Codec | Members that Cex does not know stay with the same text. Old files with other names are readable. | done | Test, compared, damaged |
| Safe files | `annotation.json` comes last, and complete. No link and no path leads out of the folder. The file has at most 64 MB. | done | Test, damaged |
| Marks | Near strokes become one mark with the name of its shape: circle, box, underline, line, arrow, cross, point, or sketch. | done | Test |
| Key frames | Each mark gets a picture. Then clicks and sentences get one, until there are 6 to 12. Each picture has the words from its time. | done | Test |
| Still pictures | The frame at the end of the mark, with the ink, the numbers, and a crop around the place. | done | Test; pictures |
| Contact sheet | All pictures in order, at most 4096 pixels high. | done | Test; pictures |
| Summary | The text for the agent. A text from another app cannot look like the first line of a summary. | done | Test, compared |
| Clipboard | A new package puts its summary there. | done | Test with a fake clipboard |
| Retention | `cex annotate prune` shows what is old enough: movies and sound after 14 days, and packages after 30 days. With `--apply`, it deletes them. Pinned ones stay. The app does not do this by itself, as in Hex 4. | done | Test |

## The router

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Discovery | The service file of OpenCode gives the port and the password, if its process runs. If not: port 4096. | done | Test |
| Only this Mac | No other address than loopback, and each request has a time limit and a size limit. | done | Test |
| Decision | An alias, a rule for the site, a rule for the folder of the terminal, a session in that folder, a rule for the app, the last choice. The first step with an open session wins. | done | Test, compared |
| Automatic delivery | If a rule decides, a new package goes out at once. A switch on the Captures page stops this. | done | Test |
| Rules | For a page, a site, a folder, or an app; to a session, or to the newest session in a folder. | done | Test, compared |
| Learning | The last choice becomes the next suggestion. "Skip" refuses a suggestion for this place. | done | Test, compared |
| Undo | 12 s, and up to 25 s more while the pointer is on the island. It stops the session and takes the message back, or it tells why not. | done | Test, compared |
| Failed deliveries | They wait on the disk. The Captures page and `cex router retry-all` send them again. | done | Test, compared |
| Receipt, log | A receipt binds the folder, the disk, and the id. The log has no passwords and no keys. | done | Test, compared |
| Card on the Captures page | The user picks a session for each saved annotation. | done | Test |
| Real OpenCode | The requests are the same as those of Hex 4. | done | Compared with a fake server: 39 of 39 requests; the real one: not run |
| Auto-route after a dictation | Hex 4 has no code for it: only annotations go to a session. | not done, as in Hex 4 | — |

## Voice control

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Program | `cex --voice-pcm MODE` reads 16 kHz audio from stdin and writes one JSON record for each step. | done | Test; compared with the real model |
| Modes | `standby`, `board`, `dictation`, `opencode`, and `focus`, where the audio names the surface, with captions. | done | Test, compared |
| Phrases | A phrase is a command only if all of its words are. "Hex" and "Cex" are both the name of the app. | done | Test |
| Sequences | "Right twice, then down": at most 12 steps. The next phrase can continue: "then left". | done | Test |
| Words of the app | The other program can teach names for moves and difficult words. The rules for them are strict. | done | Test |
| Speed | In `board` and `opencode`, the model starts after 60 ms of silence. A clear command ends after 120 to 180 ms, and "right" alone waits for 240 ms. | done | Test |
| Safety | A phrase over 12 s, a part of a sentence, and the end of the input are not commands. | done | Test; 76,000 damaged streams |

## Commands

| Command | State | Checked with |
| --- | --- | --- |
| `cex annotate list, show, summary, validate, set-dest, prune, receipt, verify-receipt, seek` | done | Test; compared: 168 of 175 answers are the same |
| `cex router status, sessions, config, set, decide, send, retries, retry-all, undo, learn, refuse` | done | Test; compared: 100 of 101 answers are the same |
| `capture annotate, annotate-stop, annotate-cancel, annotate-status` on the control socket | done in `src/app` | Not run |

## Speed and memory

On an Apple M5 Pro with macOS 27.3, with generated frames, a voice of `say`, and the model Parakeet 0.6B on the GPU.

| What | Result |
| --- | --- |
| From the end of a capture of 13 s to the package, screen of 3024 × 1964 | 624 to 762 ms: movie 31 to 164 ms, speech 46 to 50 ms, six pictures and files 547 to 552 ms |
| The same for a screen of 5120 × 2880 | 842 to 967 ms: movie 101 to 218 ms, speech 41 to 49 ms, six pictures and files 699 to 700 ms |
| Five pictures and the sheet alone, 3024 × 1964 | 501 to 536 ms and 0.4 s of CPU time (Hex 4: 552 to 579 ms and 0.7 s) |
| Ink on the main thread for each frame | 0.04 to 0.3 ms, and the laser 0.25 ms; the layers 0.13 ms |
| Light on the edge of the island | 0.7 to 0.8 ms of CPU time for each frame |
| Content that dissolves on the island | 0.2 to 0.3 ms for each frame, or 2.7 to 6.2 ms for the list "Send to" |
| A phrase of voice control | 8 ms in the model |
| List of 300 annotations | 11 ms |
| Before the first capture, and after the last step | No window, no timer, no event monitor |

Most of the time goes to the frames, because the movie has one complete frame each 2 seconds. The decoder must start there.

## Small differences from Hex 4

- If the recording ends on its own with a good movie, the capture becomes a package. Hex 4 deletes it.
- A second `capture annotate-stop` while the package grows answers "not annotating".
- One text tells that a folder cannot be made. The texts for a full stroke buffer, for a time-out of the overlay, and for a
  time-out of the pictures do not exist, because these cases do not exist. A slow Mac gives a package with fewer pictures.
- The model loads at the start of the capture, not at its end.
- The microphone can come back after a gap. Hex 4 ends the sound there.
- The crop of a picture always contains its marks.
- The search field of the island is a text field of macOS.
- Another annotation can go out while one delivery runs. Hex 4 refuses it.
- A damaged session list means "No open sessions". A list can have 4 MB, not 1 MB.
- If OpenCode gives no list, the card on the Captures page has one text for each cause: "OpenCode server not reachable".
- A `kind` or a `shape` with spaces around it is another word for Cex. Hex 4 ignores these spaces.
- `null` is a correct value for each member of `annotation.json`. Numbers have the form `400`, not `400.0`. A number that is
  too large for the format is an error.
- A time with a fraction, such as `1.5` or `1000.0`, is correct for Cex. Hex 4 refuses the file.
- If `summary.md` is empty, Cex writes the summary again from the annotation before it sends it. Hex 4 sends an empty text.
- Cex sends an annotation with a slash in its id. Hex 4 refuses it.
- If one value in `annotation-router/config.json` is wrong, Cex keeps the other values. Hex 4 ignores the whole file.
- A file that ends too early gives "invalid annotation payload", not "unterminated package JSON". `cex annotate seek 0x10` works.
- `--port` without a number prints a message, not only the exit code.
