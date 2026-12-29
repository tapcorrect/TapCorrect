#include "spelling_pairs.h"

#include "casing.h"
#include "char_classes.h"
#include "file_path.h"
#include "utf8.h"

#include <fstream>

bool LoadSpellingPairs(const std::wstring &path, SpellingTwins &twins)
{
    std::ifstream file(FilePath(path), std::ios::binary);
    if (!file.is_open())
        return false;
    std::string line;
    while (std::getline(file, line))
    {
        std::wstring text = Utf8ToWide(line);
        size_t comment = text.find(L'#');
        if (comment != std::wstring::npos)
            text.erase(comment);
        std::wstring words[2];
        int count = 0;
        bool inWord = false;
        for (wchar_t c : text)
        {
            if (CharClasses::IsSpace(c))
            {
                inWord = false;
                continue;
            }
            if (!inWord)
                ++count;
            inWord = true;
            if (count <= 2)
                words[count - 1] += static_cast<wchar_t>(Casing::Lower(c));
        }
        if (count != 2)
            continue;
        twins[words[0]] = { words[1], false };
        twins[words[1]] = { words[0], true };
    }
    return true;
}
