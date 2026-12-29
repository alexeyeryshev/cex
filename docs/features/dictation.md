# From the key to the text

The modules `src/input` (shortcuts), `src/dictation` (the recording and its rules, the models in memory), and `src/paste`
(the text in the other app). `src/app/voice.cpp` connects them to the HUD, the picker, the scripts, and the settings.

"Test" means `make test-input`, `make test-dictation`, or `make test-paste`. The tests use a fake keyboard, microphone, speech
model, and app in front, and a private clipboard. "Not run" means that the code is complete, but that nobody used it with
the real part of macOS, because the tests must not listen to the keyboard, send keys, or ask other apps.

## Shortcuts

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Hold | The recording runs while the user holds the keys. Default: ⌥, either side. A press below 0.18 s does nothing. | done | Test |
| Tap | One tap starts a hands-free recording, and the next one stops it. | done | Test |
| Hold or double tap | A hold as above. Two taps in 0.32 s start a hands-free recording. A tap is shorter than 0.22 s. | done | Test |
| Double tap | Two taps start, one press stops. | done | Test |
| More shortcuts | Up to four more, each with its own keys and its own way to press them. All of them work at the same time. Only the shortcut that started a dictation ends it. ⌥ alone gives its recording to ⌥Space, because the user presses the longer shortcut key by key. Two shortcuts cannot have the same keys, also not a shortcut of another feature: "Already used by Paste last". | done | Test; the values of the setting: compared with Hex 4 |
| Sides and fn | Left, right, either, or both sides of each modifier, and 🌐. | done | Test |
| Other shortcuts | Another key, another modifier, or a click in the first second means a shortcut of another app, such as ⌥-click or ⌥⇧V. The recording stops without a text. But Return after 0.22 s of a hold is a new line in the other app, and the recording goes on. | done | Test |
| Menus | While the user holds ⌥ alone, the app sends a key that no keyboard has, so that the other app does not open its menu. | done | Test; the real key: not run |
| Cancel | Escape or a key of the user. Escape alone belongs to Cex only while a dictation runs, and not in the first 0.3 s of a hold, because of ⌥Esc. "Cancel in any mode" also works after the stop. After 5 s of recording, the first press only asks: "Press again to discard this dictation". A second press in the next 3 s discards it. | done | Test; pictures of the HUD |
| Caps Lock | Starts and stops a hands-free recording. The app switches the light off. | done | Test; the light: not run |
| Middle mouse button | A long press (0.5 s) without a movement starts and stops a hands-free recording. | done | Test |
| Keyboard layouts | A shortcut means the letter, also on Dvorak, AZERTY, and Russian layouts, and ⌘V goes to the key for "v". | done | Test with five layouts of macOS |
| Shortcuts of other features | Paste last (a tap pastes, a hold of 0.2 s opens the picker), pictures, recordings, annotations. | done | Test |
| Pause | All keys go to the other apps. After the pause, the shortcuts work again when no key is down. | done | Test |
| Shortcut recorder | The settings show the keys while the user presses them. | done | Test |
| Event tap | The keys of a shortcut do not reach other apps. The tap has its own thread, starts again after macOS stops it, and finds the keys that went up in that time. Without the accessibility permission it only listens, and it follows a change of the permission in one to two seconds. | done | The part that reads events: Test; the tap: a run of the app with a test library in place of macOS |
| Secure Input | A field for a password, or a terminal with this option, keeps all keys except the modifiers from other apps. So a dictation with ⌥ works there, and a shortcut such as ⌥⇧V becomes a hotkey of macOS while the user holds ⌥⇧. Escape, 🌐 with a key, and F keys alone do not work there. The menu tells it. | done | Test; a real field: not run |
| Permission of macOS 27.3 | An app that presses keys needs the right "Override System Protections" for all apps. Without it, macOS reports the accessibility permission, but the tap gets no events. Cex asks for the full right, and its texts name the steps. | done | The same test library; the real list of macOS: not run |

## Dictation

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Start before the key | The recording starts with the last 0.24 s before the press, if the microphone is open. | done | Test |
| Tail | People release the key before the last word ends. The recording goes on until 0.12 s after the last sound, but for 50 ms at least. A soft sound counts for up to 160 ms, and a voice for up to 420 ms. The click of the key does not count. | done | Test; simulation with 208 pauses of real speech |
| A press in the tail | The recording continues. If this press is only a touch or belongs to another shortcut, the words before it stay. | done | Test |
| A press while the model works | The next recording starts at once, and it has no sound of the last one. The texts come in the order of the recordings, also after an error or a slow script. A cancel is only for the newest one. | done | Test |
| Hands-free | By a tap, the menu, the HUD, Caps Lock, or the mouse. The key can also go up later ("lock" in the HUD). | done | Test |
| Stop at once | "Stop tap immediately": a hands-free recording ends without a tail. | done | Test |
| Stop phrase | "Stop dictation", or words of the user, and then a short pause end a hands-free recording. The text does not have the phrase. | done | Test |
| Clean-up | Only for English. If the language is "Auto", the language that the model heard decides, or else macOS finds the language of the text. "Clean up speech" says so if another language is selected. | done | Test; the limit: measured with 272 texts |
| Live words | From the main model, or from a second small model if the main one cannot stream. Each model gets its own name for the language. | done | Test; with a real model |
| Text for the place | The text before the caret decides about the space and the capital letter. Names on the screen help the speech model. An app that answers late does not delay the text. | done | Test; real apps: not run |
| Modes | The mode of the app or the page: style, clean-up, replacements, script, language, and Return. | partly: the model of a mode has no effect, as in Hex 4 | Test |
| Next sentence | A dictation in the same place continues the sentence of the last one, if the user did nothing between them. | done | Test |
| "Scratch that" | Presses ⌘Z. | done | Test |
| Scripts | The text goes through the scripts of the user, and the history gets the result. No text as the result means no paste and no entry. They have 60 s in total, and then the text comes without them. The router can take a text as a command. | done | Test |
| Sounds and other audio | The start sound comes when the recording is real: at the first word, or after 0.35 s. Other audio gets quiet at the first word, or after 1.2 s. | done | Test |
| Cancelled words | They stay in the history without a final text, if the user wants it. | done | Test |
| Recordings | The entry in the history names the recording at once, and the file follows on another thread. `take-48k` keeps the next one with the rate of the device. | done | Test |
| New transcription | Of a recording in the history. A dictation stops this work, because it needs the model. The limit is 30 s. | done | Test |
| Models in memory | They load at the start of the app. They can leave the memory after some idle minutes, and the next key press loads them again. A model that did not start gets a new chance at the next dictation. | done | Test |
| Errors | No model, no microphone, no permission, a timeout. The HUD shows the message for 1.4 s. If the user already speaks again, it shows the message next to the new words, and the recording goes on. | done | Test; pictures of the HUD |
| No lost words | The speech model gets a second try. If it fails too, the history keeps the words until then and the recording, and the user can transcribe it again. | done | Test |
| Quit | A hands-free recording ends, and the app waits for its text. | done | Not run |

## Paste

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| ⌘V | The text is on the clipboard only for the paste. Clipboard managers ignore it. | done | Test; the real key: not run |
| Old clipboard | It comes back after 0.5 s, or after 2 s if the app did not take the text yet. It does not come back if the user copied something, and that copy never gets lost. If no app takes the text, the text stays there. | done | Test |
| Clipboard that nobody can copy | A promised file, more than 256 MB, or an app that hangs. A text of one line with up to 1,000 bytes goes out as key presses of at most 20 bytes, and the clipboard does not change. A longer text goes out with ⌘V, and then the user gets the part back that Cex has. | done | Test |
| Fast dictations | Eight pastes can wait. They go out in order. Each one waits until the app took the text before it, for 2 s at most, and 80 ms more. A touch of the key does not cancel the paste of the dictation before it. | done | Test |
| No permission | The text stays on the clipboard: "Copied (allow Cex in Privacy & Security)". | done | Test |
| Copy only, keep on the clipboard, return to the app | As in Labs. If the first app does not come back in 0.5 s, the text is only on the clipboard. | done | Test |
| Remote desktops | They read ⌘V as "v", so they get the text key by key. | done | Test; a real one: not run |
| Return after the paste | In the apps and modes of the user. It comes 0.38 s after the release and at least 0.1 s after the paste. Any key, any click, another app, another page, or a password field prevents it. It also needs the proof that the app took the text. | done | Test |
| Corrections | If the user corrects a name in the first 4.5 s, the vocabulary can learn it. | done | Test |

## The time from the release to the paste

This is the number that the user feels. So all work happens as early as possible:

1. **While the app is idle:** the models are in memory, and the microphone is open. The user can switch both off.
2. **At the press:** the models wake up. The app asks for the text before the caret and copies the old clipboard.
3. **During the recording:** each part before a pause becomes text. After 0.3 s without a word, the rest does too.
4. **At the release:** the speech model gets the rest of the audio, and then the clean-up model gets the whole text. Both work
   while the tail runs. If the last word ends in the tail, they start again at the end of that word, and again until the text is
   complete.
5. **After the tail:** the text is ready. Only the rules and the paste are left. If the final text is not the text that the
   clean-up model got, this model works one more time.

No step waits for a poll. The only fixed wait is the tail.

A text from step 3 or 4 can miss words that come later, so it is the result only if two conditions are true:

- Nothing is audible after it. People often say the last words softly, only 6 to 9 dB above the noise of the room. So "audible"
  is a tenth of a second that is 4 dB louder than the quietest sound of the last seconds, or 0.04 s that are 10 dB louder. There
  is no fixed level, because a microphone can be 40 dB quieter than another one.
- The live words do not show more than this text: three letters more, and one more for each twenty.

If not, the speech model gets the whole rest again. This needs 12 to 25 ms. If the text still has less than the live words, the
live words are the result. So the user never gets clearly less than the HUD shows. In 668 recordings with quiet and loud rooms,
the texts of the model never had less.

`bench/latency.mm` measures this time with real models, and the [list of all measurements](../BENCHMARKS.md#from-the-key-to-the-paste) has the
results: the work after the tail needs about 1 ms, also after one minute of speech. If the user is quiet before the release,
the tail is only 50 ms, and then the models can need up to 12 ms more for 11.8 s of speech.

The steps, on a quiet M5 Pro with Parakeet Unified 0.6B, live words, and the clean-up model:

| Step | Cost |
| --- | --- |
| A key of the user in the event tap | 0.00002 ms |
| Key press until the recording runs and the HUD has its signal | 0.2 ms |
| The timer at the end of the tail is late by | 0.4 to 0.8 ms |
| Clean-up model, in the tail | 4 to 6 ms for 2.4 s of speech, 12 to 15 ms for 11.8 s, and 37 ms for one minute |
| Result of the two models, if it is ready | 0.01 ms |
| Rules for the text | 0.01 ms |
| Clipboard and ⌘V | 0.5 to 0.7 ms |
| History, after the paste | 0.8 to 1.7 ms |

## Differences from Hex 4

Shortcuts and the recording:

- After the release of the key, a press in the next 0.2 to 0.7 s has no effect in Hex 4, and its words get lost. In Cex, the
  recording goes on, or the next one starts.
- Return in a hold, the question before a cancel, the shortcuts with Secure Input, and the clean-up with "Auto" are as in Hex 3.9.1.
  Hex 4 does not have them.
- A key after the stop does not cancel, if the modifiers of the shortcut are still down.
- Other apps do not get the repeats and the release of an Escape that cancelled, and not the cancel key of the user while a
  dictation runs.
- "Stop tap immediately" also works for a double tap.
- The stop phrase works also if the HUD does not show live words. Then the second model loads for it.
- If the last word ends after the release, the text comes 20 to 25 ms earlier.
- If the microphone goes away after the user spoke, the words until then become text.
- The language of a mode has an effect. Hex 4 only stores it.
- A slow model gets 30 s plus the length of the recording before the timeout.
- With "return to the app", the text goes to the app of the key press, also if the user changes the app two times.

Paste:

- Return also comes after a text that went out key by key, and with "keep on the clipboard".
- A cancel also stops a text that goes out key by key.
- A clipboard that nobody can copy stays as it is. Hex 4 loses it, and its limit is 16 MB. An app that hangs while it owns
  the clipboard does not stop Cex.
- If the speech model cannot transcribe a recording, Hex 4 shows an error and saves nothing.
- If the user copies something during a dictation, that copy comes back after the paste.
- A password field gives no text and no page.
- A paste error does not end a newer dictation.
- Hex 4 pastes nothing if the permission is missing, and it shows no message.
