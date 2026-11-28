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
        foreach (char c in word)
        {
            bool letter = (c >= 'a' && c <= 'z') || (c >= 0xDF && c <= 0xFF && c != 0xF7);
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
