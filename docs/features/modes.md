# Vocabulary, modes, and scripts

`src/vocabulary` is the Vocabulary page and its files. `src/modes` is the Modes page: modes and personal commands.
`src/scripting` runs the scripts of the user. The rules themselves (which mode fits, how a word changes) are in `src/text`.

"Test" means `make test-vocabulary`, `make test-modes`, or `make test-scripting`. "Pictures" means that the page and the
reference have the same positions, texts, and colors in the dark and in the light theme, within one point. There are two
differences: the tabs are up to 4 points narrower, because Cex measures their texts, and the text in a field is half a
point higher. "By source" means that the reference cannot make a picture of this part, so the positions come from its
source code. "Not run" means that the code is complete, but that nobody ran it on a Mac: it needs a window, a panel, or a
trackpad.

## Vocabulary page

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Lists | Terms, Replacements, and Snippets. The page starts with Replacements. Each list keeps its own draft in the bar. | done | Test; pictures of Replacements; Terms and Snippets by source |
| Add an entry | Return or "Add". Tab selects the other field. Escape empties the bar, and a second Escape closes the window. | done | Test |
| Edit in the list | A click on a side of the row edits this side. The pencil edits the right side. Return saves, Escape cancels. | done | Test, pictures |
| A row with changes | It stays open until the user saves or cancels. The page scrolls to it. | done | Test |
| An entry changed elsewhere | The page does not overwrite it: "This entry changed elsewhere. Cancel and reopen it." | done | Test |
| Wrong entries | An empty phrase, `=>`, `~` at the start, a phrase that is in use, and an empty snippet give a note. The text stays. | done | Test |
| Rules of the terms | Each term is also a rule. The Replacements tab does not list these rules, but a note below the list counts them: "3 more from Terms". A click on it opens the terms. | done | Test, pictures; the place: by source |
| A phrase of a term | A new replacement cannot have it: "That phrase is already managed in Terms." An equal rule of the user goes away when the terms change. | done | Test |
| Several lines | Such an entry does not open: "Edit it with the command line." | done | Test |
| Failed write | The text of the user stays in the fields, and the old entry stays in the settings. | done | Test |
| Limits | 500 terms, 16 spellings for each term, 64 bytes for each. | done | Test |
| Import, export | CSV and `.hexwords`, at most 4 MB. An import adds spellings to a term that is in the list. | done | Test with a fake panel; the panels of macOS: not run |
| Import from Hex | The button shows only if the app gives the function. It runs one time, and its result is a note. | done | Test with a fake import |
| Narrow window | Under 680 points, the button is "Import". | done | Test, pictures |
| VoiceOver | It reads the fields, the rows, the buttons, and the note. | done | Test of the labels; VoiceOver: not run |
| Trackpad | A light tap after each change. In the reference, only after a change of a term. | done | not run |

## Modes page

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Add a mode | A name, and apps and websites in one text: `Slack, com.apple.Notes, github.com`. `app:` and `host:` before a name decide in a doubtful case. | done | Test |
| Card | The name, the places, the style, and the switches CJK, Send, and Clean. | done | Test, pictures |
| Clean and Verbatim | "Verbatim skips cleanup", so the switch has no effect and gives a note. | done | Test |
| Delete | Each mode except the global one. | done | Test |
| Personal commands | Add, switch on and off, delete. Two commands cannot have the same trigger. | done | Test; by source |
| Limits | 64 modes and 256 commands. | done | Test |
| Narrow window | The switches get a line of their own. | done | Test, pictures |
| Model, language, rules, and script of a mode | The page shows the language and the number of the rules. It has no controls for these values, for the order, or for icons of apps, because the reference has none. The settings file sets them, and the import from Hex sets the rules and the script. The model has no effect. | done, as in the reference | Test of the summary |

## Scripts

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Config | `cex.config.ts` or `cex.config.js` in `~/.config/cex`. If only `~/.config/hex` exists, Cex uses it. The variable `CEX_CONFIG_DIR` or `HEX_CONFIG_DIR` selects another folder. The names of Hex (`hex.config.ts`, `@hex/commands`, `defineHexConfig`) also work. Two configs are an error. | done | Test |
| Transformations | The setting `dictation_transform` or the `transform` of a mode: one name or a list such as `lowercase,my-script`, at most 32. Three are built in: `lowercase`, `spongebob-case`, `no-trailing-punctuation`. | done | Test |
| A step fails | The text stays as it is, and the next step runs. The error does not go to the log, because it can contain words of the user. | done | Test |
| Commands with phrases | `open tab {n}` with the captures digit, letter, text, choice, and union, and `when` for an app or a website. The result is a list of actions. | done, as in the reference: only `cex --commands test --command` uses them | Test |
| Imports | Files in the same folder, also JSON, at most 32 files with 512 KB each. A path that leaves the folder is an error. | done | Test |
| TypeScript | Spaces replace the types, so an error has the correct line and column. | partly: `enum`, `namespace`, parameter properties, and decorators do not work. The reference refuses the first three too. | Test; compared with Node on 6,320 public files: 6,215 are equal, 102 have a namespace, 3 are different (decorators, `#!`); 227,000 damaged files without a crash or a hang |
| What a script can use | `console`, `setTimeout`, `AbortController`, `fetch`, `exec`, `execFile`, `promisify`. No files, and not the environment of the app. | done | Test |
| Approval | `fetch` and programs need `cex --commands approve`. The approval is for the SHA-256 of all files, so each change needs a new one. | done | Test |
| Time limits | 2 s for the start, 500 ms for a transformation (its `timeout` can be 1 to 60,000 ms), 1 s for a command. Also an endless loop ends. | done | Test |
| `fetch` | HTTP and HTTPS, 15 s without an answer, 30 s in total, at most 4 MB. | done | Test with a server on this Mac; the internet: not run |
| Programs | 10 s, at most 60 s, a process group of their own. All of its processes end after the time limit. | done | Test |
| Change of a file | FSEvents tells about it, also through symbolic links. The last good config stays if the new one has an error. | done | Test |
| No work, no memory | JavaScriptCore starts for the first script and ends after 90 s without use. A user without scripts does not load it. | done | Measurement |
| Command line | `cex --commands status`, `list`, `init`, `approve`, and `test`. | done | Test; compared with Hex 4: 42 configs and 51 commands. Cex reads more TypeScript, and its errors name the position in the file of the user |

## Differences of the scripts from Hex 4

- Two files that import each other and read a `const` before its file ran are an error, as in the JavaScript standard. In Hex 4
  this works.
- If `run` gives a wrong action, the text comes at once. In Hex 4 it comes after the time limit of 1 s.
- A wrong value of `dictation` in a command gives no error. In Hex 4 it is an error for the whole file. No part of Hex 4 uses
  this value.
- Cex accepts 12 forms of TypeScript that Hex 4 refuses.

## Measurements

MacBook with an M-series chip, release build, while other programs used the processors.

| What | Result |
| --- | --- |
| An app without scripts | No thread and no memory for this module. No framework, if the linker delays JavaScriptCore. |
| First transformation, with the start of JavaScriptCore | 3.0 ms |
| Next transformations | 0.012 ms (median), 0.033 ms (99 %) |
| A built-in transformation | 0.002 ms |
| Memory of the process with a running script, and after 90 s of rest | 5.6 MB, 5.2 MB |
| Types out of TypeScript | 91 MB each second |
| One event and one frame, 500 replacements or 64 modes | 3.0 ms, 3.3 ms (the window without a page: 1.2 ms) |
| One frame with 5,000 replacements and 450 terms, also after a key or a scroll. The Mac had other work | 4.2 ms (an empty page: 2.8 ms) |
| Save one rule of 5,000, with the write of the settings. The Mac had other work | 24 ms (an empty list: 21 ms) |
| Import of a CSV file with 500 terms, with the write of the settings | 3.5 ms |
| Save one rule of 500 | 0.9 ms |
| 400 windows open and close | no growth of the memory |
