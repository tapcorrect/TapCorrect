#!/usr/bin/perl
# Builds resources/dictionaries/pl_PL.txt and pl_PL_names.txt, the Polish
# word list. Kept ASCII. Same approach as build_it_IT.pl.
#
# Inputs, downloaded (not in the repo):
#   pl_full.txt        hermitdave/FrequencyWords content/2018/pl (CC BY-SA 4.0):
#                      lowercase forms with OpenSubtitles counts
#   pol_sentences.tsv  Tatoeba per-language export, "id<TAB>pol<TAB>text"
#                      (CC BY 2.0 FR) - only per-word statistics are taken:
#                      how each word is cased mid-sentence, and whether
#                      edited sentences use it at all
#   plwiki.txt         IlyaSemenov/wikipedia-word-frequency, plwiki (CC BY-SA):
#                      "word count" per line from Polish Wikipedia - to tell a
#                      word typed without its marks ("sie") from a real word
# and from the repo: en_US.txt (English words need evidence they're used in
# Polish text).
#
#   perl build_pl_PL.pl pl_full.txt pol_sentences.tsv plwiki.txt en_US.txt WORDS OUT NAMES_OUT [HOLDOUT [COUNTS_OUT]]
#
# HOLDOUT: optional file that gets every 10th Tatoeba sentence, left out of
# every count, for measuring the result fairly.
# COUNTS_OUT: optional "word count" list for scripts/make_word_counts.ps1,
# the Wikipedia counts of words in the Polish alphabet.
use strict;
use warnings;
use open qw(:std :encoding(UTF-8));

my ($fullPath, $tatoebaPath, $wikiPath, $englishPath, $maxWords, $outPath, $namesOutPath, $holdoutPath, $countsOutPath) = @ARGV;
die "usage: build_pl_PL.pl pl_full.txt pol_sentences.tsv plwiki.txt en_US.txt WORDS OUT NAMES_OUT [HOLDOUT [COUNTS_OUT]]\n"
    unless defined $namesOutPath;

# a-z and the nine Polish letters: a and e with ogonek, c n s z with acute,
# l with stroke, o with acute, z with dot.
my $marked = "\x{105}\x{107}\x{119}\x{142}\x{144}\x{f3}\x{15b}\x{17a}\x{17c}";
my $letters = qr/^[a-z$marked]+$/;
my %plain = ("\x{105}" => 'a', "\x{107}" => 'c', "\x{119}" => 'e', "\x{142}" => 'l', "\x{144}" => 'n',
    "\x{f3}" => 'o', "\x{15b}" => 's', "\x{17a}" => 'z', "\x{17c}" => 'z');
sub Base { my ($w) = @_; $w =~ s/([$marked])/$plain{$1}/g; return $w; }

# Misspellings and words run together that the sources have often enough to
# make the list.
my %wrongForm = map { $_ => 1 } ("napewno", "wog\x{f3}le", "wogole", "wzi\x{105}\x{15b}\x{107}", "wziasc", "poprostu",
    "conajmniej", "niewiem", "narazie", "zpowrotem", "spowrotem", "napradwe", "w\x{142}ancz", "w\x{142}anczy\x{107}",
    "w\x{142}ancza\x{107}", "w\x{142}anczam", "muj", "twuj", "ktury", "ktura", "zadko", "puki", "chumor", "wziol",
    "wogule", "poszlem", "conieco", "wporz\x{105}dku", "odrazu", "naprawde", "dziekuje",
    "widze", "reka", "zone", "lubie", "s\x{142}ow", "stol");

my %english;
open my $en, '<', $englishPath or die "$englishPath: $!";
while (<$en>) { my ($w) = split; $english{lc $w} = 1 if defined $w; }
close $en;

# Tatoeba: how each word is written when it isn't starting a sentence or a
# quote - Polish capitalizes proper nouns there (not weekdays, months or
# languages).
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

my %wikiCount;
open my $wi, '<', $wikiPath or die "$wikiPath: $!";
while (<$wi>)
{
    my ($w, $c) = split;
    next unless defined $c;
    $wikiCount{$w} = $c if $w =~ $letters;
}
close $wi;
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

my %droppedWhy;
sub Drop { my ($why, $w, $twin) = @_; $droppedWhy{$why}{$w} = $twin // ''; return 1; }

# Words typed without (some of) their marks, or with wrong ones: subtitles
# are full of them ("sie", "zeby", "jestes"), edited text hardly has them.
# Each word is weighed against the most used word of the same plain letters
# that has all its marks and more: the one Tatoeba uses most, and the one
# Wikipedia uses most. A word with a mark of its own ("wydaj\x{119}" beside
# "wydaje") is never dropped here, only z with acute for z with dot and back.
my (%bySeen, %byWiki);
for my $w (keys %fullCount)
{
    next unless $w =~ $letters;
    my $base = Base($w);
    push @{ $bySeen{$base} }, $w if $seen{$w};
    push @{ $byWiki{$base} }, $w if $wikiCount{$w};
}
for my $set (\%bySeen)
{
    $_ = [ sort { $seen{$b} <=> $seen{$a} || $a cmp $b } @$_ ] for values %$set;
}
$_ = [ sort { $wikiCount{$b} <=> $wikiCount{$a} || $a cmp $b } @$_ ] for values %byWiki;

# Whether $w is $twin typed without some of its marks.
sub LacksMarksOf
{
    my ($w, $twin) = @_;
    return 0 if $w eq $twin;
    for my $i (0 .. length($w) - 1)
    {
        my $a = substr($w, $i, 1);
        my $b = substr($twin, $i, 1);
        next if $a eq $b || exists $plain{$b} && $a eq $plain{$b};
        next if ($a eq "\x{17a}" && $b eq "\x{17c}") || ($a eq "\x{17c}" && $b eq "\x{17a}");
        return 0;
    }
    return 1;
}

sub IsMissingMarks
{
    my ($w) = @_;
    my $base = Base($w);
    my $mineSeen = $seen{$w} // 0;
    my $mineWiki = $wikiCount{$w} // 0;
    if ($mineSeen < 5)
    {
        my ($twin) = grep { LacksMarksOf($w, $_) } @{ $bySeen{$base} // [] };
        if (defined $twin && $seen{$twin} >= 5 && $seen{$twin} >= 10 * ($mineSeen + 1) &&
            !($mineWiki >= 200 && $mineWiki * 20 >= ($wikiCount{$twin} // 0)))
        {
            return Drop('marks', $w, $twin);
        }
    }
    # A plain spelling so frequent in subtitles that sentences have it a few
    # times too ("sie", "cie"), next to a marked word they use all the time.
    {
        my ($twin) = grep { LacksMarksOf($w, $_) } @{ $bySeen{$base} // [] };
        if (defined $twin && $seen{$twin} >= 500 && $seen{$twin} >= 100 * ($mineSeen + 1))
        {
            return Drop('marks', $w, $twin);
        }
    }
    if ($mineSeen < 3)
    {
        my ($twin) = grep { LacksMarksOf($w, $_) } @{ $byWiki{$base} // [] };
        if (defined $twin && $wikiCount{$twin} >= 200 && $wikiCount{$twin} >= 20 * ($mineWiki + 1))
        {
            return Drop('marks', $w, $twin);
        }
    }
    return 0;
}

# Subtitles have common misspellings often enough to make the list. The other
# builders' rule, narrowed: Polish inflects so much that real forms are one
# letter from far commoner ones, and Wikipedia hardly has imperatives or the
# first and second person ("wiedz", "siedzia\x{142}am"). So only a word that
# neither edited source has at all, one edit from a word 100x as frequent.
# Changing only a mark is not counted (see above).
my @alphabet = ('a' .. 'z', split(//, $marked));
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
    # One-letter words: only the real ones (and, with, in, about, at, but).
    next if length($w) == 1 && $w !~ /^[iwzoua]$/;
    if ($wrongForm{$w}) { Drop('wrong form', $w); next; }
    # Short ones are mostly fragments and noise unless real sentences use
    # them.
    # (Executioner and orchard are words all the same.)
    if (length($w) <= 3 && length($w) > 1 && $seenHere < 3 && $w !~ /^(?:kat|sad)$/) { Drop('short', $w); next; }
    # English isn't wanted: only with evidence it's used in Polish too.
    if ($english{$w} && $seenHere < 3 && $w !~ /^(?:kat|sad)$/ && ($wikiCount{$w} // 0) < 1000) { Drop('English', $w); next; }
    next if length($w) > 1 && $w !~ /^(?:kat|sad)$/ && IsMissingMarks($w);
    if (IsLikelyMisspelling($w)) { Drop('misspelt', $w); next; }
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
my %chosenBase = map { Base($_) => 1 } @chosen;
my @names;
for my $w (sort { ($capCount{$b} // 0) <=> ($capCount{$a} // 0) || $a cmp $b } keys %capCount)
{
    next if $chosen{$w} || $w !~ $letters || length($w) < 3;
    my $cap = $capCount{$w};
    my $n = $cap + ($lowerCount{$w} // 0);
    next unless $cap >= 3 && $cap >= 0.95 * $n;
    next if ($fullCount{$w} // 0) < 20;
    next if $chosenBase{Base($w)};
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
        my $n = @words < 100 ? scalar @words : 100;
        print STDERR "== $why\n", join(", ", map { $droppedWhy{$why}{$_} ne '' ? "$_>$droppedWhy{$why}{$_}" : $_ } @words[0 .. $n - 1]), "\n";
    }
}
