#include "casing.h"
#include "contraction_map.h"
#include "file_path.h"
#include "utf8.h"

#include <fstream>
#include <sstream>

bool ContractionMap::LoadFromFile(const std::wstring &path)
{
    std::ifstream file(FilePath(path));
    if (!file.is_open())
        return false;

    std::unordered_map<std::wstring, std::wstring> map;
    std::string line;
    while (std::getline(file, line))
    {
        std::istringstream lineStream(line);
        std::string typed, canonical;
        // The canonical spelling is the rest of the line: it may be two
        // words.
        if (!(lineStream >> typed >> std::ws) || !std::getline(lineStream, canonical))
            continue;
        canonical.erase(canonical.find_last_not_of(" \t\r") + 1);
        if (canonical.empty())
            continue;

        std::wstring lowerTyped = Utf8ToWide(typed);
        for (auto &ch : lowerTyped)
            ch = static_cast<wchar_t>(Casing::Lower(ch));

        map.emplace(std::move(lowerTyped), Utf8ToWide(canonical));
    }

    _map = std::move(map);
    return true;
}

std::optional<std::wstring> ContractionMap::Lookup(const std::wstring &lowerWord) const
{
    auto it = _map.find(lowerWord);
    if (it == _map.end())
        return std::nullopt;
    return it->second;
}
