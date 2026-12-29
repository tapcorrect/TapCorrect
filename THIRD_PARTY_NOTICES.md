# Third-party data

The word lists in `resources/dictionaries/` are derived from the sources
below. None of their text is shipped; the lists hold words with frequency
counts and casing decisions. How each list was built: `tools/dictionaries/`
and `docs/ARCHITECTURE.md`.

**The data files in `resources/dictionaries/` are adaptations of material under
CC BY-SA 4.0 and are licensed under CC BY-SA 4.0**
(https://creativecommons.org/licenses/by-sa/4.0/). They were changed from their
sources as described above. This covers those files only, not the program.

## FrequencyWords: word frequencies (every language)

hermitdave/FrequencyWords, https://github.com/hermitdave/FrequencyWords,
the files `content/2018/<language>/<language>_full.txt` for `en`, `de`, `es`,
`it`, `pt`, `pt_br`, `nl`, `fr`, `pl`, `sv`, `uk`, `ru`, `id`,
`tr`, `cs`, `ro`, `el`, `he`, `ar`, `da` and `no` (Norwegian), derived from OpenSubtitles. The project's code
is under the MIT License; its content, which is what's used here, is under
CC BY-SA 4.0. Copyright (c) 2016 Hermit Dave

## Wikipedia: word counts (`*_counts.bin`)

Counts of how often words occur in the Wikipedia of each language, from
`enwiki-2023-04-13.txt` and the 2022-08 lists `dewiki`, `eswiki`, `itwiki`,
`ptwiki`, `nlwiki`, `frwiki`, `plwiki`, `svwiki`, `ukwiki`, `ruwiki` and `arwiki` of IlyaSemenov/wikipedia-word-frequency,
https://github.com/IlyaSemenov/wikipedia-word-frequency (MIT License, Copyright
(c) 2015 Ilya Semenov). Wikipedia's text is by its contributors, CC BY-SA
(https://www.wikipedia.org, one address per language such as
https://de.wikipedia.org).
The files hold hashes and rounded counts, no text; `scripts/make_word_counts.ps1`
makes them. For every language but English and German the counts also decide
which spellings its word list leaves out or adds
(`tools/dictionaries/build_<language>.pl`). The frequencies in `uk_UA.txt` mix
Wikipedia's counts with those of FrequencyWords and Tatoeba, and words only
Wikipedia has are in the list too.

There are no such counts for Indonesian, Turkish, Czech, Romanian, Greek,
Hebrew, Danish and Norwegian: their `_counts.bin` files are made from the
FrequencyWords files (above) and Tatoeba sentences (below). The Norwegian list
also uses the Danish FrequencyWords file and Tatoeba sentences, to leave Danish
words out and as evidence for the capitals of names.

## Tatoeba: casing statistics (every language)

Sentences from Tatoeba (https://tatoeba.org), the exports of each language,
licensed under CC BY 2.0 FR (https://creativecommons.org/licenses/by/2.0/fr/).
Used only to count how each word is capitalized mid-sentence and, depending on
the language, whether a word appears in edited text at all and which of two
spellings with and without an accent it uses. The word and names lists contain
those decisions, no sentences.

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

## Dakshina: Hindi in Latin letters (`hi_Latn.txt`)

The Hindi part of the Dakshina dataset by Google Research,
https://github.com/google-research-datasets/dakshina, licensed under
CC BY-SA 4.0. `hi_Latn.txt` holds spellings from its romanization lexicon and
its romanized sentences, lowercased, without the words the English list has,
and the words of `tools/dictionaries/hinglish_extra.txt`, which were compiled
for this project. No sentences are shipped.

## Made for this project

`de_DE_names.txt` (German first names), `*_abbreviations.txt`,
`*_contractions.txt`, `*_shortcuts.txt`, `de_DE_noun_markers.txt` and `de_DE_s_stems.txt` were
compiled for this project; like the rest of the folder they are under
CC BY-SA 4.0.
