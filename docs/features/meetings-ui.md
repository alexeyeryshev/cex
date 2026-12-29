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
| Narrow window | Shows the list or the transcript. The selected row and the row under the pointer have icons: Trash, Finder, copy, open. | done | Test; compared |
| Missing sound | An amber box above the list tells that the microphone is silent, or that the permission for the sound of the others is missing. Its button opens the settings of macOS. A finished meeting without the words of the user tells it too, if the microphone gave only silence. | done | Test with fake sound, pictures; a real silent microphone: not run |
| Transcript | The state, the app, the day, the title, the problem, the summary, the turns with names and times, and "1 min pause". A long name ends with "…", and the time stays. | done | Test, pictures; the states: compared |
| Live transcript | The new turns come at the end while the meeting runs. | done | Test |
| Long transcripts | Only the turns near the view have a layout. The text on the screen keeps its place when a turn gets its real height. | done | Test with 3 hours |
| Delete a turn | An icon at the turn under the pointer, only in a finished transcript. | done | Test |
| Rename a meeting | A field in the place of the title. Not while the meeting runs. | done | Test |
| Rename a speaker | A click on the name opens a field. This is new: the reference has it only in the command line and in MCP. | done | Test |
| Colors of speakers | The reference has none. | not done: not in the reference | |
| Copy | The Markdown document, or a prompt for a coding agent. The icon becomes a check mark for 1.5 s. | done | Test |
| Show in Finder | The exported file, or the folder of the meeting. | done | Test with a fake Finder |
| Move to the Trash | After the question "Trash recording & Markdown". | done | Test with a fake Trash, pictures (only dark) |
| Settings | Detection, the rule for new calls, stop at the end of a call, retention, calendar, reminder, recording indicator, file names, and names of speakers. A click on any place of a row with a permission asks for it. | done | Test, pictures |
| Rules for apps and websites | One row for each app and each website that had a call, with the day of the last call. Slack, Zoom, and "Browser calls" are always there. A click selects the next rule. | done | Test, pictures |
| Quick find | The three newest meetings, or the titles with the words, also before the user opens the page. | done | Test |
| Errors | A short red text in the header or in the first card. | done | Test |
| VoiceOver | Rows, buttons, the turns, and the messages have names. | done | Test for the names; VoiceOver: not run |

## Detection of calls

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Apps with the microphone | CoreAudio tells each change. There is no polling. | done | Test with a fake list; the real list: run, but without a call |
| Catalog | Tables in `src/calls/catalog.cpp`: 33 call apps, 13 browsers, and 39 call services on websites with the pages that are a call. Helper processes belong to their app. | done | Test; compared; the apps and websites that are new here: not run |
| Calls of the past | `seen-calls.json` keeps the names of the last 64 apps and websites with a call, and the time. It has no titles and no addresses. | done | Test |
| Page of a browser | The Accessibility functions read the address and the title while a browser uses the microphone: each 2 s while an offer is possible or open (each 1 s without a page), else each 10 s, and never during a recording. The address loses the part after `?` or `#`. | partly: without the AppleScript way of the reference, which asks for one more permission | Test with fake pages; real browsers: not run |
| Stable call | An app needs the microphone for 2 s. An unknown page, Slack, and the messengers that Hex 4 does not know need 20 s, because they also record voice notes. | done | Test; 12,000 random steps |
| Dropout, sleep | A loss of the microphone for less than 2 s changes nothing. After sleep, the time starts again. | done | Test |
| Offer | Stays for 20 s. After "Not now", this call gets no new offer until it does not use the microphone for 60 s. | done | Test |
| Rules | "Ask each time", "Always record", or "Don't offer" for each app and each website, one rule for the other pages in browsers, and one rule for all others. An unknown page never records without a question. | done | Test |
| Silent side | From 15 s after the start, the capsule, the page, and the menu bar tell which side gives no sound. The microphone: only digital silence or no blocks since the start, while a call app uses it. The others: the same, and the permission is missing. The first real sound ends it for this recording, so a quiet room, a mute, or a call where nobody speaks gives no warning. | done | Test with fake sound; real devices: not run |
| End of a call | After 3 s, the capsule tells it. With the setting, the recording stops 30 s later, unless the user keeps it. | done | Test |
| Off | Without the setting and without a recording, there is no listener, no timer, and no window. | done | Test |

## Calendar

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Title of a recording | From the event that runs now, that starts in the next 5 minutes, or that ended in the last 5 minutes. The name of a Google Meet goes first. | done | Test with fake events; EventKit: not run |
| Reminder | From 5 minutes before an event until 5 minutes after its start: "Join", "Record", and "Dismiss". The settings can turn it off. | done | Test, pictures |
| Menu | The next three events of the next 12 hours. | done | Test |
| Links | "Join" opens only the link of a call service from the catalog. It comes from the address of the event, its place, or its notes. Without such a link, there is no "Join". | done | Test |
| People | The reference reads the people of an event, but never uses them. | not done: no effect in the reference | |

## The capsule

A pill of dark glass, 12 points from a corner of the screen: at first the top right one. It is dark in the light theme too, and a light goes along its edge.

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Offer | The name of the call, "Record", "…", and a cross. The page behind "…" has the rules for this app: "Don’t offer" and "Always record". The time stops on this page. | done | Test, pictures |
| Recording | The time and a meter with 11 bars: the user above the line, and the call below it. A sign tells that the microphone is off. In a pause, "Paused" takes the place of the meter. "Microphone is silent" or "Can’t hear the call" shows beside the meter. | done | Test, pictures |
| Card | The pointer or a click opens the pill: the title, "Mute", "Pause", "Stop", "Copy agent prompt", "Copy transcript", and "Open in Cex". A click also closes the card. After a click on "Record", the pointer must leave the capsule before it can open the card. | done | Test, pictures |
| End of the call | "Call ended" with "Keep recording", "Stop now", and a ring for the 30 s. Without the setting: "Still recording", and the ring stays full. | done | Test, pictures |
| Saving | "Saving transcript…" from the end of the recording until its last words are text. | done | Test, pictures |
| Saved | The title, the length, "Copy prompt", and three symbols: copy the transcript, open the meeting, close. It stays for 15 s with a ring for the time, and the pointer stops the time. | done | Test, pictures |
| Errors | The reference has no such state. | not done: not in the reference | |
| Light | Red during a recording, and brighter with each voice. Amber in a pause. It goes around the glass at the start and while the transcript is not ready, and it is green for a moment after that. | done | Test, pictures |
| Movement | Springs for the glass, and each content dissolves into the next one. At the end, an open card becomes a pill, and then a small drop. | done | Test, pictures of the same moments |
| Reduced motion | The capsule only fades, and its light does not move. | done | Test |
| Pull and throw | It goes to the corner in the direction of the throw, also on another screen. The settings keep the corner. | done | Test for the place; with a real pointer: not run |
| Window | It never takes the keyboard, and it does not show in recordings of the screen. | done | Test with a real panel that never comes to the screen |
| Energy | One frame each second in silence, for the time. 30 each second with a voice, for up to 14 s after it, and for a ring. More only while the glass moves or the light goes around it. | done | Test, measured |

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
- The text on the capsule is a little thinner. macOS makes the text of the reference bolder here, but not on its island for
  annotations.
- The light goes around the glass with 60 frames each second. The reference takes the rate of the display.
- The row "Browser calls" is the rule for each page without a rule of its own. In Hex 4, it changes only Brave without a known page.
  An old setting of this row counts for all browsers.
- From Hex 3, not in Hex 4: the rule for each app and website, more call services and browsers, the links of call services, the
  warning about a silent side, the switches for the reminder and for the recording indicator.
- For WhatsApp, Signal, Telegram, Gather, Lark, Roam, and Messenger, Hex 3 waits 20 s before an offer. Cex keeps the 2 s of Hex 4.
- Hex 3 opens a silent microphone again two times before it warns. Cex opens it again after 5 s and after 10 s more, and then the attempts
  become rare. The warning comes after 15 s in both.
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
| Capsule with a voice, 25 frames each second | 11 to 16 ms of CPU time each second, or 48 ms with the open card. A flat sheet took the place of the glass. |
| Capsule in silence, one frame each second | 0 to 3 ms of CPU time each second. |
| Light on the edge | Another thread needs 72 ms before the first frame, and a thin line shows until then. A frame needs 0.7 to 0.8 ms of CPU time. A small program with only this light has 100 MB of memory while frames run, and 10 MB 5 s after the last one. |
