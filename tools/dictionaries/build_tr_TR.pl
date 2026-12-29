#!/usr/bin/perl
# Builds resources/dictionaries/tr_TR.txt and tr_TR_names.txt, the Turkish
# word list. Kept ASCII. Same approach as build_pl_PL.pl.
#
# Inputs, downloaded (not in the repo):
#   tr_full.txt        hermitdave/FrequencyWords content/2018/tr (CC BY-SA 4.0):
#                      lowercase forms with OpenSubtitles counts (capital
#                      dotted I kept as it is, plain capital I lowercased to i)
#   tur_sentences.tsv  Tatoeba per-language export, "id<TAB>tur<TAB>text"
#                      (CC BY 2.0 FR) - only per-word statistics are taken:
#                      how each word is cased mid-sentence, and whether
#                      edited sentences use it at all
# and from the repo: en_US.txt (English words need evidence they're used in
# Turkish text).
#
#   perl build_tr_TR.pl tr_full.txt tur_sentences.tsv en_US.txt WORDS OUT NAMES_OUT [HOLDOUT [COUNTS_OUT]]
#
# HOLDOUT: optional file that gets every 10th Tatoeba sentence, left out of
# every count, for measuring the result fairly.
# COUNTS_OUT: optional "word count" list for scripts/make_word_counts.ps1
# (there are no Wikipedia counts for Turkish): the subtitle counts plus the
# Tatoeba uses not held out, without the words dropped as typed without
# marks.
#
# Turkish has two letters i, with a dot (i, capital U+0130) and without
# (U+0131, capital I). Perl's lc and uc know neither, so every case change
# goes through TrLower and TrUcfirst.
use strict;
use warnings;
use open qw(:std :encoding(UTF-8));

my ($fullPath, $tatoebaPath, $englishPath, $maxWords, $outPath, $namesOutPath, $holdoutPath, $countsOutPath) = @ARGV;
die "usage: build_tr_TR.pl tr_full.txt tur_sentences.tsv en_US.txt WORDS OUT NAMES_OUT [HOLDOUT [COUNTS_OUT]]\n"
    unless defined $namesOutPath;

sub TrLower { my ($w) = @_; $w =~ tr/I\x{130}/\x{131}i/; return lc $w; }
sub TrUcfirst
{
    my ($w) = @_;
    my $first = substr($w, 0, 1);
    my $rest = substr($w, 1);
    return ($first eq 'i' ? "\x{130}" : $first eq "\x{131}" ? 'I' : uc $first) . $rest;
}

# a-z, c with cedilla, g with breve, dotless i, o and u umlaut, s with
# cedilla, and the vowels with a circumflex.
my $marked = "\x{e7}\x{11f}\x{131}\x{f6}\x{15f}\x{fc}\x{e2}\x{ee}\x{fb}";
my $letters = qr/^[a-z$marked]+$/;
my %plain = ("\x{e7}" => 'c', "\x{11f}" => 'g', "\x{131}" => 'i', "\x{f6}" => 'o', "\x{15f}" => 's',
    "\x{fc}" => 'u', "\x{e2}" => 'a', "\x{ee}" => 'i', "\x{fb}" => 'u');
sub Base { my ($w) = @_; $w =~ s/([$marked])/$plain{$1}/g; return $w; }

# Words written together that are two (her sey, bir sey), and misspellings
# the sources have often enough to make the list. The very common ones are
# in tr_TR_contractions.txt and get written right on Space.
my %wrongForm = map { $_ => 1 } ("bir\x{15f}ey", "her\x{15f}ey", "hi\x{e7}bir\x{15f}ey", "bi\x{15f}ey", "birsey", "hersey",
    "hicbirsey", "yada", "yanl\x{131}z", "yalniz", "herkez", "orjinal", "insiyatif", "\x{15f}\x{f6}for",
    "bir\x{e7}ok\x{15f}ey", "he\x{15f}", "malesef", "sorucam", "gelcem", "gidicem", "yapcam", "olcak");

my %english;
open my $en, '<', $englishPath or die "$englishPath: $!";
while (<$en>) { my ($w) = split; $english{lc $w} = 1 if defined $w; }
close $en;

# Tatoeba: how each word is written when it isn't starting a sentence or a
# quote - Turkish capitalizes proper nouns there. A suffix after an
# apostrophe ("Tom'un") belongs to the name in front of it.
my (%lowerCount, %capCount, %seen, %plainI, %dottedUse);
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
    while ($text =~ /(\p{L}+)(?:['\x{2019}]\p{L}+)?|([.!?:"\x{201C}\x{201D}\x{201E}\x{00AB}\x{00BB}\x{2014}])/g)
    {
        if (defined $1)
        {
            my $w = $1;
            my $l = TrLower($w);
            $seen{$l}++;
            # English names keep their plain capital I in Turkish text
            # ("Instagram"): counted apart from the dotted reading.
            $plainI{lc $w}{$w}++ if $w =~ /^I[a-z]+$/;
            $dottedUse{$l}++ if $w =~ /^[i\x{130}]/;
            if (!$start)
            {
                if ($w eq $l) { $lowerCount{$l}++; }
                elsif ($w eq TrUcfirst($l)) { $capCount{$l}++; }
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
    $w = TrLower($w) if $w =~ /\x{130}/;
    $fullCount{$w} += $c;
}
close $fu;

# The subtitle source lowercased a plain capital I to a dotted i: "isik" with
# a dot, where the sentence had "Isik" without one. Where edited sentences use
# only the word with the dotless i, the count goes there.
for my $w (grep { /^i./ } keys %fullCount)
{
    my $dotless = "\x{131}" . substr($w, 1);
    next unless $seen{$dotless} && !$seen{$w};
    $fullCount{$dotless} += delete $fullCount{$w};
}

# English names that Turkish sentences also write with a plain I
# ("Instagram"): listed that way too, next to the dotted spelling, so that
# neither is changed. Not where the dotted one is nearly always used
# ("Internet").
my %foreign;
for my $plain (keys %plainI)
{
    next unless $english{$plain} && $fullCount{$plain};
    my ($cased) = sort { $plainI{$plain}{$b} <=> $plainI{$plain}{$a} || $a cmp $b } keys %{ $plainI{$plain} };
    my $uses = $plainI{$plain}{$cased};
    my $dotted = $dottedUse{$plain} // 0;
    next unless length($plain) >= 3 && $uses >= 3 && 5 * $uses >= $dotted;
    my $key = TrLower($cased);
    my $share = int($fullCount{$plain} * $uses / ($uses + $dotted)) || 1;
    $fullCount{$key} += $share;
    $foreign{$key} = $cased;
    $seen{$key} //= $uses;
}

my @fullOrder = sort { $fullCount{$b} <=> $fullCount{$a} || $a cmp $b } keys %fullCount;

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
    # A word with marks of its own that sentences use was typed on purpose
    # ("uc" with a cedilla, a tip, next to three).
    return 0 if $mineSeen > 0 && $w =~ /[$marked]/;
    my ($twin) = grep { LacksMarksOf($w, $_) } @{ $bySeen{Base($w)} // [] };
    if (defined $twin)
    {
        my $its = $seen{$twin};
        return Drop('marks', $w, $twin)
            if $mineSeen < 5 && $its >= 5 && $its >= 10 * ($mineSeen + 1) && !($mineSeen > 0 && $mine > $fullCount{$twin});
        # A plain spelling so frequent in subtitles that sentences have it a
        # few times too, next to a marked word they use all the time.
        return Drop('marks', $w, $twin) if $its >= 500 && $its >= 100 * ($mineSeen + 1);
    }
    # An i typed without its dot where it has one ("iyi"), no sentence has it.
    if ($mineSeen == 0 && $w =~ /\x{131}/)
    {
        (my $dotted = $w) =~ tr/\x{131}/i/;
        return Drop('marks', $w, $dotted) if ($fullCount{$dotted} // 0) >= 100 * $mine;
    }
    my $best = $byFull{Base($w)};
    if ($mineSeen == 0 && defined $best && LacksMarksOf($w, $best) && $fullCount{$best} >= 30 * $mine)
    {
        return Drop('marks', $w, $best);
    }
    return 0;
}

# Subtitles have common misspellings often enough to make the list: a word
# no edited sentence has, one edit from a word 100x as frequent. Turkish
# suffixes make real forms one letter apart, but those are about as frequent
# as each other. Changing only a mark is not counted (see above).
my @alphabet = ('a' .. 'z', split(//, $marked));
sub IsLikelyMisspelling
{
    my ($w) = @_;
    return 0 if $seen{$w};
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
        next if $wrongForm{$w} || (!$foreign{$w} && IsMissingMarks($w));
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
    next unless $w =~ $letters;
    my $seenHere = $seen{$w} // 0;
    # One-letter words: only the pronoun (he, she, it).
    next if length($w) == 1 && $w ne 'o';
    if ($wrongForm{$w}) { Drop('wrong form', $w); next; }
    if (!$foreign{$w})
    {
        # Short ones are mostly fragments and noise unless real sentences
        # use them.
        if (length($w) <= 3 && length($w) > 1 && $seenHere < 3) { Drop('short', $w); next; }
        # English isn't wanted: only with evidence it's used in Turkish too.
        if ($english{$w} && $seenHere < 3) { Drop('English', $w); next; }
        next if length($w) > 1 && IsMissingMarks($w);
        if (IsLikelyMisspelling($w)) { Drop('misspelt', $w); next; }
    }
    push @chosen, $w;
    $chosen{$w} = 1;
}

# Casing. With enough Tatoeba evidence: capitalized (a proper noun),
# lowercase, or both with the count split by usage. Otherwise capitalized if
# the subtitles had a dotted capital and sentences never write it small.
my $minEvidence = 5;
my $minSmallUses = 10;
sub Forms
{
    my ($w, $count) = @_;
    return ([$foreign{$w}, $count]) if $foreign{$w};
    my $lower = $lowerCount{$w} // 0;
    my $cap = $capCount{$w} // 0;
    my $n = $lower + $cap;
    if ($n >= $minEvidence)
    {
        my $share = $cap / $n;
        return ([TrUcfirst($w), $count]) if $share >= 0.85 && $lower < $minSmallUses;
        return ([$w, $count]) if $share <= 0.15;
        my $capPart = int($count * $share + 0.5);
        $capPart = 1 if $capPart < 1;
        $capPart = $count - 1 if $capPart >= $count;
        return ([TrUcfirst($w), $capPart], [$w, $count - $capPart]) if $count > 1;
    }
    return ([TrUcfirst($w), $count]) if $cap >= 2 && !$lower;
    return ([$w, $count]);
}

my @lines;
push @lines, Forms($_, $fullCount{$_}) for @chosen;
# Provinces and common given names the sources lack, or that were dropped as
# a slip of a commoner word ("Hatay"), as often as a rare word.
for my $w (split ' ', "ad\x{131}yaman afyonkarahisar aksaray amasya ardahan arif artvin aylin bal\x{131}kesir " .
    "bart\x{131}n bayburt beyza bilecik bing\x{f6}l bitlis bolu burak burdur b\x{fc}\x{15f}ra " .
    "denizli derya d\x{fc}zce ece elaz\x{131}\x{11f} ercan erzincan fadime ferhat gaziantep giresun " .
    "g\x{fc}ls\x{fc}m g\x{fc}m\x{fc}\x{15f}hane hacer hakan hakkari hanife hatay hatice hatun " .
    "hayriye kaan kahramanmara\x{15f} karab\x{fc}k karaman kastamonu kayseri kilis kocaeli " .
    "k\x{fc}tahya k\x{131}rklareli k\x{131}r\x{131}kkale k\x{131}r\x{15f}ehir mardin mehmetcan murat " .
    "mu\x{11f}la necati nev\x{15f}ehir ni\x{11f}de nurcan okan orhan osman osmaniye rabia rize " .
    "sakarya salih sibel siirt sinan sinop song\x{fc}l tekirda\x{11f} tunceli tu\x{11f}ba yalova " .
    "yasin yozgat zehra zeliha \x{e7}ank\x{131}r\x{131} \x{e7}orum \x{131}sparta " .
    "\x{131}\x{11f}d\x{131}r \x{15f}anl\x{131}urfa \x{15f}\x{131}rnak")
{
    next if $chosen{$w};
    $chosen{$w} = 1;
    push @lines, [TrUcfirst($w), 300];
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

printf STDERR "%d words, %d lines; dropped: %s; %d names; foreign: %s\n", scalar(@chosen), scalar(@lines),
    join(", ", map { "$_ " . keys %{ $droppedWhy{$_} } } sort keys %droppedWhy), scalar(@names),
    join(" ", values %foreign);
if ($ENV{PI_DROP_REPORT})
{
    for my $why (sort keys %droppedWhy)
    {
        my @words = sort { $fullCount{$b} <=> $fullCount{$a} || $a cmp $b } keys %{ $droppedWhy{$why} };
        my $n = @words < 100 ? scalar @words : 100;
        print STDERR "== $why\n", join(", ", map { $droppedWhy{$why}{$_} ne '' ? "$_>$droppedWhy{$why}{$_}" : $_ } @words[0 .. $n - 1]), "\n";
    }
}
