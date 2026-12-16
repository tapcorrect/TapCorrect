#include "word_counts.h"

#include "file_path.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>

namespace
{
    constexpr char kMagic[4] = { 'P', 'I', 'W', 'C' };
}

bool WordCounts::LoadFromFile(const std::wstring &path)
{
    // "PIWC", the number of words, their hashes in order, their counts.
    std::ifstream file(FilePath(path), std::ios::binary);
    char magic[4] = {};
    uint32_t count = 0;
    file.read(magic, sizeof(magic));
    file.read(reinterpret_cast<char *>(&count), sizeof(count));
    if (!file || std::memcmp(magic, kMagic, sizeof(magic)) != 0)
        return false;
    // The count must fit the file: a damaged one would otherwise ask for up
    // to 20 GB here (and throw in whatever app the text service runs in).
    std::streamoff header = file.tellg();
    file.seekg(0, std::ios::end);
    std::streamoff size = file.tellg();
    file.seekg(header);
    if (!file || size < header || static_cast<uint64_t>(size - header) != static_cast<uint64_t>(count) * 5)
        return false;
    std::vector<uint32_t> hashes(count);
    std::vector<uint8_t> steps(count);
    file.read(reinterpret_cast<char *>(hashes.data()), static_cast<std::streamsize>(count * sizeof(uint32_t)));
    file.read(reinterpret_cast<char *>(steps.data()), static_cast<std::streamsize>(count));
    if (!file)
        return false;
    _hashes = std::move(hashes);
    _steps = std::move(steps);
    return true;
}

std::shared_ptr<const WordCounts> WordCounts::Shared(const std::wstring &path)
{
    // Keyed by path, held weakly: alive as long as an engine uses it.
    static std::mutex lock;
    static std::map<std::wstring, std::weak_ptr<const WordCounts>> loaded;
    std::lock_guard<std::mutex> guard(lock);
    if (auto existing = loaded[path].lock())
        return existing;
    auto counts = std::make_shared<WordCounts>();
    counts->LoadFromFile(path);
    loaded[path] = counts;
    return counts;
}

float WordCounts::CountOf(std::wstring_view lowerWord) const
{
    uint32_t hash = Hash(lowerWord);
    auto found = std::lower_bound(_hashes.begin(), _hashes.end(), hash);
    if (found == _hashes.end() || *found != hash)
        return 0.0f;
    return std::pow(2.0f, static_cast<float>(_steps[found - _hashes.begin()]) / kStepsPerDoubling);
}

uint32_t WordCounts::Hash(std::wstring_view lowerWord)
{
    // FNV-1a over the UTF-16 code units.
    uint32_t hash = 2166136261u;
    for (wchar_t c : lowerWord)
    {
        hash ^= static_cast<uint32_t>(c);
        hash *= 16777619u;
    }
    return hash;
}
