"""Adds the names in brands.txt to the word lists that don't know them yet,
and the words in loanwords_de.txt to the German one.

Usage: python tools/dictionaries/add_brands.py [--dry-run]

Each name goes in with count 300 (a form of a rarer listed word with that
word's count) after the last line of the brand block
(the hand-added names with that count), so all brands stay together. A name
a list already has in any casing is left out of that list: a plain word in
it ("zoom", "slack") stays as it is. A name followed by a language code
("AMD de") goes into that language's list only.
"""
import io
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
LISTS = [("de_DE.txt", ("brands.txt", "loanwords_de.txt")), ("en_US.txt", ("brands.txt",))]
COUNT = "300"


def read_words(name, language):
    """One name per line in brands.txt (with an optional language code, for
    that list only), several per line in the others."""
    words = []
    with io.open(os.path.join(HERE, name), encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if line and not line.startswith("#"):
                if name != "brands.txt":
                    words.extend(line.split())
                    continue
                parts = line.split()
                if len(parts) == 1 or parts[1] == language:
                    words.append(parts[0])
    return words


def count_for(word, counts):
    """COUNT, but a form never outranks the listed word it is made from
    ("Feedbacks" and the rarer "Feedback"), or the plural would be offered
    for an unfinished singular."""
    bases = [counts[base] for base in (word.lower()[:-n] for n in (1, 2)) if base in counts
             and word.lower()[len(base):] in ("s", "n", "e", "en", "es")]
    return str(min([int(COUNT)] + bases))


def main():
    dry = "--dry-run" in sys.argv
    for name, sources in LISTS:
        path = os.path.join(ROOT, "resources", "dictionaries", name)
        brands = [word for source in sources for word in read_words(source, name[:2])]
        with io.open(path, encoding="utf-8", newline="") as f:
            text = f.read()
        newline = "\r\n" if "\r\n" in text else "\n"
        lines = text.split(newline)
        counts = {}
        for line in lines:
            if line:
                word, count = line.rsplit(" ", 1)
                counts[word.lower()] = max(int(count), counts.get(word.lower(), 0))
        # The brand block's last line: the last hand-added name with count 300.
        last = max(i for i, line in enumerate(lines) if line.endswith(" " + COUNT))
        missing = [b for b in brands if b.lower() not in counts]
        print(f"{os.path.basename(path)}: {len(missing)} added: {' '.join(missing)}")
        if dry or not missing:
            continue
        lines[last + 1:last + 1] = [f"{b} {count_for(b, counts)}" for b in missing]
        with io.open(path, "w", encoding="utf-8", newline="") as f:
            f.write(newline.join(lines))


if __name__ == "__main__":
    main()
