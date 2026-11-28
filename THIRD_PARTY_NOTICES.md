# Third-party data

The word lists in `resources/dictionaries/` are derived from the sources
below. None of their text is shipped; the lists hold words with frequency
counts and casing decisions. How each list was built: `tools/dictionaries/`
and `docs/ARCHITECTURE.md`.

**The data files in `resources/dictionaries/` are adaptations of material under
CC BY-SA 4.0 and are licensed under CC BY-SA 4.0**
(https://creativecommons.org/licenses/by-sa/4.0/). They were changed from their
sources as described above. This covers those files only, not the program.

## FrequencyWords: word frequencies (English, German)

hermitdave/FrequencyWords, https://github.com/hermitdave/FrequencyWords,
`content/2018/en/en_full.txt` and `content/2018/de/de_full.txt`, derived
from OpenSubtitles. The project's code is under the MIT License; its content,
which is what's used here, is under CC BY-SA 4.0. Copyright (c) 2016 Hermit Dave

## Wikipedia: word counts (`de_DE_counts.bin`, `en_US_counts.bin`)

Counts of how often words occur in the German and English Wikipedia, from
`dewiki-2022-08-29.txt` and `enwiki-2023-04-13.txt` of
IlyaSemenov/wikipedia-word-frequency,
https://github.com/IlyaSemenov/wikipedia-word-frequency (MIT License, Copyright
(c) 2015 Ilya Semenov). Wikipedia's text is by its contributors, CC BY-SA
(https://de.wikipedia.org, https://en.wikipedia.org). The files hold hashes and
rounded counts, no text; `scripts/make_word_counts.ps1` makes them.

## Tatoeba: casing statistics (German, English)

Sentences from Tatoeba (https://tatoeba.org), German and English exports,
licensed under CC BY 2.0 FR (https://creativecommons.org/licenses/by/2.0/fr/).
Used only to count how each word is capitalized mid-sentence (and, for
English, whether a word appears in edited text at all); `de_DE.txt` and
`en_US.txt` contain those decisions, no sentences.

## german-nouns: German noun casing

gambolputty/german-nouns, https://github.com/gambolputty/german-nouns,
built from Wiktionary data, CC BY-SA 4.0
(https://creativecommons.org/licenses/by-sa/4.0/). Used for the original
noun capitalization in `de_DE.txt`, which the current list falls back to
where Tatoeba has too little evidence.

## stopwords-iso (German)

stopwords-iso/stopwords-de, https://github.com/stopwords-iso/stopwords-de,
MIT License, Copyright (c) 2016 Gene Diaz. Used to keep common function
words lowercase in the original German list.

## NameDatabases: English first names (`en_US_names.txt`)

smashew/NameDatabases, https://github.com/smashew/NameDatabases,
`NamesDatabases/first names/us.txt` (5,163 US first names), released into the
public domain under The Unlicense (https://unlicense.org; the repository's
LICENSE file, there since its first commit). `en_US_names.txt` holds the same
names, lowercased, each with a placeholder count.

## Made for this project

`de_DE_names.txt` (German first names), `*_abbreviations.txt`,
`*_contractions.txt`, `de_DE_noun_markers.txt` and `de_DE_s_stems.txt` were
compiled for this project; like the rest of the folder they are under
CC BY-SA 4.0.
