#!/usr/bin/perl
# Builds resources/dictionaries/pt_PT.txt and pt_PT_names.txt, the Portuguese
# word list. Kept ASCII. Same approach as build_es_ES.pl.
#
# One list for Portugal and Brazil: the spellings of both countries
# ("facto" and "fato", "ac\x{e7}\x{e3}o" and "acc\x{e7}\x{e3}o") are words, so neither is ever
# corrected into the other. The two subtitle corpora count the same: the
# smaller one is scaled to the size of the larger before they're averaged.
#
# Inputs, downloaded (not in the repo):
#   pt_br_full.txt     hermitdave/FrequencyWords content/2018/pt_br (CC BY-SA 4.0):
#                      lowercase forms with OpenSubtitles counts, Brazil
#   pt_full.txt        the same, content/2018/pt, Portugal
#   por_sentences.tsv  Tatoeba per-language export, "id<TAB>por<TAB>text"
#                      (CC BY 2.0 FR) - only per-word statistics are taken:
#                      how each word is cased mid-sentence, and whether
#                      edited sentences use it at all
#   ptwiki.txt         IlyaSemenov/wikipedia-word-frequency, ptwiki (CC BY-SA):
#                      "word count" per line from Portuguese Wikipedia - to
#                      tell a missing or misplaced accent from a real word
# and from the repo: en_US.txt (English words need evidence they're used in
# Portuguese text).
#
#   perl build_pt_PT.pl pt_br_full.txt pt_full.txt por_sentences.tsv ptwiki.txt en_US.txt WORDS OUT NAMES_OUT [HOLDOUT]
#
# HOLDOUT: optional file that gets every 10th Tatoeba sentence, left out of
# every count, for measuring the result fairly.
use strict;
use warnings;
use open qw(:std :encoding(UTF-8));

my ($brPath, $ptPath, $tatoebaPath, $wikiPath, $englishPath, $maxWords, $outPath, $namesOutPath, $holdoutPath) = @ARGV;
die "usage: build_pt_PT.pl pt_br_full.txt pt_full.txt por_sentences.tsv ptwiki.txt en_US.txt WORDS OUT NAMES_OUT [HOLDOUT]\n"
    unless defined $namesOutPath;

# a-z, the accented vowels and c with cedilla. No u with diaeresis: it was
# dropped from Portuguese spelling, so a word that still has it is old.
my $accented = "\x{e1}\x{e0}\x{e2}\x{e3}\x{e9}\x{ea}\x{ed}\x{f3}\x{f4}\x{f5}\x{fa}\x{e7}";
my $letters = qr/^[a-z$accented]+$/;
my %plain = ("\x{e1}" => 'a', "\x{e0}" => 'a', "\x{e2}" => 'a', "\x{e3}" => 'a', "\x{e9}" => 'e',
    "\x{ea}" => 'e', "\x{ed}" => 'i', "\x{f3}" => 'o', "\x{f4}" => 'o', "\x{f5}" => 'o', "\x{fa}" => 'u',
    "\x{e7}" => 'c');
my %accentsOf;
push @{ $accentsOf{$plain{$_}} }, $_ for sort keys %plain;
my %english;
open my $en, '<', $englishPath or die "$englishPath: $!";
while (<$en>) { my ($w) = split; $english{lc $w} = 1 if defined $w; }
close $en;

# Tatoeba: how each word is written when it isn't starting a sentence or a
# quote - Portuguese capitalizes proper nouns there and nothing else (not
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

# The two countries' subtitle counts, averaged, the Portuguese corpus scaled
# to the size of the Brazilian one.
sub ReadCounts
{
    my ($path) = @_;
    my (%count, @order);
    my $total = 0;
    open my $f, '<', $path or die "$path: $!";
    while (<$f>)
    {
        my ($w, $c) = split;
        next unless defined $c;
        push @order, $w unless exists $count{$w};
        $count{$w} += $c;
        $total += $c;
    }
    close $f;
    return (\%count, \@order, $total);
}
my ($br, $brOrder, $brTotal) = ReadCounts($brPath);
my ($pt, $ptOrder, $ptTotal) = ReadCounts($ptPath);
my (%fullCount, %seenOrder, @fullOrder);
for my $w (@$brOrder, @$ptOrder)
{
    next if exists $fullCount{$w};
    my $c = int((($br->{$w} // 0) + ($pt->{$w} // 0) * $brTotal / $ptTotal) / 2 + 0.5);
    $fullCount{$w} = $c < 1 ? 1 : $c;
    push @fullOrder, $w;
}
{
    my $i = 0;
    %seenOrder = map { $_ => $i++ } @fullOrder;
    @fullOrder = sort { $fullCount{$b} <=> $fullCount{$a} || $seenOrder{$a} <=> $seenOrder{$b} } @fullOrder;
}

my %wikiCount;
open my $wi, '<', $wikiPath or die "$wikiPath: $!";
while (<$wi>)
{
    my ($w, $c) = split;
    $wikiCount{$w} = $c if defined $c && $w =~ $letters;
}
close $wi;

# Every form by its letters without accents, to find a word's accent twins.
sub Unaccented { my ($w) = @_; $w =~ s/([$accented])/$plain{$1}/g; return $w; }
my %byUnaccented;
for my $w (@fullOrder) { push @{ $byUnaccented{Unaccented($w)} }, $w if $w =~ $letters; }

# A word missing an accent (or several: "informacao") that its accented twin
# has: subtitles drop accents all the time ("nao", "voce", "tambem"), so
# their counts can't tell. Edited text can: the plain form is dropped when
# the twin is used far more often in Tatoeba. Pairs that are both real and
# common stay ("e"/"\x{e9}", "esta"/"est\x{e1}", "pais"/"pa\x{ed}s", "avo"/"av\x{f3}"/"av\x{f4}"):
# Tatoeba uses them a lot, or Wikipedia writes the plain one often enough
# next to its twin - Portuguese has many verbs that differ from a noun or
# adjective by the accent alone ("publica"/"p\x{fa}blica", "pratica"/"pr\x{e1}tica",
# "duvida"/"d\x{fa}vida").
my $accentRatio = 20;
my $accentMinSeen = 20;
my $accentKeepSeen = 10;
my $accentKeepWikiShare = 0.03;
my $accentKeepWikiMin = 100;
my %droppedForAccent;
# Whether $twin is $w with more of its letters accented.
sub AddsAccents
{
    my ($w, $twin) = @_;
    return 0 if $twin eq $w;
    for my $i (0 .. length($w) - 1)
    {
        my ($a, $b) = (substr($w, $i, 1), substr($twin, $i, 1));
        return 0 unless $a eq $b || ($plain{$b} // '') eq $a;
    }
    return 1;
}
# "avo" could be "av\x{f3}" or "av\x{f4}", grandmother or grandfather: no
# correction can know which, so it stays as typed.
my %keepPlain = (avo => 1);

sub HasFarCommonerAccentedTwin
{
    my ($w) = @_;
    my $mine = $seen{$w} // 0;
    return 0 if $mine >= $accentKeepSeen;
    my $wiki = $wikiCount{$w} // 0;
    for my $twin (@{ $byUnaccented{Unaccented($w)} })
    {
        next unless AddsAccents($w, $twin);
        next if $wiki >= $accentKeepWikiMin && $wiki >= $accentKeepWikiShare * ($wikiCount{$twin} // 0);
        my $theirs = $seen{$twin} // 0;
        if ($theirs >= $accentMinSeen && $theirs >= $accentRatio * ($mine + 1))
        {
            $droppedForAccent{$w} = $twin;
            return 1;
        }
    }
    return 0;
}

# Subtitles have common misspellings often enough to make the list, where
# they'd count as correct and never be fixed. Same rule as the other
# builders: one edit (deletion, insertion, substitution, transposition)
# away from a word at least 20x as frequent, and (nearly) absent from
# Tatoeba. Taking an accent away is not counted as such an edit (see
# HasFarCommonerAccentedTwin for the other way round), nor is another accent
# on the same letter ("econ\x{f4}mico" in Brazil, "econ\x{f3}mico" in Portugal). A word
# Wikipedia writes often is no misspelling: the spellings of one country
# ("facto", "ac\x{e7}\x{e3}o") are one letter from the other's far commoner ones. Nor
# are edits in the last two letters counted: that is where one verb or noun
# form differs from another ("olhas"/"olha", "perdes"/"perde"), and many
# are too rare in Tatoeba to be seen there.
my $misspellingKeepWiki = 100;
sub IsLikelyMisspelling
{
    my ($w) = @_;
    return 0 if ($wikiCount{$w} // 0) >= $misspellingKeepWiki;
    my $limit = 20 * $fullCount{$w};
    my $n = length $w;
    my @alphabet = ('a' .. 'z', split(//, $accented));
    for my $i (0 .. $n - 1)
    {
        my $mine = substr($w, $i, 1);
        my $deleted = substr($w, 0, $i) . substr($w, $i + 1);
        return 1 if $i < $n - 1 && ($fullCount{$deleted} // 0) > $limit;
        if ($i < $n - 2)
        {
            my $swapped = substr($w, 0, $i) . substr($w, $i + 1, 1) . $mine . substr($w, $i + 2);
            return 1 if ($fullCount{$swapped} // 0) > $limit;
        }
        next if $i >= $n - 2;
        for my $c (@alphabet)
        {
            next if $c eq $mine;
            next if ($plain{$mine} // $mine) eq ($plain{$c} // $c);
            my $replaced = substr($w, 0, $i) . $c . substr($w, $i + 1);
            return 1 if ($fullCount{$replaced} // 0) > $limit;
        }
    }
    for my $i (0 .. $n - 2)
    {
        for my $c (@alphabet)
        {
            my $inserted = substr($w, 0, $i) . $c . substr($w, $i);
            return 1 if ($fullCount{$inserted} // 0) > $limit;
        }
    }
    return 0;
}

# An accent on the wrong letter, an extra one or the wrong kind ("sozinho"
# with an acute, "tambem" with a circumflex): the subtitles have hundreds of
# such spellings. Edited text has next to none of them next to their far
# commoner twin, so such a word goes when Wikipedia writes the twin 20 times
# as often and the word itself rarely, and Tatoeba hardly knows it. Real
# words that look like this stay:
#   - c with cedilla, a and o with tilde where the twin has the plain letter
#     make another word ("co\x{e7}a"/"coca", "rom\x{e3}"/"Roma");
#   - Portugal's acute where Brazil has a circumflex ("beb\x{e9}"/"beb\x{ea}");
#   - Portugal's past tense in "-\x{e1}mos", next to the present in "-amos";
#   - an i or u accented after another vowel ("sa\x{ed}as", "inclu\x{ed}");
#   - older spellings edited text still has ("p\x{e1}ra", "p\x{ea}lo"): Wikipedia
#     writes them often enough.
# The first two hold only for a word Wikipedia writes now and then, the second
# also before m or n ("Ant\x{f3}nio"), where the countries differ. A c with
# cedilla before e or i or at the start, "\x{e7}ao" and "a\x{f5}" are no Portuguese at all.
my $strayRealWiki = 10;
my $strayRatio = 20;
my $strayMinTwinWiki = 200;
my $strayMaxWiki = 200;
my $strayKeepSeen = 3;
sub HasStrayAccent
{
    my ($w) = @_;
    return 1 if $w =~ /^\x{e7}|\x{e7}[ei\x{e9}\x{ea}\x{ed}]|\x{e7}a[o\x{f5}]|\x{e7}\x{e2}o|a\x{f5}|\x{e7}oes$/;
    return 0 if ($seen{$w} // 0) >= $strayKeepSeen;
    # Not "estav\x{e1}mos": another spelling stresses it earlier.
    return 0 if $w =~ /\x{e1}mos$/ && !grep { substr($_, 0, length($_) - 4) =~ /[$accented]/ && !/\x{e7}/ }
        @{ $byUnaccented{Unaccented($w)} };
    # Not after "qu" or "gu", where the u is no vowel of its own ("aqu\x{ed}").
    return 0 if $w =~ /(?<![qg])[aou][\x{ed}\x{fa}](?:a|as|am|amos|ste|do|da|dos|das)?$/;
    my $mine = $wikiCount{$w} // 0;
    return 0 if $mine >= $strayMaxWiki;
    TWIN: for my $twin (@{ $byUnaccented{Unaccented($w)} })
    {
        next if $twin eq $w;
        my $stray = 0;
        for my $i (0 .. length($w) - 1)
        {
            my ($a, $b) = (substr($w, $i, 1), substr($twin, $i, 1));
            next if $a eq $b;
            # "acc\x{e3}o" for "ac\x{e7}\x{e3}o": the cedilla left off in front of a tilde.
            next if !exists $plain{$a} && !($a eq 'c' && $b eq "\x{e7}" && $w =~ /[\x{e3}\x{f5}]/);
            next TWIN if $a =~ /[\x{e7}\x{e3}\x{f5}]/ && !exists $plain{$b} && $mine >= $strayRealWiki;
            next TWIN if (($a eq "\x{e9}" && $b eq "\x{ea}") || ($a eq "\x{f3}" && $b eq "\x{f4}"))
                && ($mine >= $strayRealWiki || substr($w, $i + 1, 1) =~ /[mn]/);
            $stray = 1;
        }
        next unless $stray;
        my $theirs = $wikiCount{$twin} // 0;
        if ($theirs >= $strayMinTwinWiki && $theirs >= $strayRatio * ($mine + 1)
            && ($fullCount{$twin} // 0) >= 2 * $fullCount{$w})
        {
            $droppedForAccent{$w} = $twin;
            return 1;
        }
    }
    return 0;
}

# Names of subtitle makers the counts pick up.
my %credits = map { $_ => 1 } qw(wtfsubs aboutskins diioliveira tiioliveira);

my (@chosen, %chosen);
my ($droppedEnglish, $droppedMisspelt, $droppedAccent) = (0, 0, 0);
for my $w (@fullOrder)
{
    last if @chosen >= $maxWords;
    next unless $w =~ $letters && !$credits{$w};
    my $seenHere = $seen{$w} // 0;
    if ($keepPlain{$w}) { push @chosen, $w; $chosen{$w} = 1; next; }
    # One-letter words: only the real ones ("a", "e", "o", "\x{e9}", "\x{e0}", "\x{f3}").
    next if length($w) == 1 && $w !~ /^[aeo\x{e9}\x{e0}\x{f3}]$/;
    # Short ones are mostly fragments and noise unless real sentences use them.
    next if length($w) <= 3 && $seenHere < 3;
    # English isn't wanted: only with evidence it's used in Portuguese too.
    if ($english{$w} && $seenHere < 3)
    {
        ++$droppedEnglish;
        print STDERR "  english: $w ($fullCount{$w})\n" if $ENV{PI_DROP_REPORT};
        next;
    }
    if (HasFarCommonerAccentedTwin($w) || HasStrayAccent($w)) { ++$droppedAccent; next; }
    if ($seenHere < 3 && IsLikelyMisspelling($w))
    {
        ++$droppedMisspelt;
        print STDERR "  misspelt: $w ($fullCount{$w})\n" if $ENV{PI_DROP_REPORT};
        next;
    }
    push @chosen, $w;
    $chosen{$w} = 1;
}

# The other country's spelling of a chosen word goes in too, however rare
# it is in the subtitles (post-reform Portugal hardly shows in them), or it
# would be corrected into the one the list has:
#   - a silent c or p that is written in one country only ("facto",
#     "respectivo", "recep\x{e7}\x{e3}o" next to "fato", "respetivo", "rece\x{e7}\x{e3}o");
#   - "\x{e9}" and "\x{f3}" before m or n in Portugal, with a circumflex in Brazil
#     ("econ\x{f3}mico"/"econ\x{f4}mico").
# Only spellings edited text writes, and not next to nothing compared with
# the chosen one ("tamb\x{ea}m" is a typo, not a variant).
my $variantMinWiki = 5;
my $variantMinShare = 0.005;
my $variantMinAccentShare = 0.02;
my $variantMinFrequency = 20;
my $variantMinPortugal = 100;
my %variantOf;
sub Variants
{
    my ($w) = @_;
    my @found;
    while ($w =~ /[cp](?=[t\x{e7}])/g)
    {
        my $at = pos($w) - 1;
        push @found, [substr($w, 0, $at) . substr($w, $at + 1), $variantMinShare];
    }
    my %other = ("\x{e9}" => "\x{ea}", "\x{ea}" => "\x{e9}", "\x{f3}" => "\x{f4}", "\x{f4}" => "\x{f3}");
    while ($w =~ /[\x{e9}\x{ea}\x{f3}\x{f4}](?=[mn])/g)
    {
        my $at = pos($w) - 1;
        push @found, [substr($w, 0, $at) . $other{substr($w, $at, 1)} . substr($w, $at + 1), $variantMinAccentShare];
    }
    return @found;
}
{
    my @from = @chosen;
    for my $w (@from)
    {
        my @forms = Variants($w);
        # The other way round: a c or p the chosen word lacks.
        while ($w =~ /(?<![cp])[t\x{e7}]/g)
        {
            my $at = pos($w) - 1;
            next if $at == 0;
            # Only one Portugal's subtitles write themselves, far more than
            # Brazil's: "bacteria" for "bateria" is no such spelling.
            for (qw(c p))
            {
                my $v = substr($w, 0, $at) . $_ . substr($w, $at);
                my $there = ($pt->{$v} // 0) * $brTotal / $ptTotal;
                push @forms, [$v, $variantMinShare]
                    if ($pt->{$v} // 0) >= $variantMinPortugal && $there >= 2 * ($br->{$v} // 0);
            }
        }
        for my $form (@forms)
        {
            my ($v, $share) = @$form;
            next if $chosen{$v} || $v !~ $letters || length($v) < 5 || $droppedForAccent{$v}
                || grep { AddsAccents($v, $_) && ($wikiCount{$_} // 0) > ($wikiCount{$v} // 0) * 5 }
                    @{ $byUnaccented{Unaccented($v)} // [] };
            my $theirs = $wikiCount{$v} // 0;
            next if $theirs < $variantMinWiki || $theirs < $share * ($wikiCount{$w} // 0);
            $chosen{$v} = 1;
            push @chosen, $v;
            my $own = $fullCount{$v} // 0;
            $fullCount{$v} = $own > $variantMinFrequency ? $own : $variantMinFrequency;
            $variantOf{$v} = $w;
        }
    }
}

# Common nouns Tatoeba mostly has inside names.
my %alsoSmall = map { $_ => 1 } qw(deus estado estados golfo copa salvador);

# Casing. With enough Tatoeba evidence: capitalized (a proper noun),
# lowercase, or both ("Maria" is a name, "Rosa"/"rosa" both) with the
# count split by usage. Otherwise lowercase.
my $minEvidence = 5;
sub Forms
{
    my ($w, $count) = @_;
    my $lower = $lowerCount{$w} // 0;
    my $cap = $capCount{$w} // 0;
    my $n = $lower + $cap;
    if ($n >= $minEvidence)
    {
        my $share = $cap / $n;
        $share = 0.8 if $alsoSmall{$w} && $share > 0.8;
        return ([ucfirst $w, $count]) if $share >= 0.85;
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
# sentence nearly always, seen a few times, and known to the subtitles. The names list only applies to
# words the main list lacks (SuggestionEngine).
sub HasAccentedTwinIn
{
    my ($w, $set) = @_;
    for my $i (0 .. length($w) - 1)
    {
        for my $a (@{ $accentsOf{substr($w, $i, 1)} // [] })
        {
            return 1 if $set->{substr($w, 0, $i) . $a . substr($w, $i + 1)};
        }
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
    # Seen in the subtitles too: Tatoeba alone has its contributors'
    # villages and pet names.
    next if ($fullCount{$w} // 0) < 5;
    # Not a word missing its accent ("Joao" would keep "joao" from "Jo\x{e3}o").
    next if HasAccentedTwinIn($w, \%chosen);
    # An English word the main list left out stays out here too.
    next if $english{$w};
    push @names, $w;
}
open my $no, '>', $namesOutPath or die "$namesOutPath: $!";
binmode $no, ':raw:encoding(UTF-8)';
print $no "$_ 1\n" for @names;
close $no;

printf STDERR "%d words, %d lines; dropped: %d English, %d missing an accent, %d misspelt; %d names\n",
    scalar(@chosen), scalar(@lines), $droppedEnglish, $droppedAccent, $droppedMisspelt, scalar(@names);
if ($ENV{PI_VARIANT_REPORT})
{
    print STDERR "  variant: $_ of $variantOf{$_}\n" for sort keys %variantOf;
}
if ($ENV{PI_ACCENT_REPORT})
{
    for my $w (sort { ($fullCount{$b} // 0) <=> ($fullCount{$a} // 0) } keys %droppedForAccent)
    {
        printf STDERR "  %s (%d, tatoeba %d) -> %s (tatoeba %d)\n", $w, $fullCount{$w}, $seen{$w} // 0,
            $droppedForAccent{$w}, $seen{$droppedForAccent{$w}} // 0;
    }
}
