"""Adds the names in brands.txt to the word lists that don't know them yet.

Usage: python tools/dictionaries/add_brands.py [--dry-run]

Each name goes in with count 300 after the last line of the brand block
(the hand-added names with that count), so all brands stay together. A name
a list already has in any casing is left out of that list: a plain word in
it ("zoom", "slack") stays as it is.
"""
import io
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
LISTS = [os.path.join(ROOT, "resources", "dictionaries", name) for name in ("de_DE.txt", "en_US.txt")]
COUNT = "300"


def read_brands():
    names = []
    with io.open(os.path.join(HERE, "brands.txt"), encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if line and not line.startswith("#"):
                names.append(line)
    return names


def main():
    dry = "--dry-run" in sys.argv
    brands = read_brands()
    for path in LISTS:
        with io.open(path, encoding="utf-8", newline="") as f:
            text = f.read()
        newline = "\r\n" if "\r\n" in text else "\n"
        lines = text.split(newline)
        known = {line.split(" ")[0].lower() for line in lines if line}
        # The brand block's last line: the last hand-added name with count 300.
        last = max(i for i, line in enumerate(lines) if line.endswith(" " + COUNT))
        missing = [b for b in brands if b.lower() not in known]
        print(f"{os.path.basename(path)}: {len(missing)} added: {' '.join(missing)}")
        if dry or not missing:
            continue
        lines[last + 1:last + 1] = [f"{b} {COUNT}" for b in missing]
        with io.open(path, "w", encoding="utf-8", newline="") as f:
            f.write(newline.join(lines))


if __name__ == "__main__":
    main()
