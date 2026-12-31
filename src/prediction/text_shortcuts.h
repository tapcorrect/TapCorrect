#pragma once

#include <string>
#include <string_view>
#include <vector>

// Shortcuts written out on Space: "mfg" -> "Mit freundlichen Gruessen".
// Off unless the user turns them on (SuggestionEngine::SetShortcuts). Two
// sources: a short list per language that ships with the word lists
// (<language>_shortcuts.txt, only forms nobody leaves short on purpose),
// and the user's own, for both languages. Windows-free like the rest of
// src/prediction; the tray writes the user's file, the text service reads
// it.
struct TextShortcut
{
    std::wstring typed;     // lowercase letters
    std::wstring expansion; // used verbatim, one line
};

// What can be a shortcut: letters only (any script), 1 to kMaxShortcutTypedLength
// of them - what the text service sees as one word, with no digit (a word
// with a digit gets no bar at all).
bool IsValidShortcutTyped(std::wstring_view typed);
// What it can become: one line, 1 to kMaxExpansionLength characters, no
// tab, not only spaces.
bool IsValidShortcutExpansion(std::wstring_view expansion);
constexpr size_t kMaxShortcutTypedLength = 20;
constexpr size_t kMaxShortcutExpansionLength = 200;

// The list that ships with a language: "typed<TAB>expansion" per line, UTF-8.
// Lines that don't fit IsValidShortcut* are skipped.
std::vector<TextShortcut> LoadShortcutList(const std::wstring &path);

// The user's file: their own shortcuts, and the shipped ones they removed.
// Plain UTF-8, one per line: "typed<TAB>expansion" for an own shortcut,
// "-typed" for a removed shipped one.
struct UserShortcuts
{
    std::vector<TextShortcut> own;
    std::vector<std::wstring> removed; // lowercase

    void Parse(const std::string &utf8);
    std::string Serialize() const;

    // Adds or replaces an own shortcut (typed is lowercased). False if
    // either part isn't valid.
    bool Set(std::wstring typed, std::wstring expansion);
    // An own shortcut is deleted; a shipped one is marked removed.
    void Remove(std::wstring_view typed, bool shipped);
    bool IsRemoved(std::wstring_view lowerTyped) const;
};

std::wstring LowerShortcut(std::wstring_view typed);
