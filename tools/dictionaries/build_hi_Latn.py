"""Builds resources/dictionaries/hi_Latn.txt: Hindi written in Latin letters
("Hinglish"), words that are left as typed (SuggestionEngine::SetKeptWords).

    python tools/dictionaries/build_hi_Latn.py <folder with the Dakshina files>

Sources: the Hindi part of the Dakshina dataset (CC BY-SA 4.0),
hi.translit.sampled.train.tsv and hi.romanized.rejoined.dev.roman.txt, and
hinglish_extra.txt next to this script. The dataset's test sentences are not
used: they are for measuring.

A spelling goes in when two people wrote it or it stands in the sentences
twice. Left out: what the English list has as typed anyway, contractions
typed without their apostrophe, and a rare spelling that is a likely slip of
a common English word (LIKELY_SLIP below)."""
import collections
import pathlib
import re
import sys

HERE = pathlib.Path(__file__).parent
LISTS = HERE.parent.parent / "resources" / "dictionaries"
COMMON_ENGLISH = 3000  # a slip of one of so many commonest words ...
LIKELY_SLIP = 12       # ... needs this many uses to count as Hindi
WORD = re.compile(r"[a-z]{2,}")


def lines(path):
    return path.read_text(encoding="utf-8").splitlines()


def slips(word):
    """Two letters swapped, one left out, one doubled."""
    for i in range(len(word)):
        yield word[:i] + word[i + 1:]
        yield word[:i + 1] + word[i:]
        if i + 1 < len(word):
            yield word[:i] + word[i + 1] + word[i] + word[i + 2:]


def main():
    source = pathlib.Path(sys.argv[1])
    uses = collections.Counter()
    for line in lines(source / "hi.translit.sampled.train.tsv"):
        _, latin, people = line.split("\t")
        if WORD.fullmatch(latin):
            uses[latin] += int(people)
    for line in lines(source / "hi.romanized.rejoined.dev.roman.txt"):
        uses.update(WORD.findall(line.lower()))

    english = [line.split()[0] for line in lines(LISTS / "en_US.txt") if line and not line.startswith("#")]
    small = {word for word in english if word == word.lower()}
    slip = {s for word in english[:COMMON_ENGLISH] if len(word) >= 3 for s in slips(word.lower())}
    contractions = {re.split(r"[\s=]", line)[0].lower() for line in lines(LISTS / "en_US_contractions.txt") if line and not line.startswith("#")}

    words = {word for word, count in uses.items() if count >= (LIKELY_SLIP if word in slip else 2)}
    extra = {word for line in lines(HERE / "hinglish_extra.txt") if not line.startswith("#") for word in line.split()}
    words = {word for word in words | extra if len(word) >= 2 and word not in small and word not in contractions}
    out = LISTS / "hi_Latn.txt"
    out.write_text("# Hindi in Latin letters, left as typed. Made by tools/dictionaries/build_hi_Latn.py.\n" +
                   "\n".join(sorted(words)) + "\n", encoding="utf-8", newline="\n")
    print(f"{len(words)} words, {out.stat().st_size // 1024} KB")


if __name__ == "__main__":
    main()
