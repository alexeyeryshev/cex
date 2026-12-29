# Speech: microphones, recognition, and models

The modules `src/audio`, `src/asr`, `src/engine`, and `src/models`. `src/dictation`, `src/meetings`, `src/drop`, and `src/cli`
use them.

"Test" means `make test-audio`, `make test-asr`, `make test-engine`, or `make test-models`. "Real model" means the program
`tests/speech.cpp`: it uses Parakeet Unified and recorded speech. "Not run" means that the code is complete, but that nobody used
it on a Mac: the run listens, makes a sound, asks the user, or needs a large download.

## Microphone

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| List of the devices | The name, and if the device is built in or uses Bluetooth. The list does not show the devices of Cex, and it shows virtual devices such as BlackHole only if the user made them the default. | done | Test; the devices of this Mac |
| Choice | The device of the settings, else the default of macOS. "Avoid Bluetooth microphone": instead of a Bluetooth default, another microphone, and an external one before the built-in one. | done | Test |
| Changes during a recording | If the default changes or the device disappears, the recording continues with another device. All other changes wait for the end of the recording. | done | Test with fake devices; real devices: not run |
| Watchdog | If a device gives no sound for 1.5 s, Cex opens it again. A new device has 4 s. | done | Test |
| Only zeros | Some call apps leave a microphone that runs but gives only zeros. It opens again after 5 s of zeros, and after a recording of only zeros. A mute switch and a noise gate give zeros too, so the attempts become rare. From Hex 3, not in Hex 4. | done | Test with a fake device |
| Closed lid | The built-in microphone records only silence then, so a dictation uses another one. The list says "Off while the lid is closed". | done | Test; a real lid: not run |
| Open microphone | With "Keep mic ready", it stays open between two dictations. It closes while the display sleeps, the screen is locked, another user has the screen, or the Mac sleeps, because an open microphone keeps an idle Mac awake. | done | Test; a real lock: not run |
| Headset | The microphone of a Bluetooth headset closes 20 s after a dictation. Until then, macOS plays all sound in the quality of a call. | done | Test; a real headset: not run |
| Errors | Cex tries a second device. After that, it tries again after 0.25 s, 0.5 s, and up to 4 s. Without a device: "No microphone input". | done | Test |
| Sound before the key | With an open microphone, a recording starts with the sound before it, up to two seconds. A dictation takes 0.24 s. | done | Test |
| Level and voice | The peak and the average of each 20 ms, and two flags: "speech" and "quiet". They compare the level with the room and with the voice in the last 5 s. A quiet microphone works as well as a loud one, down to a voice at -74 dB. | done | Test; simulation with the noise of real rooms |
| Conversion | From 8 to 384 kHz and up to 8 channels to 16 kHz mono. The original sound is there for the archive. | done | Test with tones |
| Energy | The audio thread writes into a ring. It does not wait, lock, or allocate. The main thread wakes up only during a recording. If nobody listens and "keep open" is off, the device closes. The output of a headset does not start. | done | Test, also with the thread sanitizer; a real device: not run |

## Sound of other apps, files, and recordings

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Sound of other apps | A process tap of all apps except Cex, as 16 kHz mono. It starts again 0.3 s after a change of the output device, and it tries four times. | done | The mix of the channels: Test; the tap: not run |
| Audio and video files | Each format that macOS can read, as the mean of all channels. Long files come in pieces that end at a quiet place. Pipes, folders, and damaged files give an error. A WAV file from a recorder that stopped too early works, also if its size is 0. | done | Test: WAV, FLAC, AIFF, AIFC, CAF, M4A, MP4, AAC, each with the voice on the right channel; MP3 and Ogg: not run, macOS cannot write them |
| WAV files | 16 bits. The file is valid after each block, so a crash does not lose a recording. | done | Test |
| Recordings of dictations | `rec-ID.wav` in one folder, at most 512 MiB. The oldest ones go first. Other files and links stay. If the disk is full, no part of a recording stays. | done | Test |
| Playback | From the start to the end, or until the user stops it. | done | Not run: it makes a sound |

## Recognition

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Library | `libcexengine.dylib` loads at the first use, so other commands and an app without a model do not pay for it. | done | Real model |
| Another model | The old model works until the new one is ready. A dictation keeps its model until its end. If the new model does not start, the old one stays. | done | Test; real model |
| GPU or CPU | "Automatic" uses the CPU if the GPU cannot load the model. | done | Both: real model; the change to the CPU after an error: not run |
| Cancel | The engine stops in about 50 ms. | done | Test; real model |
| Short clips | Silence at the end: a clip has at least 1.5 s, and then 0.4 s. A model invents words for a very short clip. | done | Test |
| Language | The code in the form that the model knows, for example `tr`, `tr-TR`, or `tl` for Filipino. A model with one language gets this language. | done | Test |
| Vocabulary | At most 512 terms and 1,024 spellings. Empty, damaged, and double entries do not count. The words on the screen can come during the dictation. | done | Test; real model |
| Pieces during a dictation | A recording of more than 12 s has cuts at its pauses, each at the quietest tenth of a second. Cex transcribes the pieces while the user speaks, so only the last words are left at the end. | done | Test; real model; simulation |
| Text at the end | Cex starts with the last piece at a pause of 0.3 s and at the release of the key. This text is the result if nothing is audible after it and if the live words do not show more. [The rules](dictation.md#the-time-from-the-release-to-the-paste). | done | Test; real model; simulation |
| Question marks | A model can end a piece with a wrong question mark. If the audio fits into one piece, Cex then transcribes all of it again. The new text counts only if it has all words. | done | Test |
| Missed words | A speech model sometimes gives no text for a piece with clear speech, most often if the piece starts in the middle of a sentence. Cex then gives the model the 8 s before the piece too, and after that the two halves of the piece. If nothing helps, or if the text has clearly less than the live words, the live words are the result. | done | Test; simulation; the limit: measured with 1,760 recordings |
| Errors of the engine | Each piece has a second try. If it fails too, the dictation can still store the words of the other pieces and the live words. | done | Test |
| Nobody spoke | No text. The phrases that models invent for silence, such as "Thank you.", count only if there is speech. In loud noise a voice is not clear, so the model hears the recording too, but a short word does not count. | done | Test; real model; simulation: 6 of 240 recordings of real rooms without a speaker have a text, and most of these have a song in them |
| Words that nobody said | Models learned credits of subtitles from films: "Subtitles by the Amara.org community". Cex removes a credit at the end, in seven languages. Whisper and Qwen can also repeat the vocabulary, so a sentence with only a part of this list goes too. Parakeet does not do this, so its text stays as it is. | done | Test; these models: not run |
| Live words | From the main model, or from a second model if the main one cannot stream. "Streaming" makes the live words the result. | done | Test; real model, but without a second model |
| Long audio | In pieces of at most 28 to 45 s, which depends on the model. A cut is at the quietest place, and the last two pieces have about the same length. A dictation can run between two pieces. | done | Test; real model with 2 minutes |
| Times of the words | For annotations. | done | Real model |
| Ready after a pause | The model stays in the memory of the GPU for 3 minutes after a run, as in Hex 4. Without this, macOS removes it after one second, and the next run needs 25 ms more. A short run at the start of a recording brings it back. | done | Real model |
| Models without the fast decoder | The engine does all the work. A line in the log says so if it cannot use the spectrogram or the decoder of Cex. | done | Real model: Parakeet Unified uses both; other models: not run |

## Models

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Catalog | 22 speech models and the clean-up model, each with a fixed address, size, and SHA-256. `HF_ENDPOINT` selects another server for Hugging Face. | done | Test |
| Folders | The downloads of Cex, and the models of Hex. Cex never writes into the folder of Hex. The user can also select a file in another folder. | done | Test |
| Name, family, live words | From the header of the file, else from its name. A damaged header is not a problem. | done | Test with 20,000 damaged headers |
| First choice | The smallest Parakeet model, else the smallest Cohere model. The user must select each other model. | done | Test |
| Languages | The list for each model, and the control only if there is a choice. | done | Test |
| Text for a list | "English · Live", "14 langs": the languages, and "Live" for a model that writes the words while the user speaks. | done | Test |
| Download | One at a time. It continues at the same place after a stop, a crash, or a lost connection. The checksum is ready with the last byte. | done | Test with a server on this Mac; real servers: not run |
| Lost connection | If three requests in turn bring no new byte, the user sees the error. | done | Test |
| Checks of a download | HTTPS only, also after a redirect. The size, the checksum, and the free space of the disk must be right. A link in the place of the file has no effect. | done | Test; a disk that becomes full during a download: not run |
| Two programs | The second one shows "Waiting…" until the first one is ready. | done | Test |
| Receipts | A small file says that the checksum was right. Cex and Hex accept the receipts of each other. | done | Test |
| Trash | `Models::remove` moves a download of Cex to the Trash. It refuses the selected model, the target of a running download, a link, and each other file. | done | Test with a fake Trash; the real one: not run |
| Clean-up model | Cex unpacks the archive next to the old version, looks at each entry, and then exchanges the folders. | done | Test with good and hostile archives |

## Speed

A quiet Apple M5 Pro, macOS 27.3, Parakeet Unified 0.6B Q8_0. Each value is a median. Three values are for 2.5 s, 11.8 s, and
58.8 s of speech.

| What | Cex | Compared with |
| --- | --- | --- |
| `cex transcribe`, a new process | 43 / 53 / 136 ms | Hex 4: 67 / 79 / 165 ms |
| Largest memory of this process | 133 / 139 / 165 MB | Hex 4: 160 / 164 / 180 MB |
| From the last sound to the text in a dictation | 11 / 22 / 15 ms | in one piece: 100 ms for 58.8 s |
| Decoder | 0.7 / 2.8 / 12 ms | the engine alone: 5.2 / 21 / 93 ms |
| Decoder with a vocabulary of 82 terms | 1.6 / 6.9 / 29 ms | the engine alone: 12 / 51 / 217 ms |
| Load of the model in the app, with one run to warm it up | 60 to 100 ms | |
| 123 s of audio in pieces | 210 ms | |
| `cex transcribe --cpu` for 2.5 s and 11.8 s | 0.21 / 0.69 s | |
| Wake-ups of an app with a loaded model | 1 to 2 each second for 3 minutes after a run, and then about 0 | Hex 4: 330 each second, for 3 minutes |
| Memory of the engine | 155 MB during the work, 81 MB after some seconds, 45 MB without a model | |

The word error rate for 1,089 files of LibriSpeech is 1.817 %, and 1.812 % with a vocabulary of 82 terms. The engine alone has
the same words in each file. Blood Hex has 1.832 %.

## Small differences from the reference

- A dictation has more cuts. In a part of more than 12 s, a pause of 0.65 s makes a cut, and the necessary pause becomes shorter
  until it is 0.2 s at 24 s. In Hex 4 it is 0.48 s from 18 s on. The end of a long dictation comes earlier.
- Hex 4 cuts in the middle of a pause. The end of a sentence can be so soft that it is a part of the pause, so Cex cuts at the
  quietest place of the pause.
- If the model gives no text for a piece with speech, Hex 4 loses these words. Cex tries again ("Missed words").
- Hex 4 compares the level with fixed values. If the microphone is quiet, or if the last words are soft, it can take them for
  silence and lose them. Cex compares the level with the room and with the voice.
- In a loud room without a pause, Cex cuts the audio during the dictation. Hex 4 does this only at its end.
- The daemon and `cex transcribe` give the model 0.4 s of silence after the audio, as the dictation of both apps does. The daemon
  of Hex 4 does not. In 1,089 files of LibriSpeech, the marks of 310 texts are different. The last period is only in Hex 4 for
  140 texts, and only in Cex for 85. After the clean-up, 890 texts are equal, and the last mark is there in 992 texts of Hex 4
  and in 1,075 texts of Cex.
- A download continues after a lost connection without a click, and "Not enough disk space" comes before the download. In
  Hex 4 the download fails in both cases.
- After more than one change of the model, malloc of macOS 27 keeps about 40 MB of free memory for the process.

## Nobody tested

- A real microphone, a headset that comes or goes, the tap of other apps, and the sound of the player.
- Downloads from Hugging Face and GitHub.
- Each model except Parakeet Unified.
