#!/usr/bin/perl
# Builds resources/dictionaries/da_DK.txt and da_DK_names.txt, the Danish
# word list. Kept ASCII. Same approach as build_sv_SE.pl, without a Wikipedia
# word list: there is none to use, so subtitles and Tatoeba are all the
# evidence.
#
# Inputs, downloaded (not in the repo):
#   da_full.txt        hermitdave/FrequencyWords content/2018/da (CC BY-SA 4.0):
#                      lowercase forms with OpenSubtitles counts
#   dan_sentences.tsv  Tatoeba per-language export, "id<TAB>dan<TAB>text"
#                      (CC BY 2.0 FR) - only per-word statistics are taken:
#                      how each word is cased mid-sentence, and whether
#                      edited sentences use it at all
# and from the repo: en_US.txt (English words need evidence they're used in
# Danish text).
#
#   perl build_da_DK.pl da_full.txt dan_sentences.tsv en_US.txt WORDS OUT NAMES_OUT [HOLDOUT [COUNTS_OUT]]
#
# The committed list: WORDS 150000 (with 100000, a fifth more rare real words
# are changed), and scripts/make_word_counts.ps1
# -MinCount 20 on COUNTS_OUT (below that the subtitles' misspellings count as
# words).
#
# HOLDOUT: optional file that gets every 10th Tatoeba sentence, left out of
# every count, for measuring the result fairly.
# COUNTS_OUT: optional "word count" list for scripts/make_word_counts.ps1:
# the subtitle counts plus the Tatoeba uses not held out, without the words
# dropped as typed without the Danish letters.
use strict;
use warnings;
use open qw(:std :encoding(UTF-8));

my ($fullPath, $tatoebaPath, $englishPath, $maxWords, $outPath, $namesOutPath, $holdoutPath, $countsOutPath) = @ARGV;
die "usage: build_da_DK.pl da_full.txt dan_sentences.tsv en_US.txt WORDS OUT NAMES_OUT [HOLDOUT [COUNTS_OUT]]\n"
    unless defined $namesOutPath;

# a-z, ae, o with stroke, a ring (letters of their own, with keys of their
# own) and e acute ("\x{e9}n", "id\x{e9}").
my $extra = "\x{e6}\x{f8}\x{e5}\x{e9}";
my $letters = qr/^[a-z$extra]+$/;
# The letters each plain one is typed for, without its marks.
my %markedOf = ('a' => ["\x{e5}", "\x{e6}"], 'o' => ["\x{f8}"]);
# Without a Danish keyboard the three letters are written as two.
my %digraph = ('aa' => "\x{e5}", 'ae' => "\x{e6}", 'oe' => "\x{f8}");

# Words written together that are two, and misspellings the sources have
# often enough to make the list. The very common ones are in
# da_DK_contractions.txt and get written right on Space.
my %wrongForm = map { $_ => 1 } ('idag', "ig\x{e5}r", 'imorgen', 'iaften', 'istedet', 'igang', 'ihvertfald',
    'iorden', 'ialt', 'pa', 'ogsa', "ogs\x{e5}a", 'ogsaa', 'paa', 'vaere', 'goere', 'maske', "vaer", "v\x{e6}ere");

# Real words one slip from a far commoner one that the filters below would
# take for that slip.
my %real = map { $_ => 1 } ("s\x{f8}", "t\x{f8}r", "f\x{f8}r", 'for', 'har', "h\x{e5}r", 'var', "v\x{e6}r", 'ad', 'af', 'ligge',
    "l\x{e6}gge", 'nogen', 'nogle', 'hver', "v\x{e6}r", 'vejr', 'hvert', 'kunne', 'skulle');

my (%english, $englishTotal);
open my $en, '<', $englishPath or die "$englishPath: $!";
while (<$en>) { my ($w, $c) = split; next unless defined $c; $english{lc $w} += $c; $englishTotal += $c; }
close $en;

# Tatoeba: how each word is written when it isn't starting a sentence or a
# quote - Danish capitalizes proper nouns there, and "I" (you, plural) next
# to "i" (in).
my (%lowerCount, %capCount, %seen);
my $holdout;
if (defined $holdoutPath) { open $holdout, '>', $holdoutPath or die "$holdoutPath: $!"; }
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
    my $start = 1;
    while ($text =~ /(\p{L}+)|([.!?:"\x{201C}\x{201D}\x{201E}\x{00AB}\x{00BB}\x{2014}])/g)
    {
        if (defined $1)
        {
            my $w = $1;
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

my (%fullCount, @fullOrder, $fullTotal);
open my $fu, '<', $fullPath or die "$fullPath: $!";
while (<$fu>)
{
    my ($w, $c) = split;
    next unless defined $c;
    push @fullOrder, $w unless exists $fullCount{$w};
    $fullCount{$w} += $c;
    $fullTotal += $c;
}
close $fu;

my %droppedWhy;
sub Drop { my ($why, $w, $twin) = @_; $droppedWhy{$why}{$w} = $twin // ''; return 1; }

# Typed without the Danish letters: "aa", "ae", "oe" for them, or just the
# plain letter. Edited sentences hardly do that. A spelling they use a few
# times is kept ("Aarhus").
sub DigraphTwin
{
    my ($w) = @_;
    return undef unless $w =~ /aa|ae|oe/;
    (my $twin = $w) =~ s/(aa|ae|oe)/$digraph{$1}/g;
    return $twin;
}
sub MarkTwins
{
    my ($w) = @_;
    my @at = grep { exists $markedOf{substr($w, $_, 1)} } 0 .. length($w) - 1;
    return () if !@at || @at > 6;
    my @twins = ($w);
    for my $i (@at)
    {
        my $mine = substr($w, $i, 1);
        @twins = map { my $t = $_; ($t, map { my $u = $t; substr($u, $i, 1) = $_; $u } @{ $markedOf{$mine} }) } @twins;
    }
    shift @twins;
    return @twins;
}
sub IsMissingMarks
{
    my ($w) = @_;
    return 0 if $real{$w};
    my $mineSeen = $seen{$w} // 0;
    my $mine = $fullCount{$w} // 0;
    my $twin = DigraphTwin($w);
    return Drop('digraph', $w, $twin)
        if defined $twin && $mineSeen < 3 && ($fullCount{$twin} // 0) >= 5 * $mine;
    return 0 if $mineSeen >= 3;
    for my $t (MarkTwins($w))
    {
        next unless exists $fullCount{$t} && $fullCount{$t} >= 5 * $mine;
        my $its = $seen{$t} // 0;
        return Drop('marks', $w, $t) if $its >= 3 && $its >= 20 * ($mineSeen + 1);
        return Drop('marks', $w, $t) if $mineSeen == 0 && $fullCount{$t} >= 50 * $mine;
    }
    return 0;
}

# A capital I read from the picture of a subtitle as a small l ("lngen").
sub IsMisreadI
{
    my ($w) = @_;
    return 0 unless $w =~ /^l([bcdfghjkmnpqrstvwxz].*)$/;
    my $twin = "i$1";
    return ($fullCount{$twin} // 0) >= 10 * $fullCount{$w} ? Drop('misread', $w, $twin) : 0;
}

# An English word here: the English list has it, it is a far larger part of
# English text than of these subtitles, and edited sentences hardly use it.
# Names are as common in one as in the other and stay.
sub IsEnglish
{
    my ($w, $seenHere) = @_;
    return 0 unless exists $english{$w};
    my $ratio = ($english{$w} / $englishTotal) / (($fullCount{$w} // 1) / $fullTotal);
    return $seenHere < 2 && $ratio >= 8;
}

# Whether a word is a regular form of a common one, or two common words
# written as one: Danish has far more of both than the sentences show, and
# they are one letter from each other all the time. The same endings as the
# engine's rules (src/prediction/languages/danish.cpp).
my @endings = qw(erne ernes ene enes ende ede edes este ere eren ers erens ets ens es en et er e n t r s);
sub Common { return ($fullCount{$_[0]} // 0) >= 200; }
sub IsInflected
{
    my ($w) = @_;
    for my $ending (@endings)
    {
        next unless $w =~ /^(.{3,})$ending$/;
        my $stem = $1;
        return 1 if Common($stem) || Common($stem . 'e');
        return 1 if $stem =~ /^(.*)([bdfgklmnprst])\2$/ && Common("$1$2");
    }
    return 0;
}
sub IsDerived
{
    my ($w) = @_;
    return 1 if IsInflected($w);
    for my $split (3 .. length($w) - 3)
    {
        my $head = substr($w, 0, $split);
        my $tail = substr($w, $split);
        next unless length($tail) > 3 ? Common($tail) || IsInflected($tail) : ($fullCount{$tail} // 0) >= 5000;
        return 1 if Common($head);
        return 1 if $head =~ /^(.{3,})[se]$/ && Common($1);
    }
    return 0;
}

# Subtitles have common misspellings often enough to make the list. Edited
# sentences are too few to vouch for the rare real words ("brud" is one
# letter from "brug", "sejl" from "fejl"), so a word they never use, that the
# rules above can't make, is only dropped where it looks like a slip and
# nothing else: an "l" and an "i" mixed up (subtitles from pictures), two
# letters swapped or a letter doubled or not, one edit from a word 30x or
# 100x as frequent, or, for a long word, any edit at 300x.
my @alphabet = ('a' .. 'z', split(//, $extra));
my $longWord = 8;
sub IsLikelyMisspelling
{
    my ($w) = @_;
    return 0 if $seen{$w} || $real{$w} || IsDerived($w);
    my $mine = $fullCount{$w};
    my $n = length $w;
    my (@sure, @doubled, @any);
    for my $i (0 .. $n - 1)
    {
        my $c = substr($w, $i, 1);
        push @sure, substr($w, 0, $i) . ($c eq 'i' ? 'l' : 'i') . substr($w, $i + 1) if $c eq 'i' || $c eq 'l';
        push @sure, substr($w, 0, $i) . substr($w, $i + 1, 1) . $c . substr($w, $i + 2) if $i < $n - 1;
        push @doubled, substr($w, 0, $i) . $c . substr($w, $i);
        push @doubled, substr($w, 0, $i) . substr($w, $i + 1) if $i > 0 && substr($w, $i - 1, 1) eq $c;
    }
    if ($n >= $longWord)
    {
        for my $i (0 .. $n - 1)
        {
            push @any, substr($w, 0, $i) . substr($w, $i + 1);
            push @any, map { substr($w, 0, $i) . $_ . substr($w, $i + 1) } @alphabet;
        }
        for my $i (0 .. $n)
        {
            push @any, map { substr($w, 0, $i) . $_ . substr($w, $i) } @alphabet;
        }
    }
    for my $check ([30, \@sure], [100, \@doubled], [300, \@any])
    {
        my ($ratio, $others) = @$check;
        for my $other (@$others)
        {
            return Drop('misspelt', $w, $other) if $other ne $w && ($fullCount{$other} // 0) > $ratio * $mine;
        }
    }
    return 0;
}

# The counts: subtitles plus the sentences, without the words dropped as
# typed without their letters. make_word_counts.ps1 cuts off the rare ones.
if (defined $countsOutPath)
{
    my %counts;
    for my $w (keys %fullCount)
    {
        next unless $w =~ $letters;
        my $c = $fullCount{$w} + ($seen{$w} // 0);
        next if $c < 5 || $wrongForm{$w} || IsMissingMarks($w) || IsMisreadI($w);
        $counts{$w} = $c;
    }
    %droppedWhy = ();
    open my $co, '>', $countsOutPath or die "$countsOutPath: $!";
    binmode $co, ':raw:encoding(UTF-8)';
    for my $w (sort { $counts{$b} <=> $counts{$a} || $a cmp $b } keys %counts)
    {
        print $co "$w $counts{$w}\n";
    }
    close $co;
}

my (@chosen, %chosen);
for my $w (@fullOrder)
{
    last if @chosen >= $maxWords;
    next unless $w =~ $letters;
    my $seenHere = $seen{$w} // 0;
    # One-letter words: only the real ones (in, river, island).
    next if length($w) == 1 && $w !~ /^[i\x{e5}\x{f8}]$/;
    if ($wrongForm{$w}) { Drop('wrong form', $w); next; }
    # Short ones are mostly fragments and noise unless real sentences use
    # them.
    if (length($w) <= 3 && length($w) > 1 && $seenHere < 2 && !$real{$w} && $fullCount{$w} < 200) { Drop('short', $w); next; }
    if (IsEnglish($w, $seenHere)) { Drop('English', $w); next; }
    next if IsMissingMarks($w) || IsMisreadI($w) || IsLikelyMisspelling($w);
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
    next if IsEnglish($w, 0) || grep { $chosen{$_} } MarkTwins($w);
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
        # And a sample from further down the list.
        my $step = int(@words / 80) || 1;
        print STDERR "-- every ${step}th\n", join(", ", map { $droppedWhy{$why}{$words[$_]} ne '' ? "$words[$_]>$droppedWhy{$why}{$words[$_]}" : $words[$_] } grep { $_ % $step == 0 } 0 .. $#words), "\n";
    }
}
