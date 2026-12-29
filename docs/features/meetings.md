# Meetings: the engine

The module `src/meetings` records meetings, writes their transcripts, and reads the library. It has no user interface.
`src/calls` detects calls and shows the capsule. `src/meetings_ui` shows the page.

"Test" means `make test-meetings`. "Files" means a run with sound files of real voices (LibriSpeech) and the real speech
model. "Compared" means that the reference app or a port of its code got the same input. "Not run" means that the code is
complete, but that nobody ran it on a Mac: it needs the microphone, a permission, or the Finder.

## Recording

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Two tracks | The microphone and the system audio go into two WAV files, 16 kHz mono. The position in the file is the time in the meeting. | done | Test, files; the real sources: not run |
| One source is missing | The other track continues. The manifest tells the problem. Without both sources, no meeting starts. | done | Test |
| Start, stop | One meeting runs at a time. The words of the last parts come after the stop, and then the meeting is complete. | done | Test |
| Pause, mute | Silence in both tracks, or only in the microphone. The time continues. | done | Test |
| Dictation during a meeting | The dictation goes first on the speech model. The part of the meeting waits and starts again. With the setting, the microphone track has silence while the user dictates. | done | Test |
| Lost sound | If blocks are missing for 250 ms or more, the file gets silence of the same length, and the manifest lists the gap. | done | Test |
| Crash | The files are correct after each write, one time each second. A lock tells other processes that a meeting runs. After a crash, the meeting is "interrupted", and its sound and its lines stay. | done | Test |
| Quit | The meeting ends as "interrupted". | done | Test |
| Transcript after a crash or a quit | The next start of the app makes the transcript and the Markdown from the sound files, the oldest meeting first. A dictation and a new recording go first. The user sees only the list change. Half a sample at the end and a wrong header do not matter. After two crashes in this work, the meeting gets the error "recovery did not finish". Without a speech model, the next start tries it again. Imported files, copies from Hex, and meetings older than the retention stay as they are. | done | Test with the files at the moment of a crash; the real app and the real model finished two recordings that SIGKILL cut off |
| Full disk, damaged file | The track stops with "Could not save FILE", and the other track continues. A file ends at 4 GB (37 hours). | done | Test for a file that cannot open; a full disk: not run |
| Closed Mac | Only zeros from the microphone for 5 seconds give the warning `digital_silence`. | done | Test |

## Words

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Parts | A part ends at the first pause after 6 s. Without a pause until 14 s, it ends in the quietest breath, or it shares 2 s with the next part. A part without speech does not go to the model. | done | Test; compared: 160 of 166 parts end at the same place (100 ms) |
| Shared seconds | Words that both parts have come only one time. | done | Test |
| Words during the meeting | Each part becomes a line some moments after its pause. The rolling transcript grows on the disk. | done | Test, files |
| Many parts wait | A part that waits is a position in the file, so it needs no memory. | done | Test, files |
| A part fails | One more try, then the part is skipped, and the meeting tells how many. More than 90 s is an error. | done | Test; the limit: not run |
| No speech model | The parts are skipped with the reason. The sound stays. | done | Test |
| Language and vocabulary | Each part gets the language and the words of the user at that moment. A new setting works from the next part on. | done | Test with a model that repeats its options |
| Rules of the text | The replacements and the form of sentences, the same as for files. | done | Test |
| Order | A line has the time of its first and last sound, so an answer never comes before its question. | done | Test |

## Echo and names

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Echo | Without headphones, the microphone hears the others. A line goes away if its loudness follows the system track, or if its words are the same. A line stays if the user speaks at the same time. | done | Test, files; compared: 372 of 372 decisions of the loudness are the same |
| "You" and "Them" | The microphone is "You". The system audio is "Them", or a name. An imported file has "Speaker". | done | Test |
| Names from a call app | `Meetings::look` gets who is in the call and who speaks. A line gets a name only without doubt: no change of the speaker, no long time between two looks. In a call of two, the other person says everything on the system track. | done | Test; the source of the looks is in `src/calls` |
| Rename a speaker | A name from the user replaces a name from the calendar or from the call app, and stays. | done | Test |
| Setting for names | Off: no names from call apps in the files. | done | Test |

## Library

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Folders | One folder for each meeting: `manifest.json`, `system.wav`, `microphone.wav`, `transcript.ndjson`, `transcript.md`. The same names and fields as in the reference. | done | Test |
| Exported file | `2026-12-28 - Title (id).md` or `2026-12-28-id.md` in the folder of the setting. A change of the meeting writes it again. A new title replaces it. | done | Test |
| Time zone | The date of a meeting stays the same on a journey. | done | Test |
| Rename, delete a turn, delete a meeting | Not while the meeting runs. A deleted meeting and its exported file go to the Trash. | done | Test with a fake Trash; the real Trash: not run |
| Retention | Complete meetings older than the setting go to the Trash with their exported file when the app reads the list. An exported file in a folder that the user selected stays. Meetings from Hex stay. If Cex cannot read the setting, all meetings stay. | done | Test |
| Search | Finds turns and summaries: the same word, the same stem, the start of a word, one wrong letter. The order is BM25. With the same score, the newest meeting is the first. | done | Test; compared through MCP |
| Formats | Markdown, SRT, VTT, JSON, and a prompt for a coding agent. | done | Test |
| Import of a file | Each sound or video file that macOS can read. All voices are in one track. | done | Test, files (WAV, M4A, MP3, FLAC, AIFF, OGG, MP4, MOV, M4V) |
| Meetings of Hex | Copies the folders. The originals do not change. No links, no paths out of the folder. | done | Test |

## Programs

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| `cex --meetings …` | `list`, `show`, `search`, `transcribe-tracks`, `import`, `import-hex`, `speaker`, `rename`, `delete`, `prompt`, `mcp`. The texts, the options, and the exit codes of the reference. | done | Test; compared; `/usr/bin/trash`: not run |
| `list --since TIME --until TIME` | The meetings with a part in this time. `net.md` has the forms of a time. | done | Test |
| `cex mcp` | JSON-RPC over stdin and stdout: 5 tools, resources, the same schemas and errors. It only reads, also a meeting that runs. | done | Test; compared: 116 of 116 answers of the program are the same |
| Control socket | `meeting status`, `start`, `stop`, `list`, `show`, `search`, and `copy-last` for the transcript of the last meeting. The daemon reads the library, and its `start` and `stop` are errors. | done | Test; compared; `start`, `stop`, and `copy-last` in the app: not run |

## Differences from the reference

- The WAV files have 16 bits for each sample, not 32. They need half of the space.
- There are no files `*.origin`, `final.pending`, `speakers.ndjson`, and no folder `.spool`. The rolling transcript goes away after
  the final one is complete.
- The names of the server are `cex-meetings` and "Cex Meetings". The addresses of the resources keep `hex-meeting://`.
- A gap starts at 250 ms, not at 1 s. The silence is at the place of the longest wait.
- The note about skipped parts tells the reason of the last error. The reference often tells only "segment decode failed".
- The loudness for the echo covers the whole meeting. The reference keeps the last 3 minutes.
- After a part without words, the next part does not lose words that are the same as in an older line.
- A part can reach 14 s while a pause starts. Then the next part ends in this pause. The reference forgets the pause, so 5 of
  166 parts end at another place.
- From 3 s to 8 s, the necessary pause falls from 600 ms to 480 ms in a line. The reference has one step at 8 s, so 1 of 166
  parts ends at another place.
- These two numbers depend on the sound. In 60 other pairs of tracks, 60 of 305 parts begin or end at another place, and 11
  short parts are only in Cex. In 18 transcripts of these tracks, 28 of 1,066 words are different.
- An empty name of an app counts as no name: there is no "·" in the list, and no `app` in the JSON. A meeting that records now
  has its duration in the list.
- `transcribe-tracks` and `import` accept all formats, and mix the channels of a stereo file.
- `import-hex` also copies the rolling transcript of an interrupted meeting.
- The transcript after a crash is from Hex 3. Hex 4 does not have it. Cex reads the whole sound again. The names from the call app
  were only in the memory, so the lines have "Them".
- Hex 4 also moves an exported file from the folder of the user to the Trash. Hex 3 and Cex do not do this.
- New: options for the model: `--model PATH`, `--cpu`.

## Measurements

Apple M5 Pro, release build, Parakeet 0.6B Q8 on the GPU. "One minute" is a minute of the meeting with both tracks.

| What | Result |
| --- | --- |
| Meeting of 3 hours without the model | 16 ms of CPU time for one minute, of which 6 ms are the test tool. Memory: 11.7 MB after 30 minutes, 16.9 MB at the end. |
| Meeting of 3 hours with the model | 136 ms of CPU time for one minute. Memory: 185 MB after 30 minutes, 153 MB after 150 minutes. The model alone needs 168 MB. |
| Recording in real time | 164 ms of CPU time for one minute without the model, with 5 MB of memory. 396 ms with the model: 0.7 % of one core. |
| `transcribe-tracks` for 3 hours | 2.6 s and 29 MB without the model. 40.6 s, 20 s of CPU time, and 199 MB with it. |
| Library with 500 meetings of one hour, 2.6 million words | The list: 8 ms. The first search reads all transcripts: 0.22 s of CPU time in the background. The next searches: 3 ms. |
| `cex --meetings search` in this library | 0.31 s, and Hex 4 needs 0.37 s. For 12 queries in 100 meetings of two hours, both programs give the same hits with the same scores and in the same order. |
| Words of a meeting of 12 minutes with an echo (LibriSpeech) | 2.7 % of 1,637 words are different from the spoken text. The echo removal takes 38 lines away. |
| `cex --meetings list` for 7 meetings | 6.8 ms: `cex` starts `cex-tools`, and this program needs 3.9 ms. The smallest of 600 runs on a busy Mac. |
