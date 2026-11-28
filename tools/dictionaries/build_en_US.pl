#!/usr/bin/perl
# Builds resources/dictionaries/en_US.txt, a larger English word list. Kept
# ASCII. Same approach as build_de_DE.pl.
#
# Inputs, downloaded (not in the repo):
#   en_full.txt        hermitdave/FrequencyWords content/2018/en (CC BY-SA 4.0)
#   eng_sentences.tsv  Tatoeba per-language export (CC BY 2.0 FR) - only
#                      used to count how each word is cased mid-sentence
# and from the repo: the current en_US.txt (its hand-made entries - the
# contractions with their estimated counts, "I'm" etc. - are kept as they
# are) and en_US_names.txt.
#
#   perl build_en_US.pl en_full.txt eng_sentences.tsv en_US.txt en_US_names.txt WORDS OUT [HOLDOUT]
#
# HOLDOUT: optional file that gets every 10th Tatoeba sentence, left out of
# the casing counts, for measuring the result fairly.
use strict;
use warnings;
use open qw(:std :encoding(UTF-8));

my ($fullPath, $tatoebaPath, $currentPath, $namesPath, $maxWords, $outPath, $holdoutPath) = @ARGV;
die "usage: build_en_US.pl en_full.txt eng_sentences.tsv en_US.txt en_US_names.txt WORDS OUT [HOLDOUT]\n"
    unless defined $outPath;

# Removed on purpose: subtitle OCR noise and two-letter fragments, the
# apostrophe fragments the real contractions replaced, and a misspelling the
# filter below misses because Tatoeba has it a few times.
my %removed = map { $_ => 1 } qw(
    lt re ls lf ll ve ii ln iike un yu wu th yi ou ji iot ng iet iove
    didn doesn isn wasn wouldn couldn aren ain shouldn weren hasn hadn mustn needn shan
    untill);

my %names;
open my $na, '<', $namesPath or die "$namesPath: $!";
while (<$na>) { my ($w) = split; $names{lc $w} = 1 if defined $w; }
close $na;

# The current list: kept as is (forms, casing, counts).
my (@currentLines, %current);
open my $cur, '<', $currentPath or die "$currentPath: $!";
while (<$cur>)
{
    my ($w, $c) = split;
    next unless defined $c;
    push @currentLines, [$w, $c];
    $current{lc $w} = 1;
}
close $cur;

# Tatoeba: how each word is written when it isn't starting a sentence or a
# quote - in English, capitalized there means a proper noun (Monday,
# English, Tom), plus "I".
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
    while ($text =~ /([A-Za-z]+)|([.!?:"\x{201C}\x{201D}])/g)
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

# New words: the most frequent ones beyond the current list.
my $wanted = $maxWords - scalar(@currentLines);
my @newWords;
my %fullCount;
open my $fu, '<', $fullPath or die "$fullPath: $!";
while (<$fu>)
{
    my ($w, $c) = split;
    next unless defined $c;
    $fullCount{$w} = $c;
}
close $fu;
for my $w (sort { $fullCount{$b} <=> $fullCount{$a} || $a cmp $b } keys %fullCount)
{
    last if @newWords >= $wanted;
    next unless $w =~ /^[a-z]+$/;
    next if $current{$w} || $removed{$w};
    # Short ones are mostly fragments and noise unless real sentences use them.
    next if length($w) <= 3 && ($seen{$w} // 0) < 3;
    # OCR swapping "I" and "l" ("lt" for "It"), unless real.
    if (!$seen{$w} && $w =~ /^([li])(.+)$/)
    {
        my $twin = ($1 eq 'l' ? 'i' : 'l') . $2;
        next if ($fullCount{$twin} // 0) > 20 * $fullCount{$w};
    }
    # Common misspellings: subtitles have "seperate", "definately",
    # "becuase" often enough to make the list, and in the list they'd count
    # as correct and never be fixed. Dropped: one edit (deletion,
    # insertion, substitution or transposition) away from a word at least
    # 20x as frequent, and (nearly) absent from Tatoeba's edited sentences,
    # where real rare words do show up.
    next if ($seen{$w} // 0) < 3 && IsLikelyMisspelling($w);
    push @newWords, $w;
}

sub IsLikelyMisspelling
{
    my ($w) = @_;
    my $limit = 20 * $fullCount{$w};
    my $n = length $w;
    my @letters = ('a' .. 'z');
    for my $i (0 .. $n - 1)
    {
        my $deleted = substr($w, 0, $i) . substr($w, $i + 1);
        return 1 if ($fullCount{$deleted} // 0) > $limit;
        if ($i < $n - 1)
        {
            my $swapped = substr($w, 0, $i) . substr($w, $i + 1, 1) . substr($w, $i, 1) . substr($w, $i + 2);
            return 1 if ($fullCount{$swapped} // 0) > $limit;
        }
        for my $c (@letters)
        {
            next if $c eq substr($w, $i, 1);
            my $replaced = substr($w, 0, $i) . $c . substr($w, $i + 1);
            return 1 if ($fullCount{$replaced} // 0) > $limit;
        }
    }
    for my $i (0 .. $n)
    {
        for my $c (@letters)
        {
            my $inserted = substr($w, 0, $i) . $c . substr($w, $i);
            return 1 if ($fullCount{$inserted} // 0) > $limit;
        }
    }
    return 0;
}

# Casing. With enough Tatoeba evidence: capitalized (nearly always written
# that way - a proper noun), lowercase, or both ("May"/"may", "Bill"/"bill")
# with the count split by usage. Otherwise lowercase - except a known name
# that's rare as a word, which the separate names check capitalizes (the
# names list only applies to words the main list doesn't have).
my $minEvidence = 5;
sub Forms
{
    my ($w, $count) = @_;
    my $lower = $lowerCount{$w} // 0;
    my $cap = $capCount{$w} // 0;
    my $n = $lower + $cap;
    if ($n >= $minEvidence)
    {
        my $share = $cap / $n;
        return ([ucfirst $w, $count]) if $share >= 0.85;
        return ([$w, $count]) if $share <= 0.15;
        my $capPart = int($count * $share + 0.5);
        $capPart = 1 if $capPart < 1;
        $capPart = $count - 1 if $capPart >= $count;
        return ([ucfirst $w, $capPart], [$w, $count - $capPart]);
    }
    return ([ucfirst $w, $count]) if $names{$w} && $count < 20000;
    return ([$w, $count]);
}

my @lines;
for my $entry (@currentLines)
{
    my ($form, $count) = @$entry;
    # Hand-made entries with an apostrophe or capital ("I'm", "don't") stay
    # exactly as they are.
    if ($form =~ /['A-Z]/) { push @lines, [$form, $count]; next; }
    push @lines, Forms($form, $count);
}
push @lines, Forms($_, $fullCount{$_}) for @newWords;

my $i = 0;
my %order = map { $_->[0] => $i++ } @lines;
open my $out, '>', $outPath or die "$outPath: $!";
binmode $out, ':raw:encoding(UTF-8)';
for my $line (sort { $b->[1] <=> $a->[1] || $order{$a->[0]} <=> $order{$b->[0]} } @lines)
{
    print $out "$line->[0] $line->[1]\n";
}
close $out;
printf STDERR "%d words (%d kept, %d new), %d lines\n",
    scalar(@currentLines) + scalar(@newWords), scalar(@currentLines), scalar(@newWords), scalar(@lines);
