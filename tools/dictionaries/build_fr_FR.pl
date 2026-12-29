#!/usr/bin/perl
# Builds resources/dictionaries/fr_FR.txt, fr_FR_names.txt and
# fr_FR_contractions.txt, the French word list. Kept ASCII. Same approach as
# build_it_IT.pl.
#
# Inputs, downloaded (not in the repo):
#   fr_full.txt        hermitdave/FrequencyWords content/2018/fr (CC BY-SA 4.0):
#                      lowercase forms with OpenSubtitles counts; elided words
#                      are split ("l'" + "ami"), hyphenated ones are one entry
#   fra_sentences.tsv  Tatoeba per-language export, "id<TAB>fra<TAB>text"
#                      (CC BY 2.0 FR) - only per-word statistics are taken
#   frwiki.txt         IlyaSemenov/wikipedia-word-frequency, frwiki (CC BY-SA):
#                      "word count" per line from French Wikipedia
# and from the repo: en_US.txt (English words need evidence they're used in
# French text).
#
#   perl build_fr_FR.pl fr_full.txt fra_sentences.tsv frwiki.txt en_US.txt WORDS OUT NAMES_OUT CONTRACTIONS_OUT [HOLDOUT [COUNTS_OUT]]
#
# HOLDOUT: optional file that gets every 10th Tatoeba sentence, left out of
# every count, for measuring the result fairly.
# COUNTS_OUT: optional "word count" list for scripts/make_word_counts.ps1:
# the Wikipedia counts with every elided ("d'une") and hyphenated word also
# counted as its parts, as the engine reads them.
use strict;
use warnings;
use open qw(:std :encoding(UTF-8));

my ($fullPath, $tatoebaPath, $wikiPath, $englishPath, $maxWords, $outPath, $namesOutPath, $contractionsOutPath, $holdoutPath, $countsOutPath) = @ARGV;
die "usage: build_fr_FR.pl fr_full.txt fra_sentences.tsv frwiki.txt en_US.txt WORDS OUT NAMES_OUT CONTRACTIONS_OUT [HOLDOUT [COUNTS_OUT]]\n"
    unless defined $contractionsOutPath;

# The accented letters of French, and the ligature oe (U+0153).
my $accented = "\x{e0}\x{e2}\x{e4}\x{e7}\x{e8}\x{e9}\x{ea}\x{eb}\x{ee}\x{ef}\x{f4}\x{f6}\x{f9}\x{fb}\x{fc}\x{ff}\x{153}";
my $letters = qr/^[a-z$accented]+$/;
# Words with an apostrophe inside that are one word.
my $whole = qr/(?:aujourd'hui|quelqu'une?|presqu'\x{ee}les?|prud'hommes?|entr'ouvert(?:e|es|s)?)/;
# The elided words, as in fr_FR_elisions.txt, before a vowel or h.
my $vowels = "aeiouy\x{e0}\x{e2}\x{e8}\x{e9}\x{ea}\x{eb}\x{ee}\x{ef}\x{f4}\x{f9}\x{fb}\x{153}\x{e6}";
my $elision = qr/(?:l|d|j|m|t|s|n|c|qu|jusqu|lorsqu|puisqu|quoiqu)'(?=[h$vowels])/;

# Pairs that are two words, both spellings right: nothing here is dropped for
# its accent, however rare one of the two is in the sentences.
my %realPair = map { $_ => 1 } (
    'a', "\x{e0}", 'ou', "o\x{f9}", 'la', "l\x{e0}", 'du', "d\x{fb}", 'sur', "s\x{fb}r", 'sure', "s\x{fb}re",
    'des', "d\x{e8}s", 'cote', "c\x{f4}te", "c\x{f4}t\x{e9}", "cot\x{e9}", "p\x{ea}cher", "p\x{e9}cher",
    "p\x{ea}che", "p\x{e9}ch\x{e9}", 'mur', "m\x{fb}r", 'mure', "m\x{fb}re", 'tache', "t\x{e2}che", "tach\x{e9}",
    'jeune', "je\x{fb}ne", 'pale', "p\x{e2}le", 'mais', "ma\x{ef}s", 'foret', "for\x{ea}t", 'pres', "pr\x{e8}s",
    "pr\x{e9}s", 'ca', "\x{e7}a", 'sa', 'notre', "n\x{f4}tre", 'votre', "v\x{f4}tre", 'cru', "cr\x{fb}",
    'roder', "r\x{f4}der", 'bailler', "b\x{e2}iller", 'matin', "m\x{e2}tin", 'chasse', "ch\x{e2}sse",
    'colon', "c\x{f4}lon", 'patte', "p\x{e2}te", 'rot', "r\x{f4}t", 'genes', "g\x{ea}nes", "g\x{e8}nes",
    'marche', "march\x{e9}", 'tu', "t\x{fb}", 'sale', "sal\x{e9}", "\x{e9}l\x{e8}ve", "\x{e9}lev\x{e9}",
    "n\x{e9}", 'ne', 'mat', "m\x{e2}t", 'de', "d\x{e9}", 'les', "l\x{e8}s", "l\x{e9}s", "d\x{e9}s", "\x{e7}\x{e0}", 'aine', "a\x{ee}n\x{e9}", 'cotes', "c\x{f4}tes",
    "m\x{e9}m\x{e9}");
# Real words the spelling reform of 1990 allows besides the old spelling;
# i and u without their circumflex are added from the list itself below.
my @reform = ("ognon", "ognons", "\x{e9}v\x{e8}nement", "\x{e9}v\x{e8}nements", "cr\x{e8}merie",
    "c\x{e8}leri", "s\x{e8}cheresse", "r\x{e8}glementaire", "all\x{e8}gement", "n\x{e9}nufar", "n\x{e9}nufars",
    "aig\x{fc}e", "aig\x{fc}es", "ambig\x{fc}e", "ambig\x{fc}es", "charriot", "combatif");
# Keep their circumflex under the reform too.
my %keepsCircumflex = map { $_ => 1 } ("d\x{fb}", "m\x{fb}r", "m\x{fb}re", "s\x{fb}r", "s\x{fb}re", "je\x{fb}ne",
    "je\x{fb}nes", "cr\x{fb}", "f\x{fb}t", "e\x{fb}t", "cro\x{ee}t", "cro\x{ee}s");

# Typed without the accent or the apostrophe, often enough to be an exact
# rule; a short one ("ca") autocorrect never touches. None of these goes into
# the list.
my @contractions = (
    ['ca', "\x{e7}a"], ['etait', "\x{e9}tait"], ['etais', "\x{e9}tais"], ['etaient', "\x{e9}taient"],
    ['tres', "tr\x{e8}s"], ['meme', "m\x{ea}me"], ['deja', "d\x{e9}j\x{e0}"], ['apres', "apr\x{e8}s"],
    ['voila', "voil\x{e0}"], ['tete', "t\x{ea}te"], ['cest', "c'est"], ['cetait', "c'\x{e9}tait"],
    ["c\x{e9}tait", "c'\x{e9}tait"], ["j\x{e9}tais", "j'\x{e9}tais"], ['quil', "qu'il"],
    ['quils', "qu'ils"], ['aujourdhui', "aujourd'hui"], ['daccord', "d'accord"], ['quelquun', "quelqu'un"],
    ['jusqua', "jusqu'\x{e0}"], ['lorsquil', "lorsqu'il"], ['puisquil', "puisqu'il"], ['presquile', "presqu'\x{ee}le"],
    ["jai", "j'ai"], ["jaime", "j'aime"], ["jaimerais", "j'aimerais"], ["jaurais", "j'aurais"],
    ["jaurai", "j'aurai"], ["javais", "j'avais"], ["jessaie", "j'essaie"], ["jesp\x{e8}re", "j'esp\x{e8}re"],
    ["jespere", "j'esp\x{e8}re"], ["jarrive", "j'arrive"], ["jattends", "j'attends"], ["jadore", "j'adore"],
    ["nest", "n'est"], ["nai", "n'ai"], ["navait", "n'avait"], ["netait", "n'\x{e9}tait"],
    ["n\x{e9}tait", "n'\x{e9}tait"], ["sest", "s'est"], ["mappelle", "m'appelle"], ["lautre", "l'autre"],
    ["lheure", "l'heure"], ["lann\x{e9}e", "l'ann\x{e9}e"], ["jusqu\x{e0}", "jusqu'\x{e0}"], ["quon", "qu'on"]);
my %contracted = map { $_->[0] => 1 } @contractions;

my %english;
open my $en, '<', $englishPath or die "$englishPath: $!";
while (<$en>) { my ($w) = split; $english{lc $w} = 1 if defined $w; }
close $en;

# The parts an entry of the subtitles or Wikipedia is read as: the elided
# word in front taken off, hyphenated words split at the hyphens.
sub Parts
{
    my ($w) = @_;
    $w =~ s/\x{2019}/'/g;
    return map { my $p = $_; $p =~ s/^$elision//; $p } split /-/, $w;
}
sub IsWord { return $_[0] =~ $letters || $_[0] =~ /^$whole$/; }

# Tatoeba: how each word is written when it isn't starting a sentence or a
# quote - French capitalizes proper nouns there and nothing else (not
# weekdays, months or languages). "l'Italie": the word after an apostrophe is
# inside the sentence.
my (%lowerCount, %capCount, %seen);
my $holdout;
if (defined $holdoutPath) { open $holdout, '>', $holdoutPath or die "$holdoutPath: $!"; binmode $holdout, ':raw:encoding(UTF-8)'; }
open my $ta, '<', $tatoebaPath or die "$tatoebaPath: $!";
while (my $line = <$ta>)
{
    $line =~ s/\r?\n$//;
    my ($id, $lang, $text) = split /\t/, $line, 3;
    next unless defined $text && $id =~ /^\d+$/;
    if ($id % 10 == 0)
    {
        print $holdout "$text\n" if $holdout;
        next;
    }
    $text =~ s/\x{2019}/'/g;
    my $start = 1;
    while ($text =~ /($whole(?!\p{L})|(?:l|d|j|m|t|s|n|c|qu|jusqu|lorsqu|puisqu|quoiqu)'(?=\p{L})|\p{L}+)|([.!?:"\x{201C}\x{201D}\x{00AB}\x{00BB}\x{2014}])/gi)
    {
        if (defined $1)
        {
            my $w = $1;
            if ($w =~ /'$/) { $start = 0; next; }
            my $l = lc $w;
            $seen{$l}++;
            if (!$start)
            {
                if ($w eq $l) { $lowerCount{$l}++; }
                elsif ($w eq ucfirst $l) { $capCount{$l}++; }
            }
            $start = 0;
        }
        else
        {
            $start = 1;
        }
    }
}
close $ta;
close $holdout if $holdout;

my %fullCount;
open my $fu, '<', $fullPath or die "$fullPath: $!";
while (<$fu>)
{
    my ($w, $c) = split;
    next unless defined $c;
    for my $p (Parts($w)) { $fullCount{$p} += $c if IsWord($p); }
}
close $fu;

my (%wikiCount);
open my $wi, '<', $wikiPath or die "$wikiPath: $!";
while (<$wi>)
{
    my ($w, $c) = split;
    next unless defined $c;
    for my $p (Parts($w)) { $wikiCount{$p} += $c if IsWord($p); }
}
close $wi;

# The ligature: "coeur" is "c\x{153}ur" typed without it. Where Wikipedia
# writes the ligature far more often, the two are one word.
my %ligature;
for my $w (keys %wikiCount)
{
    next unless $w =~ /\x{153}/;
    (my $oe = $w) =~ s/\x{153}/oe/g;
    next unless $wikiCount{$w} >= 100 && $wikiCount{$w} >= 4 * ($wikiCount{$oe} // 0);
    $ligature{$oe} = $w;
}
for my $oe (keys %ligature)
{
    my $w = $ligature{$oe};
    for my $counts (\%fullCount, \%wikiCount, \%seen, \%lowerCount, \%capCount)
    {
        $counts->{$w} += delete $counts->{$oe} if exists $counts->{$oe};
    }
}

if (defined $countsOutPath)
{
    open my $co, '>', $countsOutPath or die "$countsOutPath: $!";
    binmode $co, ':raw:encoding(UTF-8)';
    for my $w (sort { $wikiCount{$b} <=> $wikiCount{$a} || $a cmp $b } keys %wikiCount)
    {
        print $co "$w $wikiCount{$w}\n";
    }
    close $co;
}

sub Plain
{
    my ($w) = @_;
    $w =~ tr/\x{e0}\x{e2}\x{e4}\x{e7}\x{e8}\x{e9}\x{ea}\x{eb}\x{ee}\x{ef}\x{f4}\x{f6}\x{f9}\x{fb}\x{fc}\x{ff}/aaaceeeeiioouuuy/;
    return $w;
}
my %twins;
push @{ $twins{Plain($_)} }, $_ for sort keys %fullCount;

my %droppedWhy;
sub Drop { my ($why, $w, $twin) = @_; $droppedWhy{$why}{$w} = $twin // ''; return 1; }

# An accent left out or wrong ("ecole", "deja", "tr\x{e9}s"): subtitles drop
# accents all the time, Tatoeba's edited sentences don't. The form is dropped
# when another with the same letters is used there far more often.
my $accentRatio = 20;
my $accentMinSeen = 20;
my $accentKeepSeen = 10;
my $accentSureRatio = 100;
# A present and its participle ("invite", "invit\x{e9}"; "cod\x{e9}", "code") are both
# words: the two differ only in the final e, and the verb is one people write.
# Not "appele" or "envoye", whose present is spelled otherwise.
sub IsPresentOrParticiple
{
    my ($w, $twin) = @_;
    return 0 unless $w =~ /^(.*?)([e\x{e9}])(e?s?)$/;
    my ($stem, $vowel, $rest) = ($1, $2, $3);
    return 0 unless $twin eq $stem . ($vowel eq 'e' ? "\x{e9}" : 'e') . $rest;
    return 0 if ($wikiCount{$stem . 'er'} // 0) < 1000;
    return $vowel eq "\x{e9}" || ($rest ne 'e' && $stem !~ /(?:e[bcdfglmnprstv]|y)$/);
}

sub HasFarCommonerAccentedTwin
{
    my ($w) = @_;
    return 0 if $realPair{$w};
    my $mine = $seen{$w} // 0;
    for my $twin (@{ $twins{Plain($w)} // [] })
    {
        next if $twin eq $w;
        my $theirs = $seen{$twin} // 0;
        next unless $theirs >= $accentMinSeen && $theirs >= $accentRatio * ($mine + 1);
        next unless $mine < $accentKeepSeen || $theirs >= $accentSureRatio * ($mine + 1);
        next unless 10 * ($wikiCount{$w} // 0) < ($wikiCount{$twin} // 0);
        # The reform of 1990: i and u may lose their circumflex.
        (my $withoutCircumflex = $twin) =~ tr/\x{ee}\x{fb}/iu/;
        next if $w eq $withoutCircumflex && !$keepsCircumflex{$twin};
        next if IsPresentOrParticiple($w, $twin);
        return Drop('accent', $w, $twin);
    }
    return 0;
}

# Subtitles have common misspellings often enough to make the list. Same rule
# as the other builders: one edit away from a word at least 20x as frequent,
# and (nearly) absent from Tatoeba. Changing only an accent is not counted
# (see the accent rule). A word Wikipedia writes this often is a word.
my $wikiKnown = 100;
my @alphabet = ('a' .. 'z', split(//, $accented));
sub IsLikelyMisspelling
{
    my ($w) = @_;
    return 0 if ($wikiCount{$w} // 0) >= $wikiKnown || $w =~ /'/;
    # A rare verb's infinitive ("glacer" beside "glac\x{e9}"), which the engine
    # needs to know the verb's forms by.
    return 0 if $w =~ /^(.+)er$/ && ($wikiCount{$w} // 0) >= 30 && ($wikiCount{"$1\x{e9}"} // 0) >= 1000;
    my $limit = 20 * $fullCount{$w};
    my $n = length $w;
    for my $i (0 .. $n - 1)
    {
        my $mine = substr($w, $i, 1);
        return 1 if ($fullCount{substr($w, 0, $i) . substr($w, $i + 1)} // 0) > $limit;
        if ($i < $n - 1)
        {
            return 1 if ($fullCount{substr($w, 0, $i) . substr($w, $i + 1, 1) . $mine . substr($w, $i + 2)} // 0) > $limit;
        }
        for my $c (@alphabet)
        {
            next if $c eq $mine || Plain($c) eq Plain($mine);
            return 1 if ($fullCount{substr($w, 0, $i) . $c . substr($w, $i + 1)} // 0) > $limit;
        }
    }
    for my $i (0 .. $n)
    {
        for my $c (@alphabet)
        {
            return 1 if ($fullCount{substr($w, 0, $i) . $c . substr($w, $i)} // 0) > $limit;
        }
    }
    return 0;
}

my (@chosen, %chosen);
for my $w (sort { $fullCount{$b} <=> $fullCount{$a} || $a cmp $b } keys %fullCount)
{
    last if @chosen >= $maxWords;
    next if $contracted{$w};
    my $seenHere = $seen{$w} // 0;
    # One-letter words: only the real ones.
    next if length($w) == 1 && $w !~ /^[a\x{e0}y\x{f4}]$/;
    # Short ones are mostly fragments and noise unless real sentences use
    # them; the real pairs stay.
    if (length($w) <= 3 && $seenHere < 3 && !$realPair{$w}) { Drop('short', $w); next; }
    # English isn't wanted: only with evidence it's used in French too.
    if ($english{$w} && $seenHere < 3 && !$realPair{$w}) { Drop('English', $w); next; }
    next if HasFarCommonerAccentedTwin($w);
    if ($seenHere < 3 && !$realPair{$w} && IsLikelyMisspelling($w)) { Drop('misspelt', $w); next; }
    push @chosen, $w;
    $chosen{$w} = 1;
}

# Both spellings of the reform: i and u without their circumflex, and the
# others listed above.
my @extra = @reform;
for my $w (@chosen)
{
    next unless $w =~ /[\x{ee}\x{fb}]/ && !$keepsCircumflex{$w} && $fullCount{$w} >= 20;
    # The simple past and the subjunctive keep it ("f\x{ee}mes", "f\x{fb}t").
    next if $w =~ /(?:\x{ee}|\x{fb})(?:mes|tes|t)$/ && $w !~ /(?:ma\x{ee}t|go\x{fb}t|co\x{fb}t|ao\x{fb}t|pla\x{ee}t|na\x{ee}t|para\x{ee}t)$/;
    (my $plainIu = $w) =~ tr/\x{ee}\x{fb}/iu/;
    push @extra, $plainIu;
}
for my $w (@extra)
{
    next if $chosen{$w};
    $fullCount{$w} ||= 5;
    push @chosen, $w;
    $chosen{$w} = 1;
}

# Casing. With enough Tatoeba evidence: capitalized (a proper noun),
# lowercase, or both with the count split by usage. Otherwise lowercase.
my $minEvidence = 5;
my $minSmallUses = 10;
sub Forms
{
    my ($w, $count) = @_;
    my $lower = $lowerCount{$w} // 0;
    my $cap = $capCount{$w} // 0;
    my $n = $lower + $cap;
    if ($n >= $minEvidence)
    {
        my $share = $cap / $n;
        return ([ucfirst $w, $count]) if $share >= 0.85 && $lower < $minSmallUses;
        return ([$w, $count]) if $share <= 0.15;
        my $capPart = int($count * $share + 0.5);
        $capPart = 1 if $capPart < 1;
        $capPart = $count - 1 if $capPart >= $count;
        return ([ucfirst $w, $capPart], [$w, $count - $capPart]) if $count > 1;
    }
    return ([$w, $count]);
}

my @lines;
push @lines, Forms($_, $fullCount{$_}) for @chosen;
my $i = 0;
my %order = map { $_->[0] => $i++ } @lines;
open my $out, '>', $outPath or die "$outPath: $!";
binmode $out, ':raw:encoding(UTF-8)';
for my $line (sort { $b->[1] <=> $a->[1] || $order{$a->[0]} <=> $order{$b->[0]} } @lines)
{
    print $out "$line->[0] $line->[1]\n";
}
close $out;

# "coeur" -> "c\x{153}ur": the ligature typed as two letters, for every word
# of the list that has it.
open my $co, '>', $contractionsOutPath or die "$contractionsOutPath: $!";
binmode $co, ':raw:encoding(UTF-8)';
print $co "$_->[0] $_->[1]\n" for @contractions;
for my $oe (sort keys %ligature)
{
    my $w = $ligature{$oe};
    print $co "$oe $w\n" if $chosen{$w} && !$chosen{$oe} && !$contracted{$oe};
}
# "abandonnee" -> "abandonn\x{e9}e": no French word ends in "ee", so the accent
# of a feminine participle left out is an exact rule. Autocorrect alone would
# rather finish it to the infinitive.
for my $w (sort grep { /\x{e9}es?$/ && length($_) >= 5 && $fullCount{$_} >= 50 } @chosen)
{
    (my $plain = $w) =~ s/\x{e9}(es?)$/e$1/;
    print $co "$plain $w\n" unless $chosen{$plain} || $english{$plain} || $contracted{$plain};
}
close $co;

# Names the main list doesn't have: words Tatoeba writes capitalized mid-
# sentence nearly always, seen a few times, and known to the subtitles.
my @names;
for my $w (sort { ($capCount{$b} // 0) <=> ($capCount{$a} // 0) || $a cmp $b } keys %capCount)
{
    next if $chosen{$w} || $w !~ $letters || length($w) < 3 || $contracted{$w} || $ligature{$w};
    my $cap = $capCount{$w};
    my $n = $cap + ($lowerCount{$w} // 0);
    next unless $cap >= 3 && $cap >= 0.95 * $n;
    next if ($fullCount{$w} // 0) < 20;
    next if grep { $_ ne $w && $chosen{$_} } @{ $twins{Plain($w)} // [] };
    next if $english{$w};
    push @names, $w;
}
open my $no, '>', $namesOutPath or die "$namesOutPath: $!";
binmode $no, ':raw:encoding(UTF-8)';
print $no "$_ 1\n" for @names;
close $no;

printf STDERR "%d words, %d lines; dropped: %s; %d names\n", scalar(@chosen), scalar(@lines),
    join(", ", map { "$_ " . keys %{ $droppedWhy{$_} } } sort keys %droppedWhy), scalar(@names);
if ($ENV{PI_DROP_REPORT})
{
    for my $why (sort keys %droppedWhy)
    {
        my @words = sort { $fullCount{$b} <=> $fullCount{$a} || $a cmp $b } keys %{ $droppedWhy{$why} };
        my $n = @words < 120 ? scalar @words : 120;
        print STDERR "== $why\n", join(", ", map { $droppedWhy{$why}{$_} ne '' ? "$_>$droppedWhy{$why}{$_}" : $_ } @words[0 .. $n - 1]), "\n";
    }
}
