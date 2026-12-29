#!/usr/bin/perl
# Builds resources/dictionaries/cs_CZ.txt and cs_CZ_names.txt, the Czech
# word list. Kept ASCII. Same approach as build_tr_TR.pl.
#
# Inputs, downloaded (not in the repo):
#   cs_full.txt        hermitdave/FrequencyWords content/2018/cs (CC BY-SA 4.0):
#                      lowercase forms with OpenSubtitles counts
#   ces_sentences.tsv  Tatoeba per-language export, "id<TAB>ces<TAB>text"
#                      (CC BY 2.0 FR) - only per-word statistics are taken:
#                      how each word is cased mid-sentence, and whether
#                      edited sentences use it at all
# and from the repo: en_US.txt (English words need evidence they're used in
# Czech text).
#
#   perl build_cs_CZ.pl cs_full.txt ces_sentences.tsv en_US.txt WORDS OUT NAMES_OUT [HOLDOUT [COUNTS_OUT]]
#
# The committed list: WORDS 150000, and scripts/make_word_counts.ps1
# -MinCount 5 on COUNTS_OUT.
#
# HOLDOUT: optional file that gets every 10th Tatoeba sentence, left out of
# every count, for measuring the result fairly.
# COUNTS_OUT: optional "word count" list for scripts/make_word_counts.ps1
# (there are no Wikipedia counts for Czech): the subtitle counts plus the
# Tatoeba uses not held out, without the words dropped as typed without
# marks.
use strict;
use warnings;
use open qw(:std :encoding(UTF-8));

my ($fullPath, $tatoebaPath, $englishPath, $maxWords, $outPath, $namesOutPath, $holdoutPath, $countsOutPath) = @ARGV;
die "usage: build_cs_CZ.pl cs_full.txt ces_sentences.tsv en_US.txt WORDS OUT NAMES_OUT [HOLDOUT [COUNTS_OUT]]\n"
    unless defined $namesOutPath;

# a-z, the acutes (a e i o u y), the carons (c d e n r s t z) and u with ring.
my $marked = "\x{e1}\x{10d}\x{10f}\x{e9}\x{11b}\x{ed}\x{148}\x{f3}\x{159}\x{161}\x{165}\x{fa}\x{16f}\x{fd}\x{17e}";
my $letters = qr/^[a-z$marked]+$/;
my %plain = ("\x{e1}" => 'a', "\x{10d}" => 'c', "\x{10f}" => 'd', "\x{e9}" => 'e', "\x{11b}" => 'e', "\x{ed}" => 'i',
    "\x{148}" => 'n', "\x{f3}" => 'o', "\x{159}" => 'r', "\x{161}" => 's', "\x{165}" => 't', "\x{fa}" => 'u',
    "\x{16f}" => 'u', "\x{fd}" => 'y', "\x{17e}" => 'z');
sub Base { my ($w) = @_; $w =~ s/([$marked])/$plain{$1}/g; return $w; }

# Misspellings and words run together that the sources have often enough to
# make the list; the common ones are in cs_CZ_contractions.txt.
my %wrongForm = map { $_ => 1 } ("vyj\x{ed}mka", "vyj\x{ed}mku", "vyj\x{ed}mky", "vyj\x{ed}mkou",
    "vyj\x{ed}mek", "vyj\x{ed}me\x{10d}n\x{fd}", "vyj\x{ed}me\x{10d}n\x{11b}", "vyj\x{ed}me\x{10d}n\x{e1}",
    "vyj\x{ed}me\x{10d}n\x{e9}", "standartn\x{ed}", "standartn\x{11b}", "bysjme", "abysjme");

my %english;
open my $en, '<', $englishPath or die "$englishPath: $!";
while (<$en>) { my ($w) = split; $english{lc $w} = 1 if defined $w; }
close $en;

# Tatoeba: how each word is written when it isn't starting a sentence or a
# quote - Czech capitalizes proper nouns there (not weekdays, months or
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
                elsif ($w eq ucfirst($l)) { $capCount{$l}++; }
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
    $fullCount{$w} += $c;
}
close $fu;

my @fullOrder = sort { $fullCount{$b} <=> $fullCount{$a} || $a cmp $b } grep { $_ =~ $letters } keys %fullCount;

my %droppedWhy;
sub Drop { my ($why, $w, $twin) = @_; $droppedWhy{$why}{$w} = $twin // ''; return 1; }

# Words typed without (some of) their marks: subtitles are full of them,
# edited text hardly has them. Each word is weighed against the most used
# word of the same plain letters that has all its marks and more.
my %bySeen;
for my $w (keys %fullCount)
{
    next unless $w =~ $letters;
    push @{ $bySeen{Base($w)} }, $w if $seen{$w};
}
$_ = [ sort { $seen{$b} <=> $seen{$a} || $a cmp $b } @$_ ] for values %bySeen;
my %byFull;
for my $w (keys %fullCount)
{
    next unless $w =~ $letters;
    my $base = Base($w);
    $byFull{$base} = $w if !exists $byFull{$base} || $fullCount{$w} > $fullCount{$byFull{$base}};
}

my $marksShare = 25;

# Whether $w is $twin typed without some of its marks.
sub LacksMarksOf
{
    my ($w, $twin) = @_;
    return 0 if $w eq $twin || length($w) != length($twin);
    for my $i (0 .. length($w) - 1)
    {
        my $a = substr($w, $i, 1);
        my $b = substr($twin, $i, 1);
        next if $a eq $b || exists $plain{$b} && $a eq $plain{$b};
        return 0;
    }
    return 1;
}

sub IsMissingMarks
{
    my ($w) = @_;
    my $mineSeen = $seen{$w} // 0;
    my $mine = $fullCount{$w} // 0;
    # A word with marks of its own that sentences use was typed on purpose,
    # and so was a plain one they use more than a slip or two.
    return 0 if ($mineSeen > 0 && $w =~ /[$marked]/) || $mineSeen >= 3;
    # Text typed without marks is a percent or so of the marked word's uses.
    # A plain word nearer to it than that is a word of its own ("rada" next
    # to "r\x{e1}da", "tvar" next to "tv\x{e1}\x{159}").
    my ($twin) = grep { LacksMarksOf($w, $_) } @{ $bySeen{Base($w)} // [] };
    return Drop('marks', $w, $twin)
        if defined $twin && $seen{$twin} >= 5 && $mine * $marksShare < $fullCount{$twin};
    my $best = $byFull{Base($w)};
    return Drop('marks', $w, $best)
        if $mineSeen == 0 && defined $best && LacksMarksOf($w, $best) && $mine * $marksShare < $fullCount{$best};
    return 0;
}

# Subtitles have common misspellings often enough to make the list: a word
# no edited sentence has, next to one far more frequent. Czech endings make
# real forms one letter apart ("tanky", "bedna"), so a letter has to be a
# thousand times rarer for that alone; the two spellings of the same sound
# (i and y) and a letter doubled or written once are the common mistakes,
# and there a hundred times is enough. Changing only a mark is not counted
# (see above).
my @alphabet = ('a' .. 'z', split(//, $marked));
my %sameSound = ('i' => 'y', 'y' => 'i', "\x{ed}" => "\x{fd}", "\x{fd}" => "\x{ed}");
sub IsLikelyMisspelling
{
    my ($w) = @_;
    return 0 if $seen{$w};
    my $likely = 100 * $fullCount{$w};
    my $other = 1000 * $fullCount{$w};
    my $n = length $w;
    for my $i (0 .. $n - 1)
    {
        my $mine = substr($w, $i, 1);
        my $deleted = substr($w, 0, $i) . substr($w, $i + 1);
        my $doubled = $i > 0 && substr($w, $i - 1, 1) eq $mine;
        return 1 if ($fullCount{$deleted} // 0) > ($doubled ? $likely : $other);
        if ($i < $n - 1)
        {
            my $swapped = substr($w, 0, $i) . substr($w, $i + 1, 1) . $mine . substr($w, $i + 2);
            return 1 if ($fullCount{$swapped} // 0) > $other;
        }
        for my $c (@alphabet)
        {
            next if $c eq $mine;
            next if ($plain{$mine} // $mine) eq ($plain{$c} // $c);
            my $replaced = substr($w, 0, $i) . $c . substr($w, $i + 1);
            return 1 if ($fullCount{$replaced} // 0) > (($sameSound{$mine} // '') eq $c ? $likely : $other);
        }
    }
    for my $i (0 .. $n)
    {
        for my $c (@alphabet)
        {
            my $inserted = substr($w, 0, $i) . $c . substr($w, $i);
            my $doubles = ($i > 0 && substr($w, $i - 1, 1) eq $c) || ($i < $n && substr($w, $i, 1) eq $c);
            return 1 if ($fullCount{$inserted} // 0) > ($doubles ? $likely : $other);
        }
    }
    return 0;
}

# The counts: subtitles plus the sentences, without the words dropped as
# typed without marks. make_word_counts.ps1 cuts off the rare ones.
if (defined $countsOutPath)
{
    my %counts;
    for my $w (keys %fullCount)
    {
        next unless $w =~ $letters;
        my $c = $fullCount{$w} + ($seen{$w} // 0);
        next if $c < 5;
        next if $wrongForm{$w} || IsMissingMarks($w);
        $counts{$w} = $c;
    }
    delete $droppedWhy{marks};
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
    my $seenHere = $seen{$w} // 0;
    # One-letter words: the prepositions and conjunctions.
    next if length($w) == 1 && $w !~ /^[aiosukvz]$/;
    if ($wrongForm{$w}) { Drop('wrong form', $w); next; }
    # Short ones without a mark are mostly fragments and noise unless real
    # sentences use them.
    if (length($w) <= 3 && length($w) > 1 && $seenHere < 3 && $w !~ /[$marked]/) { Drop('short', $w); next; }
    # English isn't wanted: only with evidence it's used in Czech too.
    if ($english{$w} && $seenHere < 3) { Drop('English', $w); next; }
    next if length($w) > 1 && IsMissingMarks($w);
    if (IsLikelyMisspelling($w)) { Drop('misspelt', $w); next; }
    push @chosen, $w;
    $chosen{$w} = 1;
}

# Casing. With enough Tatoeba evidence: capitalized (a proper noun),
# lowercase, or both with the count split by usage. Otherwise capitalized if
# the subtitles had a dotted capital and sentences never write it small.
my $minEvidence = 5;
my $minSmallUses = 10;
# Czech places and given names the sentences write too seldom mid-sentence to
# give their capital.
my %proper = map { $_ => 1 } split ' ', "praha praze prahy prahu prahou brno brn\x{11b} brna brnu ostrava ostrav\x{11b} plze\x{148} plzni liberec olomouc \x{10d}echy \x{10d}ech\x{e1}ch \x{10d}esko \x{10d}eskem morava morav\x{11b} evropa evrop\x{11b} evropy evropu petr petra pavel jan jana martin tom\x{e1}\x{161} luk\x{e1}\x{161} ond\x{159}ej jakub ji\x{159}\x{ed} josef karel v\x{e1}clav franti\x{161}ek marie anna eva hana lenka kate\x{159}ina tereza veronika lucie michal david filip adam mat\x{11b}j vojt\x{11b}ch jaroslav miroslav zden\x{11b}k honza pepa katka";
sub Forms
{
    my ($w, $count) = @_;
    return ([ucfirst($w), $count]) if $proper{$w} && !$lowerCount{$w};
    my $lower = $lowerCount{$w} // 0;
    my $cap = $capCount{$w} // 0;
    my $n = $lower + $cap;
    if ($n >= $minEvidence)
    {
        my $share = $cap / $n;
        return ([ucfirst($w), $count]) if $share >= 0.85 && $lower < $minSmallUses;
        return ([$w, $count]) if $share <= 0.15;
        my $capPart = int($count * $share + 0.5);
        $capPart = 1 if $capPart < 1;
        $capPart = $count - 1 if $capPart >= $count;
        return ([ucfirst($w), $capPart], [$w, $count - $capPart]) if $count > 1;
    }
    return ([ucfirst($w), $count]) if $cap >= 2 && !$lower;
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
