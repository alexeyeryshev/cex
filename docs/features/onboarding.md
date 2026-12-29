# The first-run guide

The module `src/onboarding` has the guide for a new user: a demo, the speech model, the permissions, a practice with a score, and
the last page. `src/app` connects it to the dictation, the models, and the windows.

| File | Contents |
| --- | --- |
| `onboarding.hpp` | The class for the app: the window, the file with the progress, and the way of a dictation into the practice |
| `flow.hpp` | The steps of the guide, without a window |
| `scene.hpp`, `practice.hpp` | The short plays as data, and the rules of the practice |
| `guide.hpp` | The pages, in `pages.cpp`, `demo.cpp`, and `practice_page.cpp` |
| `kit.hpp`, `chat.hpp`, `keyboard.hpp` | What the pages draw with: text, buttons, shadows, the chat, and the keyboard |
| `effects.hpp`, `light.hpp`, `strike.hpp` | Words that fly, confetti, fireworks, lightning, and fire |

A picture of the guide depends only on the page and the time since the page opened. So a test can draw each moment alone.

"Test" means `make test-onboarding`. The pages get clicks and keys on a stage, which is a view without a window. "Pictures" means
that a picture of the page matches the picture of Hex 4 at the same moment within 1 point, in the dark and in the light theme.
"Compared" means a comparison with the source of Hex 4, because there is no picture of this state. "Not run" means that the code is
complete, but that nobody saw it on a screen: the tests must not show windows or ask for permissions.

## The guide

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Start | The guide opens at the first start of the app. A user who had the app before, or who completed the guide, does not see it. | done | Test |
| Order | The model, the demo, the microphone, Accessibility, the wait for the model, the practice, the last page. After the demo, the guide stops only for the things that are missing. | done | Test |
| The user closes the window | The guide opens at the same page the next time: with the app, the menu, the Dock, or a shortcut for a window. The step and the best score are in `onboarding.json`. | done | Test; the menu and the Dock: not run |
| Run setup again | The button in General starts the guide from the first page and keeps the best score. `cex ctl onboarding` shows the guide, and `cex ctl onboarding reset` starts it again. Both answer with the name of the page. | done | Test |
| Back, Skip | "Back" goes to the list of models, if the user chose from it. "Skip" leaves the demo or the practice. The demo shows its own "Skip" after some seconds. | done | Test; pictures |
| Keys | Return continues on the list of models and on the last page. Escape skips the demo and cancels a dictation. On all other pages, it ends the guide and opens the settings. | done | Test |
| Window | 980 × 760 points, at least 660 × 512. A smaller window shows the complete page smaller. | done | Test at three sizes; a real window: not run |
| Dark, light, Holy | As the theme of the app. The Holy theme has gold titles and gold sparks. A change shows at once. | done | Test; pictures; a change in an open window: not run |
| Reduced motion | Things fade in their place. No word flies, and there is no lightning, no fire, and no shake. The confetti and the light of the fireworks fade in and out one time. | done | Test; compared; the setting of macOS: not run |
| VoiceOver | Each text, key, and button has a name. | done | Test for the names; VoiceOver: not run |
| Cost | A page at rest draws no frames. The guide frees its window, pictures, and fonts when it closes. | done | Test; measured |

## The speech model

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Setting up Cex | The download of the recommended model starts at once. The demo follows after 1.6 s, also if the download fails. The language in the sentence is a button. It changes between the English and the multilingual model. | done | Test; pictures |
| Choose a speech model | If this Mac has only other models, the user selects one first. Nothing starts before that. A long list becomes smaller, so all rows and "Continue" stay in the window. | done | Test; pictures |
| Progress | A small pill at the top of each page has the language and the percentage, and then "Ready". It flies to its place on the next page. | done | Test; pictures |
| Icon in the menu bar | The last page shows the glyph that the menu bar has. | done | Test; pictures |
| Almost ready | The page for the wait: a bar, the megabytes, and the minutes that are left. | done | Test; pictures |
| Watch another one | Three short scenes during the wait: a first date, a job, and a family. When the model is here, the scene ends at its next pause. | done | Test; pictures |
| The download fails | The page has the reason, "Use a model file…", and "Try again". The guide does not try again by itself. | done | Test with a fake file panel; pictures; the real panel: not run |
| No new data for 30 s | "Continue without a model" opens the settings. The button also comes after a failure, but only if both permissions are there. | done | Test; pictures |
| The model does not load | The guide shows the page for the wait again, with the reason and the same buttons. | done | Test |
| One model at a time | A new choice stops the old download. The guide does not start a second one, also if another part of the app downloads a file. | done | Test |

## The demo

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Without Cex | A chat before a launch. Somebody types a reply by hand, with errors, and the chat ends badly. The keys of the keyboard go down with each letter, and a slip on the return key gives a red light. 23 s. | done | Test; pictures |
| With Cex | The shortcut of the user lights up on the keyboard, the voice pill comes, and the words fly into the reply. The people send reactions, and confetti and fireworks follow. 11 s. | done | Test; pictures |
| Shortcut | The text and the keyboard show the shortcut of the user: hold, tap, or double-tap, with "Left" or "Right" for one side. | done | Test; the default shortcut: pictures |
| End | The next page comes by itself. | done | Test |

## The permissions

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Microphone | "Allow" asks macOS. After a "no", the button opens the System Settings. | done | Test; pictures; the question of macOS: not run |
| Accessibility | "Allow" asks macOS. Then the button opens the System Settings again. | done | Test; pictures; the question of macOS: not run |
| Live state | The guide looks for a new permission only while one is missing. | done | Test |
| An older entry | If Accessibility stays off for 2 s after the user came back, or for 6 s beside the System Settings, "Still grey? Fix it" deletes the old answer and asks again. | done | Test; pictures; the old answer of macOS: not run |
| Allowed | The card shows a check mark for 0.6 s and flies away, and the next page comes. | done | Test; pictures |

## The practice

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Real dictations | The user holds the real shortcut and speaks. The text goes into the practice. It does not go into another app or into the history. | done | Test; a real microphone: not run |
| Messages | Nine stories with three messages each, in a new order each time. The lit message gets the answer. | done | Test; pictures |
| Words | They fly from the pill into the reply while the user speaks. A long answer fills the field and no more. | done | Test; pictures |
| Lightning | It follows the last word. The card burns to ash, and the count at the top goes up. | done | Test; pictures |
| Keyboard | The user can also type an answer and send it with Return. The score counts the keys. | done | Test |
| Help | One line tells what went wrong: a short press, no words, or an error. After two short presses, "Use tap to start" changes the setting. | done | Test; pictures |
| Certificate | The third message. The user signs it with a name, and then the score comes. | done | Test; pictures |
| Score | The number of messages, the best score, the words, the keys, the time, the replies, and the signature. The replies scroll. | done | Test; pictures |
| Keep playing | The score folds into the count, and more messages come. "Done" shows the score again. | done | Test; pictures |
| Nobody plays | After 45 s without an answer, nothing on the page moves. | done | Test |

## The last page

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Cex is ready | The logo grows out of the pill of the download. The page shows the shortcut again. | done | Test; pictures |
| Launch at login | Changes at once and works in the background. If macOS refuses, the button goes back. | done | Test with a fake login item; the real one: not run |
| Try again | The practice, with other messages. | done | Test |
| Start using Cex | Closes the guide. | done | Test |

## As in Hex 4

- The guide has no page for the import from Hex. The import is in General and in the quick find.
- The guide has no page for Input Monitoring. General has a banner for it.
- The guide plays no sounds. The practice has the normal sounds of a dictation, and the login button gives a haptic tap.
- "Use tap to start" is the only choice for the shortcut. General has all others.

## Differences from Hex 4

- The guide has a window of its own. Hex 4 shows it in the window of the settings.
- Hex 4 keeps the rim of the voice pill and the keys visible while a page fades. In Cex, all parts fade together.
- A long name of a model ends with "…", and a long list of models becomes smaller. In Hex 4, both go out of their place.

## Measurements

Apple M5 Pro, release build, while other programs used the processors. A frame has 980 × 760 points with 2 pixels for each point.
The time is from the first step of the page to the last pixel, without the window. It is the fastest of 16 runs for each frame.

| Frame | Median | 90 % | Slowest |
| --- | --- | --- | --- |
| Practice, the words fly | 1.9 ms | 2.6 ms | 4.8 ms |
| Practice, lightning and fire | 2.6 ms | 3.3 ms | 4.8 ms |
| Practice, the score comes | 2.4 ms | 4.3 ms | 7.3 ms, and 6 ms for the next 9 frames |
| Demo, the reply by hand | 1.9 ms | 2.0 ms | 2.1 ms |
| Demo, the words and the reactions | 2.1 to 2.7 ms | 2.8 ms | 3.0 ms |
| Demo, confetti | 3.7 ms | 4.0 ms | 4.2 ms |
| Demo, fireworks | 3.5 ms | 4.2 ms | 4.4 ms |
| All other pages | 0.3 to 0.5 ms | 1.1 ms | 1.1 ms |

This is the dark theme. In the light theme, lightning, confetti, and fireworks have a median of 3.4 to 4.6 ms, and 90 % of their
frames stay under 5.2 ms. The slowest frames make new pictures for shadows or a new map for the fire. The aim was 4 ms for each
frame.

| Memory of the process | Result |
| --- | --- |
| Before the guide, after another window | 15 MB |
| Demo, practice | 137 MB, 162 MB: the Metal driver takes about 90 MB |
| After the guide closed | 28 MB. 8 MB are in use, and the rest is free. |
| After the guide ran two or three times in one process | 58 to 76 MB. 12 MB are in use, and the rest is free. |

## What nobody ran

- The real window: its focus, its place, a change of its size, and frames at the rate of the display.
- The questions of macOS for the permissions, and the System Settings beside the guide.
- A practice with a real microphone and a real model.
- The file panel, the real login item, and the haptic tap.
- VoiceOver, and the setting "Reduce motion" of macOS.
