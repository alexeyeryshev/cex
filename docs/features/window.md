# The main window, its pages, and the menu

The module `src/window` has the main window, the quick find, and the sheet with all shortcuts. `src/general`, `src/history`,
and `src/labs` are three of its eight pages. `src/menu` has the icon in the menu bar and its menu. `src/ui` has the controls of
all views. `src/app` connects them: `windows.cpp` the pages, and `menu.cpp` the menu.

"Test" means `make test-window`, `test-general`, `test-history`, `test-labs`, `test-menu`, or `test-ui`. The views get clicks
and keys on a stage, which is a view without a window. "Pictures" means that a picture of the view matches the picture of Hex 4
within 1 point, in the dark and in the light theme. "Compared" means a comparison with the source of Hex 4, because there is
no picture of this state. "Not run" means that the code is complete, but that nobody saw it on a screen: the tests must not
show windows.

A script compared the texts of these views with the source of Hex 4. Only the name of the app and the last line of the
sidebar are different.

## Main window

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Sidebar | The search, the eight pages, "Shortcuts", the app icon, the version, and "Based on Hex 4" with a link. A click on the icon opens the app icons on the Appearance page. | done | Test; pictures |
| Pages | The window makes a page when the user opens it, and it frees all pages when it closes. A visit starts at the top of the page. The page changes without a motion, as in Hex 4. | done | Test |
| Keys | ⌘1 to ⌘8, ⌘, for General, ⌘K, ⌘/, and ⌘W. ⌘F goes to the search of the page, or to the quick find. Escape closes the open part first, and then the window. | done | Test |
| Size and position | At least 660 × 560 points. macOS remembers the frame for the next time. | done | Not run |
| Theme | Standard or Blood; dark, light, or as macOS. A change shows at once. | done | Pictures; a change in an open window: not run |
| Files | The user drops audio or video files on the window, and Cex transcribes them. While the pointer holds the files, the window shows "Drop audio to transcribe". | done | Test; compared; a real drag: not run |
| Notes | A short answer of the app, such as "Copied capture to clipboard", stays at the lower edge of the page for 4 seconds. It takes no clicks, and the next note replaces it. With reduced motion, it only fades. | done | Test; the setting of macOS: not run |
| Another window gets the keyboard | The text field loses the caret, and a recording of a shortcut stops. | done | Not run |
| VoiceOver | Each control has a name, a value, and a role. | done | Test for the names; VoiceOver: not run |
| Cost of a closed window | Cex frees the window, its pages, and its pictures. macOS keeps about 14 MB for its symbols, fonts, and classes. The next windows add less than 1 MB. | partly: the memory of macOS stays | Measured |

## Quick find and shortcuts

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Quick find | One list of pages, settings, actions, dictations, meetings, and captures. Return or a click opens the page and lights the row, or runs the action. | done | Test; pictures |
| Order | First an equal title, then the start of a title, then a part of it, then the other words of a row. The list has at most 40 rows. | done | Test |
| Pages that are not open | The window makes them for the search, and it frees them when the sheet closes. | done | Test |
| Sheet with all shortcuts | Five groups with a filter. The first Escape clears the filter, and the second one closes the sheet. | done | Test; pictures |
| New shortcut | A click on one of the nine global shortcuts waits for the new keys. Escape keeps the old ones, and Delete selects the default. Only the dictation shortcut can be a modifier alone. | done | Test |
| No permission for the keyboard | The window reads the new keys itself. | done | Test |

## General page

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Missing permissions | A banner for the microphone, Accessibility, and Input Monitoring, with "Open Settings". The page looks for the new permission only while one is missing. | done | Test; pictures; the question of macOS: not run |
| Dictation shortcut | Shows the shortcut as keys of a keyboard. A key goes down while the user holds it in any app. A click waits for a new shortcut, and the edge of the card pulses. | done | Test; pictures |
| Way to press, side | Hold, Tap, Hold / 2×, 2× tap. For one modifier alone, also Left, Either, or Right. | done | Test; pictures |
| Speech model | The installed models, and the others with their size and languages. A download has a bar, Cancel, and Retry. A dot shows the state of the model. | done | Test; pictures |
| Language | Only for a model with more than one language. | done | Test |
| Microphone | The devices of the Mac and "System Default". Three bars show the level, but only while the microphone is open for another reason: the page never opens it. | done | Test; pictures; a real microphone: not run |
| Auto-submit | Return after the paste for each of six chat apps. | done | Test; pictures |
| Sound effects | 13 styles. A click selects a style and plays it. | done | Test; the sound: not run |
| Clean up speech | A switch, or the download of the model. "Warming…" while the model loads. | done | Test; pictures |
| Launch at login | The switch moves at once, and the change runs on another thread. If macOS refuses it, the switch goes back and a note tells why. | done | Test with a fake login item; the real one: not run |
| Other preferences | Dock icon, other audio (Off, Duck, Muffle, Mute, Pause), Bluetooth microphone, "Keep mic ready", recordings. | done | Test; pictures |
| Updates | The state of the updater and its button. Without updates in this build, there is no row. | done | Test; pictures |
| Output | Spoken commands, smart continuation, screen vocabulary, app-specific modes, and "Pause shortcuts". | done | Test; pictures |
| More shortcuts | Paste last and cancel, each with a button that clears it or selects the default. Caps Lock and the middle mouse button. | done | Test; pictures |
| Agent setup | Copies a text that explains the command line and the MCP server to an agent. | done | Test; the general clipboard: not run |
| Import from Hex 3 | The row shows only if the data of Hex 3 is on this Mac. | done | Test |
| Run setup again | The button calls `GeneralActions::run_setup`, which opens the guide from its start. | done | Test of the button; the guide in a window: not run |

## History page

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| List | All dictations, the newest first, with their age and app. The page draws only the visible rows, and it keeps 8 bytes for each dictation. | done | Test with 10,000; pictures |
| Search | Finds while the user types. Each word matches the start of a word in the text or in the id of the app. A letter on the page goes into the search. | done | Test; pictures |
| Wide window | From 780 points, the list and the selected dictation are side by side. | done | Test; pictures |
| Narrow window | Only the list. The selected row and the row under the pointer have the buttons. | done | Test; compared |
| Final, Raw, Diff | The text, the text before the clean-up, or the words that the clean-up removed and added. ⌘D goes to the next one. | done | Test; pictures |
| Facts | App, clean-up, speech model, latency, duration, words, and the size of the recording. | done | Test; pictures |
| Copy | ⌘C, Return, or the button, which becomes a check mark for 1.2 s. It copies the text that the user sees. | done | Test with a private clipboard |
| Delete | ⌘⌫ or the button deletes the dictation and its recording at once, as in Hex 4. | done | Test |
| Transcribe again, undo | ⌘R writes a new text from the recording, and ⌘Z gets the old text back. | done | Test with a fake model |
| Play | Space or the button plays the recording. It stops when the page closes. | done | Test with a fake player; the sound: not run |
| Totals | Dictations, words, words each minute, and saved minutes. Labs can hide them. | done | Test; pictures |
| Keep | Off, 24h, 7d, 30d, or Forever. "Off" keeps the old dictations and saves no new ones. | done | Test; pictures |
| Clear | Asks in the bar at the bottom, then deletes all dictations, all recordings, and old files that Cex cannot read. | done | Test; pictures |
| Dictations without a text | After an error, the row says "Failed" and shows the words until then. "Transcribe again" makes the text from the recording. After a cancel, it says "Cancelled". | done | Test |
| Damaged file | Cex gives it another name and starts a new history, so the next dictation is not lost. The bar at the bottom shows the name of the old file. | done | Test |
| Transcribe a file | "File…" selects one or more files. The bar shows the progress and "Cancel". | done | Test; the file panel: not run |
| Suggestion | The user corrected a word after a paste: "Add … to Vocabulary?" with Add and Dismiss. | done | Test; compared |
| Empty page | The shortcut to start with, "No matches", or "Import from Hex 3". | done | Test; pictures |
| Changes from outside | A new dictation, or a change from the command line, shows at once. The selected dictation stays selected. | done | Test |

## Labs page

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Switches | 22 settings in three groups. A click on the text of a row does the same as a click on its switch. | done | Test; pictures |
| Idle timeout | 5, 15, 30, or 60 minutes. The row shows only while "Unload model when idle" is on. | done | Test |
| Stop phrase | A click selects the next of four phrases. | done | Test |
| Signature text, trigger phrase | Text fields with at most 200 and 120 bytes. The settings get only a valid text: the trigger phrase needs two words. | done | Test; pictures |
| Reset | All settings of this page get their defaults. | done | Test |

## Menu bar

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Icon | Idle, dictation, screen recording (red), meeting, call, and error (red). A pause of the shortcuts has no icon, as in Hex 4: the menu tells it. | done | Test for the state; the icon in the menu bar: not run |
| Time | "01:23" next to the icon during a screen recording or a meeting. A timer runs only while a time shows. | done | Test |
| Hidden icon | The setting is in Labs. The icon still shows during a meeting or a screen recording, so that the user can stop them. | done | Test |
| Menu | It exists only while it is open. Cex reads the state when the user opens it, and frees the items one second after it closes. | done | Test with the native menu; a real click: not run |
| First line | The state and the model, or why nothing works: no model, a pause, or Secure Input of macOS. | done | Test; compared |
| Dictation | Start and stop, transcribe a file, paste or copy the last text, the picker, and the five newest texts. | done | Test; compared |
| Settings | Speech model, microphone, clean-up, sounds, pause, launch at login, and updates. | done | Test; compared |
| Meetings | The next three events with their start. A click opens the link of the call, or the Meetings page. | done | Test |
| Captures | Screenshot, text, recording, annotation, and the folders. With the setting off, the menu has no captures. | done | Test; compared |
| Newest captures | Three rows with a picture, the name, the size, and a button to copy. A screenshot also has a button to pin it to the screen. | done | Test; pictures |

## Toolkit

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| One function for each view | It handles the events and draws the picture. A frame comes only after an event, a change of the state, or for an animation. | done | Test |
| Parts of a frame | An animation, a row under the pointer, and an event in a sheet draw only their area again. | done | Test for the sheet: the pixels are the same as in a complete frame |
| Text fields | The native text view of macOS edits the text, with undo, input methods, and the letters of the keyboard layout. | done | Test without a window; real typed text: not run |
| Colors | Symbols and transparent colors blend in linear light, as in the shaders of Hex 4. | done | Pictures |

## Differences from Hex 4

- The last line of the sidebar says "Based on Hex 4". Hex 4 says "Built with OpenCode", and this is not true for Cex.
- The History page lists all matches of a search, and Hex 4 lists at most 64. The Diff compares 1,000 words, and not 128.
- The History page keeps the empty lines of a text.
- Cex measures each text. Hex 4 guesses some widths, so some buttons and columns are a few points wider or narrower.
- The menu shows the keys ⌥⇧V only while this is the shortcut for "Paste last". Hex 4 always shows them.
- The menu cuts the title of a long event, so that the time of its start stays visible.
- All pages show the notes of the app in the same place. In Hex 4, some pages show them in their last line, and others do not.
- The user can select more than one file for a transcription.

## Measurements

Apple M5 Pro, optimized build, load 7 to 8. The numbers are the CPU time of the main thread. The window had 880 × 660 points
with 2 pixels for each point. It existed, but it never showed. macOS makes the pixels of a window later, and nobody measured
this part.

| What | Result |
| --- | --- |
| First window of the process | 21 ms for the window, almost all of it in macOS, and 14 ms for the first frame |
| Next windows | 3 to 5 ms for the window, and 7 to 8 ms for the first frame |
| A complete frame again | 0.2 ms |
| Open Labs, open History with 10,000 dictations | 4 to 6 ms, 6 to 8 ms |
| Memory before the window | 6.5 MB |
| Memory with General, after a visit to all three pages | 17.6 MB, 20.7 MB |
| Memory after the first window closed, after the third one closed | 20.5 MB, 21.0 MB |

On a stage, the CPU also makes the pixels:

| What | Result |
| --- | --- |
| One step of the scroll wheel in General | 1.9 to 2.4 ms, at most 3.1 ms |
| In Labs | 2.2 to 2.5 ms, at most 3.8 ms |
| In History with 10,000 dictations | 1.2 to 1.4 ms, at most 2.0 ms |
| A letter in the search of History, with its frame | 1.3 to 2.6 ms |
| Open the quick find with 10,000 dictations | 19 to 21 ms |
| A letter in the quick find, with its frame | 3 ms, or 14 ms if the sheet changes its size |
| The items of the menu | 0.01 to 0.06 ms |
| The native menu | 18 ms the first time in the process, then 0.5 to 0.8 ms |

## What nobody ran

- A window on the screen with real clicks, a real drag of files, and the text fields.
- The icon in the menu bar, its menu under the pointer, and its tooltips.
- The real microphone level, sounds, playback, login item, file panel, general clipboard, and questions of macOS.
- VoiceOver, and the setting "Reduce motion" of macOS.
- The memory that macOS needs for the picture of a window on the screen.
