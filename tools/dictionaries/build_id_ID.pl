#!/usr/bin/perl
# Builds resources/dictionaries/id_ID.txt and id_ID_names.txt, the Indonesian
# word list. Kept ASCII (Indonesian is written without accents). Same
# approach as build_it_IT.pl, without a Wikipedia word list: there is none
# to use, so subtitles and Tatoeba are all the evidence.
#
# Inputs, downloaded (not in the repo):
#   id_full.txt        hermitdave/FrequencyWords content/2018/id (CC BY-SA 4.0):
#                      lowercase forms with OpenSubtitles counts
#   ind_sentences.tsv  Tatoeba per-language export, "id<TAB>ind<TAB>text"
#                      (CC BY 2.0 FR) - only per-word statistics are taken:
#                      how each word is cased mid-sentence, and whether
#                      edited sentences use it at all
# and from the repo: en_US.txt (English words need evidence they're used in
# Indonesian text).
#
#   perl build_id_ID.pl id_full.txt ind_sentences.tsv en_US.txt WORDS OUT NAMES_OUT [HOLDOUT [COUNTS_OUT]]
#
# The committed list: WORDS 75000 (more brings in subtitle typos as words,
# which then stay as typed; fewer changes more rare real words), and
# scripts/make_word_counts.ps1 -MinCount 20 on COUNTS_OUT.
#
# HOLDOUT: optional file that gets every 10th Tatoeba sentence, left out of
# every count, for measuring the result fairly.
# COUNTS_OUT: optional "word count" list for scripts/make_word_counts.ps1:
# the subtitle counts plus the Tatoeba sentences not held out, the halves of
# a doubled word ("anak-anak") counted as words of their own, as the engine
# reads them.
use strict;
use warnings;
use open qw(:std :encoding(UTF-8));

my ($fullPath, $tatoebaPath, $englishPath, $maxWords, $outPath, $namesOutPath, $holdoutPath, $countsOutPath) = @ARGV;
die "usage: build_id_ID.pl id_full.txt ind_sentences.tsv en_US.txt WORDS OUT NAMES_OUT [HOLDOUT [COUNTS_OUT]]\n"
    unless defined $namesOutPath;

my $letters = qr/^[a-z]+$/;

# Malay spellings the subtitles carry: Indonesian writes these differently
# ("karena", "saja", "paham", "polisi"), so none is offered as a correction.
# Typed, they stay as they are wherever the counts know them.
my %malay = map { $_ => 1 } qw(
    kerana sahaja encik cik faham fikir berfikir beza berbeza sikit polis ianya bercakap pejabat
    ubat telefon menelefon fon tayar bas pelbagai doktor kemahuan mahukan khabar seronok korang
    diorang kitorang risau bomba akhbar percutian selesa);

# Misspellings the subtitles have often enough to make the list.
my %wrongForm = map { $_ => 1 } qw(
    bgaimana bagaiman bgmn dimna mengpa apkah tdak tida tisak kmu ak sya meraka selamt selamtkan);

# Real words one slip from a far commoner one that the filter below would take
# for that slip.
my %real = map { $_ => 1 } qw(sila sapa asma akur busa isap ketiak kuarsa luak menjemukan);

# Chat short forms people write on purpose: no words of the list (the engine
# keeps them through id_ID_abbreviations.txt). The spoken words ("gak",
# "udah", "aja") are words and stay.
my %short = map { $_ => 1 } qw(
    yg dgn utk tdk sdh blm krn jg bgt gmn dmn kmn tp klo sy km dr pd dlm org skrg bkn jgn lg sm);

my (%english, $englishTotal);
open my $en, '<', $englishPath or die "$englishPath: $!";
while (<$en>) { my ($w, $c) = split; next unless defined $c; $english{lc $w} += $c; $englishTotal += $c; }
close $en;

# Tatoeba: how each word is written when it isn't starting a sentence or a
# quote - Indonesian capitalizes proper nouns there, days, months, languages
# and the polite "Anda". A doubled word ("anak-anak") is two words here, as
# for the engine.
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
    while ($text =~ /(\p{L}+)|([.!?:"\x{201C}\x{201D}\x{00AB}\x{00BB}\x{2014}])/g)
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

my (%fullCount, @fullOrder, %countsForEngine);
open my $fu, '<', $fullPath or die "$fullPath: $!";
while (<$fu>)
{
    my ($w, $c) = split;
    next unless defined $c;
    for my $part (split /-/, $w)
    {
        $countsForEngine{$part} += $c if $part =~ $letters;
    }
    push @fullOrder, $w unless exists $fullCount{$w};
    $fullCount{$w} += $c;
}
close $fu;

if (defined $countsOutPath)
{
    for my $w (keys %seen) { $countsForEngine{$w} += $seen{$w} if $w =~ $letters; }
    open my $co, '>', $countsOutPath or die "$countsOutPath: $!";
    binmode $co, ':raw:encoding(UTF-8)';
    for my $w (sort { $countsForEngine{$b} <=> $countsForEngine{$a} || $a cmp $b } keys %countsForEngine)
    {
        print $co "$w $countsForEngine{$w}\n";
    }
    close $co;
}

# Whether the word is a regular affixed form of a common word: these are
# one letter from a commoner word all the time ("makannya", "makanya") and
# are no misspellings for that. The same affixes as the engine's rules
# (src/prediction/languages/indonesian.cpp).
sub Common { return ($fullCount{$_[0]} // 0) >= 200; }
sub IsAffixed
{
    my ($w) = @_;
    for my $suffix ('', qw(nya lah kah pun ku mu kan i an))
    {
        next unless $w =~ /^(.{3,})$suffix$/;
        my $base = $1;
        return 1 if $suffix ne '' && Common($base);
        for my $prefix (qw(memper diper keber me mem men meng meny menge pe pem pen peng peny per penge ber bel ter di ke se))
        {
            next unless $base =~ /^$prefix(.{3,})$/;
            my $rest = $1;
            return 1 if Common($rest) || ($prefix =~ /^(?:mem|pem)$/ && Common("p$rest"))
                || ($prefix =~ /^(?:men|pen)$/ && Common("t$rest"))
                || ($prefix =~ /^(?:meng|peng)$/ && Common("k$rest"))
                || ($prefix =~ /^(?:meny|peny)$/ && Common("s$rest"));
        }
    }
    return 0;
}

my $fullTotal = 0;
$fullTotal += $_ for values %fullCount;
# An English word here: the English list has it, and it is at least as large
# a part of English text as of these subtitles. The English list's tail holds
# words that are none ("gerak", 71 times).
sub IsEnglish
{
    my ($w) = @_;
    return exists $english{$w} && $english{$w} / $englishTotal >= $fullCount{$w} / $fullTotal;
}

my %droppedWhy;
sub Drop { my ($why, $w, $twin) = @_; $droppedWhy{$why}{$w} = $twin // ''; return 1; }

# Subtitles have common misspellings often enough to make the list. Edited
# sentences are too few to vouch for the rare real words ("celah" is one
# letter from "telah", "lada" from "ada"), so a word they never use, that is
# no affixed form, is only dropped where it looks like a slip and nothing
# else: one edit from a word 100x as frequent that is an "l" read as "i"
# (subtitles from pictures), two letters swapped, a letter doubled or "-nya"
# without its "n", or, for a long word, any edit at 500x.
my @alphabet = ('a' .. 'z');
my $longWord = 8;
sub IsLikelyMisspelling
{
    my ($w) = @_;
    return 0 if $seen{$w} || IsAffixed($w);
    my $limit = 100 * $fullCount{$w};
    my $n = length $w;
    my @near;
    for my $i (0 .. $n - 1)
    {
        my $mine = substr($w, $i, 1);
        push @near, substr($w, 0, $i) . "l" . substr($w, $i + 1) if $mine eq 'i';
        push @near, substr($w, 0, $i) . substr($w, $i + 1, 1) . $mine . substr($w, $i + 2) if $i < $n - 1;
        push @near, substr($w, 0, $i) . substr($w, $i + 1) if $i > 0 && substr($w, $i - 1, 1) eq $mine;
    }
    push @near, "${1}nya" if $w =~ /^(.+[aeiou])ya$/;
    for my $other (@near)
    {
        return Drop('misspelt', $w, $other) if $other ne $w && ($fullCount{$other} // 0) > $limit;
    }
    # Any edit of a long word needs far more to stand on: "koperasi" is no
    # "operasi".
    $limit = 500 * $fullCount{$w};
    @near = ();
    if ($n >= $longWord)
    {
        for my $i (0 .. $n - 1)
        {
            push @near, substr($w, 0, $i) . substr($w, $i + 1);
            push @near, map { substr($w, 0, $i) . $_ . substr($w, $i + 1) } @alphabet;
        }
        for my $i (0 .. $n)
        {
            push @near, map { substr($w, 0, $i) . $_ . substr($w, $i) } @alphabet;
        }
    }
    for my $other (@near)
    {
        return Drop('misspelt', $w, $other) if $other ne $w && ($fullCount{$other} // 0) > $limit;
    }
    return 0;
}

my (@chosen, %chosen);
for my $w (@fullOrder)
{
    last if @chosen >= $maxWords;
    next unless $w =~ $letters;
    my $seenHere = $seen{$w} // 0;
    if (length($w) == 1) { next; }
    if ($wrongForm{$w}) { Drop('wrong form', $w); next; }
    if ($short{$w}) { Drop('chat', $w); next; }
    if ($malay{$w}) { Drop('Malay', $w); next; }
    # Short ones are mostly fragments and noise unless real sentences use
    # them.
    if (length($w) <= 3 && $seenHere < 3 && $w !~ /^(?:gak|aja|udh|kok|deh|dong|sih|nih|tuh|yuk|lho|wah|hai|bu|om)$/)
    {
        Drop('short', $w);
        next;
    }
    # English isn't wanted: only with evidence it's used in Indonesian too.
    if ($seenHere < 3 && IsEnglish($w)) { Drop('English', $w); next; }
    next if !$real{$w} && IsLikelyMisspelling($w);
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
    next if IsEnglish($w) || $short{$w};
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
    }
}
