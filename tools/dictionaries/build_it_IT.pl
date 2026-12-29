#!/usr/bin/perl
# Builds resources/dictionaries/it_IT.txt and it_IT_names.txt, the Italian
# word list. Kept ASCII. Same approach as build_es_ES.pl.
#
# Inputs, downloaded (not in the repo):
#   it_full.txt        hermitdave/FrequencyWords content/2018/it (CC BY-SA 4.0):
#                      lowercase forms with OpenSubtitles counts; elided words
#                      are already split ("l'" + "amico")
#   ita_sentences.tsv  Tatoeba per-language export, "id<TAB>ita<TAB>text"
#                      (CC BY 2.0 FR) - only per-word statistics are taken:
#                      how each word is cased mid-sentence, and whether
#                      edited sentences use it at all
#   itwiki.txt         IlyaSemenov/wikipedia-word-frequency, itwiki (CC BY-SA):
#                      "word count" per line from Italian Wikipedia - to tell a
#                      wrong accent ("perch\x{e8}") from a real word
# and from the repo: en_US.txt (English words need evidence they're used in
# Italian text).
#
#   perl build_it_IT.pl it_full.txt ita_sentences.tsv itwiki.txt en_US.txt WORDS OUT NAMES_OUT [HOLDOUT [COUNTS_OUT]]
#
# HOLDOUT: optional file that gets every 10th Tatoeba sentence, left out of
# every count, for measuring the result fairly.
# COUNTS_OUT: optional "word count" list for scripts/make_word_counts.ps1,
# the Wikipedia counts with every elided word ("l'anno") also counted as the
# word after the apostrophe ("anno"), as the engine reads it.
use strict;
use warnings;
use open qw(:std :encoding(UTF-8));

my ($fullPath, $tatoebaPath, $wikiPath, $englishPath, $maxWords, $outPath, $namesOutPath, $holdoutPath, $countsOutPath) = @ARGV;
die "usage: build_it_IT.pl it_full.txt ita_sentences.tsv itwiki.txt en_US.txt WORDS OUT NAMES_OUT [HOLDOUT [COUNTS_OUT]]\n"
    unless defined $namesOutPath;

# a-z, the grave vowels and e acute. Italian writes an accent on the last
# letter only; elsewhere it marks a rare reading and is mostly noise.
my $accented = "\x{e0}\x{e8}\x{e9}\x{ec}\x{f2}\x{f9}";
my $letters = qr/^[a-z$accented]+$/;
my %plain = ("\x{e0}" => 'a', "\x{e8}" => 'e', "\x{e9}" => 'e', "\x{ec}" => 'i', "\x{f2}" => 'o', "\x{f9}" => 'u');
my %accentsOf;
push @{ $accentsOf{$plain{$_}} }, $_ for sort keys %plain;

# Pairs that are two words, both spellings right: nothing here is dropped for
# its accent, however rare one of the two is in the sentences.
my %realPair = map { $_ => 1 } (
    'e', "\x{e8}", 'la', "l\x{e0}", 'li', "l\x{ec}", 'si', "s\x{ec}", 'se', "s\x{e9}", 'ne', "n\x{e9}",
    'da', "d\x{e0}", 'di', "d\x{ec}", 'te', "t\x{e8}", 'meta', "met\x{e0}", 'pero', "per\x{f2}",
    'papa', "pap\x{e0}", 'faro', "far\x{f2}", 'ancora', "ancor\x{e0}", 'principi', "princip\x{ec}");

# Words written with an apostrophe at the end (short forms), kept whole. The
# imperatives ("fa'", "di'") are in it_IT_abbreviations.txt instead.
my @apostrophed = ("po'");

my %english;
open my $en, '<', $englishPath or die "$englishPath: $!";
while (<$en>) { my ($w) = split; $english{lc $w} = 1 if defined $w; }
close $en;

# Tatoeba: how each word is written when it isn't starting a sentence or a
# quote - Italian capitalizes proper nouns there and nothing else (not
# weekdays, months or languages). "l'Italia": the word after an apostrophe is
# inside the sentence.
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
    while ($text =~ /(\p{L}+(?:['\x{2019}](?![\p{L}]))?)|([.!?:"\x{201C}\x{201D}\x{00AB}\x{00BB}\x{2014}])/g)
    {
        if (defined $1)
        {
            my $w = $1;
            $w =~ s/\x{2019}/'/g;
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

my (%wikiCount, %countsForEngine);
open my $wi, '<', $wikiPath or die "$wikiPath: $!";
while (<$wi>)
{
    my ($w, $c) = split;
    next unless defined $c;
    my $plainWord = $w;
    $plainWord =~ s/^.*['\x{2019}]//;
    $countsForEngine{$plainWord} += $c if $plainWord =~ $letters;
    $wikiCount{$w} = $c if $w =~ $letters;
}
close $wi;
if (defined $countsOutPath)
{
    open my $co, '>', $countsOutPath or die "$countsOutPath: $!";
    binmode $co, ':raw:encoding(UTF-8)';
    for my $w (sort { $countsForEngine{$b} <=> $countsForEngine{$a} || $a cmp $b } keys %countsForEngine)
    {
        print $co "$w $countsForEngine{$w}\n";
    }
    close $co;
}

my %droppedForAccent;
my %droppedWhy;
sub Drop { my ($why, $w, $twin) = @_; $droppedWhy{$why}{$w} = $twin // ''; return 1; }

# A final accent left out ("citta", "perche", "piu"): subtitles drop accents
# all the time, Tatoeba's edited sentences don't. The plain form is dropped
# when the accented twin is used there far more often.
my $accentRatio = 20;
my $accentMinSeen = 20;
my $accentKeepSeen = 10;
sub HasFarCommonerAccentedTwin
{
    my ($w) = @_;
    return 0 if $realPair{$w};
    my $mine = $seen{$w} // 0;
    return 0 if $mine >= $accentKeepSeen;
    my $last = substr($w, -1);
    for my $a (@{ $accentsOf{$last} // [] })
    {
        my $twin = substr($w, 0, -1) . $a;
        my $theirs = $seen{$twin} // 0;
        if ($theirs >= $accentMinSeen && $theirs >= $accentRatio * ($mine + 1))
        {
            return Drop('missing accent', $w, $twin);
        }
    }
    return 0;
}

# The wrong accent: e grave for e acute ("perch\x{e8}", "n\x{e8}") or the other
# way round ("caff\x{e9}"): Wikipedia and Tatoeba both write the right one far
# more often.
my $wrongRatio = 10;
# An accent where none belongs ("v\x{e0}", "s\x{f9}"): only near zero in
# Wikipedia, next to the plain word it hangs on. Many accented words are real
# forms beside a far commoner plain one ("gir\x{f2}", "terr\x{e0}").
my $extraRatio = 100;
my $extraMinWiki = 1000;
my $extraMaxWiki = 10;
# Accents typed where none belongs that the counts keep (quoted speech,
# Tatoeba's contributors): spellings, not words.
my %wrongForm = map { $_ => 1 } ("qu\x{ec}", "qu\x{e0}", "f\x{e0}", "st\x{e0}", "s\x{f2}", "v\x{e0}", "d\x{f2}", "n\x{f2}",
    "s\x{f9}", "tr\x{e8}", "f\x{f9}", "bl\x{f9}", "p\x{f2}", "c\x{e8}");
sub HasWrongAccent
{
    my ($w) = @_;
    return 0 if $realPair{$w} || $w !~ /[$accented]$/;
    return Drop('wrong accent', $w) if $wrongForm{$w};
    my $last = substr($w, -1);
    my $mine = $wikiCount{$w} // 0;
    my $mineSeen = $seen{$w} // 0;
    if ($plain{$last} eq 'e')
    {
        my $twin = substr($w, 0, -1) . ($last eq "\x{e9}" ? "\x{e8}" : "\x{e9}");
        if (($wikiCount{$twin} // 0) >= 500 && $wikiCount{$twin} >= $wrongRatio * ($mine + 1) &&
            ($seen{$twin} // 0) >= $wrongRatio * ($mineSeen + 1))
        {
            return Drop('wrong accent', $w, $twin);
        }
    }
    my $bare = substr($w, 0, -1) . $plain{$last};
    my $theirs = $wikiCount{$bare} // 0;
    if ($mineSeen < $accentKeepSeen && $mine < $extraMaxWiki && $theirs >= $extraMinWiki && $theirs >= $extraRatio * ($mine + 1))
    {
        return Drop('wrong accent', $w, $bare);
    }
    return 0;
}

# An accent inside a word: only where edited text uses that spelling.
sub HasInnerAccent
{
    my ($w) = @_;
    return 0 unless substr($w, 0, -1) =~ /[$accented]/;
    return 0 if ($seen{$w} // 0) >= $accentKeepSeen;
    return Drop('inner accent', $w);
}

# Subtitles have common misspellings often enough to make the list. Same rule
# as the other builders: one edit away from a word at least 20x as frequent,
# and (nearly) absent from Tatoeba. Changing only an accent is not counted
# (see the accent rules).
# A word Wikipedia writes this often is a word, however rare in Tatoeba
# ("direttori", "polizza").
my $wikiKnown = 100;
sub IsLikelyMisspelling
{
    my ($w) = @_;
    return 0 if ($wikiCount{$w} // 0) >= $wikiKnown;
    my $limit = 20 * $fullCount{$w};
    my $n = length $w;
    my @alphabet = ('a' .. 'z', split(//, $accented));
    for my $i (0 .. $n - 1)
    {
        my $mine = substr($w, $i, 1);
        my $deleted = substr($w, 0, $i) . substr($w, $i + 1);
        return 1 if ($fullCount{$deleted} // 0) > $limit;
        if ($i < $n - 1)
        {
            my $swapped = substr($w, 0, $i) . substr($w, $i + 1, 1) . $mine . substr($w, $i + 2);
            return 1 if ($fullCount{$swapped} // 0) > $limit;
        }
        for my $c (@alphabet)
        {
            next if $c eq $mine;
            next if ($plain{$mine} // $mine) eq ($plain{$c} // $c);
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

my (@chosen, %chosen);
for my $w (@fullOrder)
{
    last if @chosen >= $maxWords;
    next unless $w =~ $letters;
    my $seenHere = $seen{$w} // 0;
    # One-letter words: only the real ones.
    next if length($w) == 1 && $w !~ /^[aeio\x{e8}]$/;
    # Short ones are mostly fragments and noise unless real sentences use
    # them; the real pairs stay.
    if (length($w) <= 3 && $seenHere < 3 && !$realPair{$w}) { Drop('short', $w); next; }
    # English isn't wanted: only with evidence it's used in Italian too.
    if ($english{$w} && $seenHere < 3) { Drop('English', $w); next; }
    next if HasWrongAccent($w) || HasFarCommonerAccentedTwin($w) || HasInnerAccent($w);
    if ($seenHere < 3 && !$realPair{$w} && IsLikelyMisspelling($w)) { Drop('misspelt', $w); next; }
    push @chosen, $w;
    $chosen{$w} = 1;
}
for my $w (@apostrophed)
{
    die "$w is not in $fullPath" unless $fullCount{$w};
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
        # A capital in names of states and the like ("Regno Unito") doesn't
        # make the small word wrong where it is used too.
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
sub HasAccentedTwinIn
{
    my ($w, $set) = @_;
    for my $a (@{ $accentsOf{substr($w, -1)} // [] })
    {
        return 1 if $set->{substr($w, 0, -1) . $a};
    }
    return 0;
}
my @names;
for my $w (sort { ($capCount{$b} // 0) <=> ($capCount{$a} // 0) || $a cmp $b } keys %capCount)
{
    next if $chosen{$w} || $w !~ $letters || length($w) < 3;
    my $cap = $capCount{$w};
    my $n = $cap + ($lowerCount{$w} // 0);
    next unless $cap >= 3 && $cap >= 0.95 * $n;
    next if ($fullCount{$w} // 0) < 20;
    next if HasAccentedTwinIn($w, \%chosen);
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
        my $n = @words < 80 ? scalar @words : 80;
        print STDERR "== $why\n", join(", ", map { $droppedWhy{$why}{$_} ne '' ? "$_>$droppedWhy{$why}{$_}" : $_ } @words[0 .. $n - 1]), "\n";
    }
}
