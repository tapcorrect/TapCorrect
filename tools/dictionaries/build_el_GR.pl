#!/usr/bin/perl
# Builds resources/dictionaries/el_GR.txt and el_GR_names.txt, the Greek word
# list. Kept ASCII (Greek letters as code points). Same approach as
# build_id_ID.pl, without a Wikipedia word list: there is none to use, so
# subtitles and Tatoeba are all the evidence.
#
# Inputs, downloaded (not in the repo):
#   el_full.txt        hermitdave/FrequencyWords content/2018/el (CC BY-SA 4.0):
#                      lowercase forms with OpenSubtitles counts
#   ell_sentences.tsv  Tatoeba per-language export, "id<TAB>ell<TAB>text"
#                      (CC BY 2.0 FR) - only per-word statistics are taken:
#                      how each word is cased mid-sentence, and whether
#                      edited sentences use it at all
#
#   perl build_el_GR.pl el_full.txt ell_sentences.tsv WORDS OUT NAMES_OUT [HOLDOUT [COUNTS_OUT]]
#
# The committed list: WORDS 100000 (150000 measured no better and typed slower), and scripts/make_word_counts.ps1
# -MinCount 4 on COUNTS_OUT.
#
# The subtitles are noisy in ways of their own, undone or filtered here:
# - Latin letters that look like Greek ones inside Greek words ("v" for nu,
#   "o" for omicron): replaced, so those counts join the right word;
# - text without the tonos: a word of two syllables or more without one is
#   dropped;
# - the older polytonic habit of accenting one-syllable words: dropped, except
#   where today's spelling has it too (poy, pos, i, and the weak pronouns);
# - a sigma of the middle form at a word's end: joined with the final form;
# - misspellings: a word edited sentences never use whose tonos is elsewhere,
#   or that only spells the same sounds otherwise, than a far commoner word.
#
# HOLDOUT: optional file that gets every 10th Tatoeba sentence, left out of
# every count, for measuring the result fairly.
# COUNTS_OUT: optional "word count" list for scripts/make_word_counts.ps1: the
# subtitle counts of well formed words plus the Tatoeba sentences not held out.
use strict;
use warnings;
use open qw(:std :encoding(UTF-8));

my ($fullPath, $tatoebaPath, $maxWords, $outPath, $namesOutPath, $holdoutPath, $countsOutPath) = @ARGV;
die "usage: build_el_GR.pl el_full.txt ell_sentences.tsv WORDS OUT NAMES_OUT [HOLDOUT [COUNTS_OUT]]\n"
    unless defined $namesOutPath;

sub U { return join '', map { chr hex } split ' ', $_[0]; }

# The small letters: alpha to omega (final sigma among them), then those with
# a tonos or dieresis.
my $plainLetters = join '', map { chr } 0x3B1 .. 0x3C9;
my $accented = U('3AC 3AD 3AE 3AF 3CC 3CD 3CE 390 3B0');
my $dieresis = U('3CA 3CB');
my $letters = qr/^[$plainLetters$accented$dieresis]+$/;
my $finalSigma = U('3C2');
my $sigma = U('3C3');

# Latin letters standing in for Greek ones.
my %lookalike = (
    a => '3B1', e => '3B5', i => '3B9', k => '3BA', m => '3BC', n => '3BD', v => '3BD', o => '3BF',
    p => '3C1', t => '3C4', u => '3C5', x => '3C7', l => '3B9', s => '3C2');
$_ = chr hex $_ for values %lookalike;

sub Clean
{
    my ($w) = @_;
    return undef unless $w =~ /[\x{370}-\x{3FF}]/;
    $w =~ s/([a-z])/exists $lookalike{$1} ? $lookalike{$1} : $1/ge;
    $w =~ s/$finalSigma(?=.)/$sigma/g;
    $w =~ s/$sigma$/$finalSigma/;
    return $w =~ $letters ? $w : undef;
}

# Syllables. A vowel pair read as one sound is one nucleus (alpha-iota,
# epsilon-iota, omicron-iota, upsilon-iota, omicron-upsilon, alpha-, epsilon-,
# eta-upsilon); an accent or dieresis on the first letter keeps them apart.
# An unaccented i-sound before another vowel may be read with it (mia, gia,
# poios).
my $vowels = U('3B1 3B5 3B7 3B9 3BF 3C5 3C9') . $accented . $dieresis;
my %pair = map { U($_) => 1 }
    '3B1 3B9', '3B1 3AF', '3B5 3B9', '3B5 3AF', '3BF 3B9', '3BF 3AF', '3C5 3B9', '3C5 3AF',
    '3BF 3C5', '3BF 3CD', '3B1 3C5', '3B1 3CD', '3B5 3C5', '3B5 3CD', '3B7 3C5', '3B7 3CD';
my %iSound = map { U($_) => 1 } '3B9', '3B7', '3C5', '3B5 3B9', '3BF 3B9';
my $tonos = qr/[$accented]/;

# (nuclei, nuclei with every i-sound joined to a following vowel, positions of
# the accented nuclei)
sub Syllables
{
    my ($w) = @_;
    my @nuclei;
    pos($w) = 0;
    my $i = 0;
    my $n = length $w;
    while ($i < $n)
    {
        my $c = substr $w, $i, 1;
        if (index($vowels, $c) < 0) { $i++; next; }
        my $two = substr $w, $i, 2;
        my $len = length($two) == 2 && $pair{$two} ? 2 : 1;
        push @nuclei, [$i, substr($w, $i, $len)];
        $i += $len;
    }
    my ($joined, @accented) = (0);
    for my $k (0 .. $#nuclei)
    {
        my ($at, $text) = @{ $nuclei[$k] };
        push @accented, $k if $text =~ $tonos;
        my $next = $nuclei[$k + 1];
        if ($next && $iSound{$text} && $next->[0] == $at + length $text)
        {
            $joined++;
        }
    }
    return (scalar @nuclei, @nuclei - $joined, \@accented);
}

# One-syllable words today's spelling does accent: poy, pos, i (or), and the
# weak pronouns where the accent tells which word they belong to.
my %accentedShort = map { U($_) => 1 }
    '3C0 3BF 3CD', '3C0 3CE 3C2', '3AE', '3BC 3BF 3CD', '3C3 3BF 3CD', '3C4 3BF 3CD', '3C4 3AE 3C2',
    '3C4 3BF 3CD 3C2', '3C4 3CE 3BD', '3BC 3AC 3C2', '3C3 3AC 3C2', '3CE 3C2', '3B5 3AF 3C2';

# Words read as one syllable that the polytonic habit accents. Others of that
# shape are two syllables as often as one (skies, "shadows"), so only these
# are taken for it.
my %oldAccent = map { U($_) => 1 }
    '3BC 3B9 3AC', '3C0 3B9 3CC', '3B3 3B9 3AC', '3C0 3BF 3B9 3AC', '3C0 3BF 3B9 3CC',
    '3C0 3BF 3B9 3CC 3C2', '3C0 3BF 3B9 3CC 3BD', '3C0 3B9 3AC', '3B3 3B5 3B9 3AC', '3B4 3C5 3CC',
    '3C0 3BF 3B9 3BF 3AF', '3C0 3BF 3B9 3AD 3C2', '3C0 3BF 3B9 3BF 3CD 3C2', '3C0 3BF 3B9 3AC 3BD';

sub WellFormed
{
    my ($w) = @_;
    my ($n, $merged, $accents) = Syllables($w);
    if (!@$accents)
    {
        return $merged <= 1;
    }
    if (@$accents == 1)
    {
        return $accentedShort{$w} ? 1 : 0 if $n == 1;
        return 0 if $oldAccent{$w};
        return 1;
    }
    # Two: a word stressed third from the end before a weak pronoun.
    return @$accents == 2 && $accents->[1] == $n - 1 && $accents->[0] == $n - 3;
}

my %base;
@base{ split //, U('3AC 3AD 3AE 3AF 3CC 3CD 3CE 390 3B0 3CA 3CB') } =
    split //, U('3B1 3B5 3B7 3B9 3BF 3C5 3C9 3B9 3C5 3B9 3C5');
sub Bare { my ($w) = @_; $w =~ s/([$accented$dieresis])/$base{$1}/g; return $w; }

# The same sounds: every i spelt alike, omega as omicron, alpha-iota as
# epsilon inside a word (at the end it tells verb forms apart), and a doubled
# consonant as one.
my ($eps, $iota, $alpha, $omega, $omicron) = map { U($_) } '3B5', '3B9', '3B1', '3C9', '3BF';
my @iPairs = (U('3B5 3B9'), U('3BF 3B9'), U('3C5 3B9'));
my @iSingles = (U('3B7'), U('3C5'));
sub Sound
{
    my ($w) = @_;
    $w = Bare($w);
    for my $p (@iPairs) { $w =~ s/$p/$iota/g; }
    $w =~ s/$alpha$iota(?=.)/$eps/g;
    my ($eta, $upsilon) = @iSingles;
    $w =~ s/$eta/$iota/g;
    # Upsilon after alpha, epsilon or omicron is part of that sound.
    $w =~ s/(?<![$alpha$eps$omicron])$upsilon/$iota/g;
    $w =~ s/$omega/$omicron/g;
    $w =~ s/([^$alpha$eps$iota$omicron])\1/$1/g;
    return $w;
}

# Tatoeba: how each word is written when it isn't starting a sentence or a
# quote - Greek capitalizes names, days, months and nationalities there. The
# Greek question mark (a semicolon) ends a sentence too.
my (%lowerCount, %capCount, %seen);
my $ends = '\.|!|\?|;|:|"|' . join('|', map { U($_) } '37E', '201C', '201D', 'AB', 'BB', '2014', '2013');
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
    my $start = 1;
    while ($text =~ /([\p{L}\x{300}-\x{36F}]+)(['\x{2019}\x{2018}]?)|($ends)/g)
    {
        if (defined $1)
        {
            my ($w, $apostrophe) = ($1, $2);
            my $l = lc $w;
            # An elided word ("ap'") is no form of its own.
            if (!$apostrophe && $l =~ $letters)
            {
                $l =~ s/$sigma$/$finalSigma/;
                $seen{$l}++;
                if (!$start)
                {
                    if ($w eq lc $w) { $lowerCount{$l}++; }
                    elsif ($w eq ucfirst lc $w) { $capCount{$l}++; }
                }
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

my (%count, %raw);
open my $fu, '<:encoding(UTF-8)', $fullPath or die "$fullPath: $!";
while (<$fu>)
{
    my ($w, $c) = split;
    next unless defined $c;
    my $clean = Clean($w);
    next unless defined $clean;
    $count{$clean} += $c;
}
close $fu;

my %droppedWhy;
sub Drop { my ($why, $w, $twin) = @_; $droppedWhy{$why}{$w} = $twin // ''; return 1; }

# The commonest well formed spelling of the same letters and of the same
# sounds.
my (%bareBest, %soundBest);
for my $w (keys %count)
{
    next unless WellFormed($w);
    for my $slot ([\%bareBest, Bare($w)], [\%soundBest, Sound($w)])
    {
        my ($best, $key) = @$slot;
        $best->{$key} = $w if !exists $best->{$key} || $count{$w} > $count{ $best->{$key} }
            || ($count{$w} == $count{ $best->{$key} } && $w lt $best->{$key});
    }
}

# Real words the filters below would take for a misspelling of a far
# commoner one: accent pairs and words that only sound like another.
my %real = map { U($_) => 1 }
    '3C0 3C9 3BB 3B5 3AF', '3C0 3C9 3BB 3B5 3AF 3C2', '3C0 3C9 3BB 3CE', '3C0 3C9 3BB 3BF 3CD 3BD',
    '3BD 3BF 3BC 3CC 3C2', '3C7 3C9 3C1 3CC 3C2', '3B8 3B5 3B9 3AC', '3BC 3B1 3BD 3AC', '3C8 3CD 3C7 3B7', '3B1 3BB 3BB 3AE', '3B2 3B9 3CC 3C2',
    '3AD 3BA 3C4 3BF 3C2', '3BC 3BF 3BD 3CC 3C2', '3BC 3BF 3BD 3CC', '3BA 3AC 3BB 3BF 3C2', '3AC 3C0
    3BB 3B1', '3C0 3B5 3B4 3AF 3B1', '3C0 3B5 3B4 3AF 3BF', '3C0 3CC 3BB 3BF 3C5 3C2', '3C0 3CC 3BB
    3BF 3B9', '3BA 3B1 3BD 3CC', '3BB 3AF 3C0 3B7', '3C0 3CD 3BF 3BD', '3C6 3C5 3B3 3AE 3C2', '3C3
    3C4 3BF 3B9 3C7 3B5 3B9 3CE', '3B4 3C5 3BD 3AC 3BC 3B5 3B9', '3C5 3C0 3BF 3B8 3AD 3C3 3B5 3B9',
    '3C0 3AD 3C1 3B1 3C3 3B7', '3C7 3B1 3AF 3C1 3B5 3B9', '3BA 3AC 3BD 3B7', '3C0 3BF 3AF 3BF 3B9',
    '3BA 3CC 3BD 3C4 3C1 3B1', '3AC 3B3 3B9 3B1', '3B1 3B3 3AF 3B1', '3B8 3AD 3B1', '3B8 3B5 3AC',
    '3C3 3BA 3AD 3C0 3B7', '3C3 3BA 3B5 3C0 3AE', '3C6 3CC 3C1 3B1', '3BF 3C1 3CC 3C2', '3B3 3AD 3C1
    3BF 3C2', '3B3 3B5 3C1 3CC 3C2', '3C4 3B5 3BB 3B5 3AF 3B1', '3BC 3B1 3C4 3B9 3AC', '3B4 3BF 3CD
    3BB 3B5 3B9 3B1', '3C7 3CE 3C1 3B9 3BF', '3AC 3C1 3B3 3BF 3C2', '3C4 3BF 3AF 3C7 3BF 3B9', '3C4
    3B5 3AF 3C7 3B7', '3C4 3CD 3C7 3B7', '3C4 3BF 3AF 3C7 3BF 3C2', '3C8 3B9 3BB 3CC 3C2', '3C8 3B7
    3BB 3CC 3C2', '3C6 3AF 3BB 3B7', '3C6 3CD 3BB 3BB 3BF', '3C6 3CD 3BB 3BF', '3BA 3BB 3B5 3AF 3BD
    3C9', '3BA 3BB 3AF 3BD 3C9', '3C3 3AE 3BA 3C9', '3C3 3CD 3BA 3BF', '3BA 3C1 3B9 3C4 3B9 3BA 3CC
    3C2', '3BA 3C1 3B7 3C4 3B9 3BA 3CC 3C2', '3BB 3BF 3B9 3BC 3CC 3C2', '3BB 3B9 3BC 3CC 3C2', '3BA
    3AC 3BB 3BB 3BF 3C2', '3C3 3C4 3AF 3C7 3BF 3C2', '3C3 3C4 3BF 3AF 3C7 3BF 3C2', '3BC 3AD 3BB
    3B7', '3BC 3AD 3BB 3B9', '3BA 3CC 3BC 3BC 3B1', '3BA 3CE 3BC 3B1', '3CE 3BC 3BF 3C2', '3C9 3BC
    3CC 3C2';

# Letters that are no words: what elided words leave behind, and single
# letters but the articles and "or".
my %fragment = map { U($_) => 1 } '3B1 3C0', '3B3 3B9';
my %oneLetter = map { U($_) => 1 } '3BF', '3B7', '3AE';

my $genitive = U('3C9 3BD');
sub Wanted
{
    my ($w) = @_;
    if (!WellFormed($w)) { Drop('accents', $w); return 0; }
    if (length($w) == 1 && !$oneLetter{$w}) { return 0; }
    if ($fragment{$w}) { Drop('fragment', $w); return 0; }
    return 1 if $seen{$w} || $real{$w} || $accentedShort{$w};
    my $mine = $count{$w};
    my $other = $bareBest{ Bare($w) };
    if (defined $other && $other ne $w && $count{$other} >= 100 * $mine) { Drop('tonos', $w, $other); return 0; }
    $other = $soundBest{ Sound($w) };
    # A genitive plural in -on spelt with omega sounds as the singular does.
    if (defined $other && $other ne $w && Bare($other) ne Bare($w) && $count{$other} >= 200 * $mine
        && Bare($w) !~ /$genitive$/)
    {
        Drop('spelling', $w, $other);
        return 0;
    }
    return 0 if IsSlip($w);
    return 1;
}

# A slip of the fingers the subtitles have often enough to make the list: a
# longer word edited sentences never use, one letter left out, typed twice or
# swapped with its neighbour away from a word 500x as common.
my @alphabet = map { chr } 0x3B1 .. 0x3C9, 0x3AC .. 0x3AF, 0x3CC .. 0x3CE;
sub IsSlip
{
    my ($w) = @_;
    my $n = length $w;
    return 0 if $n < 5;
    my @near;
    for my $i (1 .. $n - 1)
    {
        push @near, map { substr($w, 0, $i) . $_ . substr($w, $i) } @alphabet;
        push @near, substr($w, 0, $i) . substr($w, $i + 1) if substr($w, $i - 1, 1) eq substr($w, $i, 1);
        push @near, substr($w, 0, $i) . substr($w, $i + 1, 1) . substr($w, $i, 1) . substr($w, $i + 2) if $i < $n - 1;
    }
    my $limit = 500 * $count{$w};
    for my $other (@near)
    {
        return Drop('slip', $w, $other) if $other ne $w && ($count{$other} // 0) >= $limit;
    }
    return 0;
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
    for my $w (keys %seen) { $counts{$w} += $seen{$w} if WellFormed($w); }
    open my $co, '>:raw:encoding(UTF-8)', $countsOutPath or die "$countsOutPath: $!";
    for my $w (sort { $counts{$b} <=> $counts{$a} || $a cmp $b } keys %counts)
    {
        print $co "$w $counts{$w}\n";
    }
    close $co;
}

# Casing. With enough Tatoeba evidence: capitalized (a name), lowercase, or
# both with the count split by usage. Otherwise lowercase.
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
        return ([ucfirst $w, $count]) if $share >= 0.85 && $lower < $minSmallUses
            && ($lower == 0 || $cap >= 10 * $lower);
        return ([$w, $count]) if $share <= 0.15;
        my $capPart = int($count * $share + 0.5);
        $capPart = 1 if $capPart < 1;
        $capPart = $count - 1 if $capPart >= $count;
        return ([ucfirst $w, $capPart], [$w, $count - $capPart]) if $count > 1;
    }
    return ([$w, $count]);
}

my @lines;
push @lines, Forms($_, $count{$_}) for @chosen;
my $i = 0;
my %place = map { $_->[0] => $i++ } @lines;
open my $out, '>:raw:encoding(UTF-8)', $outPath or die "$outPath: $!";
for my $line (sort { $b->[1] <=> $a->[1] || $place{$a->[0]} <=> $place{$b->[0]} } @lines)
{
    print $out "$line->[0] $line->[1]\n";
}
close $out;

# Names the main list doesn't have: words Tatoeba writes capitalized mid-
# sentence nearly always.
my @names;
for my $w (sort { ($capCount{$b} // 0) <=> ($capCount{$a} // 0) || $a cmp $b } keys %capCount)
{
    next if $chosen{$w} || length($w) < 3 || !WellFormed($w);
    my $cap = $capCount{$w};
    my $n = $cap + ($lowerCount{$w} // 0);
    next unless $cap >= 2 && $cap >= 0.95 * $n && ($count{$w} // 0) >= 5;
    push @names, $w;
}
open my $no, '>:raw:encoding(UTF-8)', $namesOutPath or die "$namesOutPath: $!";
print $no "$_ 1\n" for @names;
close $no;

printf STDERR "%d words, %d lines; dropped: %s; %d names\n", scalar(@chosen), scalar(@lines),
    join(", ", map { "$_ " . keys %{ $droppedWhy{$_} } } sort keys %droppedWhy), scalar(@names);
if ($ENV{PI_DROP_REPORT})
{
    for my $why (sort keys %droppedWhy)
    {
        my @words = sort { ($count{$b} // 0) <=> ($count{$a} // 0) || $a cmp $b } keys %{ $droppedWhy{$why} };
        my $n = @words < 100 ? scalar @words : 100;
        my %step = (map { $_ => 1 } @words[0 .. $n - 1]);
        my @sample = (@words[0 .. $n - 1]);
        push @sample, '...', grep { defined } @words[ map { int($_ * @words / 60) } 0 .. 59 ];
        print STDERR "== $why\n", join(", ", map { ($droppedWhy{$why}{$_} // '') ne '' ? "$_>$droppedWhy{$why}{$_}" : $_ } @sample), "\n";
    }
}
