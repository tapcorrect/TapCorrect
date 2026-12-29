#!/usr/bin/perl
# Builds resources/dictionaries/nl_NL.txt, nl_NL_names.txt and
# nl_NL_contractions.txt, the Dutch word lists. Kept ASCII. Same approach as
# build_it_IT.pl.
#
# Inputs, downloaded (not in the repo):
#   nl_full.txt        hermitdave/FrequencyWords content/2018/nl (CC BY-SA 4.0):
#                      lowercase forms with OpenSubtitles counts; apostrophes
#                      are split off ("foto" + "s"), so words written with one
#                      come from the other two sources
#   nld_sentences.tsv  Tatoeba per-language export, "id<TAB>nld<TAB>text"
#                      (CC BY 2.0 FR) - only per-word statistics are taken:
#                      how each word is cased mid-sentence, and whether
#                      edited sentences use it at all
#   nlwiki.txt         IlyaSemenov/wikipedia-word-frequency, nlwiki (CC BY-SA):
#                      "word count" per line from Dutch Wikipedia - to tell a
#                      missing or wrong accent or trema from a real word, and
#                      for the words with an apostrophe
# and from the repo: en_US.txt (English words need evidence they're used in
# Dutch text).
#
#   perl build_nl_NL.pl nl_full.txt nld_sentences.tsv nlwiki.txt en_US.txt WORDS OUT NAMES_OUT CONTRACTIONS_OUT [HOLDOUT]
#
# HOLDOUT: optional file that gets every 10th Tatoeba sentence, left out of
# every count, for measuring the result fairly.
use strict;
use warnings;
use open qw(:std :encoding(UTF-8));

my ($fullPath, $tatoebaPath, $wikiPath, $englishPath, $maxWords, $outPath, $namesOutPath, $contractionsPath, $holdoutPath) = @ARGV;
die "usage: build_nl_NL.pl nl_full.txt nld_sentences.tsv nlwiki.txt en_US.txt WORDS OUT NAMES_OUT CONTRACTIONS_OUT [HOLDOUT]\n"
    unless defined $contractionsPath;

# a-z and the accented vowels and c cedilla Dutch writes (trema, acute for
# stress, grave and circumflex in loanwords).
my %plain = (
    "\x{e0}" => 'a', "\x{e1}" => 'a', "\x{e2}" => 'a', "\x{e4}" => 'a', "\x{e7}" => 'c',
    "\x{e8}" => 'e', "\x{e9}" => 'e', "\x{ea}" => 'e', "\x{eb}" => 'e', "\x{ed}" => 'i',
    "\x{ee}" => 'i', "\x{ef}" => 'i', "\x{f3}" => 'o', "\x{f4}" => 'o', "\x{f6}" => 'o',
    "\x{fa}" => 'u', "\x{fb}" => 'u', "\x{fc}" => 'u');
my $accented = join '', sort keys %plain;
my $letters = qr/^[a-z$accented]+$/;
sub Plain { my ($w) = @_; $w =~ s/([$accented])/$plain{$1}/g; return $w; }

# IJ is one letter: capital IJ, not Ij.
sub Capital { my ($w) = @_; my $c = ucfirst $w; $c =~ s/^Ij/IJ/; return $c; }

# Pairs that are two words, both spellings right: an accent here marks stress
# or another word. Nothing of these is dropped for its accent.
my %realPair = map { $_ => 1 } (
    'een', "\x{e9}\x{e9}n", 'voor', "v\x{f3}\x{f3}r", 'he', "h\x{e9}", "h\x{e8}", 'zo', "z\x{f3}",
    'al', "\x{e1}l", 'dat', "d\x{e1}t", 'wel', "w\x{e9}l", 'nu', "n\x{fa}", 'heel', "h\x{e9}\x{e9}l",
    'of', "\x{f3}f", 'ja', "j\x{e1}", 'me', "m\x{e9}", 'we', "w\x{e9}", 'het', "h\x{e8}t");

# Spellings the subtitles have often that are no words.
my %wrongForm = map { $_ => 1 } ("\x{e9}en", "h\x{ea}", "v\x{f2}\x{f3}r");
# Common misspellings the subtitles have often enough to pass, by one letter
# doubled or not; Wikipedia has the right word fifty times as often.
$wrongForm{$_} = 1 for qw(onmiddelijk onmiddelijke verassing verassingen verassend geweldadig geweldadige pakistaan permiteren phillippe sinasappelsap bruidschat hemmingway perzikken wierrook gefinancieerd eifeltoren adelijke sherriff sierraad accupunctuur machtstrijd chineese accomodatie geregiseerd mafiabaas), "caffe\x{ef}ne";

# Written with an apostrophe, hand-picked counts on the list's scale (the
# subtitles split them).
# "e\x{e9}n" is how a sentence starts with "\x{e9}\x{e9}n" (no accent on the capital),
# so it stays as typed.
my %apostrophed = ("e\x{e9}n" => 500, "zo'n" => 150000, "m'n" => 180000, "z'n" => 90000, "d'r" => 20000, "da's" => 8000);

my %english;
open my $en, '<', $englishPath or die "$englishPath: $!";
while (<$en>) { my ($w) = split; $english{lc $w} = 1 if defined $w; }
close $en;

# Tatoeba: how each word is written when it isn't starting a sentence or a
# quote. Dutch capitalizes proper nouns, nationalities and languages; days and
# months are small. After "'s" or "'t" at a start the next word still starts
# the sentence ("'s Morgens").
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
    $text =~ s/\x{2019}/'/g;
    my $start = 1;
    while ($text =~ /((?<![\p{L}])'[stn](?![\p{L}])|\p{L}+(?:'\p{L}+)*)|([.!?:"\x{201C}\x{201D}\x{201E}\x{00AB}\x{00BB}\x{2014}])/g)
    {
        if (defined $1)
        {
            my $w = $1;
            next if $w =~ /^'/;
            my $l = lc $w;
            $seen{$l}++;
            if (!$start)
            {
                if ($w eq $l) { $lowerCount{$l}++; }
                elsif ($w eq Capital($l)) { $capCount{$l}++; }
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
    $w =~ s/\x{2019}/'/g;
    $wikiCount{$w} += $c;
}
close $wi;

# Words that differ only in accents.
my %twins;
for my $w (keys %fullCount) { push @{ $twins{Plain($w)} }, $w if $w =~ $letters; }

my %droppedWhy;
sub Drop { my ($why, $w, $twin) = @_; $droppedWhy{$why}{$w} = $twin // ''; return 1; }

# An accent or trema left out ("belgie", "reunie", "geinteresseerd"): the
# subtitles drop them all the time, Wikipedia and Tatoeba don't.
my $accentKeepSeen = 10;
sub HasFarCommonerAccentedTwin
{
    my ($w) = @_;
    return 0 if $realPair{$w} || $w ne Plain($w);
    my $mine = $seen{$w} // 0;
    return 0 if $mine >= $accentKeepSeen;
    my $mineWiki = $wikiCount{$w} // 0;
    for my $t (@{ $twins{$w} // [] })
    {
        next if $t eq $w;
        my $theirs = $seen{$t} // 0;
        my $theirsWiki = $wikiCount{$t} // 0;
        return Drop('missing accent', $w, $t)
            if ($theirs >= 20 && $theirs >= 20 * ($mine + 1)) ||
               ($theirsWiki >= 200 && $theirsWiki >= 5 * ($mineWiki + 1) && $theirs >= $mine &&
                $fullCount{$t} >= 2 * $fullCount{$w});
    }
    return 0;
}

# An accent where none belongs, or the wrong one.
sub HasWrongAccent
{
    my ($w) = @_;
    return 0 if $realPair{$w};
    return Drop('wrong accent', $w) if $wrongForm{$w};
    return 0 if $w eq Plain($w) || ($seen{$w} // 0) >= $accentKeepSeen;
    my $mine = $wikiCount{$w} // 0;
    for my $t (@{ $twins{Plain($w)} // [] })
    {
        next if $t eq $w;
        my $theirs = $wikiCount{$t} // 0;
        return Drop('wrong accent', $w, $t) if $mine < 30 && $theirs >= 300 && $theirs >= 30 * ($mine + 1);
    }
    return 0;
}

# A plural or genitive written without its apostrophe ("fotos", "autos",
# "babys" for "foto's"): Wikipedia writes the apostrophe.
sub IsMissingApostrophe
{
    my ($w) = @_;
    return 0 unless $w =~ /^(.*[aiouy\x{e9}])s$/;
    my $with = "$1's";
    my $theirs = $wikiCount{$with} // 0;
    return Drop('missing apostrophe', $w, $with) if $theirs >= 30 && $theirs >= 5 * (($wikiCount{$w} // 0) + 1);
    return 0;
}

# Everyday words edited text hardly writes, one edit from a far commoner one.
my %colloquial = map { $_ => 1 } qw(zooi peuk bieb sneu doeg mams oudje zeur wicht dooie asjeblieft geinig knus koest snak puik
    klef jammie weltrusten krent puist plee geks nietes);

# Subtitles have common misspellings often enough to make the list. Same rule
# as the other builders: one edit away from a word at least 20x as frequent,
# and (nearly) absent from Tatoeba and Wikipedia.
my $wikiKnown = 25;
sub IsLikelyMisspelling
{
    my ($w) = @_;
    return 0 if ($wikiCount{$w} // 0) >= $wikiKnown || $colloquial{$w};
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
            next if $c eq $mine || ($plain{$mine} // $mine) eq ($plain{$c} // $c);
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

# A short form that is a plural, a verb form or a diminutive of a common word
# is no misspelling of it ("tafels" next to "tafel").
sub IsRegularForm
{
    my ($w) = @_;
    # A verb's stem ("ik fluister") next to its infinitive.
    return 1 if ($wikiCount{$w . 'en'} // 0) >= 100 && ($fullCount{$w . 'en'} // 0) >= 20;
    for my $end (qw(s en n e t je tje jes tjes))
    {
        next unless length($w) > length($end) + 2 && $w =~ /\Q$end\E$/;
        my $base = substr($w, 0, -length($end));
        return 1 if ($fullCount{$base} // 0) >= 20 * $fullCount{$w} && ($wikiCount{$w} // 0) >= 20;
    }
    return 0;
}

my (@chosen, %chosen);
for my $w (keys %apostrophed)
{
    $fullCount{$w} = $apostrophed{$w};
    push @chosen, $w;
    $chosen{$w} = 1;
}
@chosen = sort @chosen;
for my $w (@fullOrder)
{
    last if @chosen >= $maxWords;
    next if $chosen{$w} || $w !~ $letters;
    my $seenHere = $seen{$w} // 0;
    # One-letter words: only "u" (you). The other single letters in the
    # subtitles are the rest of "'s", "'t" and "'n".
    next if length($w) == 1 && $w ne 'u' && $w ne 'o';
    # Short ones are mostly fragments and noise unless real sentences use
    # them.
    if (length($w) <= 3 && $seenHere < 3 && !$realPair{$w} && ($english{$w} || ($wikiCount{$w} // 0) < 700)) { Drop('short', $w); next; }
    # English isn't wanted: only with evidence it's used in Dutch too.
    if ($english{$w} && $seenHere < 3 && ($wikiCount{$w} // 0) < 500) { Drop('English', $w); next; }
    next if HasWrongAccent($w) || HasFarCommonerAccentedTwin($w) || IsMissingApostrophe($w);
    if ($seenHere < 3 && !$realPair{$w} && !IsRegularForm($w) && IsLikelyMisspelling($w)) { Drop('misspelt', $w); next; }
    push @chosen, $w;
    $chosen{$w} = 1;
}

# Plurals and genitives with an apostrophe ("foto's", "Anna's"), the word
# before it being in the list: Wikipedia writes them, the subtitles split
# them. Counted on the subtitles' scale.
my $apostropheAdded = 0;
for my $w (sort { $wikiCount{$b} <=> $wikiCount{$a} || $a cmp $b } grep { /^[a-z$accented]+'s$/ } keys %wikiCount)
{
    last if $apostropheAdded >= 1500;
    my $stem = substr($w, 0, -2);
    next unless $chosen{$stem} && $stem =~ /[aiouy\x{e9}]$/ && $stem !~ /(?:au|ou|eu|ai|oi|ui|ei|ay|oy|ey)$/;
    next unless $wikiCount{$w} >= 30;
    next if $english{$w} || $chosen{$w};
    $fullCount{$w} = int($wikiCount{$w} / 3) + 1;
    push @chosen, $w;
    $chosen{$w} = 1;
    $apostropheAdded++;
}

# Casing. With enough Tatoeba evidence: capitalized (a proper noun),
# lowercase, or both with the count split by usage. Otherwise lowercase.
my $minEvidence = 5;
my $minSmallUses = 3;
sub Forms
{
    my ($w, $count) = @_;
    my $lower = $lowerCount{$w} // 0;
    my $cap = $capCount{$w} // 0;
    my $n = $lower + $cap;
    if ($n >= $minEvidence)
    {
        my $share = $cap / $n;
        return ([Capital($w), $count]) if $share >= 0.85 && $lower < $minSmallUses;
        return ([$w, $count]) if $share <= 0.15;
        my $capPart = int($count * $share + 0.5);
        $capPart = 1 if $capPart < 1;
        $capPart = $count - 1 if $capPart >= $count;
        return ([Capital($w), $capPart], [$w, $count - $capPart]) if $count > 1;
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

# Contractions: the very common mistakes, typed -> meant. The trema and accent
# left out of a word that has one (the autocorrector prices o for o-trema as
# another letter, so these are exact), and a few apostrophe and accent slips.
my %fix = ('zn' => "z'n", 'mn' => "m'n", "\x{e9}en" => "\x{e9}\x{e9}n");
my %plainTo;
for my $w (@chosen)
{
    next if $w eq Plain($w) || $w =~ /'/ || $realPair{$w};
    push @{ $plainTo{Plain($w)} }, $w;
}
for my $p (keys %plainTo)
{
    next if $chosen{$p} || $realPair{$p} || $english{$p} || length($p) < 4;
    my ($best) = sort { $fullCount{$b} <=> $fullCount{$a} || $a cmp $b } @{ $plainTo{$p} };
    next if $fullCount{$best} < 30;
    my ($form) = sort { $b->[1] <=> $a->[1] } Forms($best, $fullCount{$best});
    $fix{$p} = $form->[0];
}
open my $co, '>', $contractionsPath or die "$contractionsPath: $!";
binmode $co, ':raw:encoding(UTF-8)';
print $co "$_ $fix{$_}\n" for sort keys %fix;
close $co;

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
    next if $english{$w} || $plainTo{$w} || $fix{$w};
    push @names, $w;
}
open my $no, '>', $namesOutPath or die "$namesOutPath: $!";
binmode $no, ':raw:encoding(UTF-8)';
print $no "$_ 1\n" for @names;
close $no;

printf STDERR "%d words, %d lines, %d with apostrophe 's; dropped: %s; %d contractions, %d names\n",
    scalar(@chosen), scalar(@lines), $apostropheAdded,
    join(", ", map { "$_ " . keys %{ $droppedWhy{$_} } } sort keys %droppedWhy), scalar(keys %fix), scalar(@names);
if ($ENV{PI_DROP_REPORT})
{
    for my $why (sort keys %droppedWhy)
    {
        my @words = sort { $fullCount{$b} <=> $fullCount{$a} || $a cmp $b } keys %{ $droppedWhy{$why} };
        my $n = @words < 120 ? scalar @words : 120;
        print STDERR "== $why\n", join(", ", map { $droppedWhy{$why}{$_} ne '' ? "$_>$droppedWhy{$why}{$_}" : $_ } @words[0 .. $n - 1]), "\n";
    }
}
