"""Finds forms of German nouns the word list lacks and writes them, with their
counts, to nouns_de.txt (add_verbs.py puts them into the list).

Usage: python tools/dictionaries/find_nouns_de.py WIKIPEDIA_COUNTS DICTIONARY

The list comes from film subtitles: it has "Forum", but not "Foren", so
"Foren" was corrected to "Formen". The inputs are those of find_verbs_de.py,
and a form has to pass the same two questions: Wikipedia uses it often
enough, and it isn't one slip away from a far more common word.

A form belongs to a noun if the list has the noun with a capital, the free
spelling dictionary has the form with a capital, and one of the endings
below makes one from the other. Left to the rules of the engine
(GermanRules::FormOf): genitives on -s, and the plurals of -ung, -ion, -heit
and the like.
"""
import io
import os
import sys

from find_verbs_de import COUNTS, HERE, LISTS, one_slip, read_counts, read_words, takes_the_slip

MIN_COUNT = 20
MIN_COUNT_LONG = 5
LONG_WORD = 10
# How rare the noun may be in the list.
MIN_NOUN_COUNT = 5
# Singular ending, plural endings. The first group is Latin, Greek and
# Italian, where the ending is exchanged; the empty one is added to.
PLURALS = [
    ("um", ("en", "a")), ("us", ("en", "i", "ora", "era")), ("a", ("en", "ata")),
    ("is", ("en", "ides")), ("on", ("a", "en")), ("os", ("en",)), ("o", ("en", "i")),
    ("ex", ("izes",)), ("ix", ("izes",)), ("as", ("anten",)), ("e", ("i",)), ("in", ("innen",)),
    ("nis", ("nisse", "nissen")), ("", ("e", "en", "n", "er", "ern", "se", "sen")),
]
RULE_PLURALS = ("ungen", "ionen", "t\u00e4ten", "heiten", "keiten", "schaften")
UMLAUTS = {"a": "\u00e4", "o": "\u00f6", "u": "\u00fc"}


def with_umlaut(word):
    """The word with the last a, o or u of it changed ("Baum", "B\u00e4um")."""
    for i in range(len(word) - 1, -1, -1):
        if word[i] in UMLAUTS:
            i = i - 1 if word[i] == "u" and i > 0 and word[i - 1] == "a" else i
            return word[:i] + UMLAUTS[word[i]] + word[i + 1:]
    return None


def plurals_of(noun):
    forms = set()
    for singular, plurals in PLURALS:
        if noun.endswith(singular) and len(noun) - len(singular) >= 2:
            stem = noun[:len(noun) - len(singular)]
            forms.update(stem + plural for plural in plurals)
    changed = with_umlaut(noun)
    if changed:
        forms.update(changed + plural for plural in ("", "e", "en", "n", "er", "ern"))
    return forms


def main():
    wiki = read_counts(sys.argv[1])
    with io.open(sys.argv[2], encoding="utf-8") as f:
        dictionary = {line.strip() for line in f}
    known = read_counts(os.path.join(LISTS, "de_DE.txt"))
    other = set()
    for name in ("en_US.txt", "es_ES.txt", "de_DE_names.txt", "en_US_names.txt"):
        other |= read_words(os.path.join(LISTS, name))
    nouns = {}
    with io.open(os.path.join(LISTS, "de_DE.txt"), encoding="utf-8") as f:
        for line in f:
            word, _, count = line.strip().rpartition(" ")
            if word[1:].islower() and word[0].isupper() and word in dictionary and int(count) >= MIN_NOUN_COUNT:
                nouns[word.lower()] = max(int(count), nouns.get(word.lower(), 0))

    nouns_of = {}
    for noun in nouns:
        for form in plurals_of(noun):
            capital = form[:1].upper() + form[1:]
            if form.endswith(RULE_PLURALS):
                continue
            if form not in known and form not in other and len(form) >= 4 and capital in dictionary:
                nouns_of.setdefault(form, set()).add(noun)

    found, left_out = [], []
    for form, singulars in nouns_of.items():
        count = wiki.get(form, 0)
        if count < (MIN_COUNT_LONG if len(form) >= LONG_WORD else MIN_COUNT):
            continue
        same_noun = set(singulars).union(*(plurals_of(noun) for noun in singulars))
        if any(takes_the_slip(word, count, known, wiki) for word in one_slip(form) - same_noun):
            left_out.append(form)
            continue
        own = next(own for limit, own in COUNTS if limit is None or count < limit)
        # Never above the noun itself: a slip of "Forum" isn't "Foren".
        found.append((form[:1].upper() + form[1:], max(1, min(own, max(nouns[noun] for noun in singulars) // 2))))

    path = os.path.join(HERE, "nouns_de.txt")
    with io.open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("# Forms of German nouns the subtitle-based word list lacked, with their counts\n"
                "# for the list. Written by find_nouns_de.py, put into the list by add_verbs.py;\n"
                "# additions by hand go into nouns_de_extra.txt.\n")
        for form, count in sorted(found):
            f.write("%s %d\n" % (form, count))
    print("%d forms, %d left out next to a far more common word" % (len(found), len(left_out)))
    print("left out:", " ".join(sorted(left_out)))


if __name__ == "__main__":
    main()
