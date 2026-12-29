#!/usr/bin/perl
# Builds resources/dictionaries/ro_RO.txt and ro_RO_names.txt, the Romanian
# word list. Kept ASCII. Same approach as build_tr_TR.pl.
#
# Inputs, downloaded (not in the repo):
#   ro_full.txt        hermitdave/FrequencyWords content/2018/ro (CC BY-SA 4.0):
#                      lowercase forms with OpenSubtitles counts
#   ron_sentences.tsv  Tatoeba per-language export, "id<TAB>ron<TAB>text"
#                      (CC BY 2.0 FR) - only per-word statistics are taken:
#                      how each word is cased mid-sentence, and whether
#                      edited sentences use it at all
# and from the repo: en_US.txt (English words need evidence they're used in
# Romanian text).
#
#   perl build_ro_RO.pl ro_full.txt ron_sentences.tsv en_US.txt WORDS OUT NAMES_OUT [HOLDOUT [COUNTS_OUT]]
#
# HOLDOUT: optional file that gets every 10th Tatoeba sentence, left out of
# every count, for measuring the result fairly.
# COUNTS_OUT: optional "word count" list for scripts/make_word_counts.ps1
# (there are no Wikipedia counts for Romanian): the subtitle counts plus the
# Tatoeba uses not held out, without the words dropped as typed without
# marks.
#
# Romanian writes s and t with a comma below (U+0219, U+021B). Old keyboards
# write them with a cedilla (U+015F, U+0163), and some text has a with tilde
# for a with breve: all of these are converted. The hyphen separates words
# for the engine ("s-a", "intr-o"), so their parts are counted on their own.
use strict;
use warnings;
use open qw(:std :encoding(UTF-8));

my ($fullPath, $tatoebaPath, $englishPath, $maxWords, $outPath, $namesOutPath, $holdoutPath, $countsOutPath) = @ARGV;
die "usage: build_ro_RO.pl ro_full.txt ron_sentences.tsv en_US.txt WORDS OUT NAMES_OUT [HOLDOUT [COUNTS_OUT]]\n"
    unless defined $namesOutPath;

sub Convert { my ($w) = @_; $w =~ tr/\x{15f}\x{163}\x{15e}\x{162}\x{e3}\x{c3}/\x{219}\x{21b}\x{218}\x{21a}\x{103}\x{102}/; return $w; }

# a-z, a with breve and with circumflex, i with circumflex, s and t with comma.
my $marked = "\x{103}\x{e2}\x{ee}\x{219}\x{21b}";
my $letters = qr/^[a-z$marked]+$/;
my %plain = ("\x{103}" => 'a', "\x{e2}" => 'a', "\x{ee}" => 'i', "\x{219}" => 's', "\x{21b}" => 't');
sub Base { my ($w) = @_; $w =~ s/([$marked])/$plain{$1}/g; return $w; }

# Misspellings and words written together that are two, which the sources
# have often enough to make the list. The commonest are in
# ro_RO_contractions.txt and get written right on Space.
my %wrongForm = map { $_ => 1 } ("deasemenea", "deobicei", "dealtfel", "defapt", "deasemeni", "niciodata",
    "dece", "dedemult", "odeata", "vroiam", "vroiai", "vroia", "vroiau", "vroiati",
    "sint", "sintem", "sinteti", "cind", "atit", "miine", "gindit", "tirziu", "citeva");

# Words that are only ever written with a final a with breve; typed with a
# plain a they are no other word. Elsewhere a final a against a with breve is
# grammar (the article: "casa", the house, against "cas\x{103}", a house), and
# both stay.
my %bareFinal = map { $_ => 1 } ("daca", "fara", "dupa", "inca", "langa", "fiindca", "\x{ee}nca",
    "l\x{e2}nga", "c\x{e2}teodata", "altadata", "totodata", "nicicand");

# One-letter words, the hyphenated ones' parts among them ("s-a", "m-am",
# "n-o", "v-am", "l-am", "mi-e", "du-i").
my %oneLetter = map { $_ => 1 } qw(a e i l m n o s v);

my %english;
open my $en, '<', $englishPath or die "$englishPath: $!";
while (<$en>) { my ($w) = split; $english{lc $w} = 1 if defined $w; }
close $en;

my %fullCount;
open my $fu, '<', $fullPath or die "$fullPath: $!";
while (<$fu>)
{
    my ($w, $c) = split;
    next unless defined $c;
    $fullCount{$_} += $c for grep { $_ ne '' } split /-/, Convert($w);
}
close $fu;

# Spelling from before 1993 wrote i with circumflex inside words where it is
# a with circumflex now ("c\x{ee}nd"). Not where the rest from that letter on
# is a word of its own: a prefix in front of it ("ne\x{ee}n\x{21b}eles",
# "bine\x{ee}n\x{21b}eles").
my %oldSpelling;
sub Modern
{
    my ($w) = @_;
    # "To be" went back to u.
    my %toBe = ("s\x{ee}nt" => "sunt", "s\x{ee}ntem" => "suntem", "s\x{ee}nte\x{21b}i" => "sunte\x{21b}i");
    return $toBe{$w} if $toBe{$w};
    my $new = $w;
    for my $i (1 .. length($w) - 2)
    {
        next unless substr($w, $i, 1) eq "\x{ee}";
        my $rest = substr($w, $i);
        next if length($rest) >= 4 && ($fullCount{$rest} // 0) >= 50;
        substr($new, $i, 1) = "\x{e2}";
    }
    return $new;
}
for my $w (keys %fullCount)
{
    my $new = Modern($w);
    $oldSpelling{$w} = $new if $new ne $w;
}
for my $w (sort keys %oldSpelling)
{
    $fullCount{$oldSpelling{$w}} += delete $fullCount{$w};
}

# Tatoeba: how each word is written when it isn't starting a sentence or a
# quote - Romanian capitalizes proper nouns there.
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
    $text = Convert($text);
    my $start = 1;
    while ($text =~ /(\p{L}+)(-?)|([.!?:"\x{201C}\x{201D}\x{201E}\x{00AB}\x{00BB}\x{2014}])/g)
    {
        if (defined $1)
        {
            my $w = $1;
            my $l = lc $w;
            $l = $oldSpelling{$l} // $l;
            $seen{$l}++;
            if (!$start)
            {
                if ($w eq lc $w) { $lowerCount{$l}++; }
                elsif ($w eq ucfirst lc $w) { $capCount{$l}++; }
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
    # A word with marks of its own that sentences use was typed on purpose.
    return 0 if $mineSeen > 0 && $w =~ /[$marked]/;
    # The final a against a with breve: grammar, but for the words above.
    if ($w =~ /a$/)
    {
        (my $twin = $w) =~ s/a$/\x{103}/;
        if ($bareFinal{$w})
        {
            return Drop('marks', $w, $twin);
        }
    }
    my $onlyArticle = sub
    {
        my ($twin) = @_;
        return $w =~ /a$/ && $twin =~ /\x{103}$/ && substr($w, 0, -1) eq substr($twin, 0, -1);
    };
    my ($twin) = grep { LacksMarksOf($w, $_) && !$onlyArticle->($_) } @{ $bySeen{Base($w)} // [] };
    if (defined $twin)
    {
        my $its = $seen{$twin};
        return Drop('marks', $w, $twin)
            if $mineSeen < 5 && $its >= 3 && $its >= 10 * ($mineSeen + 1) && !($mineSeen > 0 && $mine > $fullCount{$twin});
        # A plain spelling so frequent in subtitles that sentences have it a
        # few times too, next to a marked word they use all the time.
        return Drop('marks', $w, $twin) if $its >= 100 && $its >= 30 * ($mineSeen + 1);
    }
    # The old spelling typed without its mark ("cind" for "c\x{e2}nd").
    if ($mineSeen == 0)
    {
        for my $i (1 .. length($w) - 2)
        {
            next unless substr($w, $i, 1) eq 'i';
            my $now = $w;
            substr($now, $i, 1) = "\x{e2}";
            return Drop('marks', $w, $now) if ($fullCount{$now} // 0) >= 10 * $mine;
        }
    }
    my $best = $byFull{Base($w)};
    if ($mineSeen == 0 && defined $best && LacksMarksOf($w, $best) && !$onlyArticle->($best) &&
        $fullCount{$best} >= $mine)
    {
        return Drop('marks', $w, $best);
    }
    return 0;
}

# Subtitles have common misspellings often enough to make the list: a word
# no edited sentence has, one edit from a word 100x as frequent. Romanian
# endings make real forms one letter apart, but those are about as frequent
# as each other. Changing only a mark is not counted (see above).
my @alphabet = ('a' .. 'z', split(//, $marked));
sub IsLikelyMisspelling
{
    my ($w) = @_;
    return 0 if $seen{$w};
    # A form this frequent is a word the sentences happen to lack, unless
    # its neighbour is a thousand times as frequent.
    my $limit = ($fullCount{$w} < 300 ? 100 : 1000) * $fullCount{$w};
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
    next unless $w =~ $letters;
    my $seenHere = $seen{$w} // 0;
    next if length($w) == 1 && !$oneLetter{$w};
    if ($wrongForm{$w}) { Drop('wrong form', $w); next; }
    # Short ones are mostly fragments and noise unless real sentences use
    # them.
    # A frequent one written with marks is Romanian, not noise ("la\x{219}").
    if (length($w) <= 3 && length($w) > 1 && $seenHere < 3 && !($w =~ /[$marked]/ && $fullCount{$w} >= 200))
    {
        Drop('short', $w);
        next;
    }
    # English isn't wanted: only with evidence it's used in Romanian too.
    if ($english{$w} && !$seenHere) { Drop('English', $w); next; }
    next if length($w) > 1 && IsMissingMarks($w);
    if (IsLikelyMisspelling($w)) { Drop('misspelt', $w); next; }
    push @chosen, $w;
    $chosen{$w} = 1;
}

# Casing. With enough Tatoeba evidence: capitalized (a proper noun),
# lowercase, or both with the count split by usage. Otherwise capitalized if
# the sentences never write it small.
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
# Common given names and places the sources lack or have rarely, as often as a
# rare word.
for my $name (split ' ',
    "Mihai Andrei Alexandru Ion Ioan Ionu\x{21b} George Cristian Florin Marian Gabriel Adrian " .
    "Daniel Constantin Gheorghe Vasile Nicolae Marius R\x{103}zvan C\x{103}t\x{103}lin Bogdan " .
    "Radu Mircea Vlad Matei \x{218}tefan Sorin Ciprian Claudiu Cosmin Drago\x{219} Lucian " .
    "Ovidiu Liviu Valentin Sebastian Maria Elena Ioana Ana Andreea Alexandra Cristina Mihaela " .
    "Daniela Georgiana Alina Oana Raluca Ilinca Gabriela Roxana Loredana Simona Nicoleta Larisa " .
    "M\x{103}d\x{103}lina Anca Corina Diana Irina Monica Ramona Carmen Crina Anamaria " .
    "Bucure\x{219}ti Cluj Timi\x{219}oara Ia\x{219}i Constan\x{21b}a Craiova Bra\x{219}ov " .
    "Gala\x{21b}i Ploie\x{219}ti Oradea Br\x{103}ila Arad Pite\x{219}ti Sibiu Bac\x{103}u " .
    "T\x{e2}rgu Mure\x{219} Baia Buz\x{103}u Boto\x{219}ani Suceava Chi\x{219}in\x{103}u " .
    "Rom\x{e2}nia Moldova Transilvania Dobrogea Banat Maramure\x{219} Popescu Ionescu ")
{
    if ($chosen{lc $name})
    {
        # Listed in small letters, which sentences never write it in.
        for my $line (@lines) { $line->[0] = $name if $line->[0] eq lc $name && !$lowerCount{lc $name}; }
        next;
    }
    $chosen{lc $name} = 1;
    push @lines, [$name, 300];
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
