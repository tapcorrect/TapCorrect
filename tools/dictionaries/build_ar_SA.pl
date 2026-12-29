#!/usr/bin/perl
# Builds resources/dictionaries/ar_SA.txt, the Arabic (Modern Standard Arabic)
# word list. Kept ASCII (Arabic letters as code points).
#
# Inputs, downloaded (not in the repo):
#   ar_full.txt        hermitdave/FrequencyWords content/2018/ar (CC BY-SA 4.0):
#                      forms with OpenSubtitles counts
#   ara_sentences.tsv  Tatoeba per-language export, "id<TAB>ara<TAB>text"
#                      (CC BY 2.0 FR): only per-word counts are taken
#   arwiki.txt         IlyaSemenov/wikipedia-word-frequency, Arabic, 2022-08
#                      dump (CC BY-SA): edited text, so the evidence for how a
#                      word is spelt
#
#   perl build_ar_SA.pl ar_full.txt ara_sentences.tsv arwiki.txt WORDS OUT [HOLDOUT [COUNTS_OUT]]
#
# The committed list has 150000 words; its counts file is COUNTS_OUT through
# scripts/make_word_counts.ps1 -Language ar_SA -MinCount 10.
#
# What the subtitles need:
# - vowel marks and tatweel are stripped, ligature characters taken apart;
#   words with Persian, Urdu or Latin letters are dropped;
# - very many are typed lazily: alef for alef with hamza, heh for teh marbuta,
#   yeh for alef maksura (and the Egyptian way round). Such spellings differ
#   only in Casing::Base letters. Of each group the ones Wikipedia and Tatoeba
#   write often enough are words of their own; the others give their counts to
#   those;
# - words no edited text has are misspellings, run together or dialect: kept
#   only if common, and a slip of a far commoner word is dropped;
# - everyday dialect words stay (so they are never changed) with a small count,
#   so they are not what a standard word is corrected to.
#
# HOLDOUT: optional file that gets every 10th Tatoeba sentence, left out of
# every count, for measuring the result fairly.
# COUNTS_OUT: optional "word count" list for scripts/make_word_counts.ps1: the
# Wikipedia counts without the lazy spellings.
use strict;
use warnings;
use open qw(:std :encoding(UTF-8));
use Unicode::Normalize qw(NFKC);

my ($fullPath, $tatoebaPath, $wikiPath, $maxWords, $outPath, $holdoutPath, $countsOutPath) = @ARGV;
die "usage: build_ar_SA.pl ar_full.txt ara_sentences.tsv arwiki.txt WORDS OUT [HOLDOUT [COUNTS_OUT]]\n"
    unless defined $outPath;

sub U { return join '', map { chr hex } split ' ', $_[0]; }
sub W { return map { U($_) } split /,/, $_[0]; }

# Hamza to yeh (the letters), without tatweel.
my $letters = qr/^[\x{621}-\x{63A}\x{641}-\x{64A}]+$/;
my $marks = qr/[\x{610}-\x{61A}\x{640}\x{64B}-\x{65F}\x{670}\x{6D6}-\x{6ED}\x{200C}-\x{200F}]/;

sub Clean
{
    my ($w) = @_;
    $w = NFKC($w) if $w =~ /[\x{FB50}-\x{FEFF}]/;
    $w =~ s/$marks//g;
    return $w =~ $letters ? $w : undef;
}

# The letters as typed without their marks (Casing::Base).
my %base;
@base{ W('622,623,625,624,626,649,629') } = W('627,627,627,648,64A,64A,647');
sub Bare { my ($w) = @_; $w =~ s/([\x{622}-\x{626}\x{629}\x{649}])/exists $base{$1} ? $base{$1} : $1/ge; return $w; }

# Whether $w is $main typed with fewer marks: everywhere they differ, $w has
# the plain letter.
sub Plainer
{
    my ($w, $main) = @_;
    for my $i (0 .. length($w) - 1)
    {
        my ($a, $b) = (substr($w, $i, 1), substr($main, $i, 1));
        return 0 if $a ne $b && exists $base{$a};
    }
    return 1;
}

# Pairs of real words whose plainer one is rare next to the other.
my %realPlain = map { $_ => 1 } W(join ',',
    '639 644 64A',          # Ali; "on" has the alef maksura
    '625 644 64A',          # "to me"
    '644 62F 64A',          # "I have"
    '639 644 64A 647',      # "on him"
    '623 646 647',          # "that he"
    '625 646 647',          # "indeed he"
    '643 627 646',          # "was"
    '642 62F 645 647',      # "his foot"
    '648 62C 647',          # face
    '633 646 647',          # his age, a tooth
    '644 647',              # "for him"
    '628 647',              # "with him"
    '622 646',              # "time"
    '625 630 646',          # "so then"
    '648 62D 62F 647',      # "he alone"
    '641 642 647', '627 644 641 642 647', '648 627 644 641 642 647', # law studies
    '641 642 64A 647', '627 644 641 642 64A 647', '648 641 642 64A 647', # a jurist
    '643 631 647',          # hatred
    '628 62F 64A',          # "I want" in everyday speech
    '623 630 646',          # "ear", "he allowed"
    '625 630 627',          # "if"
    '625 630',              # "since"
    '62A 639 627 644 64A',  # "come" to a woman
);

my (%sub, %wiki, %tat);
open my $fu, '<:encoding(UTF-8)', $fullPath or die "$fullPath: $!";
while (<$fu>)
{
    my ($w, $c) = split ' ';
    next unless defined $c;
    my $clean = Clean($w);
    $sub{$clean} += $c if defined $clean;
}
close $fu;
open my $wi, '<:encoding(UTF-8)', $wikiPath or die "$wikiPath: $!";
while (<$wi>)
{
    my ($w, $c) = split ' ';
    next unless defined $c && $c >= 3;
    my $clean = Clean($w);
    $wiki{$clean} += $c if defined $clean;
}
close $wi;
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
    $text =~ s/$marks//g;
    $tat{$_}++ for grep { /$letters/ } $text =~ /([\p{L}\p{M}]+)/g;
}
close $ta;
close $holdout if $holdout;

# The lazy spellings: for each group of the same bare letters, the spelling
# edited text uses most, and the others that are words too.
my %group;
$group{ Bare($_) }{$_} = 1 for keys %sub, keys %wiki, keys %tat;
my %lazy;       # spelling => 1 if no word of its own
my %count;      # word => subtitle count, the lazy ones' handed on
my %evidence = map { $_ => ($wiki{$_} // 0) + 50 * ($tat{$_} // 0) } keys %sub, keys %wiki, keys %tat;
for my $bare (keys %group)
{
    my @forms = sort { $evidence{$b} <=> $evidence{$a} || ($sub{$b} // 0) <=> ($sub{$a} // 0) || $a cmp $b }
        keys %{ $group{$bare} };
    my $main = $forms[0];
    if (@forms == 1)
    {
        $count{$main} = $sub{$main} if $sub{$main};
        next;
    }
    # No edited text has any of them: the commonest spelling in the subtitles
    # is the word, another one only if it is nearly as common.
    if (!$evidence{$main})
    {
        my $most = $sub{$main};
        for my $w (@forms)
        {
            if ($sub{$w} * 2 >= $most) { $count{$w} = $sub{$w}; }
            else { $lazy{$w} = 1; $count{$main} += $sub{$w}; }
        }
        next;
    }
    my (@real, $total, $realEvidence, $spare);
    $total = $spare = 0;
    for my $w (@forms)
    {
        my $real = $w eq $main;
        if (!$real && $evidence{$w})
        {
            my $wikiShare = ($wiki{$w} // 0) / (($wiki{$main} // 0) + 1);
            my $tatShare = ($tat{$main} // 0) >= 10 ? ($tat{$w} // 0) / $tat{$main} : undef;
            if (Plainer($w, $main))
            {
                $real = $realPlain{$w}
                    || ($wikiShare >= 0.15 && (!defined $tatShare || $tatShare >= 0.15));
                # "his book" next to "writing": the word without the heh is
                # common, so the heh is the pronoun.
                $real ||= length($w) >= 4 && $w =~ /\x{647}$/ && ($wiki{ substr $w, 0, -1 } // 0) >= 1000 && $wikiShare >= 0.05;
            }
            else
            {
                # A hamza the plainer spelling lacks often makes another
                # word ("I delete" next to "delete!", "as if" next to "was"),
                # so one the subtitles write often stays. Not a hamza below
                # the first alef, which is mostly written where none belongs.
                $real = $realPlain{$w} || $wikiShare >= 0.02 || (defined $tatShare && $tatShare >= 0.1)
                    || (($sub{$w} // 0) >= 100 && $w =~ /[\x{622}\x{623}\x{624}\x{626}]/ && $w !~ /^\x{625}/);
            }
        }
        # A hamza below the first alef of a word edited text writes without.
        $real = 0 if $real && $w ne $main && $w =~ /^\x{625}/ && $main =~ /^\x{627}/ && ($wiki{$w} // 0) < 0.2 * ($wiki{$main} // 0);
        if ($real) { push @real, $w; $realEvidence += $evidence{$w}; }
        else { $lazy{$w} = 1; $spare += $sub{$w} // 0; }
        $total += $sub{$w} // 0;
    }
    for my $w (@real)
    {
        my $share = $realEvidence ? $evidence{$w} / $realEvidence : 1;
        my $own = $sub{$w} // 0;
        # A plain spelling that is a word too still has the lazy uses of the
        # marked one in its own count.
        my $most = int($total * $share * 3) + 1;
        $own = $most if @real > 1 && Plainer($w, $main) && $w ne $main && $own > $most;
        my $c = $own + int($spare * $share + 0.5);
        $count{$w} = $c if $c > 0;
    }
}

# Frequent misspellings with a letter of their own wrong (the contractions
# file puts them right), and words run together.
my %misspelt = map { $_ => 1 } W(join ',',
    '628 62F 649',
    '647 627 630 627', '647 627 630 647', '630 627 644 643', '644 627 643 646',
    '647 627 624 644 627 621', '627 644 644 630 64A', '627 644 644 62A 64A',
    '644 627 643 646 647', '627 646 634 627 644 644 647', '627 646 634 627 621 627 644 644 647');
my @joined = W('64A 627,644 627,645 627');

# Everyday dialect (Egyptian, Levantine, Gulf, Iraqi): words Standard Arabic
# does not have. They are words, but never what a slip is corrected to.
my %dialect = map { $_ => 1 } W(join ',',
    '628 62F 64A', '647 644 642',
    '627 64A 647', '62F 647', '62F 64A', '62F 648 644', '645 634', '645 648 634',
    '639 627 64A 632', '639 627 648 632', '639 627 648 632 647', '639 627 64A 632 647',
    '643 62F 647', '643 62F 627', '627 632 627 64A', '625 632 627 64A', '627 632 627 643',
    '625 632 64A 643', '62F 644 648 642 62A 64A', '62F 644 648 642 62A', '639 644 634 627 646', '639 634 627 646',
    '644 64A 647', '634 648', '647 644 642', '628 62F 64A', '628 62F 643', '645 646 64A 62D', '647 64A 643',
    '647 64A 643 64A', '634 646 648', '648 64A 646', '634 643 648', '647 633 647', '647 644 627', '639 646 62F 64A 634',
    '645 648 62C 648 62F 627 62A', '639 643 633', '628 627 644 644 647', '643 648 64A 633', '643 648 64A 633 647',
    '62D 627 62C 647', '62D 627 62C 629', '627 648 64A', '627 648 649', '642 648 64A', '62C 627 64A',
    '631 627 64A 62D', '647 62A 643 648 646', '647 64A 643 648 646', '628 64A 642 648 644', '628 62A 639 631 641',
    '628 62D 628 643', '639 634 627 646 643', '627 62D 646 627', '627 646 62A 648', '627 646 62A 64A',
    '627 646 62A 647', '645 627 641 64A', '645 641 64A 634', '645 627 641 64A 634', '645 62D 62F 634',
    '62F 647 648', '62F 648', '62F 648 644 627', '627 644 644 64A', '647 627 64A', '647 627 64A 62F 64A',
    '628 631 627', '62C 648 627', '632 64A 647', '645 627 643 648', '634 642 62F', '647 648 627 64A 647',
    '62A 627 646 64A', '62C 627 628', '634 627 64A 641', '639 627 648 632 629', '639 627 64A 632 629',
    '639 627 631 641', '645 62A 631 648 62D');

sub IsDialect { my ($w) = @_; return $dialect{$w} || $dialect{ Bare($w) }; }

# A slip of the fingers the subtitles have often enough to make the list: a
# word edited text never has, one letter too many, twice or swapped away from
# one far commoner.
my @alphabet = map { chr } 0x621 .. 0x63A, 0x641 .. 0x64A;
sub IsSlip
{
    my ($w) = @_;
    my $n = length $w;
    return 0 if $n < 4;
    my $limit = 100 * $count{$w};
    for my $i (0 .. $n - 1)
    {
        my @near = map { substr($w, 0, $i) . $_ . substr($w, $i) } @alphabet;
        push @near, substr($w, 0, $i) . substr($w, $i + 1) if $i && substr($w, $i - 1, 1) eq substr($w, $i, 1);
        push @near, substr($w, 0, $i) . substr($w, $i + 1, 1) . substr($w, $i, 1) . substr($w, $i + 2) if $i < $n - 1;
        for my $other (@near)
        {
            return 1 if $other ne $w && ($count{$other} // 0) >= $limit;
        }
    }
    return 0;
}

my %dropped;
sub Drop { my ($why, $w) = @_; $dropped{$why}{$w} = 1; return 0; }

my $waw = U('648');
my $minUnseen = 40;
sub Wanted
{
    my ($w) = @_;
    return 0 if length($w) == 1 && $w ne $waw;
    return Drop('misspelt', $w) if $misspelt{$w};
    # The same letter three times is a drawn out shout.
    return Drop('stretched', $w) if $w =~ /(.)\1\1/;
    return 1 if ($wiki{$w} // 0) >= 10 || $tat{$w} || IsDialect($w);
    for my $first (@joined)
    {
        return Drop('joined', $w) if index($w, $first) == 0 && length($w) >= length($first) + 3
            && ($count{ substr $w, length $first } // 0) >= 500;
    }
    return 1 if ($wiki{$w} // 0) >= 3 && $count{$w} >= 20;
    return Drop('unseen', $w) if $count{$w} < $minUnseen;
    return Drop('slip', $w) if IsSlip($w);
    return 1;
}

# Dialect counts are kept small.
my $dialectCap = 150;
my (%dialectWords);
for my $w (keys %count)
{
    next unless IsDialect($w);
    $dialectWords{$w} = 1;
    $count{$w} = $dialectCap if $count{$w} > $dialectCap;
}

my @order = sort { $count{$b} <=> $count{$a} || $a cmp $b } keys %count;
my @chosen;
for my $w (@order)
{
    last if @chosen >= $maxWords || $count{$w} < 2;
    push @chosen, $w if Wanted($w);
}

open my $out, '>:raw:encoding(UTF-8)', $outPath or die "$outPath: $!";
print $out "$_ $count{$_}\n" for @chosen;
close $out;

if (defined $countsOutPath)
{
    my %out;
    for my $w (keys %wiki, keys %tat)
    {
        next if $lazy{$w} || $misspelt{$w};
        $out{$w} = ($wiki{$w} // 0) + ($tat{$w} // 0);
    }
    open my $co, '>:raw:encoding(UTF-8)', $countsOutPath or die "$countsOutPath: $!";
    print $co "$_ $out{$_}\n" for sort { $out{$b} <=> $out{$a} || $a cmp $b } keys %out;
    close $co;
}

my ($dialectEntries, $dialectTokens, $tokens) = (0, 0, 0);
for my $w (@chosen)
{
    $tokens += $sub{$w} // 0;
    next unless $dialectWords{$w};
    $dialectEntries++;
    $dialectTokens += $sub{$w} // 0;
}
printf STDERR "%d words; dialect: %d entries, %.2f%% of their subtitle uses; lazy spellings joined: %d; dropped: %s\n",
    scalar(@chosen), $dialectEntries, 100 * $dialectTokens / ($tokens || 1), scalar(grep { $sub{$_} } keys %lazy),
    join(", ", map { "$_ " . keys %{ $dropped{$_} } } sort keys %dropped);
if ($ENV{PI_DROP_REPORT})
{
    for my $why (sort keys %dropped)
    {
        my @words = sort { $count{$b} <=> $count{$a} || $a cmp $b } keys %{ $dropped{$why} };
        print STDERR "== $why\n", join(' ', @words[ grep { $_ < @words } 0 .. 40 ]), "\n... ",
            join(' ', grep { defined } @words[ map { int($_ * @words / 40) } 0 .. 39 ]), "\n";
    }
    my @joinedLazy = sort { $sub{$b} <=> $sub{$a} } grep { $sub{$_} } keys %lazy;
    print STDERR "== lazy\n", join(' ', @joinedLazy[ 0 .. 100 ]), "\n... ",
        join(' ', @joinedLazy[ map { int($_ * @joinedLazy / 100) } 0 .. 99 ]), "\n";
}
