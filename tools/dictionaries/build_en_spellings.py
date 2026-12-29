"""Builds resources/dictionaries/en_US_spellings.txt: words American and
British English spell differently, one "american british" pair per line.

    python tools/dictionaries/build_en_spellings.py

The only source is resources/dictionaries/en_US.txt: a pair counts only when
both spellings are in that list. Candidates come from the regular differences
(-or/-our, -ize/-ise, -yze/-yse, -er/-re, one or two l, -og/-ogue, -ense/-ence,
ae and oe) and a short hand list. A pattern alone is not enough ("four" is no
"for", "size" no "sise"), so most groups work from a list of stems and the
endings that keep the difference, and -ize from the exceptions.

Left out on purpose, because the two are different words or one of them is
ambiguous in either country: tire/tyre, curb/kerb, story/storey,
program/programme, check/cheque, practice/practise, license/licence,
meter/metre, draft/draught, disk/disc, dialog/dialogue, analog/analogue,
analyses and paralyses (also plural nouns), rigor ("rigor mortis"),
and spellings both countries use (ax/axe, judgment/judgement,
archaeology, curtsy, aesthetic, ameba, encyclopedia, fetus, likable, sizable,
specialty, donut, yogurt, whiskey)."""
import pathlib
import re

LISTS = pathlib.Path(__file__).parent.parent.parent / "resources" / "dictionaries"

PREFIXES = ["", "un", "dis", "re", "mis", "mal", "over", "under", "multi", "out",
            "in", "im", "pre", "de", "en", "non", "semi", "anti", "bi", "tri",
            "co", "self", "tech", "water", "sea", "be"]

# -or / -our. No -ous, -ary, -ific, -ation: British drops the u there too
# ("humorous", "honorary", "honorific", "coloration").
OUR_STEMS = ("arbor ardor armor behavior candor clamor color demeanor enamor endeavor "
             "favor fervor flavor harbor honor humor labor neighbor odor parlor rancor "
             "rumor savior savor splendor succor tumor valor vapor vigor").split()
OUR_ENDINGS = ["", "s", "ed", "ing", "ings", "er", "ers", "able", "ably", "al", "ally",
               "ful", "fully", "less", "lessly", "ite", "ites", "itism", "hood",
               "hoods", "ly", "liness", "y", "ies", "some", "blind", "fulness"]

# A single l in American, a double l in British, before these endings.
L_STEMS = ("apparel barrel bevel bushel cancel carol channel chisel counsel councilor "
           "cruel cudgel dial drivel duel enamel equal fuel funnel gambol gavel gravel "
           "grovel initial jewel kennel label level libel marshal marvel model panel "
           "parcel pedal pencil peril pummel quarrel ravel revel rival shovel shrivel "
           "signal snivel spiral stencil swivel tassel tinsel total towel trammel travel "
           "trowel tunnel weasel yodel").split()
L_ENDINGS = ["ed", "ing", "ings", "er", "ers", "or", "ors", "ous", "ously", "est"]
L_PREFIXES = PREFIXES + ["refu", "inter"]

# -er / -re: stem without the ending.
RE_STEMS = ("accout amphithea caliber cent centimet epicent fib goit kilomet lackluster "
            "lit lust meag millimet mit och reconnoit sab sepulch somb spect theat").split()

# Words with "iz" that stay with z, or whose -ise twin is another word
# ("prize", "seize"), by the end of the stem; "size" and its compounds apart,
# so that "emphasize" is not caught.
Z_STEMS = "priz seiz capsiz maiz baiz assiz friz whiz quiz wiz".split()
SIZE = re.compile(r"(re|over|out|under|down|super|mid|king|queen|full|life|pint|fun|bite)?-?siz")
# British "tranquillise" doubles the l, so a plain s is no twin of it.
OTHER_CHANGE = ("tranquiliz",)
# Stems both countries spell with s: a "z" form in the list is a misspelling.
S_ALWAYS = ("advertis surpris exercis compromis advis revis supervis devis despis "
            "televis improvis franchis merchandis enterpris disguis premis "
            "compris excis incis circumcis chastis demis appris aris ris wis "
            "promis paradis cruis bruis nois rais prais").split()
IZE_ENDING = re.compile(
    r"iz(e|es|ed|ing|ingly|er|ers|able|ably|ation|ations|ational|ationally|ement|ements)('s)?$")
YZE_ENDING = re.compile(r"yz(e|es|ed|ing|er|ers|able)('s)?$")
# Also a noun's plural with s, so the two are not one word twice.
ALSO_NOUNS = {"analyzes", "paralyzes", "catalyzes"}

# Whole words: (american, british, endings added to both).
HAND = [
    ("gray", "grey", ["", "s", "ed", "er", "est", "ing", "ish", "ness"]),
    ("airplane", "aeroplane", ["", "s"]),
    ("aluminum", "aluminium", [""]),
    ("artifact", "artefact", ["", "s"]),
    ("carburetor", "carburettor", ["", "s"]),
    ("cesarean", "caesarean", ["", "s"]),
    ("chili", "chilli", ["", "es"]),
    ("cozy", "cosy", [""]),
    ("cozier", "cosier", [""]),
    ("coziest", "cosiest", [""]),
    ("cozily", "cosily", [""]),
    ("coziness", "cosiness", [""]),
    ("maneuver", "manoeuvre", ["", "s"]),
    ("maneuvered", "manoeuvred", [""]),
    ("maneuvering", "manoeuvring", [""]),
    ("maneuverable", "manoeuvrable", [""]),
    ("maneuverability", "manoeuvrability", [""]),
    ("mold", "mould", ["", "s", "ed", "ing", "ings", "y", "er"]),
    ("molt", "moult", ["", "s", "ed", "ing"]),
    ("mollusk", "mollusc", ["", "s"]),
    ("mustache", "moustache", ["", "s", "d"]),
    ("pajama", "pyjama", ["", "s"]),
    ("plow", "plough", ["", "s", "ed", "ing", "man", "men"]),
    ("skeptic", "sceptic", ["", "s", "al", "ally", "ism"]),
    ("smolder", "smoulder", ["", "s", "ed", "ing"]),
    ("sulfur", "sulphur", ["", "ic", "ous"]),
    ("sulfate", "sulphate", ["", "s"]),
    ("sulfide", "sulphide", ["", "s"]),
    ("tidbit", "titbit", ["", "s"]),
    ("tranquility", "tranquillity", [""]),
    ("aging", "ageing", [""]),
    ("catalog", "catalogue", ["", "s"]),
    ("cataloged", "catalogued", [""]),
    ("cataloging", "cataloguing", [""]),
    ("counselor", "counsellor", ["", "s"]),
    ("jewelry", "jewellery", [""]),
    ("woolen", "woollen", ["", "s"]),
    ("marvelous", "marvellous", ["", "ly"]),
    ("worshiped", "worshipped", [""]),
    ("worshiping", "worshipping", [""]),
    ("worshiper", "worshipper", ["", "s"]),
    ("grueling", "gruelling", ["", "ly"]),
    # Two l in American, one in British.
    ("appall", "appal", ["", "s"]),
    ("distill", "distil", ["", "s"]),
    ("enroll", "enrol", ["", "s"]),
    ("enrollment", "enrolment", ["", "s"]),
    ("enthrall", "enthral", ["", "s"]),
    ("fulfill", "fulfil", ["", "s"]),
    ("fulfillment", "fulfilment", [""]),
    ("installment", "instalment", ["", "s"]),
    ("instill", "instil", ["", "s"]),
    ("skillful", "skilful", ["", "ly"]),
    ("unskillful", "unskilful", [""]),
    ("willful", "wilful", ["", "ly", "ness"]),
    # -ense / -ence.
    ("defense", "defence", ["", "s", "less", "lessly", "lessness"]),
    ("offense", "offence", ["", "s"]),
    ("pretense", "pretence", ["", "s"]),
    ("self-defense", "self-defence", [""]),
    # ae and oe.
    ("anemia", "anaemia", [""]),
    ("anemic", "anaemic", [""]),
    ("anesthesia", "anaesthesia", [""]),
    ("anesthetic", "anaesthetic", ["", "s"]),
    ("anesthetist", "anaesthetist", ["", "s"]),
    ("anesthetize", "anaesthetise", ["", "d"]),
    ("diarrhea", "diarrhoea", [""]),
    ("edema", "oedema", [""]),
    ("esophagus", "oesophagus", [""]),
    ("estrogen", "oestrogen", [""]),
    ("feces", "faeces", [""]),
    ("gonorrhea", "gonorrhoea", [""]),
    ("gynecology", "gynaecology", [""]),
    ("gynecologist", "gynaecologist", ["", "s"]),
    ("hemoglobin", "haemoglobin", [""]),
    ("hemophilia", "haemophilia", [""]),
    ("hemorrhage", "haemorrhage", ["", "s", "d"]),
    ("hemorrhaging", "haemorrhaging", [""]),
    ("hemorrhoid", "haemorrhoid", ["", "s"]),
    ("hematoma", "haematoma", ["", "s"]),
    ("leukemia", "leukaemia", [""]),
    ("orthopedic", "orthopaedic", ["", "s"]),
    ("pediatric", "paediatric", ["", "s"]),
    ("pediatrician", "paediatrician", ["", "s"]),
    ("pedophile", "paedophile", ["", "s"]),
    ("pedophilia", "paedophilia", [""]),
    ("paleontologist", "palaeontologist", ["", "s"]),
    ("paleontology", "palaeontology", [""]),
    ("septicemia", "septicaemia", [""]),
    ("celiac", "coeliac", [""]),
]


def candidates(words):
    for word in words:
        for american, british in ((s, s[:-2] + "our") for s in OUR_STEMS):
            yield from at_stem(word, american, british, OUR_ENDINGS, PREFIXES)
        for stem in L_STEMS:
            yield from at_stem(word, stem, stem + "l", L_ENDINGS, L_PREFIXES)

        match = IZE_ENDING.search(word)
        if match:
            stem = word[:match.start() + 2]  # up to and with "iz"
            s_stem = stem[:-1] + "s"
            if (match.start() >= 3 and not SIZE.fullmatch(stem)
                    and not stem.endswith(tuple(Z_STEMS))
                    and not any(part in word for part in OTHER_CHANGE)
                    and not any(s_stem == p + known for known in S_ALWAYS for p in PREFIXES)):
                yield word, s_stem + word[len(stem):]
        match = YZE_ENDING.search(word)
        if match and word not in ALSO_NOUNS:
            yield word, word[:match.start() + 1] + "s" + word[match.start() + 2:]

    for stem in RE_STEMS:
        american, british = stem + "er", stem + "re"
        if stem == "lackluster":
            american, british = "lackluster", "lacklustre"
        for prefix in ["", "off", "dis"]:
            for a, b in (("", ""), ("s", "s"), ("ed", "d"), ("ing", "ing"),
                         ("'s", "'s")):
                base = british[:-1] if b == "ing" else british
                yield prefix + american + a, prefix + base + b
            for tail in ("piece", "pieces", "fold", "goer", "goers", "glass", "ly", "ness"):
                yield prefix + american + tail, prefix + british + tail

    for american, british, endings in HAND:
        for ending in endings:
            yield american + ending, british + ending


def at_stem(word, american, british, endings, prefixes):
    at = word.find(american)
    if at < 0:
        return
    prefix, rest = word[:at], word[at + len(american):]
    possessive = ""
    if rest.endswith("'s"):
        rest, possessive = rest[:-2], "'s"
    if prefix in prefixes and rest in endings:
        yield word, prefix + british + rest + possessive


def main():
    words = []
    for line in (LISTS / "en_US.txt").read_text(encoding="utf-8").splitlines():
        if line:
            words.append(line.split()[0].lower())
    known = set(words)
    pairs = set()
    for american, british in candidates(words):
        if american != british and american in known and british in known:
            pairs.add((american, british))
    # The possessive of every pair, where the list has both.
    for american, british in list(pairs):
        if american + "'s" in known and british + "'s" in known:
            pairs.add((american + "'s", british + "'s"))
    seen = {}
    for pair in sorted(pairs):
        for word in pair:
            if word in seen and seen[word] != pair:
                raise SystemExit(f"{word} is in two pairs: {seen[word]} and {pair}")
            seen[word] = pair
    out = LISTS / "en_US_spellings.txt"
    with out.open("w", encoding="utf-8", newline="\n") as file:
        for american, british in sorted(pairs):
            file.write(f"{american} {british}\n")
    print(f"{len(pairs)} pairs -> {out}")


main()
