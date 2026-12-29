#!/usr/bin/perl
# Builds resources/dictionaries/sv_SE.txt and sv_SE_names.txt, the Swedish
# word list. Kept ASCII. Same approach as build_it_IT.pl.
#
# Inputs, downloaded (not in the repo):
#   sv_full.txt        hermitdave/FrequencyWords content/2018/sv (CC BY-SA 4.0):
#                      lowercase forms with OpenSubtitles counts
#   swe_sentences.tsv  Tatoeba per-language export, "id<TAB>swe<TAB>text"
#                      (CC BY 2.0 FR) - only per-word statistics are taken:
#                      how each word is cased mid-sentence, and whether
#                      edited sentences use it at all
#   svwiki.txt         IlyaSemenov/wikipedia-word-frequency, svwiki (CC BY-SA):
#                      "word count" per line from Swedish Wikipedia, to tell a
#                      word from a spelling without its dots and rings
# and from the repo: en_US.txt (English words need evidence they're used in
# Swedish text).
#
#   perl build_sv_SE.pl sv_full.txt swe_sentences.tsv svwiki.txt en_US.txt WORDS OUT NAMES_OUT [HOLDOUT]
#
# HOLDOUT: optional file that gets every 10th Tatoeba sentence, left out of
# every count, for measuring the result fairly. svwiki.txt goes to
# scripts/make_word_counts.ps1 as it is.
use strict;
use warnings;
use open qw(:std :encoding(UTF-8));

my ($fullPath, $tatoebaPath, $wikiPath, $englishPath, $maxWords, $outPath, $namesOutPath, $holdoutPath) = @ARGV;
die "usage: build_sv_SE.pl sv_full.txt swe_sentences.tsv svwiki.txt en_US.txt WORDS OUT NAMES_OUT [HOLDOUT]\n"
    unless defined $namesOutPath;

# a-z, a ring, a and o umlaut (letters of their own, with keys of their own)
# and e acute ("id\x{e9}", "kaf\x{e9}").
my $extra = "\x{e5}\x{e4}\x{f6}\x{e9}";
my $letters = qr/^[a-z$extra]+$/;
# The letters each of them is typed as without its marks.
my %markedOf = ('a' => ["\x{e5}", "\x{e4}"], 'o' => ["\x{f6}"], 'e' => ["\x{e9}"]);
my %plain = ("\x{e5}" => 'a', "\x{e4}" => 'a', "\x{f6}" => 'o', "\x{e9}" => 'e');

# Pairs that are two words, both spellings right: nothing here is dropped for
# its missing marks, however rare one of the two is in the sentences.
my %realPair = map { $_ => 1 } (
    'har', 'far', 'var', 'mor', 'sa', 'bara', 'hall', 'an', 'al', 'man', 'mal', 'satt', 'sal', 'salt',
    'lat', 'lar', 'rad', 'mat', 'tak', 'tack', 'tank', 'vag', 'val', 'vart', 'ratt', 'manga', 'ide', 'ha',
    'hav', 'fall', 'dag', 'sad', 'skal', 'ska', 'matt', 'mala', 'rar', 'dom', 'ner', 'son', 'kor',
    'lag', 'las', 'los', 'tom', 'sot', 'rot', 'lok', 'ko', 'sko', 'bo', 'ro', 'mo', 'vi', 'vad',
    'mas', 'fast', 'vask', 'kar', 'lon', 'dam', 'damm', 'hem', 'hamn', 'ben', 'fat', 'lass',
    'bast', 'glas', 'slat', 'bar', 'bor', 'rak', 'nat', 'saga', 'rost', 'tanka', 'slappa', 'kanna', 'oron',
    'vaxa', 'vanta', 'vantar', 'ratta', 'halla', 'langa', 'satta', 'racka', 'kora', 'ana', 'lata');

my %english;
open my $en, '<', $englishPath or die "$englishPath: $!";
while (<$en>) { my ($w) = split; $english{lc $w} = 1 if defined $w; }
close $en;

# Tatoeba: how each word is written when it isn't starting a sentence or a
# quote - Swedish capitalizes proper nouns there and nothing else (not
# weekdays, months or languages).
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

my %droppedForAccent;
my %droppedWhy;
sub Drop { my ($why, $w, $twin) = @_; $droppedWhy{$why}{$w} = $twin // ''; return 1; }

# Marks left out ("nagon", "ocksa", "gora"): subtitles drop them all the time,
# Tatoeba's edited sentences don't. A form is dropped when one with marks put
# back is used there far more often, or by Wikipedia where Tatoeba's small
# Swedish part doesn't have either.
my $markRatio = 20;
my $markMinSeen = 3;
my $markKeepSeen = 3;
my $markWikiRatio = 30;
my $markMinWiki = 300;
my $markSubRatio = 50;
# Words with marks that subtitle typing drops so often that even the rule
# above isn't enough: the plain form is no Swedish word ("\x{e4}r", "p\x{e5}").
my %wrongForm = map { $_ => 1 } ('ar', 'nar', 'pa', 'da', 'fa', 'sta', 'ga', 'for', 'dar', 'maste', 'fran');
sub Twins
{
    my ($w) = @_;
    my @at = grep { exists $markedOf{substr($w, $_, 1)} } 0 .. length($w) - 1;
    return () if !@at || @at > 6;
    my @twins = ($w);
    for my $i (@at)
    {
        my $mine = substr($w, $i, 1);
        @twins = map { my $t = $_; ($t, map { my $u = $t; substr($u, $i, 1) = $_; $u } @{ $markedOf{$mine} }) } @twins;
    }
    shift @twins;
    return @twins;
}
sub HasFarCommonerMarkedTwin
{
    my ($w) = @_;
    return 0 if $realPair{$w};
    my $mineSeen = $seen{$w} // 0;
    my $mineWiki = $wikiCount{$w} // 0;
    for my $twin (Twins($w))
    {
        next unless exists $fullCount{$twin};
        return Drop('missing marks', $w, $twin) if $wrongForm{$w};
        my $theirSeen = $seen{$twin} // 0;
        my $theirWiki = $wikiCount{$twin} // 0;
        next unless $fullCount{$twin} >= 5 * $fullCount{$w};
        return Drop('missing marks', $w, $twin)
            if $mineSeen < $markKeepSeen && $theirSeen >= $markMinSeen && $theirSeen >= $markRatio * ($mineSeen + 1)
            && $theirWiki >= $markWikiRatio * $mineWiki / 10;
        return Drop('missing marks', $w, $twin)
            if $mineSeen < $markKeepSeen && $theirWiki >= $markMinWiki && $theirWiki >= $markWikiRatio * ($mineWiki + 1);
        # Written nowhere but in subtitles, far less than with its marks.
        return Drop('missing marks', $w, $twin)
            if $mineSeen == 0 && $mineWiki < 10 && $fullCount{$twin} >= $markSubRatio * $fullCount{$w};
    }
    return 0;
}

# Subtitles have common misspellings often enough to make the list. Same rule
# as the other builders: one edit away from a word at least 20x as frequent,
# and (nearly) absent from Tatoeba. Changing only dots or a ring is not counted
# (see the rules for marks).
# A word Wikipedia writes this often is a word, however rare in Tatoeba
# ("g\x{e4}ddor").
my $wikiKnown = 30;
sub IsLikelyMisspelling
{
    my ($w) = @_;
    return 0 if ($wikiCount{$w} // 0) >= $wikiKnown;
    my $limit = 20 * $fullCount{$w};
    my $n = length $w;
    my @alphabet = ('a' .. 'z', split(//, $extra));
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
    next if length($w) == 1 && $w !~ /^[i\x{e5}\x{f6}]$/;
    # Short ones are mostly fragments and noise unless real sentences or
    # Wikipedia use them; the real pairs stay.
    if (length($w) <= 3 && $seenHere == 0 && ($wikiCount{$w} // 0) < 200 && !$realPair{$w}
        && !($w =~ /[\x{e5}\x{e4}\x{f6}]/ && ($wikiCount{$w} // 0) >= 20)) { Drop('short', $w); next; }
    # English isn't wanted: only with evidence it's used in Swedish too
    # (Tatoeba's Swedish part is small, so one sentence and Wikipedia do).
    if ($english{$w} && ($seenHere == 0 || ($seenHere == 1 && ($wikiCount{$w} // 0) < 1000))) { Drop('English', $w); next; }
    next if HasFarCommonerMarkedTwin($w);
    if ($seenHere == 0 && !$realPair{$w} && IsLikelyMisspelling($w)) { Drop('misspelt', $w); next; }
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
        # A capital in names of states and the like ("F\x{f6}renta staterna") doesn't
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
sub HasMarkedTwinIn
{
    my ($w, $set) = @_;
    for my $twin (Twins($w))
    {
        return 1 if $set->{$twin};
    }
    return 0;
}
my @names;
for my $w (sort { ($capCount{$b} // 0) <=> ($capCount{$a} // 0) || $a cmp $b } keys %capCount)
{
    next if $chosen{$w} || $w !~ $letters || length($w) < 3;
    # Words Tatoeba only has as someone's name, that are ordinary words too.
    next if $w eq "rima" || $w eq "parkgatan";
    my $cap = $capCount{$w};
    my $n = $cap + ($lowerCount{$w} // 0);
    next unless $cap >= 3 && $cap >= 0.95 * $n;
    next if ($fullCount{$w} // 0) < 5 && ($wikiCount{$w} // 0) < 100;
    next if HasMarkedTwinIn($w, \%chosen);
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
