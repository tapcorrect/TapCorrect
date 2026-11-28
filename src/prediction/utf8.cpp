#include "utf8.h"

std::wstring Utf8ToWide(const std::string &utf8)
{
    std::wstring result;
    result.reserve(utf8.size());
    size_t i = 0;
    while (i < utf8.size())
    {
        unsigned char lead = static_cast<unsigned char>(utf8[i]);
        char32_t codepoint;
        size_t extraBytes;
        if (lead < 0x80) { codepoint = lead; extraBytes = 0; }
        else if ((lead & 0xE0) == 0xC0) { codepoint = lead & 0x1F; extraBytes = 1; }
        else if ((lead & 0xF0) == 0xE0) { codepoint = lead & 0x0F; extraBytes = 2; }
        else if ((lead & 0xF8) == 0xF0) { codepoint = lead & 0x07; extraBytes = 3; }
        else { ++i; continue; } // invalid leading byte

        if (i + extraBytes >= utf8.size()) { ++i; continue; }

        bool valid = true;
        for (size_t j = 1; j <= extraBytes; ++j)
        {
            unsigned char cont = static_cast<unsigned char>(utf8[i + j]);
            if ((cont & 0xC0) != 0x80) { valid = false; break; }
            codepoint = (codepoint << 6) | (cont & 0x3F);
        }
        if (!valid) { ++i; continue; }
        i += extraBytes + 1;

        if (codepoint <= 0xFFFF)
        {
            result.push_back(static_cast<wchar_t>(codepoint));
        }
        else // surrogate pair; not expected for this dictionary's content
        {
            codepoint -= 0x10000;
            result.push_back(static_cast<wchar_t>(0xD800 + (codepoint >> 10)));
            result.push_back(static_cast<wchar_t>(0xDC00 + (codepoint & 0x3FF)));
        }
    }
    return result;
}

std::string WideToUtf8(std::wstring_view wide)
{
    std::string result;
    result.reserve(wide.size());
    for (size_t i = 0; i < wide.size(); ++i)
    {
        char32_t codepoint = wide[i];
        if (codepoint >= 0xD800 && codepoint <= 0xDBFF && i + 1 < wide.size() &&
            wide[i + 1] >= 0xDC00 && wide[i + 1] <= 0xDFFF)
        {
            codepoint = 0x10000 + ((codepoint - 0xD800) << 10) + (wide[i + 1] - 0xDC00);
            ++i;
        }
        if (codepoint < 0x80)
        {
            result.push_back(static_cast<char>(codepoint));
        }
        else if (codepoint < 0x800)
        {
            result.push_back(static_cast<char>(0xC0 | (codepoint >> 6)));
            result.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
        }
        else if (codepoint < 0x10000)
        {
            result.push_back(static_cast<char>(0xE0 | (codepoint >> 12)));
            result.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F)));
            result.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
        }
        else
        {
            result.push_back(static_cast<char>(0xF0 | (codepoint >> 18)));
            result.push_back(static_cast<char>(0x80 | ((codepoint >> 12) & 0x3F)));
            result.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F)));
            result.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
        }
    }
    return result;
}
