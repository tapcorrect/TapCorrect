#!/usr/bin/perl
# Builds resources/dictionaries/uk_UA.txt and uk_UA_names.txt, the Ukrainian
# word list. Kept ASCII; Cyrillic letters are written as code points.
#
# Inputs, downloaded (not in the repo):
#   uk_full.txt        hermitdave/FrequencyWords content/2018/uk (CC BY-SA 4.0):
#                      lowercase forms with OpenSubtitles counts. A small
#                      list with a lot of Russian in it.
#   ukr_sentences.tsv  Tatoeba per-language export, "id<TAB>ukr<TAB>text"
#                      (CC BY 2.0 FR): per-word statistics only
#   ukwiki.txt         IlyaSemenov/wikipedia-word-frequency, ukwiki (CC BY-SA):
#                      "word count" per line from Ukrainian Wikipedia
#
#   perl build_uk_UA.pl uk_full.txt ukr_sentences.tsv ukwiki.txt WORDS OUT NAMES_OUT [HOLDOUT [COUNTS_OUT]]
#
# HOLDOUT: optional file that gets every 10th Tatoeba sentence, left out of
# every count, for measuring the result fairly.
# COUNTS_OUT: optional "word count" list for scripts/make_word_counts.ps1,
# run with -MinCount 15: the list is small for so many endings, and the lower
# bar keeps far more rare words as typed.
#
# Unlike the other builders the words are not taken in subtitle order: the
# subtitle list is too small for a language with so many endings, so a word's
# frequency is a mix of all three sources.
use strict;
use warnings;
use open qw(:std :encoding(UTF-8));

my ($fullPath, $tatoebaPath, $wikiPath, $maxWords, $outPath, $namesOutPath, $holdoutPath, $countsOutPath) = @ARGV;
die "usage: build_uk_UA.pl uk_full.txt ukr_sentences.tsv ukwiki.txt WORDS OUT NAMES_OUT [HOLDOUT [COUNTS_OUT]]\n"
    unless defined $namesOutPath;

# The alphabet: a..shcha, soft sign, yu, ya and ie, i, yi, ghe with upturn.
# Russian yeru, e, io and the hard sign are not in it, so words with them
# drop out on their own.
my $alphabet = "\x{430}\x{431}\x{432}\x{433}\x{491}\x{434}\x{435}\x{454}\x{436}\x{437}\x{438}\x{456}\x{457}"
    . "\x{439}\x{43a}\x{43b}\x{43c}\x{43d}\x{43e}\x{43f}\x{440}\x{441}\x{442}\x{443}\x{444}\x{445}\x{446}\x{447}"
    . "\x{448}\x{449}\x{44c}\x{44e}\x{44f}";
# An apostrophe only between letters and before ya, yu, ie or yi.
my $word = qr/^[$alphabet]+(?:'(?=[\x{44f}\x{44e}\x{454}\x{457}])[$alphabet]+)*$/;
# Letters Russian doesn't have: a word with one is no Russian word.
my $ukrainianOnly = qr/[\x{454}\x{456}\x{457}\x{491}']/;
# All apostrophes are one: U+2019, U+02BC and the grave accent.
sub Normal { my ($w) = @_; $w =~ s/[\x{2019}\x{2bc}`]/'/g; return $w; }

# Misspellings and Russian words the sources have often enough to make the
# list: the Russian "what", "only", "now" and the like are caught by the
# evidence test below, these slip through it.
my %wrongForm = map { $_ => 1 } (
    "\x{448}\x{43e}\x{441}\x{44c}",                         # shos' for shchos'
);

# Tatoeba: how often each word is used, and how it is cased mid-sentence.
my (%lowerCount, %capCount, %seen);
my $seenTotal = 0;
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
    while ($text =~ /(\p{L}+(?:['\x{2019}\x{2bc}]\p{L}+)*)|([.!?:"\x{201C}\x{201D}\x{201E}\x{00AB}\x{00BB}\x{2014}])/g)
    {
        if (defined $1)
        {
            my $w = Normal($1);
            my $l = lc $w;
            $seen{$l}++;
            $seenTotal++;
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

# A hyphenated word is typed as its parts.
sub ReadCounts
{
    my ($path) = @_;
    my (%count, $total);
    open my $in, '<', $path or die "$path: $!";
    while (<$in>)
    {
        my ($w, $c) = split;
        next unless defined $c;
        for my $part (split /-/, Normal($w))
        {
            next unless $part =~ $word;
            $count{$part} += $c;
            $total += $c;
        }
    }
    close $in;
    return (\%count, $total);
}
my ($sub, $subTotal) = ReadCounts($fullPath);
my ($wiki, $wikiTotal) = ReadCounts($wikiPath);
if (defined $countsOutPath)
{
    open my $co, '>', $countsOutPath or die "$countsOutPath: $!";
    binmode $co, ':raw:encoding(UTF-8)';
    for my $w (sort { $wiki->{$b} <=> $wiki->{$a} || $a cmp $b } keys %$wiki)
    {
        print $co "$w $wiki->{$w}\n";
    }
    close $co;
}

# One frequency from the three sources, on the scale of the other lists (the
# engine's thresholds count in it): subtitles for everyday speech, Tatoeba for
# correct everyday sentences, Wikipedia for the many forms neither has.
my $scale = 200_000_000;
my %score;
for my $w (keys %$sub, keys %$wiki, keys %seen)
{
    next if exists $score{$w} || $w !~ $word;
    $score{$w} = $scale * (0.45 * ($sub->{$w} // 0) / $subTotal + 0.25 * ($seen{$w} // 0) / $seenTotal
        + 0.30 * ($wiki->{$w} // 0) / $wikiTotal);
}

my %droppedWhy;
sub Drop { my ($why, $w, $twin) = @_; $droppedWhy{$why}{$w} = $twin // ''; return 1; }

# Russian words the subtitle list is full of: often in the subtitles, hardly
# in Ukrainian Wikipedia or sentences. Only words that could be Russian.
sub IsRussian
{
    my ($w) = @_;
    return 0 if $w =~ $ukrainianOnly;
    my $s = $sub->{$w} // 0;
    my $t = $seen{$w} // 0;
    my $k = $wiki->{$w} // 0;
    return 1 if $s > 10 * $k && $s > 100 * $t;
    return 1 if !$t && $k < 3 * $s;
    # Wikipedia quotes Russian titles: a few uses there alone say little.
    return 1 if !$t && !$s && $k < 100;
    return 0;
}

# Too little to tell a word from a slip or noise.
sub IsThin
{
    my ($w) = @_;
    return !$seen{$w} && ($wiki->{$w} // 0) < 30 && ($sub->{$w} // 0) < 3;
}

# Words typed without their marks (i for yi, ghe for ghe with upturn) or
# without the apostrophe, weighed against the spelling with them.
my %plain = ("\x{457}" => "\x{456}", "\x{491}" => "\x{433}");
sub Base { my ($w) = @_; $w =~ s/([\x{457}\x{491}])/$plain{$1}/g; $w =~ s/'//g; return $w; }
sub Marks { my ($w) = @_; my $n = () = $w =~ /[\x{457}\x{491}']/g; return $n; }
my %best;
for my $w (keys %score)
{
    next unless Marks($w);
    my $b = Base($w);
    $best{$b} = $w if !$best{$b} || $score{$w} > $score{$best{$b}};
}
sub IsMissingMarks
{
    my ($w) = @_;
    my $twin = $best{Base($w)};
    return 0 unless defined $twin && $twin ne $w && Marks($twin) > Marks($w);
    return 0 unless $score{$twin} >= 10 * $score{$w};
    # A word of its own that sentences or Wikipedia use a lot stays.
    return 0 if ($seen{$w} // 0) >= 5 || ($wiki->{$w} // 0) >= 300;
    return Drop('marks', $w, $twin);
}

# A word only the subtitles have, one slip from one far more common.
my @letters = split //, $alphabet;
sub IsLikelyMisspelling
{
    my ($w) = @_;
    return 0 if ($wiki->{$w} // 0) >= 30 || $seen{$w};
    my $limit = 100 * $score{$w};
    my $n = length $w;
    for my $i (0 .. $n - 1)
    {
        my $mine = substr($w, $i, 1);
        return 1 if ($score{substr($w, 0, $i) . substr($w, $i + 1)} // 0) > $limit;
        return 1 if $i < $n - 1 && ($score{substr($w, 0, $i) . substr($w, $i + 1, 1) . $mine . substr($w, $i + 2)} // 0) > $limit;
        for my $c (@letters)
        {
            next if $c eq $mine;
            return 1 if ($score{substr($w, 0, $i) . $c . substr($w, $i + 1)} // 0) > $limit;
        }
    }
    for my $i (0 .. $n)
    {
        for my $c (@letters)
        {
            return 1 if ($score{substr($w, 0, $i) . $c . substr($w, $i)} // 0) > $limit;
        }
    }
    return 0;
}

# One-letter words: and, would, in (u, v), indeed (zh), with (z), but (a), I, oh, o, y (i).
my $oneLetter = qr/^[\x{430}\x{431}\x{432}\x{436}\x{437}\x{438}\x{439}\x{43e}\x{443}\x{454}\x{456}\x{44f}]$/;
my (@chosen, %chosen);
for my $w (sort { $score{$b} <=> $score{$a} || $a cmp $b } keys %score)
{
    last if @chosen >= $maxWords;
    my $t = $seen{$w} // 0;
    next if length($w) == 1 && $w !~ $oneLetter;
    if ($wrongForm{$w}) { Drop('wrong form', $w); next; }
    if (IsThin($w)) { next; }
    # Short ones are mostly fragments and initials unless sentences use them.
    if (length($w) == 2 && $t < 3) { Drop('short', $w); next; }
    if (length($w) == 3 && !$t && ($wiki->{$w} // 0) < 1000) { Drop('short', $w); next; }
    if (IsRussian($w)) { Drop('Russian', $w); next; }
    next if length($w) > 1 && IsMissingMarks($w);
    if (IsLikelyMisspelling($w)) { Drop('misspelt', $w); next; }
    push @chosen, $w;
    $chosen{$w} = 1;
}

# Casing from Tatoeba: capitalized (a proper noun), lowercase, or both with
# the count split by usage. Without evidence, lowercase.
sub Forms
{
    my ($w, $count) = @_;
    my $lower = $lowerCount{$w} // 0;
    my $cap = $capCount{$w} // 0;
    my $n = $lower + $cap;
    if ($n >= 4 && $lower == 0)
    {
        return ([ucfirst $w, $count]);
    }
    if ($n >= 5)
    {
        my $share = $cap / $n;
        return ([ucfirst $w, $count]) if $share >= 0.85 && $lower < 10;
        return ([$w, $count]) if $share <= 0.15;
        my $capPart = int($count * $share + 0.5);
        $capPart = 1 if $capPart < 1;
        $capPart = $count - 1 if $capPart >= $count;
        return ([ucfirst $w, $capPart], [$w, $count - $capPart]) if $count > 1;
    }
    return ([$w, $count]);
}

my @lines;
push @lines, Forms($_, int($score{$_}) || 1) for @chosen;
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
# sentence nearly always.
my %chosenBase = map { Base($_) => 1 } @chosen;
my @names;
for my $w (sort { ($capCount{$b} // 0) <=> ($capCount{$a} // 0) || $a cmp $b } keys %capCount)
{
    next if $chosen{$w} || $w !~ $word || length($w) < 3;
    my $cap = $capCount{$w};
    next unless $cap >= 3 && $cap >= 0.95 * ($cap + ($lowerCount{$w} // 0));
    next if $chosenBase{Base($w)};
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
        my @words = sort { ($score{$b} // 0) <=> ($score{$a} // 0) || $a cmp $b } keys %{ $droppedWhy{$why} };
        my $n = @words < 120 ? scalar @words : 120;
        print STDERR "== $why\n", join(", ", map { $droppedWhy{$why}{$_} ne '' ? "$_>$droppedWhy{$why}{$_}" : $_ } @words[0 .. $n - 1]), "\n";
    }
}
