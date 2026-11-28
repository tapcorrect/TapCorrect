#!/usr/bin/perl
# Builds resources/dictionaries/de_DE.txt, a larger German word list with
# real casing. Kept ASCII (umlauts as \x{..}).
#
# Inputs, downloaded (not in the repo):
#   de_full.txt        hermitdave/FrequencyWords content/2018/de (CC BY-SA 4.0):
#                      lowercase word forms with OpenSubtitles counts
#   deu_sentences.tsv  Tatoeba per-language export, "id<TAB>deu<TAB>text"
#                      (CC BY 2.0 FR) - only used to count how each word
#                      is cased mid-sentence; no sentence ends up in the
#                      output
# and from the repo: the current de_DE.txt (its hand-made casing is the
# fallback for words Tatoeba has too little evidence on) and en_US.txt.
#
#   perl build_de_DE.pl de_full.txt deu_sentences.tsv de_DE.txt en_US.txt WORDS OUT [HOLDOUT]
#
# WORDS: how many words to keep (most frequent first). HOLDOUT: optional
# file that gets every 10th Tatoeba sentence - those are left out of the
# casing counts, so they can measure the result fairly
# (prediction_tests.exe --audit de HOLDOUT).
use strict;
use warnings;
use open qw(:std :encoding(UTF-8));

my ($fullPath, $tatoebaPath, $currentPath, $englishPath, $maxWords, $outPath, $holdoutPath) = @ARGV;
die "usage: build_de_DE.pl de_full.txt deu_sentences.tsv de_DE.txt en_US.txt WORDS OUT [HOLDOUT]\n"
    unless defined $outPath;

my $letters = qr/^[a-z\x{e4}\x{f6}\x{fc}\x{df}\x{e9}]+$/;

# Subtitle OCR noise removed on purpose, and the English apostrophe
# fragments the English list dropped too ("didn" from "didn't", "re" from
# "we're") - left here, the language detection would take them for German
# words.
my %removed = map { $_ => 1 } qw(lhr lhre lch lhnen lhren lhrem lhrer ll ln lm ii
    didn couldn doesn wouldn shouldn shan isn wasn aren weren hasn hadn mustn needn re ve em);

my %english;
open my $en, '<', $englishPath or die "$englishPath: $!";
while (<$en>) { my ($w) = split; $english{lc $w} = 1 if defined $w; }
close $en;

# The current list: its casing (hand-checked nouns, stopwords kept
# lowercase, "Hallo"/"Bitte" fixed by hand) and counts.
my (%currentForm, %currentCount);
open my $cur, '<', $currentPath or die "$currentPath: $!";
while (<$cur>)
{
    my ($w, $c) = split;
    next unless defined $c;
    $currentForm{lc $w} //= $w;
    $currentCount{lc $w} += $c;
}
close $cur;

# Tatoeba: how each word is written when it isn't starting a sentence (or
# a quote), where German capitalizes nouns and only nouns.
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
    while ($text =~ /(\p{L}+)|([.!?:"\x{201E}\x{201C}\x{00AB}\x{00BB}])/g)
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

my (%fullCount, @fullOrder);
open my $fu, '<', $fullPath or die "$fullPath: $!";
while (<$fu>)
{
    my ($w, $c) = split;
    next unless defined $c;
    push @fullOrder, $w unless exists $fullCount{$w};
    $fullCount{$w} += $c;
}
close $fu;

# Which words to keep: the most frequent ones that look like German.
my (@chosen, %chosen);
for my $w (@fullOrder)
{
    last if @chosen >= $maxWords;
    next unless $w =~ $letters;
    next if $removed{$w};
    if (!exists $currentForm{$w})
    {
        next if length($w) < 2;
        # More English isn't wanted: only with evidence it's German too.
        next if $english{$w} && ($seen{$w} // 0) < 3;
        # OCR swapping "I" and "l" ("lhm" for "ihm"), unless real.
        if (!$seen{$w} && $w =~ /^([li])(.+)$/)
        {
            my $twin = ($1 eq 'l' ? 'i' : 'l') . $2;
            next if ($fullCount{$twin} // 0) > 20 * $fullCount{$w};
        }
        # Common misspellings ("vieleicht", "eigendlich", "gesehn") - see
        # IsLikelyMisspelling.
        next if ($seen{$w} // 0) < 3 && IsLikelyMisspelling($w);
    }
    push @chosen, $w;
    $chosen{$w} = 1;
}

# Subtitles have common misspellings often enough to make the list, where
# they'd count as correct and never be fixed. Same rule as
# build_en_US.pl: one edit (deletion, insertion, substitution,
# transposition) away from a word at least 20x as frequent, and (nearly)
# absent from Tatoeba's edited sentences, where real rare words show up.
sub IsLikelyMisspelling
{
    my ($w) = @_;
    my $limit = 20 * $fullCount{$w};
    my $n = length $w;
    my @letters = ('a' .. 'z', "\x{e4}", "\x{f6}", "\x{fc}", "\x{df}");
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
# Everything the current list has stays (it's all frequent anyway).
for my $w (sort { $currentCount{$b} <=> $currentCount{$a} } keys %currentCount)
{
    next if $chosen{$w};
    push @chosen, $w;
    $chosen{$w} = 1;
    $fullCount{$w} //= $currentCount{$w};
}

# Casing. With enough Tatoeba evidence: capitalized (nearly always written
# that way), lowercase (nearly never), or both - a word that's a noun and
# something else ("Lachen"/"lachen", "Liebe"/"liebe"), listed twice with
# the count split by usage, so Dictionary::IsValidCasing accepts either.
# Without evidence: the current list's casing, else a noun-shape guess.
my $minEvidence = 5;
my %capNoun;
for my $w (@chosen)
{
    my $n = ($lowerCount{$w} // 0) + ($capCount{$w} // 0);
    if ($n >= $minEvidence) { $capNoun{$w} = 1 if ($capCount{$w} // 0) >= 0.85 * $n; }
    elsif (($currentForm{$w} // '') =~ /^\p{Lu}/) { $capNoun{$w} = 1; }
}
my @nounSuffixes = ('ung', 'ungen', 'heit', 'heiten', 'keit', 'keiten', 'schaft', 'schaften',
    'tion', 'tionen', "t\x{e4}t", "t\x{e4}ten", 'ismus', 'nis', 'nisse', 'chen', 'lein', 'tum');

sub NounShaped
{
    my ($w) = @_;
    for my $suffix (@nounSuffixes)
    {
        return 1 if length($w) > length($suffix) + 2 && substr($w, -length($suffix)) eq $suffix;
    }
    # An inflected form of a known noun: "konzepts", "abschnitte".
    for my $ending ('s', 'es', 'e', 'en', 'n', 'er', 'ern')
    {
        next unless length($w) > length($ending) + 3 && substr($w, -length($ending)) eq $ending;
        return 1 if $capNoun{substr($w, 0, -length($ending))};
    }
    # A compound ending in a known noun: "kundenbetreuung".
    for my $i (3 .. length($w) - 4)
    {
        return 1 if $capNoun{substr($w, $i)};
    }
    return 0;
}

my @lines;
for my $w (@chosen)
{
    my $count = $fullCount{$w};
    my $lower = $lowerCount{$w} // 0;
    my $cap = $capCount{$w} // 0;
    my $n = $lower + $cap;
    if ($n >= $minEvidence)
    {
        my $share = $cap / $n;
        if ($share >= 0.85) { push @lines, [ucfirst $w, $count]; }
        elsif ($share <= 0.15) { push @lines, [$w, $count]; }
        else
        {
            my $capPart = int($count * $share + 0.5);
            $capPart = 1 if $capPart < 1;
            $capPart = $count - 1 if $capPart >= $count;
            push @lines, [ucfirst $w, $capPart], [$w, $count - $capPart];
        }
    }
    elsif (exists $currentForm{$w}) { push @lines, [$currentForm{$w}, $count]; }
    elsif (NounShaped($w)) { push @lines, [ucfirst $w, $count]; }
    else { push @lines, [$w, $count]; }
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

printf STDERR "%d words, %d lines\n", scalar(@chosen), scalar(@lines);
