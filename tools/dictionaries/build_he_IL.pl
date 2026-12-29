#!/usr/bin/perl
# Builds resources/dictionaries/he_IL.txt and he_IL_names.txt, the Hebrew word
# list. Kept ASCII (Hebrew letters as code points). Same approach as
# build_el_GR.pl, without a Wikipedia word list: there is none to use, so
# subtitles and Tatoeba are all the evidence.
#
# Inputs, downloaded (not in the repo):
#   he_full.txt        hermitdave/FrequencyWords content/2018/he (CC BY-SA 4.0):
#                      word forms with OpenSubtitles counts
#   heb_sentences.tsv  Tatoeba per-language export, "id<TAB>heb<TAB>text"
#                      (CC BY 2.0 FR) - only per-word statistics are taken
#
#   perl build_he_IL.pl he_full.txt heb_sentences.tsv WORDS OUT NAMES_OUT [HOLDOUT [COUNTS_OUT]]
#
# The committed list: WORDS 150000, and scripts/make_word_counts.ps1
# -MinCount 2 on COUNTS_OUT.
#
# What is special:
# - vowel points and cantillation marks are stripped, a maqaf or hyphen
#   splits, the geresh (U+05F3) is the apostrophe. Words with a quote
#   (abbreviations) are left out: the engine leaves them alone;
# - the subtitle counts have no apostrophe at all: a word with a geresh
#   ("g'on", John) was cut in two there. Such words come from Tatoeba, and
#   the counts of their tails ("on") are given back to them;
# - a form of a letter used at a word's end (kaf, mem, nun, pe, tsadi) in the
#   middle of a word, or the middle form at its end where the other spelling
#   is far commoner, is a mistake. Loan words ending in the common pe stay
#   when Tatoeba has them or the other form is rare;
# - both spellings of a word, with and without the extra vav and yod, stay.
#
# The names file is empty: Hebrew has no capitals, and names are ordinary
# words of the main list.
#
# HOLDOUT: optional file that gets every 10th Tatoeba sentence, left out of
# every count, for measuring the result fairly.
# COUNTS_OUT: optional "word count" list for scripts/make_word_counts.ps1: the
# subtitle counts of well formed words plus the Tatoeba sentences not held out.
use strict;
use warnings;
use open qw(:std :encoding(UTF-8));

my ($fullPath, $tatoebaPath, $maxWords, $outPath, $namesOutPath, $holdoutPath, $countsOutPath) = @ARGV;
die "usage: build_he_IL.pl he_full.txt heb_sentences.tsv WORDS OUT NAMES_OUT [HOLDOUT [COUNTS_OUT]]\n"
    unless defined $namesOutPath;

my $letter = '[\x{5D0}-\x{5EA}]';
# Letters, with a geresh inside or at the end.
my $wordPattern = qr/^$letter+(?:'$letter*)*$/;
my $marks = qr/[\x{591}-\x{5BD}\x{5BF}-\x{5C7}\x{200E}\x{200F}]/;

# Middle form -> final form: kaf, mem, nun, pe, tsadi.
my %final = map { chr(hex $_->[0]) => chr(hex $_->[1]) }
    ['5DB', '5DA'], ['5DE', '5DD'], ['5E0', '5DF'], ['5E4', '5E3'], ['5E6', '5E5'];
my $finals = join '', values %final;
my $pe = chr 0x5E4;

sub Words
{
    my ($text) = @_;
    $text =~ s/$marks//g;
    $text =~ tr/\x{5F3}\x{2019}\x{2018}/'''/;
    $text =~ tr/\x{5F4}\x{201D}\x{201C}/"""/;
    return split /[^\x{5D0}-\x{5EA}'"]+/, $text;
}

sub Clean
{
    my ($w) = @_;
    $w =~ s/^'+//;
    return undef unless $w =~ $wordPattern;
    return $w;
}

# Tatoeba.
my %seen;
my $holdout;
if (defined $holdoutPath) { open $holdout, '>:encoding(UTF-8)', $holdoutPath or die "$holdoutPath: $!"; }
open my $ta, '<:encoding(UTF-8)', $tatoebaPath or die "$tatoebaPath: $!";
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
    for my $w (Words($text))
    {
        # An apostrophe at the end without a geresh letter in front of it is
        # a quotation mark.
        $w =~ s/'+$// unless $w =~ /[\x{5D2}\x{5D6}\x{5E6}\x{5EA}\x{5E5}]'$/;
        my $c = Clean($w);
        $seen{$c}++ if defined $c;
    }
}
close $ta;
close $holdout if $holdout;

my (%count);
open my $fu, '<:encoding(UTF-8)', $fullPath or die "$fullPath: $!";
while (<$fu>)
{
    my ($w, $c) = split;
    next unless defined $c;
    for my $part (Words($w))
    {
        next if $part =~ /"/;
        my $clean = Clean($part);
        $count{$clean} += $c if defined $clean;
    }
}
close $fu;

# The geresh words: the subtitles hold their tails.
my (%tailOf, %fragment);
for my $w (grep { /'$letter/ } keys %seen)
{
    my @parts = split /'/, $w;
    my $tail = $parts[-1];
    next if length($tail) < 2 || $seen{$tail};
    push @{ $tailOf{$tail} }, $w;
    $fragment{$_} = 1 for grep { length >= 2 && !$seen{$_} } @parts;
}
for my $tail (sort keys %tailOf)
{
    my $total = 0;
    $total += $seen{$_} for @{ $tailOf{$tail} };
    my $sub = $count{$tail} // 0;
    $count{$_} += int($sub * $seen{$_} / $total) for @{ $tailOf{$tail} };
}
# Tails of the common names no Tatoeba sentence of the set happens to have,
# as they show up at the top of the counts.
$fragment{ join '', map { chr hex } split ' ', $_ } = 1 for
    '5D5 5E8 5D2', '5D5 5E0', '5D9 5D9 5DE 5E1', '5D5 5E0 5D9';
for my $w (keys %seen)
{
    $count{$w} += $seen{$w} * 40 if $w =~ /'/;
}

my %droppedWhy;
sub Drop { my ($why, $w, $twin) = @_; $droppedWhy{$why}{$w} = $twin // ''; return 1; }

# A slip of the fingers the subtitles have often enough to make the list: a
# longer word edited sentences never use, one letter left out, typed twice or
# swapped with its neighbour away from a word 500x as common.
my @alphabet = map { chr } 0x5D0 .. 0x5EA;
sub IsSlip
{
    my ($w) = @_;
    my $n = length $w;
    return 0 if $n < 5;
    # Doubled letters at the start are prefixes on a word beginning with the
    # same letter ("that years"), and the doubled vav and yod are spellings
    # in their own right.
    for my $i (2 .. $n - 1)
    {
        next unless substr($w, $i - 1, 1) eq substr($w, $i, 1);
        my $other = substr($w, 0, $i) . substr($w, $i + 1);
        my $ratio = substr($w, $i, 1) =~ /[\x{5D5}\x{5D9}]/ ? 1000 : 500;
        return Drop('slip', $w, $other) if ($count{$other} // 0) >= $ratio * $count{$w};
    }
    # Two swapped letters often give another real word in so dense an
    # alphabet: only a far commoner one.
    for my $i (1 .. $n - 2)
    {
        my $other = substr($w, 0, $i) . substr($w, $i + 1, 1) . substr($w, $i, 1) . substr($w, $i + 2);
        return Drop('slip', $w, $other) if $other ne $w && ($count{$other} // 0) >= 2000 * $count{$w};
    }
    return 0;
}

# Subtitle lines stored back to front.
sub IsReversed
{
    my ($w) = @_;
    return 0 if length($w) < 3;
    return Drop('reversed', $w) if $w =~ /^[$finals]/;
    my $back = reverse $w;
    my $last = substr $back, -1;
    $back = substr($back, 0, -1) . $final{$last} if exists $final{$last};
    return 0 if $back eq $w;
    return Drop('reversed', $w, $back) if ($count{$back} // 0) >= 500 * $count{$w};
    return 0;
}

# Real two-letter words are common ones; rare pairs are fragments of names.
my $minShort = 2000;
sub Wanted
{
    my ($w) = @_;
    return 0 if length($w) < 2;
    if ($w =~ /[$finals](?=$letter)/) { Drop('final inside', $w); return 0; }
    my $last = substr $w, -1;
    if (exists $final{$last})
    {
        my $twin = substr($w, 0, -1) . $final{$last};
        my $need = $last eq $pe ? 10 : 3;
        if (($count{$twin} // 0) >= $need * $count{$w} && !($seen{$w} && $last eq $pe))
        {
            Drop('final form', $w, $twin);
            return 0;
        }
    }
    return 1 if $seen{$w};
    if ($fragment{$w}) { Drop('fragment', $w); return 0; }
    if (length($w) == 2 && $count{$w} < $minShort) { Drop('short', $w); return 0; }
    return 0 if IsReversed($w) || IsSlip($w);
    return 1;
}

my @order = sort { $count{$b} <=> $count{$a} || $a cmp $b } keys %count;
my (@chosen, %chosen, %counts);
for my $w (@order)
{
    last if $count{$w} < 2;
    next unless Wanted($w);
    $counts{$w} = $count{$w};
    next if @chosen >= $maxWords;
    push @chosen, $w;
    $chosen{$w} = 1;
}

if (defined $countsOutPath)
{
    for my $w (keys %seen) { $counts{$w} += $seen{$w}; }
    open my $co, '>:raw:encoding(UTF-8)', $countsOutPath or die "$countsOutPath: $!";
    for my $w (sort { $counts{$b} <=> $counts{$a} || $a cmp $b } keys %counts)
    {
        print $co "$w $counts{$w}\n";
    }
    close $co;
}

open my $out, '>:raw:encoding(UTF-8)', $outPath or die "$outPath: $!";
print $out "$_ $count{$_}\n" for @chosen;
close $out;

open my $no, '>:raw:encoding(UTF-8)', $namesOutPath or die "$namesOutPath: $!";
close $no;

printf STDERR "%d words; dropped: %s\n", scalar(@chosen),
    join(", ", map { "$_ " . keys %{ $droppedWhy{$_} } } sort keys %droppedWhy);
if ($ENV{PI_DROP_REPORT})
{
    for my $why (sort keys %droppedWhy)
    {
        my @words = sort { ($count{$b} // 0) <=> ($count{$a} // 0) || $a cmp $b } keys %{ $droppedWhy{$why} };
        my $n = @words < 60 ? scalar @words : 60;
        my @sample = (@words[0 .. $n - 1], '...', grep { defined } @words[ map { int($_ * @words / 40) } 0 .. 39 ]);
        print STDERR "== $why\n", join(", ", map { ($droppedWhy{$why}{$_} // '') ne '' ? "$_>$droppedWhy{$why}{$_}" : $_ } @sample), "\n";
    }
}
