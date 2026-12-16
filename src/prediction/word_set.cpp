#include "word_set.h"

#include "casing.h"
#include "char_classes.h"
#include "file_path.h"
#include "utf8.h"

#include <fstream>

bool LoadWordSet(const std::wstring &path, std::unordered_set<std::wstring> &words)
{
    // One per line, lowercase, without the period; "#" starts a comment.
    std::ifstream file(FilePath(path), std::ios::binary);
    if (!file.is_open())
        return false;
    std::string line;
    while (std::getline(file, line))
    {
        std::wstring word = Utf8ToWide(line);
        size_t comment = word.find(L'#');
        if (comment != std::wstring::npos)
            word.erase(comment);
        while (!word.empty() && CharClasses::IsSpace(word.back()))
            word.pop_back();
        while (!word.empty() && CharClasses::IsSpace(word.front()))
            word.erase(0, 1);
        if (word.empty())
            continue;
        for (wchar_t &c : word)
            c = static_cast<wchar_t>(Casing::Lower(c));
        words.insert(std::move(word));
    }
    return true;
}
