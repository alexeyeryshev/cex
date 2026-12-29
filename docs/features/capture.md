# Captures

The module `src/capture` takes screenshots and recognizes text. It shows the results as small cards and pinned pictures,
and it has the screenshot editor and the Captures page. `src/recording` records the screen and edits the movies, and
`src/annotate` makes the annotations. `src/app` connects these modules with the shortcuts, the menu, and the `capture`
commands.

"Test" means `make test-capture`. In these tests, drawn pictures take the place of the screen, and the views run without
a window. Four tests also build the real windows, but AppKit does not show them. "Pictures" means that a picture without
a window matches a picture from the drawing code of Hex 4 within one point, in both themes. "Not run" means that the code
is complete, but that nobody ran it: it records the screen, shows a window, or needs a permission.

## Selection

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Overlay | A dark veil on each screen, and a toolbar with Area, Window, Screen, Record, and Text on the screen with the pointer. | done | Test; pictures of the toolbar, the pointer, and the loupe; a real screen: not run |
| Area | A drag on one screen. The pointer is a crosshair with its position, and during the drag it shows the size. A click selects nothing. | done | Test |
| Window | The front window under the pointer gets a line, its name, and its size. A click takes it. | done | Test with windows that are not real |
| Screen | A click takes the full screen with the pointer. | done | Test |
| Text | An area, as above. The text goes to the clipboard. | done | Test |
| Record | An area of at least 36 × 36 points, or the full screen with the red button or Space. "Mic" and "Audio" select the sounds. `src/recording` gets the selection. | done | Test; pictures |
| Keys | Space changes between Area and Window. Escape ends the selection, also with Control down. Both work while another app has the keyboard. | done | Test; real key events: not run |
| Loupe | Control shows the 27 × 27 pixels around the pointer. It needs the mode Area, a frozen screen, and a screen wider than 416 points. | done | Test; pictures |
| Frozen screen | Area, Screen, and Text show the screen from the moment of the shortcut, and the result has the same pixels. The overlay opens after 120 ms at the latest, also if the pictures are late. | done | Test with drawn screens; ScreenCaptureKit: not run |
| Countdown | 3, 5, or 10 seconds after the selection, with the pill "Capturing in 3s". Escape ends it. Text and Record have no countdown. | done | Test; pictures |
| Second start | It ends the selection or the countdown. During the work it waits, and then it starts. | done | Test |
| Permission | Without the permission to record the screen, macOS asks, and a note tells the user where to give it. | done | Test with a fake permission; the question: not run |
| Handles, move, Shift, Option | Not in Hex 4: the area is complete when the user releases the button. | done, as in Hex 4 | Source code of Hex 4 |

## Picture and text

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Picture | ScreenCaptureKit gives the pixels of the screen, without the pointer and without the windows of Cex. After 5 s without an answer, the capture fails. | done | Test with a fake; ScreenCaptureKit: not run |
| Shadows | A picture of one window has no shadow. From macOS 26, a picture of a screen or an area has the shadows of its windows. | done | Not run |
| Format | PNG, or JPEG with 70, 80, 90, or 100 %. It has all pixels of a Retina screen, or one pixel for each point. | done | Test |
| Save and copy | A file, the clipboard, or both. The clipboard gets the file together with its picture. Without both, a note tells why there is no picture. | done | Test with a private clipboard |
| Name | "Cex Screenshot 2026-12-28 at 14.03.22.png". If the name exists, the next file gets " (2)". | done | Test |
| Folder | `screenshots` and `screen-recordings` in the folder of the settings, or else in the data folder. | done | Test |
| Text recognition | Vision reads the area. Each line of the picture is a line of text, with 64 KB at most. A note tells the number of characters, or that there is no text. | done | Test with a fake reader; Vision: run with drawn pictures only |
| Errors | One text for each cause. The app keeps the last one for `capture status`. | done | Test |
| Quit | The phase `shooting` lets the app wait until the picture is complete. | done | Test of the phase; the app: not run |
| QR codes, sound, flash | Not in Hex 4. | done, as in Hex 4 | Source code of Hex 4 |

## Cards

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Stack | A card of 204 × 144 points for each new file, in the corner of the settings. The newest one is nearest to the corner, and there are six at most. | done | Test; pictures |
| Buttons | They show with the pointer: Copy, Annotate, Pin, Dismiss, Move to Trash, and More. A movie has the video editor and "Reveal in Finder". | done | Test; pictures |
| Click, menu | A click opens the editor. A right click opens a menu with all actions. | done | Test; the real menu: not run |
| Movie | The card shows its time, its size, and a sign for its sound. | done | Test; pictures |
| Drag | Another app gets the file. | done | Test that AppKit gets the drag; a real drag: not run |
| Auto close | After 30 s without the pointer, if the user turns it on in Labs. | done | Test of the conditions; the 30 s: not run |
| Delete | The file goes to the Trash. With the setting in Labs, a second click within 4 s confirms it. | done | Test with a fake Trash |
| Changes | The cards move to their new places if the user closes one or changes the corner. They follow the theme. | done | Test of the places, also with real windows; the change of the theme: not run |
| Not in captures | No screenshot and no recording contains the cards, the pins, or the pill. | done | Not run |
| Swipe | Not in Hex 4. | done, as in Hex 4 | Source code of Hex 4 |

## Pinned pictures

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Pin | The picture stays above all windows, at 65 % of the screen at most. The thirteenth pin closes the first one. | done | Test; pictures |
| Move, zoom | A drag moves it. The wheel, two fingers, and the keys + and − zoom from 25 to 400 %, and 0 goes back. | done | Test; a real trackpad: not run |
| Close | The button, a double click, Escape, or ⌘W. | done | Test |
| Copy | The button or ⌘C. It also works after the user deletes the file. | done | Test of the action; the copy without a file: not run |
| Menu | Copy Image, Reset Size, Reveal in Finder, Close, Close All Pins. | done | Test |

## Editor

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Open | PNG, JPEG, TIFF, and HEIC up to 256 MB and 16,384 pixels, but no links. There is one window. Another picture replaces the one that is open. | done | Test |
| Select (V) | Click, move, delete. Lines have two handles, and shapes have four. A double click changes a text. | done | Test; pictures |
| Pen (P), Line (L) | A free line, or a straight one. | done | Test; pictures |
| Arrow (A) | With the button "Comment", each new arrow asks for a text. A pin shows it later. | done | Test; pictures |
| Shape (R) | Rectangle, Rounded, or Ellipse, with a line or filled. | done | Test; pictures |
| Highlight (H) | A marker with its own ten colors, from 20 to 100 %. | done | Test; pictures |
| Spotlight (S) | All outside of the shape is darker, from 0 to 95 %. | done | Test; pictures |
| Redact (B) | Pixelate, Blur (secure), Blur (smooth), and Black Out, with a strength. The secure blur and Black Out use no pixel of the picture. | done | Test; pictures |
| Text (T) | Seven styles, from 10 to 144 px, with a background for three of them. The user types on the picture. | done | Test; pictures |
| Step (N) | A circle with the next number. | done | Test |
| Crop (C) | Eight handles, "Reset", and "Done". The crop is a part of the document, so the user can change it later. | done | Test; pictures |
| Styles | Ten colors and nine widths. Each tool keeps its own style. A change with a selected mark changes this mark. | done | Test; pictures |
| Undo, redo | 64 steps. A complete movement, for example of a slider, is one step. | done | Test |
| More | A list of the marks, a backdrop (Indigo, Teal, Rose, or Mist), Reset All, Save, Pin, Reveal, and Close. | done | Test; pictures |
| Zoom | ⌘+ and ⌘− from 50 to 400 %, and ⌘0. | done | Test |
| Save | ⌘S writes into the file, and ⇧⌘S asks for another one. All pixels of the picture stay. A close without a save loses the marks without a question, as in Hex 4. | done | Test; the real panel: not run |
| Copy | ⌘C copies the finished picture as PNG. | done | Test with a private clipboard |
| Actions | A list with a search field and the arrow keys: copy, save, pin, reveal. | done | Test; pictures |
| Same picture | The window, the file, and the clipboard use the same drawing code. | done | Test that compares both |
| Small window | Below 875 points, Undo and Redo move into "More". Below 801 points, Save does the same, and Copy is only a symbol. No control covers another one. | done | Test for each tool in six widths; pictures |

## Captures page

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Header | The parts "Captures" and "Settings", and the buttons Screenshot, OCR, and Record. | done | Test; pictures |
| Filters | All, Screenshots, Recordings, and Annotations, each with a number. Next to them are Window, Screen, Annotate, and Refresh. | done | Test; pictures |
| Rows | The newest 200 files and the annotations, with a small picture, the kind, the size, and the age. Only a row that shows loads its picture, and four load at the same time. | done | Test; pictures |
| Buttons of a row | Copy, Open, Reveal in Finder, Move to Trash, and for an annotation "Send to Session". | done | Test |
| Keys | Arrows, Page Up, Page Down, Home, End, Return, ⌘C, and ⌘⌫. | done | Test |
| Safe delete | Only a file in a folder of the captures goes to the Trash. A link never does. | done | Test |
| Permission | A banner shows while the permission is missing. It goes away as soon as the user gives it. | done | Test |
| Send to Session | The list of sessions of `src/router` shows above the captures. | done | Test with another card in its place |
| Settings | Screenshots, Screen Recording, Capture Shortcuts, Storage & Router, with all rows of Hex 4. | done | Test; pictures |
| Quick find | The four newest captures, or up to 40 captures with the words of the user. | done | Test |

## Speed

Apple M5 Pro, release build, while other programs used the processors. The pictures have 5120 × 2880 pixels, and the
bitmaps have two pixels for each point.

| What | Result |
| --- | --- |
| Before the first capture | No window, and no object of ScreenCaptureKit or Vision. No timer runs while the user does nothing. |
| Cut an area out of the frozen screen | less than 0.01 ms |
| Write a PNG, or a JPEG with 90 % | 85 ms, or 27 ms, on a worker thread |
| Text recognition | 25 to 60 ms for a small picture, and 125 ms for the first one after a start. macOS prepares its model for each new version of the app, which took 4 s. The very first time on this Mac, it took 29 s. |
| Overlay on a screen with 2560 × 1440 points | 2 ms for all of the screen, or 7 to 8 ms with a selected window. |
| A movement of the pointer on the overlay | It draws only the parts that change, and never the frozen screen: 0.2 ms, 0.6 ms with the loupe, and 0.3 to 3 ms during a drag. |
| Picture for a card | 90 ms on a worker thread |
| Editor in a window of 1440 × 860 points | 27 ms for the first picture, then 6 ms for each movement, or 13 ms with a spotlight |
| Export of the editor | 25 ms, or 160 ms with a backdrop or a mask, and then the time for the PNG |
| List of 1000 files | 2 to 3 ms after a change of the folder, 0.01 ms without a change |
| Page with 200 rows | 1.5 ms for a full picture |

## Differences from Hex 4

- The editor has two more things: the tool "Step", and the row "Backdrop Frame…". In Hex 4, only the version for other
  systems has them.
- If the user opens a picture again that is open in the editor, its marks stay. Hex 4 reads the file again.
- Cards and pins open on the screen with the pointer. Hex 4 uses the main screen.
- A drag of a card copies the file. In Hex 4, the Finder can also move it.
- The user sees a note after each error. Hex 4 keeps some of them for `capture status` only.
- A file has the resolution of its screen, for example 144 dpi. Hex 4 writes 144 dpi also for a screen without Retina.
- The cards move without overshoot, and a pin shows with a fade only.
- One step of a mouse wheel zooms a pin by 6.6 %, not by 8.3 %.

## Open points

- Nobody ran ScreenCaptureKit, the overlay on a real screen, or the question for the permission. These steps record the
  screen of the user, so the tests leave them out. Check them first: an area, a window, and a screen, with and without
  "Freeze screen", on a Mac with two screens.
- Nobody saw the glass of macOS below the toolbars, the real menus, the save panel, or a drag out of a card.
- VoiceOver gets a name for each control, but nobody listened to it.
