#!/usr/bin/perl
# Builds resources/dictionaries/nb_NO.txt and nb_NO_names.txt, the Norwegian
# (Bokmal) word list. Kept ASCII. Same approach as build_sv_SE.pl and
# build_tr_TR.pl.
#
# Inputs, downloaded (not in the repo):
#   nb_full.txt        hermitdave/FrequencyWords content/2018/no (CC BY-SA 4.0):
#                      lowercase forms with OpenSubtitles counts
#   nob_sentences.tsv  Tatoeba per-language export, "id<TAB>nob<TAB>text"
#                      (CC BY 2.0 FR) - only per-word statistics are taken
#   da_full.txt, dan_sentences.tsv
#                      the same two sources for Danish, which tell a Danish
#                      word from a Norwegian one and add casing evidence
# and from the repo: en_US.txt (English words need evidence they're used in
# Norwegian text) and sv_SE.txt, both also as casing evidence for names.
#
#   perl build_nb_NO.pl nb_full.txt nob_sentences.tsv da_full.txt dan_sentences.tsv
#       en_US.txt sv_SE.txt WORDS OUT NAMES_OUT [HOLDOUT [COUNTS_OUT]]
#
# HOLDOUT: optional file that gets every 10th Tatoeba sentence, left out of
# every count, for measuring the result fairly.
# COUNTS_OUT: optional "word count" list for scripts/make_word_counts.ps1
# -MinCount 5 (there are no Wikipedia counts for Norwegian): the subtitle
# counts plus the Tatoeba uses not held out, without the words dropped as
# Danish, Nynorsk or typed without their letters.
use strict;
use warnings;
use open qw(:std :encoding(UTF-8));

my ($fullPath, $tatoebaPath, $daFullPath, $daTatoebaPath, $englishPath, $swedishPath, $maxWords, $outPath,
    $namesOutPath, $holdoutPath, $countsOutPath) = @ARGV;
die "usage: build_nb_NO.pl nb_full.txt nob_sentences.tsv da_full.txt dan_sentences.tsv en_US.txt sv_SE.txt WORDS OUT NAMES_OUT [HOLDOUT [COUNTS_OUT]]\n"
    unless defined $namesOutPath;

# a-z, ae, o with stroke, a ring (letters of their own, with keys of their
# own) and the accents Bokmal writes now and then ("id\x{e9}", "f\x{f4}r").
my $extra = "\x{e6}\x{f8}\x{e5}\x{e9}\x{e8}\x{ea}\x{f3}\x{f2}\x{f4}\x{e2}";
my $letters = qr/^[a-z$extra]+$/;

sub SplitWords { return split ' ', $_[0]; }

# Nynorsk words Bokmal doesn't have (the subtitles mix a few in).
my %nynorsk = map { $_ => 1 } SplitWords("ikkje eg kva kvifor korleis kven nokon noko nokre fr\x{e5} "
    . "sj\x{e5} vere vore mykje berre dei deira dykk dykkar medan ogs\x{e5}nn eigentleg leggje "
    . "gjere kjem auga hjarte fyrste kvarandre nokosinne meir spurde vatn namn saman utan annan");
# Danish spellings that are no Bokmal, however the subtitles mix them in.
my %danish = map { $_ => 1 } SplitWords("af mig dig sig_da hvad hvordan_da efter nogen_da noget_da "
    . "j\x{e6}vla_da ogs\x{e5}_da selvf\x{f8}lgelig_da m\x{e5}ske hvorn\x{e5}r aldrig ingenting_da "
    . "k\x{e6}rlighed lejlighed virkelighed sandhed frihed mulighed sikkerhed godhed skj\x{f8}nhed "
    . "h\x{f8}j lige siger sagde gik fik blev hedder pige dreng b\x{f8}rn vej nej jeg_da "
    . "uden hos_da sidste bliver giver tager kigge snakke_da");
delete $danish{$_} for grep { /_/ } keys %danish;

# Words of Bokmal that Danish subtitles have far more of, so the comparison
# below takes them for Danish.
my %bokmal = map { $_ => 1 } SplitWords("hende hendte fat fatet lade lader ladet bag bagen bande banden "
    . "banner sund sundet turde holdet skrider vandt taler slip mode vide tage bange fyre flyt slutt "
    . "hundre levet tal jamen allesammen juleaften godaften aften aftenen aftener loyalitet larm maven "
    . "sydlig sydlige klaver pointe tingest skytte kredit studerende sluk mure barnlig flot sluk vred "
    . "v\x{e6}relse poolen hospitalet grin gavn moster snuppe sludre s\x{e5}dan");

# Spellings written together or misspelt often enough to make the list;
# the common ones are in nb_NO_contractions.txt and get written right.
my %wrongForm = map { $_ => 1 } SplitWords("idag imorgen ig\x{e5}r ikveld imorges ig\x{e5}rkveld i\x{e5}r "
    . "iallefall ihvertfall itillegg istad etterhvert ivei forrest\x{e5}ende desverre dessverr "
    . "ogs\x{e5}s selvf\x{f8}lgli intressant");

# Pairs that are two words, both spellings right: never dropped for their
# missing letters.
my %realPair = map { $_ => 1 } SplitWords("for var sa lar tar far har at ga an ha bar bor bo ro so os "
    . "mor lag las dag rad mat tak vann lat sal salt masse hall halv mal male fat rot lok kor sko vi "
    . "ta vart mot fot fort rort bom lom tom nok bok rar ser far mar lam dam kal kar vag gar rad "
    . "satt fatt matt hat hate lete ode orn ose eng pa_no "
    . "mate brak ror haren klarne gard garde sprak romme vaken braket mott sporre nade");
delete $realPair{pa_no};

my (%english, %englishCap, %englishLower);
my $englishTotal = 0;
open my $en, '<', $englishPath or die "$englishPath: $!";
while (<$en>)
{
    my ($w, $c) = split;
    next unless defined $c;
    $english{lc $w} += $c;
    $englishTotal += $c;
    if ($w eq lc $w) { $englishLower{$w} = 1; } else { $englishCap{lc $w} = 1; }
}
close $en;

my (%svCap, %svLower);
open my $sv, '<', $swedishPath or die "$swedishPath: $!";
while (<$sv>)
{
    my ($w) = split;
    next unless defined $w;
    if ($w eq lc $w) { $svLower{$w} = 1; } else { $svCap{lc $w} = 1; }
}
close $sv;

# Tatoeba: how each word is written when it isn't starting a sentence or a
# quote - Norwegian capitalizes proper nouns there and nothing else (not
# weekdays, months or languages).
sub Sentences
{
    my ($path, $holdoutTo) = @_;
    my (%lower, %cap, %seen);
    my $holdout;
    if (defined $holdoutTo) { open $holdout, '>', $holdoutTo or die "$holdoutTo: $!"; }
    open my $ta, '<', $path or die "$path: $!";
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
        # A part of a hyphened name ("S\x{f8}r-Korea") says nothing about how
        # the word is written on its own.
        $text =~ s/\p{L}+(?:-\p{L}+)+/x/g;
        while ($text =~ /(\p{L}+)|([.!?:"\x{201C}\x{201D}\x{201E}\x{00AB}\x{00BB}\x{2013}\x{2014}])/g)
        {
            if (defined $1)
            {
                my $w = $1;
                my $l = lc $w;
                $seen{$l}++;
                if (!$start)
                {
                    if ($w eq $l) { $lower{$l}++; }
                    elsif ($w eq ucfirst $l) { $cap{$l}++; }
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
    return (\%lower, \%cap, \%seen);
}
my ($lowerRef, $capRef, $seenRef) = Sentences($tatoebaPath, $holdoutPath);
my (%lowerCount, %capCount, %seen);
%lowerCount = %$lowerRef; %capCount = %$capRef; %seen = %$seenRef;
my ($daLowerRef, $daCapRef, $daSeenRef) = Sentences($daTatoebaPath, undef);

sub Counts
{
    my ($path) = @_;
    my (%count, @order);
    my $total = 0;
    open my $fu, '<', $path or die "$path: $!";
    while (<$fu>)
    {
        my ($w, $c) = split;
        next unless defined $c;
        push @order, $w unless exists $count{$w};
        $count{$w} += $c;
        $total += $c;
    }
    close $fu;
    return (\%count, \@order, $total);
}
my ($fullRef, $orderRef, $fullTotal) = Counts($fullPath);
my %fullCount = %$fullRef;
my @fullOrder = @$orderRef;
my ($daFull, undef, $daTotal) = Counts($daFullPath);

my %droppedWhy;
sub Drop { my ($why, $w, $twin) = @_; $droppedWhy{$why}{$w} = $twin // ''; return 1; }

# The endings Bokmal hangs on a word. A word with forms of its own that
# Norwegian text uses is a word of the language, whatever else it looks like
# ("test" with "testen", "bane" with "banen").
sub HasOwnForms
{
    my ($w) = @_;
    for my $end (qw(en et ene er ets ens te ede ing a e))
    {
        my $form = $w . $end;
        return 1 if ($fullCount{$form} // 0) >= 20 && !$english{$form};
    }
    return 1 if $w =~ /e$/ && grep { ($fullCount{$w . $_} // 0) >= 20 && !$english{$w . $_} } qw(n r t ne);
    return 0;
}

# The Norwegian spellings a Danish one may stand for: "bog" is "bok", "gade"
# "gate", "af" "av", "vej" "vei", "hende" "henne", "kastede" "kastet".
sub NorwegianSpellings
{
    my ($w) = @_;
    my %out;
    my %harder = ('d' => 't', 'g' => 'k', 'b' => 'p');
    for my $i (1 .. length($w) - 1)
    {
        my $c = substr($w, $i, 1);
        $out{substr($w, 0, $i) . $harder{$c} . substr($w, $i + 1)} = 1 if exists $harder{$c};
    }
    for my $rule (['ej', 'ei'], ["\x{f8}j", "\x{f8}y"], ['af', 'av'], ['nd', 'nn'], ['ld', 'll'], ['ede$', 'et'],
        ['ede$', 'a'], ['ig$', 'eg'], ['ds', 's'], ['hv', 'v'])
    {
        my ($from, $to) = @$rule;
        (my $u = $w) =~ s/$from/$to/;
        $out{$u} = 1;
    }
    delete $out{$w};
    return sort keys %out;
}

# Danish: a word Norwegian sentences never use and that is far more of Danish
# subtitles than of Norwegian ones - with a Norwegian spelling next to it, or
# by a great deal more.
sub IsDanish
{
    my ($w) = @_;
    return Drop('Danish', $w) if $danish{$w};
    return 0 if $seen{$w} || $bokmal{$w};
    my $da = ($daFull->{$w} // 0) / $daTotal;
    my $nb = $fullCount{$w} / $fullTotal;
    return 0 if $da < 8 * $nb;
    for my $other (NorwegianSpellings($w))
    {
        return Drop('Danish', $w, $other) if ($fullCount{$other} // 0) >= 2 * $fullCount{$w};
    }
    return Drop('Danish', $w) if $da >= 30 * $nb && ($daFull->{$w} // 0) >= 100;
    return 0;
}

# English: a word no Norwegian sentence has, without Norwegian forms, that is
# far more of English text than of Norwegian subtitles.
sub IsEnglish
{
    my ($w) = @_;
    return 0 unless $english{$w};
    return 0 if ($seen{$w} // 0) >= 2 || HasOwnForms($w);
    my $ratio = ($fullCount{$w} / $fullTotal) / ($english{$w} / $englishTotal);
    return $ratio < ($seen{$w} ? 0.05 : 0.3);
}

# Letters left out: "pa", "nar", "ogsa", also as "paa" or "oe". A form is
# dropped when one with the letters put back is far more used.
my %markedOf = ('a' => ["\x{e5}", "\x{e6}"], 'o' => ["\x{f8}"], 'e' => ["\x{e9}"]);
my %digraph = ('aa' => "\x{e5}", 'ae' => "\x{e6}", 'oe' => "\x{f8}");
sub Twins
{
    my ($w) = @_;
    my @twins = ('');
    my $marks = 0;
    for (my $i = 0; $i < length $w; )
    {
        my $two = $i + 1 < length $w ? substr($w, $i, 2) : '';
        my $one = substr($w, $i, 1);
        my @next = map { $_ . $one } @twins;
        if (exists $markedOf{$one} && $marks < 6)
        {
            for my $letter (@{ $markedOf{$one} }) { push @next, map { $_ . $letter } @twins; }
            ++$marks;
        }
        if (exists $digraph{$two})
        {
            # The digraph read as its letter skips the second character.
            push @next, map { $_ . $digraph{$two} . "\0" } @twins;
        }
        @twins = @next;
        ++$i;
    }
    my %out;
    for my $t (@twins)
    {
        (my $u = $t) =~ s/\0.//g;
        $out{$u} = 1 if $u ne $w;
    }
    return sort keys %out;
}

sub HasFarCommonerMarkedTwin
{
    my ($w) = @_;
    return 0 if $realPair{$w};
    my $mineSeen = $seen{$w} // 0;
    for my $twin (Twins($w))
    {
        next unless exists $fullCount{$twin};
        my $theirSeen = $seen{$twin} // 0;
        return Drop('missing letters', $w, $twin)
            if $mineSeen == 0 && $theirSeen >= 1 && $fullCount{$twin} >= 10 * $fullCount{$w};
        return Drop('missing letters', $w, $twin) if $mineSeen == 0 && $fullCount{$twin} >= 30 * $fullCount{$w};
        return Drop('missing letters', $w, $twin)
            if $mineSeen < 3 && $theirSeen >= 10 * ($mineSeen + 1) && $fullCount{$twin} >= 20 * $fullCount{$w};
    }
    return 0;
}

# The endings Bokmal hangs on a noun, adjective or verb: a rarer word that
# is a commoner one with such an ending is its form, no misspelling.
my @endings = qw(en et ene ens ets er ers ere este est ende te de dde a ane e);
sub IsFormOfCommonWord
{
    my ($w) = @_;
    for my $end (@endings, 'enes', 'ets', 's', 't')
    {
        next unless length($w) >= length($end) + 3 && substr($w, -length $end) eq $end;
        my $stem = substr($w, 0, -length $end);
        return 1 if ($fullCount{$stem} // 0) >= 100 || ($fullCount{$stem . 'e'} // 0) >= 100;
    }
    return 0;
}

# Norwegian writes compounds together: two common words are no typo.
sub IsCompoundOfCommonWords
{
    my ($w) = @_;
    for my $at (3 .. length($w) - 3)
    {
        my $head = substr($w, 0, $at);
        my $tail = substr($w, $at);
        next unless ($fullCount{$tail} // 0) >= 200 && length($tail) >= 4;
        return 1 if ($fullCount{$head} // 0) >= 200;
        return 1 if $head =~ /^(.{3,})[se]$/ && ($fullCount{$1} // 0) >= 200;
    }
    return 0;
}

# Subtitles have common misspellings often enough to make the list: a word no
# sentence has, one edit from a word 100x as frequent, and neither a form nor
# a compound of common words. Changing only a letter to its plain one is not
# counted (see above).
my @alphabet = ('a' .. 'z', "\x{e6}", "\x{f8}", "\x{e5}", "\x{e9}");
my %plain = ("\x{e6}" => 'a', "\x{f8}" => 'o', "\x{e5}" => 'a', "\x{e9}" => 'e', "\x{e8}" => 'e',
    "\x{ea}" => 'e', "\x{f3}" => 'o', "\x{f2}" => 'o', "\x{f4}" => 'o', "\x{e2}" => 'a');
sub IsLikelyMisspelling
{
    my ($w) = @_;
    # Scanned subtitles read "l" as "i" ("aidri", "veidig").
    for my $i (0 .. length($w) - 1)
    {
        next if $seen{$w} || substr($w, $i, 1) ne 'i';
        my $read = substr($w, 0, $i) . 'l' . substr($w, $i + 1);
        return 1 if ($fullCount{$read} // 0) > 20 * $fullCount{$w};
    }
    return 0 if $seen{$w} || ($daSeenRef->{$w} // 0) >= 2;
    # A doubled consonant typed once ("dete", "komer") is the commonest
    # misspelling there is, whatever forms it looks like.
    for my $i (1 .. length($w) - 1)
    {
        my $c = substr($w, $i, 1);
        next if $c =~ /[aeiouy]/ || $c eq substr($w, $i - 1, 1);
        my $doubled = substr($w, 0, $i) . $c . substr($w, $i);
        return 1 if ($fullCount{$doubled} // 0) > 200 * $fullCount{$w};
    }
    return 0 if IsFormOfCommonWord($w) || IsCompoundOfCommonWords($w) || HasOwnForms($w) || IsName($w);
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

# Casing evidence. Norwegian Tatoeba is small, so a capital comes from it
# where it has the word, and otherwise from the other sources agreeing that it is a name:
# capitalized in Danish sentences, the Swedish or the English list, and
# written small by none of them.
my %notNames = map { $_ => 1 } SplitWords("januar februar mars april mai juni juli august september oktober "
    . "november desember mandag tirsdag onsdag torsdag fredag l\x{f8}rdag s\x{f8}ndag jul p\x{e5}ske internett "
    . "universitetet hotel doktor s\x{f8}r nord vest \x{f8}st sentrum park "
    . "gud herre mamma pappa mor far");
delete $notNames{gud};
# Common Norwegian given names and towns that are no ordinary word, which the
# other sources don't know as names.
my %norwegianName = map { $_ => 1 } SplitWords("jonas lars henrik nils knut h\x{e5}kon bjarne kjetil trond espen "
    . "marte eirik \x{f8}yvind solveig torbj\x{f8}rn vegard \x{f8}ystein sindre silje geir magnus ingrid kari "
    . "astrid kristin sigrid oslo bergen trondheim stavanger drammen troms\x{f8}");
sub IsName
{
    my ($w) = @_;
    return 1 if $norwegianName{$w};
    return 0 if $notNames{$w} || ($lowerCount{$w} // 0) || length($w) < 3;
    return 0 if $svLower{$w} || $englishLower{$w} || ($daLowerRef->{$w} // 0);
    # A name the English list only writes capitalized, with no Norwegian
    # forms ("hage" has "hagen", so it stays a word).
    return 1 if length($w) >= 4 && $englishCap{$w} && !HasOwnForms($w);
    return ($svCap{$w} ? 1 : 0) + ($englishCap{$w} ? 1 : 0) + (($daCapRef->{$w} // 0) >= 2 ? 1 : 0) >= 2
        || (($capCount{$w} // 0) >= 1 && ($svCap{$w} || $englishCap{$w} || ($daCapRef->{$w} // 0) >= 1));
}
# The counts: subtitles plus the sentences, without what is no Bokmal.
# make_word_counts.ps1 cuts off the rare ones.
if (defined $countsOutPath)
{
    my %counts;
    for my $w (keys %fullCount)
    {
        next unless $w =~ $letters;
        my $c = $fullCount{$w} + ($seen{$w} // 0);
        next if $c < 5;
        next if $nynorsk{$w} || $wrongForm{$w} || IsDanish($w) || HasFarCommonerMarkedTwin($w);
        $counts{$w} = $c;
    }
    %droppedWhy = ();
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
    # Once or twice in all the subtitles is noise.
    next if $fullCount{$w} < 4 && !$seenHere;
    # One-letter words: only "i", "a ring" (to) and "o stroke" (island).
    next if length($w) == 1 && $w !~ /^[i\x{e5}\x{f8}]$/;
    if ($nynorsk{$w}) { Drop('Nynorsk', $w); next; }
    if ($wrongForm{$w}) { Drop('wrong form', $w); next; }
    # Short ones are mostly fragments and noise unless sentences use them.
    if (length($w) == 2 && !$seenHere && $fullCount{$w} < 2000 && !$realPair{$w}) { Drop('short', $w); next; }
    if (length($w) == 3 && !$seenHere && $fullCount{$w} < 100 && !$realPair{$w}) { Drop('short', $w); next; }
    if (IsEnglish($w)) { Drop('English', $w); next; }
    next if IsDanish($w);
    next if HasFarCommonerMarkedTwin($w);
    if (!$realPair{$w} && IsLikelyMisspelling($w)) { Drop('misspelt', $w); next; }
    push @chosen, $w;
    $chosen{$w} = 1;
}

my $minEvidence = 5;
my $minSmallUses = 10;
sub Forms
{
    my ($w, $count) = @_;
    my $lower = $lowerCount{$w} // 0;
    my $cap = $capCount{$w} // 0;
    my $n = $lower + $cap;
    if ($n >= $minEvidence && !$notNames{$w})
    {
        my $share = $cap / $n;
        return ([ucfirst $w, $count]) if $share >= 0.85 && $lower < $minSmallUses;
        return ([$w, $count]) if $share <= 0.15;
        my $capPart = int($count * $share + 0.5);
        $capPart = 1 if $capPart < 1;
        $capPart = $count - 1 if $capPart >= $count;
        return ([ucfirst $w, $capPart], [$w, $count - $capPart]) if $count > 1;
    }
    return ([ucfirst $w, $count]) if ($cap >= 3 && !$lower && !$notNames{$w}) || IsName($w);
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
    next unless $cap >= 3 && $cap >= 0.95 * ($cap + ($lowerCount{$w} // 0));
    next if ($fullCount{$w} // 0) < 5 || $notNames{$w};
    next if grep { $chosen{$_} } Twins($w);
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
        my $n = @words < 400 ? scalar @words : 400;
        print STDERR "== $why\n", join(", ", map { $droppedWhy{$why}{$_} ne '' ? "$_>$droppedWhy{$why}{$_}" : $_ } @words[0 .. $n - 1]), "\n";
        print STDERR "-- random: ", join(", ", map { $words[int(rand(@words))] } 1 .. 80), "\n";
    }
}
