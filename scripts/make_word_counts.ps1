# Makes resources\dictionaries\<language>_counts.bin from a word frequency
# list of Wikipedia ("word count" per line, most frequent first, as in
# https://github.com/IlyaSemenov/wikipedia-word-frequency). The source isn't
# part of the product; only this file is, see src\prediction\word_counts.h.
#
#   scripts\make_word_counts.ps1 -Source build\downloads\dewiki\dewiki-2022-08-29.txt -Language de_DE
param(
    [Parameter(Mandatory = $true)][string]$Source,
    [Parameter(Mandatory = $true)][string]$Language,
    # Below this a word may as well be a typo that happened often enough.
    [int]$MinCount = 30
)
$ErrorActionPreference = "Stop"

Add-Type -TypeDefinition @"
using System;
using System.Collections.Generic;
using System.IO;
using System.Text;

public static class WordCountsMaker
{
    // As WordCounts::Hash in src\prediction\word_counts.cpp.
    static uint Hash(string word)
    {
        uint hash = 2166136261;
        foreach (char c in word)
        {
            hash ^= c;
            hash = unchecked(hash * 16777619);
        }
        return hash;
    }

    static bool IsWord(string word)
    {
        if (word.Length < 2 || word.Length > 40)
            return false;
        for (int i = 0; i < word.Length; i++)
        {
            char c = word[i];
            // An apostrophe inside a Cyrillic (Ukrainian) or Hebrew word.
            if (c == '\'' && i > 0 && i < word.Length - 1 && word[i - 1] >= 0x430)
                continue;
            // Latin-1 small letters, the French oe ligature and the Polish ones.
            bool letter = (c >= 'a' && c <= 'z') || (c >= 0xDF && c <= 0xFF && c != 0xF7) || c == 0x153 ||
                c == 0x105 || c == 0x107 || c == 0x119 || c == 0x142 || c == 0x144 || c == 0x15B || c == 0x17A || c == 0x17C ||
                // Turkish, then Cyrillic with the Ukrainian letters.
                c == 0x11F || c == 0x131 || c == 0x15F ||
                // Czech and Romanian, Greek.
                c == 0x10D || c == 0x10F || c == 0x11B || c == 0x148 || c == 0x159 || c == 0x161 || c == 0x165 || c == 0x16F ||
                c == 0x17E || c == 0x103 || c == 0x219 || c == 0x21B || c == 0x390 || (c >= 0x3AC && c <= 0x3CE) ||
                (c >= 0x430 && c <= 0x45F) || c == 0x491 ||
                // Hebrew and Arabic.
                (c >= 0x5D0 && c <= 0x5EA) || (c >= 0x621 && c <= 0x64A && c != 0x640);
            if (!letter)
                return false;
        }
        return true;
    }

    public static int Make(string source, string output, int minCount)
    {
        var hashes = new List<uint>();
        var steps = new List<byte>();
        foreach (string line in File.ReadLines(source, Encoding.UTF8))
        {
            int space = line.IndexOf(' ');
            if (space <= 0)
                continue;
            long count = long.Parse(line.Substring(space + 1));
            if (count < minCount)
                break;
            string word = line.Substring(0, space);
            if (!IsWord(word))
                continue;
            hashes.Add(Hash(word));
            steps.Add((byte)Math.Round(Math.Log(count, 2.0) * 8.0));
        }
        uint[] sortedHashes = hashes.ToArray();
        byte[] sortedSteps = steps.ToArray();
        Array.Sort(sortedHashes, sortedSteps);
        using (var file = new BinaryWriter(File.Create(output)))
        {
            file.Write(Encoding.ASCII.GetBytes("PIWC"));
            file.Write((uint)sortedHashes.Length);
            foreach (uint hash in sortedHashes)
                file.Write(hash);
            file.Write(sortedSteps);
        }
        return sortedHashes.Length;
    }
}
"@

$output = Join-Path $PSScriptRoot "..\resources\dictionaries\${Language}_counts.bin"
$output = [IO.Path]::GetFullPath($output)
$words = [WordCountsMaker]::Make((Resolve-Path $Source).Path, $output, $MinCount)
Write-Host "$words words, $([math]::Round((Get-Item $output).Length / 1MB, 2)) MB: $output"
