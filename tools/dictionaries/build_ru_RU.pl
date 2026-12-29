#!/usr/bin/perl
# Builds resources/dictionaries/ru_RU.txt and ru_RU_names.txt, the Russian
# word list. Kept ASCII. Same approach as build_pl_PL.pl.
#
# Inputs, downloaded (not in the repo):
#   ru_full.txt        hermitdave/FrequencyWords content/2018/ru (CC BY-SA 4.0):
#                      lowercase forms with OpenSubtitles counts
#   rus_sentences.tsv  Tatoeba per-language export, "id<TAB>rus<TAB>text"
#                      (CC BY 2.0 FR) - only per-word statistics are taken:
#                      how each word is cased mid-sentence, and whether
#                      edited sentences use it at all
#   ruwiki.txt         IlyaSemenov/wikipedia-word-frequency, ruwiki (CC BY-SA):
#                      "word count" per line from Russian Wikipedia
# and from the repo nothing: English words are in the other alphabet.
#
#   perl build_ru_RU.pl ru_full.txt rus_sentences.tsv ruwiki.txt WORDS OUT NAMES_OUT [HOLDOUT [COUNTS_OUT]]
#
# HOLDOUT: optional file that gets every 10th Tatoeba sentence, left out of
# every count, for measuring the result fairly.
# COUNTS_OUT: optional "word count" list for scripts/make_word_counts.ps1,
# the Wikipedia counts of words in the Russian alphabet.
#
# Hyphenated words are counted as their parts: the engine sees a word end at
# the hyphen. The letter io (U+0451) is normally written as ie (U+0435), so
# every listed word with io also gets its ie spelling, in the list and in the
# counts.
use strict;
use warnings;
use open qw(:std :encoding(UTF-8));

my ($fullPath, $tatoebaPath, $wikiPath, $maxWords, $outPath, $namesOutPath, $holdoutPath, $countsOutPath) = @ARGV;
die "usage: build_ru_RU.pl ru_full.txt rus_sentences.tsv ruwiki.txt WORDS OUT NAMES_OUT [HOLDOUT [COUNTS_OUT]]\n"
    unless defined $namesOutPath;

my $io = "\x{451}";
my $ie = "\x{435}";
my $letters = qr/^[\x{430}-\x{44f}\x{451}]+$/;
sub Plain { my ($w) = @_; $w =~ s/$io/$ie/g; return $w; }
# Lowercase Cyrillic from escaped code points, so that this file stays ASCII:
# W("0432 043e") is two letters, several words are separated by "|".
sub W { my ($codes) = @_; return map { join '', map { chr hex } split ' ' } split /\|/, $codes; }

# Misspellings and words written together that the sources have often enough
# to make the list (ru_RU_contractions.txt says what most of them are).
my %wrongForm = map { $_ => 1 } W(
    "0432 043e 043e 0431 0449 0435 043c|0437 0434 0440 0430 0441 0442 0432 0443 0439 0442 0435|" .
    "0437 0434 0440 0430 0441 0442 0432 0443 0439|0438 0437 0432 0435 043d 0438|" .
    "0438 0437 0432 0435 043d 0438 0442 0435|0431 0443 0434 0443 044e 0449 0438 0439|" .
    "0431 0443 0434 0443 044e 0449 0435 0435|0431 0443 0434 0443 044e 0449 0435 043c|" .
    "0430 0433 0435 043d 0441 0442 0432 043e|0441 0434 0435 0441 044c|0437 0434 0435 043b 0430 0442 044c|" .
    "0437 0434 0435 043b 0430 043b|0437 0434 0435 043b 0430 043b 0430|0437 0434 0435 043b 0430 044e|" .
    "0442 043e 0435 0441 0442 044c|0432 0440 044f 0442 043b 0438|043d 0435 0437 043d 0430 044e|" .
    "043d 0435 043c 043e 0433 0443|043d 0435 0445 043e 0447 0443|0432 0441 043c 044b 0441 043b 0435|" .
    "043a 0430 0440 043e 0447 0435|043a 0430 043d 0435 0448 043d 043e|043a 043e 043d 0435 0448 043d 043e|" .
    "0441 0438 043c 043f 043e 0442 0438 0447 043d 044b 0439|0447 0442 043e 0442 043e|043a 0442 043e 0442 043e|" .
    "043a 0430 043a 0442 043e|0433 0434 0435 0442 043e|043f 0440 0438 0434 0442 0438|0438 0437 0437 0430|0447 0442 043e 043b 0438");

# Tatoeba: how each word is written when it isn't starting a sentence or a
# quote - Russian capitalizes proper nouns there (not weekdays, months or
# languages). Stress marks (U+0301) in the text aren't part of the spelling.
my (%lowerCount, %capCount, %allCapsCount, %seen);
my $holdout;
if (defined $holdoutPath) { open $holdout, '>', $holdoutPath or die "$holdoutPath: $!"; }
open my $ta, '<', $tatoebaPath or die "$tatoebaPath: $!";
while (my $line = <$ta>)
{
    $line =~ s/\r?\n$//;
    my ($id, $lang, $text) = split /\t/, $line, 3;
    next unless defined $text && $id =~ /^\d+$/;
    $text =~ s/\x{301}//g;
    if ($id % 10 == 0)
    {
        print $holdout "$text\n" if $holdout;
        next;
    }
    my $start = 1;
    while ($text =~ /(\p{L}+)|([.!?:"\x{201C}\x{201D}\x{201E}\x{00AB}\x{00BB}\x{2014}])/g)
    {
        if (defined $1)
        {
            my $w = $1;
            my $l = lc $w;
            $seen{$l}++;
            # Abbreviations written in capitals ("SShA" for the USA).
            $allCapsCount{$l}++ if length($w) > 1 && $w eq uc $w;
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

my (%fullCount, @fullOrder);
open my $fu, '<', $fullPath or die "$fullPath: $!";
while (<$fu>)
{
    my ($token, $c) = split;
    next unless defined $c;
    for my $w (split /-/, $token)
    {
        push @fullOrder, $w unless exists $fullCount{$w};
        $fullCount{$w} += $c;
    }
}
close $fu;
# The parts of hyphenated words add to their counts.
@fullOrder = sort { $fullCount{$b} <=> $fullCount{$a} } @fullOrder;

my %wikiCount;
open my $wi, '<', $wikiPath or die "$wikiPath: $!";
while (<$wi>)
{
    my ($token, $c) = split;
    next unless defined $c;
    for my $w (split /-/, $token)
    {
        $wikiCount{$w} += $c if $w =~ $letters;
    }
}
close $wi;
if (defined $countsOutPath)
{
    my %counts = %wikiCount;
    for my $w (keys %wikiCount)
    {
        $counts{Plain($w)} += $wikiCount{$w} if index($w, $io) >= 0;
    }
    open my $co, '>', $countsOutPath or die "$countsOutPath: $!";
    binmode $co, ':raw:encoding(UTF-8)';
    for my $w (sort { $counts{$b} <=> $counts{$a} || $a cmp $b } keys %counts)
    {
        print $co "$w $counts{$w}\n";
    }
    close $co;
}

my %droppedWhy;
sub Drop { my ($why, $w) = @_; $droppedWhy{$why}{$w} = 1; return 1; }

# Subtitles have common misspellings often enough to make the list. Russian
# inflects so much that real forms are one letter from far commoner ones, so
# only a word that neither edited source has at all, one edit from a word
# 100x as frequent. (ie for io and back is no edit.)
my @alphabet = map { chr } (0x430 .. 0x44f, 0x451);
sub IsLikelyMisspelling
{
    my ($w) = @_;
    return 0 if $wikiCount{$w} || $seen{$w};
    my $limit = 100 * $fullCount{$w};
    my $n = length $w;
    for my $i (0 .. $n - 1)
    {
        my $mine = substr($w, $i, 1);
        my $deleted = substr($w, 0, $i) . substr($w, $i + 1);
        return 1 if ($fullCount{$deleted} // 0) > $limit;
        if ($i < $n - 1)
        {
            my $swapped = substr($w, 0, $i) . substr($w, $i + 1, 1) . $mine . substr($w, $i + 2);
            return 1 if $swapped ne $w && ($fullCount{$swapped} // 0) > $limit;
        }
        for my $c (@alphabet)
        {
            next if $c eq $mine || Plain($c) eq Plain($mine);
            my $replaced = substr($w, 0, $i) . $c . substr($w, $i + 1);
            return 1 if ($fullCount{$replaced} // 0) > $limit;
        }
    }
    for my $i (0 .. $n)
    {
        for my $c (@alphabet)
        {
            my $inserted = substr($w, 0, $i) . $c . substr($w, $i);
            return 1 if ($fullCount{$inserted} // 0) > $limit;
        }
    }
    return 0;
}

# One-letter words: and, in, with, to, at, about, a, I.
my %oneLetter = map { $_ => 1 } W("0438|0432|0441|043a|0443|043e|0430|044f");

my (@chosen, %chosen);
for my $w (@fullOrder)
{
    last if @chosen >= $maxWords;
    next unless $w =~ $letters;
    my $seenHere = $seen{$w} // 0;
    next if length($w) == 1 && !$oneLetter{$w};
    if ($wrongForm{$w}) { Drop('wrong form', $w); next; }
    # Short ones are mostly fragments and noise unless real sentences use
    # them.
    if (length($w) <= 3 && length($w) > 1 && $seenHere < 3) { Drop('short', $w); next; }
    if (IsLikelyMisspelling($w)) { Drop('misspelt', $w); next; }
    push @chosen, $w;
    $chosen{$w} = 1;
}

# Casing. With enough Tatoeba evidence: capitalized (a proper noun),
# lowercase, or both with the count split by usage. Otherwise lowercase.
my $minEvidence = 5;
my $minSmallUses = 10;
my $skAdjective = qr/\x{441}\x{43a}(?:\x{438}\x{439}|\x{43e}\x{433}\x{43e}|\x{43e}\x{43c}\x{443}|\x{438}\x{43c}|\x{43e}\x{43c}|\x{430}\x{44f}|\x{43e}\x{439}|\x{443}\x{44e}|\x{43e}\x{435}|\x{438}\x{435}|\x{438}\x{445}|\x{438}\x{43c}\x{438})$/;
sub Forms
{
    my ($w, $count) = @_;
    my $lower = $lowerCount{$w} // 0;
    my $cap = $capCount{$w} // 0;
    my $n = $lower + $cap;
    my $caps = $allCapsCount{$w} // 0;
    return ([uc $w, $count]) if $caps >= $minEvidence && $caps >= 0.85 * ($seen{$w} // 0);
    if ($n >= $minEvidence)
    {
        my $share = $cap / $n;
        # Adjectives in -sk- are written small, but capitalized inside names
        # ("Evropejskogo Soyuza"): any small use keeps both. Surnames of that
        # shape have none.
        my $adjective = $w =~ $skAdjective;
        return ([ucfirst $w, $count]) if $share >= 0.85 && $lower < ($adjective ? 1 : $minSmallUses);
        return ([$w, $count]) if $share <= 0.15;
        my $capPart = int($count * $share + 0.5);
        $capPart = 1 if $capPart < 1;
        $capPart = $count - 1 if $capPart >= $count;
        return ([ucfirst $w, $capPart], [$w, $count - $capPart]) if $count > 1;
    }
    return ([$w, $count]);
}

my @lines;
my $added = 0;
for my $w (@chosen)
{
    my @forms = Forms($w, $fullCount{$w});
    push @lines, @forms;
    next unless index($w, $io) >= 0;
    my $plain = Plain($w);
    next if $chosen{$plain};
    $chosen{$plain} = 1;
    ++$added;
    push @lines, map { [Plain($_->[0]), $_->[1]] } @forms;
}
my $i = 0;
my %order = map { $_->[0] => $i++ } @lines;
open my $out, '>', $outPath or die "$outPath: $!";
binmode $out, ':raw:encoding(UTF-8)';
for my $line (sort { $b->[1] <=> $a->[1] || $order{$a->[0]} <=> $order{$b->[0]} } @lines)
{
    print $out "$line->[0] $line->[1]\n";
}
close $out;

# Names the main list doesn't have: words Tatoeba writes capitalized mid-
# sentence nearly always, seen a few times, and known to the subtitles.
my @names;
for my $w (sort { ($capCount{$b} // 0) <=> ($capCount{$a} // 0) || $a cmp $b } keys %capCount)
{
    next if $chosen{$w} || $w !~ $letters || length($w) < 3;
    my $cap = $capCount{$w};
    my $n = $cap + ($lowerCount{$w} // 0);
    next unless $cap >= 3 && $cap >= 0.95 * $n;
    next if ($fullCount{$w} // 0) < 20;
    push @names, $w;
}
open my $no, '>', $namesOutPath or die "$namesOutPath: $!";
binmode $no, ':raw:encoding(UTF-8)';
print $no "$_ 1\n" for @names;
close $no;

printf STDERR "%d words, %d lines, %d ie spellings added; dropped: %s; %d names\n", scalar(@chosen), scalar(@lines),
    $added, join(", ", map { "$_ " . keys %{ $droppedWhy{$_} } } sort keys %droppedWhy), scalar(@names);
if ($ENV{PI_DROP_REPORT})
{
    for my $why (sort keys %droppedWhy)
    {
        my @words = sort { $fullCount{$b} <=> $fullCount{$a} || $a cmp $b } keys %{ $droppedWhy{$why} };
        my $n = @words < 100 ? scalar @words : 100;
        print STDERR "== $why\n", join(", ", @words[0 .. $n - 1]), "\n";
    }
}
