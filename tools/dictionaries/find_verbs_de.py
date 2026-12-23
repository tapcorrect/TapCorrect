"""Finds German verb forms the word list lacks and writes them, with their
counts, to verbs_de.txt (add_verbs.py puts them into the list).

Usage: python tools/dictionaries/find_verbs_de.py WIKIPEDIA_COUNTS DICTIONARY

The list comes from film subtitles, where people talk in the present tense:
"sicherte", "gliedert" or "fragmentieren" hardly occur, so a slip in them
couldn't be corrected.

WIKIPEDIA_COUNTS: "word count" per line, lower case (the same file the word
counts are made from). DICTIONARY: one word per line with its casing, the
free spelling dictionary igerman98 (Debian/Ubuntu package wngerman). It only
decides what is a word: a form counts as a verb's if the dictionary has the
infinitive in lower case and its present participle.

A form goes in if
- Wikipedia uses it often enough (kept rarer for long words, which are hardly
  a slip of something else),
- no other list has it (English "lost", Spanish, names), and
- it isn't one slip away from a far more common word: with "hetzt" in the
  list a slip of "jetzt" would stand. Only far more common ones count, or
  real words like "bebaut" (next to "gebaut") would go on being "corrected".
"""
import io
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
LISTS = os.path.join(ROOT, "resources", "dictionaries")

MIN_COUNT = 20
MIN_COUNT_LONG = 5
LONG_WORD = 10
# A neighbour this much more common in Wikipedia takes the slip: an everyday
# word (by its count in the list) sooner than another.
NEIGHBOUR_RATIO_EVERYDAY = 50
NEIGHBOUR_RATIO = 200
EVERYDAY_LIST_COUNT = 20000
NEIGHBOUR_LIST_COUNT = 200
LETTERS = "abcdefghijklmnopqrstuvwxyz\u00e4\u00f6\u00fc\u00df"
# Wikipedia count up to, count in the list: a little under what the forms
# already in the list have there.
COUNTS = [(30, 20), (100, 30), (300, 45), (1000, 70), (None, 100)]
# The present, the past, participle endings: what may stand one letter from
# a form without being another word.
ENDINGS = "e st est t et te test ten tet ete etest eten etet end ende enden endes ender n en".split()


def read_counts(path):
    counts = {}
    with io.open(path, encoding="utf-8") as f:
        for line in f:
            word, _, count = line.strip().rpartition(" ")
            if word:
                counts[word.lower()] = counts.get(word.lower(), 0) + int(count)
    return counts


def read_words(path):
    with io.open(path, encoding="utf-8") as f:
        return {line.split()[0].lower() for line in f if line.strip()}


def stem_of(infinitive):
    return infinitive[:-1] if re.search("e[rl]n$", infinitive) else infinitive[:-2]


def one_slip(word):
    words = set()
    for i in range(len(word) + 1):
        left, right = word[:i], word[i:]
        if right:
            words.add(left + right[1:])
            words.update(left + c + right[1:] for c in LETTERS)
        if len(right) > 1:
            words.add(left + right[1] + right[0] + right[2:])
        words.update(left + c + right for c in LETTERS)
    return words


def takes_the_slip(word, count, known, wiki):
    """Whether a slip gives this word sooner than a form with this count."""
    often = known.get(word, 0)
    ratio = NEIGHBOUR_RATIO_EVERYDAY if often >= EVERYDAY_LIST_COUNT else NEIGHBOUR_RATIO
    return often >= NEIGHBOUR_LIST_COUNT and wiki.get(word, 0) >= ratio * count


def main():
    wiki = read_counts(sys.argv[1])
    with io.open(sys.argv[2], encoding="utf-8") as f:
        dictionary = {line.strip() for line in f}
    known = read_counts(os.path.join(LISTS, "de_DE.txt"))
    other = set()
    for name in ("en_US.txt", "es_ES.txt", "de_DE_names.txt", "en_US_names.txt"):
        other |= read_words(os.path.join(LISTS, name))
    prefixes = sorted(read_words(os.path.join(LISTS, "de_DE_verb_prefixes.txt")))

    def main_forms(infinitive):
        stem = stem_of(infinitive)
        forms = {infinitive, "ge" + stem + "t", "ge" + stem + "et", "ge" + infinitive}
        forms |= {stem + ending for ending in ("t", "et", "te", "ete", "ten", "eten")}
        for prefix in prefixes:
            if infinitive.startswith(prefix) and len(infinitive) - len(prefix) >= 5:
                tail, rest = stem[len(prefix):], infinitive[len(prefix):]
                forms |= {prefix + "ge" + tail + "t", prefix + "ge" + tail + "et", prefix + "ge" + rest, prefix + "zu" + rest}
        return forms & dictionary

    def all_forms(infinitive):
        forms = {stem_of(infinitive) + ending for ending in ENDINGS}
        for form in main_forms(infinitive):
            forms |= {form + ending for ending in ("", "e", "en", "er", "es", "em", "d")}
        return forms

    verbs_of = {}
    for word in dictionary:
        if re.fullmatch("[%s]+(en|ern|eln)" % LETTERS, word) and word + "d" in dictionary:
            for form in main_forms(word):
                verbs_of.setdefault(form, []).append(word)

    found, left_out = [], 0
    for form, verbs in verbs_of.items():
        count = wiki.get(form, 0)
        if form in known or form in other or len(form) < 4:
            continue
        if count < (MIN_COUNT_LONG if len(form) >= LONG_WORD else MIN_COUNT):
            continue
        same_verb = set().union(*(all_forms(verb) for verb in verbs))
        if any(takes_the_slip(word, count, known, wiki) for word in one_slip(form) - same_verb):
            left_out += 1
            continue
        own = next(own for limit, own in COUNTS if limit is None or count < limit)
        # A form never outranks its infinitive in the list: a slip of
        # "minimieren" isn't "minimierten".
        infinitives = [known[verb] for verb in verbs if verb in known and verb != form]
        if infinitives:
            own = max(1, min(own, max(infinitives) // 2))
        found.append((form, own))

    path = os.path.join(HERE, "verbs_de.txt")
    with io.open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("# German verb forms the subtitle-based word list lacked, with their counts for\n"
                "# the list. Written by find_verbs_de.py, put into the list by add_verbs.py;\n"
                "# additions by hand go into verbs_de_extra.txt.\n")
        for form, count in sorted(found):
            f.write("%s %d\n" % (form, count))
    print("%d forms, %d left out next to a far more common word" % (len(found), left_out))


if __name__ == "__main__":
    main()
