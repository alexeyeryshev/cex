# Screen recordings

The module `src/recording` records an area, a window, or a screen into a movie. It shows the controls of the recording and
the picture of the camera, and it has the editor for the movie. `src/capture` has the overlay that selects the target, the
thumbnails, and the Captures page. `src/app` connects both modules and has the `capture` commands.

"Test" means `make test-recording`. These tests send generated frames and sound to the place where the samples of
ScreenCaptureKit arrive, and read the finished movie with AVFoundation. "Pictures" means that a picture without a window
matches a picture from the drawing code of Hex 4 within one point, in the dark and in the light theme. "Not run" means that
the code is complete, but that nobody ran it: it records the screen, or it needs a permission, a camera, or a window.

## Recorder

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Target | An area, a window, or a full screen. An area belongs to the screen with its largest part. | done | Test with a fake stream; ScreenCaptureKit: not run |
| Video | H.264 or HEVC; 24, 30, or 60 frames each second; a maximum height; one pixel for each point, or the pixels of a Retina screen. The sides are even, and common players can play the size. | done | Test |
| Pointer, windows | The movie shows the pointer. It shows no window of Cex, except the camera and the drawing, also if the window opens later. A movie of one window shows only this window. | done | Test with a fake stream; ScreenCaptureKit: not run |
| Sound | The microphone and the sound of the Mac, each in a track with a name. The sound of Cex is not in it. | done | Test; the real sources: not run |
| Mute | Silence replaces the sound, so all that follows stays in time. | done | Test |
| Pause, resume | The movie has no gap. Its picture, its sound, and its clicks stay in time, and the clock stands still. | done | Test |
| Still screen | macOS sends no frames while nothing moves. The last frame stays until the end. | done | Test |
| Lost sound, other clocks | Silence fills a gap. The time of a microphone with a clock of its own changes to the time of the Mac. | done | Test |
| Stop | The bar, the menu bar, the shortcut of a recording, and the command `capture stop` end it. The movie is complete some milliseconds later, and `saved` gives its path. | done | Test; measured |
| Cancel | It deletes the movie. A stop before the start is complete is also a cancel, without an error. | done | Test |
| Safe files | The movie grows in a hidden folder next to its place and moves there at the end. It never replaces a file, and a crash leaves no damaged movie with this name. | done | Test |
| Full disk | The recording or the export ends with an error, and no part of the file stays on the disk. | done | Test with a limit for the size of a file |
| Errors | One text for each cause: no permission, no screen, a size without pixels, a file that cannot be saved. If the stream ends on its own, the movie until then stays. | done | Test |
| Clicks, shortcuts | They go into a file next to the movie, `NAME.mp4.hex-layers.json`, in the format of Hex 4. It never contains typed text, and nothing from a password field. | done. Only the card below turns them on, as in Hex 4 | Test; real events: not run |
| Settings | Codec, frame rate, maximum height, scale, sounds, microphone. Without Save, Copy, and Quick Access, no recording starts, and a note tells why. | done | Test |
| Cost | 1080p with 60 frames and two sounds takes 6 % of one core and about 15 MB. Nothing runs before the first recording. | done | Measured with generated frames |

## Controls

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Bar | Stop, the time, the voice, microphone, system audio, camera, draw, discard, and a grip. It shows near the lower edge of the recorded screen, also above menus, and it is dark in each theme. | done | Test; pictures. The level of the window: not run |
| Move | Each part of the bar moves it. It stays on the screen. A drag is not a click. | done | Test of the place; a real window: not run |
| Buttons | A sound that the recording does not have, and a camera without a permission text in the app, have a gray button. | done | Test; pictures |
| Draw | Opens the tools of `src/annotate` on the recorded area. Their Escape also switches the button off. | done | Test with fake tools; the real tools: not run |
| Discard | It asks "Discard" or "Keep Recording". Without the pointer, the question goes away after 4 seconds. | done | Test; pictures |
| Voice | The bars follow the microphone, or the sound of the Mac without a microphone. | done | Test; pictures |
| Processing | A pill shows until the movie is complete. Clicks go through it. | done | Test; pictures |
| Not in the movie | The recording does not contain the controls. | done | Not run |
| Reduced motion | The bars stand still, and the sign for the work turns in steps. | done | Not run |
| Pause, countdown, restart | The bar has no buttons for them, because Hex 4 has none. The commands `capture pause` and `capture resume` work. | done, as in Hex 4 | Test |

## Camera

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Picture | 180 points wide, above all windows, like a mirror, and a part of the movie. It shows when the first picture is there. | done | Not run |
| Shapes | Circle, square, portrait. Only the card below changes the shape, as in Hex 4. | done | Test |
| Move | The user drags it. It stays on the screen. | done | Test of the place; a real window: not run |
| Permission | The first click asks, and the next click shows the camera. An app without `NSCameraUsageDescription` never touches it, because macOS ends such an app. | done | Test without the key; the question: not run |
| Lost camera | The picture goes away, and the button is off. | done | Not run |

## The card before a recording

Hex 4 contains this card, but nothing opens it there: the overlay of `src/capture` has its place. In Cex it is the class
`RecordingSetup`, which `src/app` does not use. The linker leaves it out.

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Area | The user draws it, moves it, and changes its size with eight handles. It shows its size, its place, and its sounds. | done | Test; pictures |
| Card | Area, window, or screen; microphone, sound, camera, clicks, and keys; the button that starts. | done | Test; pictures |
| Menus | Microphones, cameras, and the options: 2×, maximum size, frame rate, codec, quality, camera frame, effects, "Restore Defaults". | done | Test; pictures |
| Keys | Return starts. Space selects the full screen. Escape closes a page, a menu, and then the card. | done | Test |

## Editor

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Open | `mp4`, `mov`, and `m4v` up to 4 GB. There is one window. Another movie replaces the one that is open. | done | Test; the window: not run |
| Player | Play, one frame back or forward, one second back or forward, loop, and 0.5×, 1×, 1.5×, or 2×. The speed does not change the export, as in Hex 4. | done | Test with a fake player; the player of macOS without sound |
| Timeline | The film, the loudness of each sound, and a ruler. Zoom up to 8×, scroll, and a small picture at the pointer. | done | Test; pictures |
| Cut | A drag of an end, or the keys I and O. At least 0.1 s stays. The parts outside are dim. | done | Test; pictures |
| Precision | The seven frames around the current time. A click goes to a frame. | done | Test; pictures |
| Sound | A switch and a volume for each sound. The player and the export use the same mix. | done | Test; pictures |
| Layers | Switches for clicks and shortcuts. The switches for the camera and the drawing do not change the picture, because the movie contains both, as in Hex 4. | done, as in Hex 4 | Test; pictures |
| Name | A click on the name changes it. The file with the layers gets the new name too. | done | Test |
| Reset | Removes all changes. There is no undo, as in Hex 4. | done | Test |
| Copy | Copies the file. With changes, it makes a new movie in the temporary folder first. | done | Test with a fake clipboard |
| Send to | Reveal in Finder, Save As, Open in QuickTime Player, with a search field and the arrow keys. | done | Test with fakes; pictures |
| Keys | All keys of Hex 4, and a list of them. | done | Test; pictures |
| Small window | The texts, the header, and the buttons change below 750, 530, and 410 points. | done | Pictures with a width of 700, 480, 420, and 357 points |

## Export

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Movie | MP4 with the selected part, one sound track, and the clicks and shortcuts that the preview shows. One function draws them for both. | done | Test |
| Resolution | The original, or a longer side of 1080, 720, or 480 pixels. | done | Test; pictures |
| Quality | Low, Medium, Good, High, Maximum. Each one has its own bit rate. | done | Test; pictures |
| Still pictures | A click that moves over a still picture adds frames, so its ring is smooth. | done | Test |
| No change | The export is a clone of the file, without any work. | done | Test; measured |
| Progress, cancel | A bar and a percent number. A cancel leaves no file. | done | Test; pictures |
| Same file | An export over the recording opens the new movie in the editor. | done | Test |
| Time | A cut of a 1080p movie with 60 frames runs at 4 times its speed, and with 720p at 8 times. | done | Measured |
| GIF, background, aspect ratio, cuts in the middle | Not in Hex 4, so not in Cex. | done, as in Hex 4 | Source code of Hex 4 |

## Differences from Hex 4

- After a mute or lost sound, the sound of the movie stays in time. In Hex 4 it comes too early, because the encoder
  ignores gaps.
- Clicks and shortcuts have the time of the movie. In Hex 4, their time also contains the pauses, so they come too late.
- If the stream ends on its own, Cex saves the movie. Hex 4 deletes it.
- The export and "Copy" contain the clicks and the shortcuts that show. Hex 4 shows them only in its preview.
- "Good", "High", and "Maximum" are different. Hex 4 uses the same encoder settings for them.
- "Precision" shows the exact frames. Hex 4 shows the nearest pictures of the timeline.
- A second click on the button of a popover closes it.
- An export deletes the layer file of an older movie with the same name, so its clicks do not show on the new one.
- Windows of Cex that open during a recording are not in the movie. In Hex 4 they are, on macOS 15.4 and later, because
  macOS does not hide them from ScreenCaptureKit any more.

## Frameworks

`cex-app` loads the video frameworks at its start. The linker option `-delay_framework` can load them on first use. A test
program then starts with 478 libraries, not with 748, but only 0.6 ms faster. So Cex does not use this option.
