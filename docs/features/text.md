# Text, clean-up, and vocabulary

The modules `src/text` and `src/cleanup`. They change the words of the speech model into the text that the app pastes.
`src/dictation` calls them after the release of the key.

"Test" means `make test-text` or `make test-cleanup`. "Compared" means that the source of the reference ran on the same
random inputs and gave the same results. See "Comparison with the reference" for the numbers.

## Order of the steps

1. The mode for the app or the website.
2. Repair of the UTF-8, and no space at the ends.
3. The clean-up model.
4. Spaces, sentences, and the replacements with the terms of the vocabulary.
5. Continuation of the last dictation, or a capital letter.
6. The stop phrase goes away. "Scratch that" ends the pipeline here.
7. Snippets, spoken commands, spoken quotes, and spoken symbols.
8. Names on the screen, the period in chat apps, and the text before the caret.
9. Labs: spoken formatting, filler words, technical words, the period at the end, and the signature.
10. The replacements and the style of the mode, and the personal commands.
11. The script of the user (`src/scripting`). The history gets the text of this step. Then the text of the clipboard goes into it.

## Text

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Spaces | One space between two words, and no space next to a line break. | done | Test, compared |
| Sentences | A capital after ". ", "? ", and "! ", but not after "e.g." or "v1.". The first word stays if it is a name, a path, or code. | done | Test, compared |
| Double words | "the the" becomes "the", for eight small words. | done | Test, compared |
| Replacements | The leftmost and longest match wins, then the first rule. Case does not matter in any script. Whole words, or parts of words with `~`. | done | Test, compared |
| Terms | A term writes itself in its own case, and each of its sounds becomes the term. | done | Test, compared |
| Snippets | A trigger alone becomes exactly the snippet. In a sentence, only the trigger changes. Case does not matter in any script. The snippets run one after the other, so the text of one can contain the trigger of the next one. | done | Test, compared |
| Spoken commands | "new line", "new paragraph", "open quote", "close quote", "quote … unquote", also in Spanish with and without accents. "Newline" only alone. | done | Test, compared |
| "Scratch that" | Also "undo last dictation". The app undoes the last paste. | done | Test; the undo: module `paste` |
| Spoken quotes | Only "quote … unquote" with 1 to 12 words, if the commands are off and the clean-up is on. | done | Test, compared |
| Spoken symbols | "hashtag", "at sign", "underscore", "hyphen", "slash", "comma", "semicolon", "colon", and the Spanish words. | done | Test, compared |
| Continuation of a dictation | If the user did nothing since the last paste, the text gets a space and the correct case. | done | Test, compared |
| Continuation at the caret | The same with the text before the caret. No space between Chinese or Japanese characters. | done | Test, compared |
| Chat apps | Messages, Slack, Discord, Telegram, and WhatsApp: no period after one short sentence. | done | Test, compared |
| Filler words | "Um", "uh", and 11 more. The next word gets the capital, and the mark stays. | done | Test, compared |
| Technical words | 47 names such as "GitHub" and "Node.js", but not in addresses. | done | Test, compared |
| Period at the end | Goes away after one sentence, but not after "etc." or one letter. | done | Test, compared |
| Signature | On the same line or on a new line, at most 200 bytes, and not two times. | done | Test, compared |
| Styles | Verbatim, polished, casual (small first letter, no period), and notes (a list from lines, ";", and "bullet point"). | done | Test, compared |
| CJK spacing | A space between Chinese, Japanese, or Korean text and Latin words or numbers. Addresses stay. | done | Test, compared |
| Personal commands | If the text is exactly the trigger, the text of the command replaces it. Nothing runs. | done | Test, compared |
| Clipboard phrase | "paste clipboard" becomes the quoted text of the clipboard, at most 16 KB. The app reads the clipboard only after this phrase. | done | Test, compared |
| Return after the paste | For the apps in the settings and for modes with "send". Some apps have two ids. | done | Test, compared |
| Modes | An exact host wins, then the longest parent domain, an app (name, id, or part of an id), and the global mode. | done | Test, compared |
| Stop phrase, live | The phrase must be at the end of two live texts in a row, or of one text before 0.4 s of silence. | done | Test, compared |
| Stop phrase, final | The phrase and the comma or dash before it go away, but only if the live text had it. Case, marks, and apostrophes do not matter. | done | Test, compared |
| Stop phrase of the user | At least two words and six letters. The settings do not accept a shorter one. | done | Test, compared |

## Clean-up

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Policy | Only English texts: from the language of the mode or of the settings, or from a model that knows only English. Not for numbers alone, and not for the verbatim style. | done | Test |
| Model | CleanupTaggerV3 with CoreML on the CPU. If the folder has only the package, macOS compiles it one time into `cache/` of the data folder. | done | Test with `CEX_CLEANUP_MODEL=FOLDER` |
| Tokenizer | The byte pairs of `tokenizer.json`. A compact copy of 0.4 MB in `cache/` is mapped into memory. | done | Test, compared |
| Long texts | Windows of at most 512 tokens with 16 common words. | done | Test, compared |
| Speech model | The tokens `<asr:parakeet>` or `<asr:qwen3>`, and `<style:prose>` or `<style:casual>`. | done | Compared |
| Deletions | Fillers, restarts, and corrections, if the probability is high enough. | done | Test, compared |
| Safety | "Not", code, numbers, a quote after "like", and a repetition for effect stay. Only a clear correction or an exact repetition can remove them. A deletion never removes the whole text. | done | Test, compared |
| Numbers | Digits, money, percent, ordinals, clock times, and "50k". | done | Test, compared |
| Units | Lengths, weights, times, data sizes, frequencies, power, and temperatures. | done | Test, compared |
| E-mail, web addresses, code | "john at foo dot com", "foo dot com slash docs", "dash dash dry dash run", and "use state". | done | Test, compared |
| Marks and case | The model can add, change, and remove a mark, or change the case of a word. Names and code stay. | done | Test, compared |
| Last pass | "at 1430", "alex.smith at example dot com", "main dot rs", "version two dot one", and the correct name in an address. | done | Test, compared |
| Time limit | 100 ms and 250 ms for each window, at most 1 s. After that, the app pastes the text without a change. | done | By hand with 42,000 words: the text came back after 1.01 s |
| Cancel | The text comes back at once and without a change. | done | Test with the real model; by hand during a run: 2 ms |
| Load | In the background. A second load of the same folder does nothing. An error is only in the log, and the texts stay as they are. | done | Test |

## Vocabulary

| Feature | How it behaves (short) | State | Checked with |
| --- | --- | --- | --- |
| Terms | Up to 500 terms with 16 sounds. Doubles go away. | done | Test, compared |
| Terms and replacements | Each term is also a rule for the text. If the user has the same rule, it goes away when the terms change. | done | Test; 5 recordings with and without rules and terms: the same texts as Hex 4 |
| CSV and `.hexwords` | Import and export. The first line of a CSV file can be a header. | done | Test; CSV: compared |
| Names on the screen | Up to 48 names such as "DotScope", "hex_dsp", and "Parakeet" from the text of the window. | done | Test, compared |
| Correct names | "dot scope" becomes "DotScope", and "Parakit" becomes "Parakeet". | done | Test, compared |
| Vocabulary of the speech model | The results of the replacements, the terms, and the names on the screen, at most 320. | done | Test, compared |
| Corrections of the user | Finds one or two words that the user changed after the paste, if they sound almost the same and no rule has them. | done | Test, compared |

## Comparison with the reference

A small translator runs the Blood source of the reference in JavaScript, with the same scores of the model. The tool is not
a part of this repository.

| What | Inputs | Differences |
| --- | --- | --- |
| Clean-up with the real model | 162,309 texts | 0 |
| Clean-up with random scores, so that each rule of the decoder runs | 232,618 texts | 8, all in the list below |
| Last pass of the clean-up alone, with texts made for it | 100,000 texts | 525, all in the list below |
| Whole text pipeline with random settings, modes, and places | 640,000 dictations | 341, all in the list below |
| Single functions: hosts, modes, stop phrase, CSV, terms, names, corrections | 142,057 calls | 77, all in the list below |
| Text pipeline against the source of Hex 4 beta.23 | 200,000 dictations | 97, all in the list below |
| Single functions against beta.23 | 140,000 calls | 94, all in the list below |

## Speed and memory

On an Apple M5 Pro with macOS 27.3. The clean-up was not measured on macOS 15.

| What | Result |
| --- | --- |
| Text pipeline, 60 words, settings of a new user | 4.4 µs, 5 allocations |
| The same with 40 terms, 25 names on the screen, and all steps on | 24 µs, 102 allocations |
| The same with 500 terms | 48 µs, or 88 µs if all terms start with the same letter |
| The same with 5,000 replacements and 450 terms, while other programs used all processors | 0.34 to 0.42 ms |
| Clean-up of 21 words | 2.6 to 3.5 ms, of which 0.06 ms are on the main thread |
| Clean-up of 63 words, and of 840 words | 4 to 6 ms, and 48 to 85 ms |
| Load of the clean-up | 31 to 55 ms in the background, 3.7 MB of memory |
| First load after an update of Cex or macOS | 0.2 to 0.5 s, and 35 MB until the next start, because macOS prepares the model in the app |
| First load of a new package | 6 s, because macOS compiles it |
| Disk, without the model | 0.4 MB for the tokenizer. macOS keeps 122 MB in its cache for the app, the same as for the reference |

## Small differences from the reference

- After a comma, a name such as "GitHub" keeps its capital. The reference writes "gitHub".
- After a filler word goes away, there is only one period. The reference can write "Home..".
- A spoken quote at the start of a dictation keeps the space before it.
- Each clipboard phrase in a text changes. The reference changes at most four. "_" next to the phrase belongs to a word.
- A period that goes away at the end does not take the line break at the start with it.
- Digits of all scripts and fractions protect a word from a deletion. The reference knows only 0 to 9.
- A mark alone before a number stays, and the number stays too, as in "[ 1" and "’ 5". The reference deletes one of them. A dash
  alone at the start of a text also stays.
- The last pass also changes a time or an address next to a bracket or a quote, as in "at (1430)". It does not change an
  address after "mailto:".
- A number that does not fit into 64 bits stays in words.
- A text that ends with a fraction after a word, as in "nine½", gets no period. The reference writes one.
- The language of a mode counts for the clean-up. The reference reads only the language of the settings.
- A term goes to the speech model also if a replacement has the same words, or if one of its sounds is empty. "Σ" and "ς" are
  one letter there, and "İ" is not equal to "i" in a correction.
- The model gets each text in its exact length. The reference fills it to 16, 32, 64, … tokens. The texts are the same.
