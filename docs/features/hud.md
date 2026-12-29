# The HUD and the Appearance page

The modules `src/hud` (the floating indicator during a dictation) and `src/appearance` (the Appearance page and the app
icons). `src/app` connects them to the dictation, the microphone, the shortcuts, and the control commands.

"Test" means `make test-hud` or `make test-appearance`. "Pictures" means that pictures without a window match the
pictures of Hex 4 at the same moments. "Not run" means that the code is complete, but that nobody saw it on a screen,
because the tests must not show windows.

## HUD

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Start | The pill shows in the same pass of the run loop as the key press. Before the first dictation, there is no window and no Metal device. | done | Test; measured with the real window, but nobody saw it |
| Five looks | Hex Pearl, Hex Ember, Ghost Matrix, Silk Braid, Horizon Line: two beams that braid and follow the voice. | done | Test; pictures |
| Twelve motions | How the pill comes, works, and leaves. It leaves in another way after a finished dictation than after a cancelled one. The page offers Caustic, Zip, and Quiet, the command line offers all. | done | Test at 60 and 120 frames; pictures |
| Voice | The level learns the noise of the room and the loudness of the voice, so a quiet microphone moves the wave as much as a loud one. | done | Test |
| Height | 26, 28, or 30 points. | done | Test; pictures |
| Live Words | The pill starts as a circle and grows with the words up to the limit of the settings. Then the line moves to the left, and the round ends bend the words like a lens. Words that show never change. | done | Test; pictures |
| Rims | Grail, sanguine, garnet, flare, pearl, split, prism. The light makes a lap at the start and with the first word. Then it stays at the right end and follows the voice. | done | Test; pictures (at most 2 of 255 different; Hex 4 does not have "Grail") |
| Live Words without a model | The waveform shows in place of the words. | done | Test |
| Buttons | The pill opens while the pointer is over it: cancel at the left, and at the right "continue without the key" or finish. In a hands-free dictation it stays open. A button stays under the pointer while words come. A second click in the first 0.36 s does nothing. | done | Test; words: pictures; waveform: not compared, because Hex 4 has no picture |
| Clicks | Only a button takes the click. All other clicks go to the window below. | done | Test; real clicks: not run |
| Error | A red pill with a message. It shows also if the HUD is off, and VoiceOver says the message. | done | Test; pictures; VoiceOver: not run |
| Position | Auto (at the notch, or at the bottom without a notch), bottom, top, notch. At the bottom, the gap to the Dock is 24 points, or 0 to 400 points with "HUD height" in Labs. A change moves the pill at once, also while it shows. | done | Test |
| Screen | The screen with the pointer. The HUD follows the pointer to another screen after 0.12 s, and it finds its place again after a change of the screens. | done | Test; real screens: not run |
| Above all windows | Also above full-screen apps and on all spaces. The HUD never takes the keyboard. | done | Not run |
| No frames | macOS sends no frames to a window that is on no display, for example while the display sleeps. Then the pill cannot leave, so the HUD hides 1.2 s after the end of the dictation. | done | Test with a host that sends no frames; a real display that sleeps: not run |
| Glass | Native glass on macOS 26 and later: regular, clear, smoked, pure, or crystal (control command `glass`). Older systems get a drawn plate. | done | Plate: pictures; native glass: not run |
| Reduced motion | The Quiet motion in place of the selected one. | done | Not run |
| Haptics | A tap at the start, at the end, after an error, and after the lock, if the setting is on. | done | Test with a fake trackpad |
| Preview | 6.5 s with a voice and a sentence that are not real. If the microphone is open, the voice of the user moves the wave. A dictation ends the preview. | done | Test |
| Other shaders | For work on the shaders while the app runs: `Hud::load_shaders` compiles another file in the background, and the HUD draws with it until the end of the app (control commands `reload-shaders` and `shader-status`). After an error, the old shaders stay, and the answer has the lines of the compiler. | done | Test; the real host with a hidden window |
| Cost | Frames come from the display only while the HUD shows. It frees its window and the memory of Metal after one minute without a dictation. | done | Test; measured |

## Appearance page

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Stage | The real pill with a sentence, or with the waveform and the choice Listening or Processing. If the microphone is open all the time, the voice of the user moves it. | done | Test; pictures |
| Preview button | Shows the HUD on the screen. Return and Space do the same. A change of a setting starts the preview again. | done | Test |
| Style, position | Live Words, waveform, or off. The style stays in the settings while the HUD is off. | done | Test; pictures |
| Rim | Grail, Sanguine, Pearl, Prism. | done | Test; pictures |
| Pill height, motion, look | For the waveform. A click on a motion plays it on the stage, also if it is the selected one. Each look has its own small pill that moves. | done | Test; pictures |
| Notes | Why Live Words do not work with the model or the language, and why a setting is not saved. | done; the main window shows the notes of other features | Test; pictures |
| Theme, color mode | Holy, Standard, or Blood; dark, light, or as macOS. | done | Test; pictures |
| App icon | Six icons: a large one that turns to the pointer, two buttons, the arrow keys, and a tray. | done | Test; pictures |
| Dock and app switcher | The icon changes at once. macOS takes the grail from the app bundle. The app gives the other icons itself, one time before its Dock icon comes and one time after that. It also gives the grail while the Dock is older than this copy of the app, because the Dock can still have the icon of the copy before. | done | Test without a Dock icon; the calls of AppKit with a small app; the Dock: not run |
| Quick find | Six entries. "App Icon" scrolls to the icons. | done | Test |
| Cost | The page draws frames only while the user sees something that moves, and only in the active window. If another window becomes active, the pill rests as it is. The page frees all memory when it closes. | done | Test; measured |

## Differences from Hex 4

- Cex starts with its own look: the theme "Holy", the rim "Grail", and the icon "Grail". The looks of Hex 4 are all in the choices.
- The stage and the small pills move with 60 frames each second, also on a display with 120. There they take turns,
  because one frame for both also draws all that is between them.
- If the user changes the size of the window, the longest line on the stage changes at once, without a motion.
- The line below the app icons shows only errors of this page.

## Measurements

Apple M5 Pro, release build, while other programs used the processors. The window of the HUD existed but did not show.
CPU time is for each second, on one core.

| What | Result |
| --- | --- |
| From the first key press to the first frame | 20 ms for the window and 0.4 ms for the picture. For the next dictations 1.3 ms and 0.3 ms. |
| Shaders | 45 ms in the background the first time after an update of the app, or 140 ms on a busy Mac. Then macOS has them: 0.6 ms. |
| Waveform, 120 frames each second | 39 ms of CPU time |
| Live Words, 120 frames each second | 95 ms of CPU time while words come, because macOS makes a new layout of its glass for each step. 31 ms while they rest. |
| Memory of the process | 6 MB before the first dictation, and 110 MB while the HUD shows: the Metal driver takes about 90 MB. 17 MB after one minute without a dictation. |
| Appearance page with words | 46 ms of CPU time |
| Appearance page with the waveform | 115 ms of CPU time on a display with 120 frames, 210 ms on a display with 60. |
| Appearance page while nothing moves in the visible part, while another window is active, or while the HUD is off | 0 ms |
| First picture of the page | 13.5 ms the first time, then 5 to 6 ms. The live pill follows 12 to 24 ms later. |
