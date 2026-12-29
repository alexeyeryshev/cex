# System, media, and the paste picker

The modules `src/system`, `src/media`, and `src/picker`. `src/app` connects them to the shortcuts, the menu, and the
control commands.

"Test" means `make test-system`, `make test-media`, or `make test-picker`. "Not run" means that the code is complete, but
that nobody ran it on a Mac: the run asks the user, makes a sound, takes the focus, or changes the Mac.

## System

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Status of a permission | Microphone, accessibility, input monitoring, screen recording, system audio, calendar. The answer `granted` stays, because each question to macOS takes 2 ms. | done | Test; measured with the real functions |
| Watch of the permissions | macOS sends no message after a change. One timer for all views looks once each second, only while a view holds the watch. | done | Test |
| Question for a permission | Shows the question of macOS. If the user answered before, it opens the correct page of the System Settings. | done | Not run |
| The right to press keys | macOS 27.3 gives it in the list "System & App Protection Override". A question puts Cex under "Recently Requested" there. macOS can report the accessibility permission without this right, so Cex tests the right itself. | done | Test with a library that plays the answers of macOS; the real list: not run |
| Repair of a permission | After an update with another signature: deletes the old answer with `tccutil`, then asks again. | done | Not run |
| Nobody at the Mac | The display sleeps, the screen is locked, another user has the screen, or the Mac sleeps. Then the microphone closes, because an open microphone keeps an idle Mac awake. | done | Test with a fake state; the messages of macOS: not run |
| App in front | Name, bundle id, and process id, and a signal after each change. | done | Measured; the signal: not run |
| Running apps | The apps with a Dock icon. | done | Measured |
| Activation | By bundle id or by process id. | done | Test for missing apps; a real app: not run |
| Short app names | "Chrome", "VS Code", "Slack". If the app is not on this Mac, the last part of the bundle id. | done | Test |
| Links | Opens only `http` and `https` links with a host. | done | Not run |
| Files | Open, show in the Finder, move to the trash. | done | Test for a missing file; the rest: not run |
| File panels, native question | Open and save panels with a folder, a name, and file types. A question with any number of buttons. | done | Not run |
| Login item | `SMAppService`. The view must make the change on another thread. | done | Status measured; a change: not run |
| Clipboard: read | At most 16 KB. Not if the app marked the text as secret or temporary. | done | Test |
| Clipboard: copy | Text, a file with its picture, or only a picture. PNG and JPEG up to 64 MB. No links. | done | Test |
| Clipboard: text for a paste | Clipboard managers ignore it, other devices do not get it, and Cex knows when an app takes it. | done | Test |
| Clipboard: snapshot | All items in all formats, up to 256 MB. A worker thread reads them, so an app that is slow or hangs does not stop Cex. The snapshot knows if something is missing, for example a file that an app only promises. | done | Test |
| Version, bundle id | From the bundle of the app. | done | Measured |

## Sounds

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| 13 styles | Off, 5 styles from formulas (taptic, felt, drop, whisper, subtle), and 7 styles from files. Four sounds: start, stop, cancel, error. | done | Test; samples compared with the reference |
| Names in the settings | The names of Hex 3 and of Hex 4. | done | Test |
| Volume, preview | The volume of the settings, also for the preview in the settings. | done | Test |
| Low delay | The device opens at the key press. It closes 60 s after the start sound, or 4 s after the last sound. | done | Test with a fake device; real sound: not run |
| No sound for shortcuts of other apps | `StartGate`: the start sound waits for speech, or for a hold of 350 ms if the shortcut is only a modifier. Without a start sound, there is no stop sound. | done | Test |

## Other audio during a dictation

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Start | At the first speech, or after 1.2 s. A hands-free dictation does not wait. Except for mute, only if another app plays. | done | Test |
| Lower the volume | To 20 % in 120 ms, and back in 180 ms. If the user moves the volume during the dictation, it stays there. | done | Test with a fake device; a real volume: not run |
| Muffle | A tap on all other apps with a low-pass filter of 340 Hz: 320 ms to go under water, 280 ms to come back. Without the permission or the tap, it lowers the volume. The microphone of a headset never goes to the speaker. | done | Test of the filter and of the audio callback; the filter compared with the reference; the tap: not run |
| Mute | The switch of the device, or the volume 0 if the device has no switch. | done | Test with a fake device; a real device: not run |
| Pause | Music, Spotify, and VLC. Only the players that Cex paused play again. | done | Test with a fake `osascript`; real players: not run |
| Another output device | The old device gets its volume back, and the new device becomes quiet. | done | Test with fake devices |
| Repair after a crash | A file holds the old volume during a dictation. The next start repairs it. Players play again at once. | done | Test |

## Paste picker

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Paste the newest item | A short press of the shortcut pastes the newest dictation, capture, or annotation, also without a history. | done | Test; a real paste: module `paste` |
| Open | A hold of the shortcut, the control command `capture paste-picker`, or the search of the settings. The panel is in the center of the display with the pointer. | done | Test without a window; the real window: not run |
| Focus | The panel takes the keyboard, but the app in front stays in front. A click in another window closes the panel. | done | Not run |
| List | The 32 newest dictations, screenshots, recordings, and annotations, with their day, age, and app. The header of the day stays visible. | done | Test; pictures compared with the reference |
| Search | All words must be in the text, the raw text, the file name, the app, or the age, in any order. Uppercase and lowercase are the same. | done | Test |
| Filter | All, Dictations, Shots, Videos, Annotations. The last three show only if the list has such items. | done | Test |
| Preview | The complete text with the number of words, a picture, or the first frame of a video. A bad file shows "Preview unavailable". | done | Test; pictures compared with the reference |
| Raw text | Tab, or the switch, shows the text before the clean-up. Copy and Paste use the text that the user sees. | done | Test |
| Keys | Arrows, J, K, page keys, Home, End, Return, 1 to 9, Tab, ⌘C, ⌘O, Escape. Other letters start a search. | done | Test |
| Pointer | A click selects, a double click pastes. The buttons Open, Copy, and Paste. A click on the picture shows the file in the Finder. | done | Test |
| Paste into an app | The app gets the text or the file. An annotation gives its picture and its words. A terminal gets the path of that picture and the words in one text. | done | Test |

## Not in Cex, because the reference does not have it

- The picker has no snippets, no pins, and no edit actions. The reference opens it in the center of the display, not near
  the caret.

## Small differences from the reference

- The size of a video in the preview is the size of the video. The reference shows the size of its preview.
- The dots at the end of a title that is too long can be at another letter. macOS makes the letters of the reference narrower.
- If the tap for "muffle" fails, Cex lowers the volume in the same dictation. The reference does this only in the next one.
- The answer of macOS for the permission "system audio" comes before the tap. Without it, the tap would make other apps
  silent.
