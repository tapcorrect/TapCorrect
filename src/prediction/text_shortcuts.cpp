#include "casing.h"
#include "char_classes.h"
#include "file_path.h"
#include "text_shortcuts.h"
#include "utf8.h"

#include <algorithm>
#include <fstream>
#include <sstream>

namespace
{
    // Each line of a UTF-8 text, without its line break.
    template <typename F>
    void ForEachLine(const std::string &utf8, F &&f)
    {
        std::wstring text = Utf8ToWide(utf8);
        size_t start = 0;
        while (start < text.size())
        {
            size_t end = text.find(L'\n', start);
            if (end == std::wstring::npos)
                end = text.size();
            std::wstring_view line = std::wstring_view(text).substr(start, end - start);
            if (!line.empty() && line.back() == L'\r')
                line.remove_suffix(1);
            f(line);
            start = end + 1;
        }
    }

    bool ParsePair(std::wstring_view line, TextShortcut &out)
    {
        size_t tab = line.find(L'\t');
        if (tab == std::wstring_view::npos)
            return false;
        std::wstring typed = LowerShortcut(line.substr(0, tab));
        std::wstring expansion(line.substr(tab + 1));
        if (!IsValidShortcutTyped(typed) || !IsValidShortcutExpansion(expansion))
            return false;
        out = { std::move(typed), std::move(expansion) };
        return true;
    }
}

std::wstring LowerShortcut(std::wstring_view typed)
{
    std::wstring lower(typed);
    for (auto &c : lower)
        c = static_cast<wchar_t>(Casing::Lower(c));
    return lower;
}

bool IsValidShortcutTyped(std::wstring_view typed)
{
    return typed.size() >= 2 && typed.size() <= kMaxShortcutTypedLength &&
        std::all_of(typed.begin(), typed.end(), [](wchar_t c) { return CharClasses::IsLetter(c); });
}

bool IsValidShortcutExpansion(std::wstring_view expansion)
{
    return !expansion.empty() && expansion.size() <= kMaxShortcutExpansionLength &&
        std::none_of(expansion.begin(), expansion.end(), [](wchar_t c) { return c == L'\t' || c == L'\r' || c == L'\n'; }) &&
        std::any_of(expansion.begin(), expansion.end(), [](wchar_t c) { return c != L' '; });
}

std::vector<TextShortcut> LoadShortcutList(const std::wstring &path)
{
    std::vector<TextShortcut> list;
    std::ifstream file(FilePath(path), std::ios::binary);
    if (!file.is_open())
        return list;
    std::stringstream content;
    content << file.rdbuf();
    ForEachLine(content.str(), [&](std::wstring_view line)
    {
        TextShortcut shortcut;
        if (!line.empty() && line.front() != L'#' && ParsePair(line, shortcut))
            list.push_back(std::move(shortcut));
    });
    return list;
}

void UserShortcuts::Parse(const std::string &utf8)
{
    own.clear();
    removed.clear();
    ForEachLine(utf8, [&](std::wstring_view line)
    {
        if (!line.empty() && line.front() == L'-')
        {
            std::wstring typed = LowerShortcut(line.substr(1));
            if (IsValidShortcutTyped(typed) && !IsRemoved(typed))
                removed.push_back(std::move(typed));
            return;
        }
        TextShortcut shortcut;
        if (ParsePair(line, shortcut))
            Set(std::move(shortcut.typed), std::move(shortcut.expansion));
    });
}

std::string UserShortcuts::Serialize() const
{
    std::wstring text;
    for (const TextShortcut &shortcut : own)
        text += shortcut.typed + L"\t" + shortcut.expansion + L"\n";
    for (const std::wstring &typed : removed)
        text += L"-" + typed + L"\n";
    return WideToUtf8(text);
}

bool UserShortcuts::Set(std::wstring typed, std::wstring expansion)
{
    typed = LowerShortcut(typed);
    if (!IsValidShortcutTyped(typed) || !IsValidShortcutExpansion(expansion))
        return false;
    for (TextShortcut &shortcut : own)
    {
        if (shortcut.typed == typed)
        {
            shortcut.expansion = std::move(expansion);
            return true;
        }
    }
    own.push_back({ std::move(typed), std::move(expansion) });
    return true;
}

void UserShortcuts::Remove(std::wstring_view typed, bool shipped)
{
    std::wstring lower = LowerShortcut(typed);
    own.erase(std::remove_if(own.begin(), own.end(), [&](const TextShortcut &s) { return s.typed == lower; }), own.end());
    if (shipped && !IsRemoved(lower))
        removed.push_back(std::move(lower));
}

bool UserShortcuts::IsRemoved(std::wstring_view lowerTyped) const
{
    return std::find(removed.begin(), removed.end(), lowerTyped) != removed.end();
}
