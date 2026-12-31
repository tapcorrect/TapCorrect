"""Puts the verb forms of verbs_de.txt and verbs_de_extra.txt and the noun
forms of nouns_de.txt and nouns_de_extra.txt into the German list. A form the
list has already, in any casing, stays as it is there.

Usage: python tools/dictionaries/add_verbs.py [--dry-run]

Each goes behind the last word with its count, so the list keeps its order,
the most frequent first.
"""
import io
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
LIST = os.path.join(os.path.dirname(os.path.dirname(HERE)), "resources", "dictionaries", "de_DE.txt")


def main():
    forms = {}
    for name in ("verbs_de.txt", "verbs_de_extra.txt", "nouns_de.txt", "nouns_de_extra.txt"):
        with io.open(os.path.join(HERE, name), encoding="utf-8") as f:
            for line in f:
                if line.strip() and not line.startswith("#"):
                    word, count = line.split()
                    forms.setdefault(word, int(count))
    with io.open(LIST, encoding="utf-8", newline="") as f:
        text = f.read()
    newline = "\r\n" if "\r\n" in text else "\n"
    lines = text.split(newline)
    known, last = set(), {}
    for i, line in enumerate(lines):
        if line:
            word, count = line.rsplit(" ", 1)
            known.add(word.lower())
            last[int(count)] = i
    missing = {}
    for word in sorted(forms):
        if word.lower() not in known:
            missing.setdefault(forms[word], []).append(word)
    print("%d forms added" % sum(len(words) for words in missing.values()))
    if "--dry-run" in sys.argv:
        return
    # From the end, so the places before stay right.
    for count in sorted(missing, key=lambda count: -last[count]):
        lines[last[count] + 1:last[count] + 1] = ["%s %d" % (word, count) for word in missing[count]]
    with io.open(LIST, "w", encoding="utf-8", newline="") as f:
        f.write(newline.join(lines))


if __name__ == "__main__":
    main()
