# Meetings: the page, the calls, and the capsule

The module `src/calls` detects calls, reads the calendar, gives the names of speakers from Slack, and shows the capsule. The
module `src/meetings_ui` is the Meetings page of the window. `src/meetings` records and writes the transcripts, see
[meetings.md](meetings.md).

"Test" means `make test-calls` or `make test-meetings_ui`: the views get real presses, and the calls, the calendar, and the
clock are fakes. "Pictures" means that the pictures of the reference are the same within 1 point, in the dark and the light
theme. "Compared" means a comparison with the source of the reference, because there is no picture of this state. "Not run"
means that the code is complete, but that nobody ran it on a Mac: it needs a call, a permission, or a window on the screen.

## The page

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| First page | A card with the state of the microphone, the system audio, and the calendar, the rule for new calls, "Record Now", and "Enable Meetings". | done | Test, pictures |
| Empty library | "Start recording", a hint for the rule in use, and the time that transcripts stay. | done | Test; compared |
| List | Groups for each day, the newest meeting first. A row has the title, the time, the app, the length, or the state: "Failed · reason". | done | Test, pictures |
| Record button | "Record", then the time and "Stop & transcribe", then "Finalizing…". While a meeting runs, only the area of the time gets one frame each second. | done | Test, pictures |
| Search | Finds titles, summaries, and turns. A result shows its place in the meeting. A letter on the page goes into the search field. | done | Test, pictures (only dark) |
| Keys | The arrows, Return, Escape, ⌘C, ⌘F, and ⌘⌫. | done | Test |
| Wide window | The list and the transcript are side by side if the page has 576 points or more. | done | Test, pictures |
| Narrow window | Shows the list or the transcript. The selected row and the row under the pointer have icons. | done | Test; compared |
| Transcript | The state, the app, the day, the title, the problem, the summary, the turns with names and times, and "1 min pause". | done | Test, pictures; the states: compared |
| Live transcript | The new turns come at the end while the meeting runs. | done | Test |
| Long transcripts | Only the turns near the view have a layout. The text on the screen keeps its place when a turn gets its real height. | done | Test with 3 hours |
| Delete a turn | An icon at the turn under the pointer, only in a finished transcript. | done | Test |
| Rename a meeting | A field in the place of the title. Not while the meeting runs. | done | Test |
| Rename a speaker | A click on the name opens a field. This is new: the reference has it only in the command line and in MCP. | done | Test |
| Colors of speakers | The reference has none. | not done: not in the reference | |
| Copy | The Markdown document, or a prompt for a coding agent. The icon becomes a check mark for 1.5 s. | done | Test |
| Show in Finder | The exported file, or the folder of the meeting. | done | Test with a fake Finder |
| Move to the Trash | After the question "Trash recording & Markdown". | done | Test with a fake Trash, pictures (only dark) |
| Settings | Detection, the rule for new calls, stop at the end of a call, retention, calendar, file names, names of speakers, and rules for Slack, Zoom, and browsers. | done | Test, pictures |
| Quick find | The three newest meetings, or the titles with the words, also before the user opens the page. | done | Test |
| Errors | A short red text in the header or in the first card. | done | Test |
| VoiceOver | Rows, buttons, the turns, and the messages have names. | done | Test for the names; VoiceOver: not run |

## Detection of calls

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Apps with the microphone | CoreAudio tells each change. There is no polling. | done | Test with a fake list; the real list: run, but without a call |
| Catalog | 18 entries for call apps, 10 for browsers, and 22 for web pages. Helper processes belong to their app. | done | Test; compared |
| Page of a browser | The Accessibility functions read the address and the title while a browser uses the microphone: each 2 s while an offer is possible or open (each 1 s without a page), else each 10 s, and never during a recording. The address loses the part after `?` or `#`. | partly: without the AppleScript way of the reference, which asks for one more permission | Test with fake pages; real browsers: not run |
| Stable call | An app needs the microphone for 2 s. Slack and an unknown page need 20 s, because they also record voice notes. | done | Test; 12,000 random steps |
| Dropout, sleep | A loss of the microphone for less than 2 s changes nothing. After sleep, the time starts again. | done | Test |
| Offer | Stays for 20 s. After "Not now", this call gets no new offer until it does not use the microphone for 60 s. | done | Test |
| Rules | "Ask each time", "Always record", or "Don't offer" for each app and page, and one rule for all others. | done | Test |
| End of a call | After 3 s, the capsule tells it. With the setting, the recording stops 30 s later, unless the user keeps it. | done | Test |
| Off | Without the setting and without a recording, there is no listener, no timer, and no window. | done | Test |

## Calendar

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Title of a recording | From the event that runs now, that starts in the next 5 minutes, or that ended in the last 5 minutes. The name of a Google Meet goes first. | done | Test with fake events; EventKit: not run |
| Reminder | From 5 minutes before an event until 5 minutes after its start: "Join", "Record", and "Dismiss". | done | Test, pictures |
| Menu | The next three events of the next 12 hours. | done | Test |
| Links | Only http and https. The address comes from the event, its notes, or its place. | done | Test |
| People | The reference reads the people of an event, but never uses them. | not done: no effect in the reference | |

## The capsule

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Offer | The icon, the name of the call, "Record", "Not now", and a page with the rules. The time stops on this page. | done | Test, pictures |
| Recording | The wave and the time. The pointer or a click opens it: "Stop", "Pause", "Mute mic", two copies, and "Open in Cex". | done | Test, pictures |
| End of the call | "Zoom call ended" with "Stop now", "Keep recording", and a ring for the 30 s. Without the setting: "Stop & transcribe" and no ring. | done | Test, pictures |
| Saved | Copies the prompt or the transcript, or opens the meeting. It stays for 15 s, and the pointer stops the time. | done | Test, pictures |
| Saving, errors | The reference has no such states. | not done: not in the reference | |
| Movement | Springs for the size, the rows, and the pages. The text is soft at an edge that moves. | done | Test |
| Reduced motion | The capsule only fades. | done | Test |
| Pull and throw | It goes to the corner in the direction of the throw, also on another screen. The settings keep the corner. | done | Test for the place; with a real pointer: not run |
| Window | It never takes the keyboard, and it does not show in recordings of the screen. | done | Test with a real panel that never comes to the screen |
| Energy | A recording needs one frame each second in silence, 30 with only the noise of the room, and 60 with a voice. A ring needs 15. | done | Test, measured |

## Names of speakers

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Slack huddles | Reads the tiles of the people 10 times each second, only while a huddle is in a recording and the setting is on. It needs the permission for Accessibility, but it does not ask for it. | done | Test for the rules of the tiles; Slack: not run |
| One speaker | Only one other person speaks: the line gets this name. In doubt, it gets no name. | done | Test |

## Differences from the reference

- The page shows errors. The reference keeps them in a text that this page does not show.
- The row for the retention says "Keep meetings". The reference says "Audio retention", but the transcript and the exported
  file go to the Trash too.
- The pencil does not show while a meeting runs. The reference shows it, but it refuses the new title.
- After a search, the selected meeting stays selected. The reference goes back to the newest one.
- Buttons are up to 4.5 points wider or narrower, because Cex measures the text and the reference guesses its width. The
  corners and the rim of the search field differ by 1 point or less.
- The capsule appears on the screen with the pointer. The reference takes the screen with the active window.
- The shadow of the capsule is the one of the running reference. Its demo pictures have a softer one. The corners of the
  capsule are parts of a circle, and not a squircle.
- The wave needs no frames in silence, and 30 instead of 60 frames each second if nobody speaks.
- The row "Browser calls" changes only the rule for Brave without a known page, as in the reference.
- If a recording with the rule "Always record" cannot start, Cex tries again after 2 s, and the reference after 3 s.

## Measurements

Apple M5 Pro, release build. A frame is the whole window (880 × 660 points at 2×) in a picture, without the screen.

| What | Result |
| --- | --- |
| Meeting of 3 hours with 2,160 lines | Read: 1.1 ms. Turns: 0.6 ms. A frame: 1.6 ms. The slowest frame of a fast scroll: 2.2 ms. |
| Meeting of 3 hours with 10,800 lines | Read: 5.7 ms. Turns: 2.5 ms. A frame: 1.6 ms. The slowest frame of a fast scroll: 2.4 ms. |
| Layout of the transcript in each pass | 17 µs for 2,160 turns, 28 µs for 10,800 turns. |
| One step of the call logic | 0.01 µs without a call, 0.4 µs with one, 2 µs with 256 events. |
| The list of the apps with the microphone | 45 ms on another thread, one time. The main thread needs 0.05 ms. The list changed 48 times in 15 minutes. |
| Wave with a voice, 60 frames each second | 2.6 ms of CPU time each second (6.2 ms if the capsule is open), without the work of AppKit. |
