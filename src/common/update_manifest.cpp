#include "update_manifest.h"

#include <algorithm>
#include <array>

#include "update_crypto.h"

namespace
{
    int HexValue(char c)
    {
        if (c >= '0' && c <= '9')
            return c - '0';
        if (c >= 'a' && c <= 'f')
            return c - 'a' + 10;
        return -1;
    }

    bool IsVersion(std::string_view text)
    {
        return !text.empty() && std::all_of(text.begin(), text.end(), [](char c) { return c == '.' || (c >= '0' && c <= '9'); });
    }

    // The next number of a dotted version, moving past it; 0 at the end.
    uint64_t NextPart(std::string_view &version)
    {
        uint64_t value = 0;
        size_t i = 0;
        for (; i < version.size() && version[i] != '.'; ++i)
            value = value * 10 + static_cast<uint64_t>(version[i] - '0');
        version.remove_prefix(std::min(i + 1, version.size()));
        return value;
    }
}

std::optional<UpdateManifest::Info> UpdateManifest::Parse(std::string_view text)
{
    std::vector<std::string> lines;
    while (!text.empty() && lines.size() < 5)
    {
        size_t end = std::min(text.find('\n'), text.size());
        std::string_view line = text.substr(0, end);
        if (!line.empty() && line.back() == '\r')
            line.remove_suffix(1);
        lines.emplace_back(line);
        text.remove_prefix(std::min(end + 1, text.size()));
    }
    if (lines.size() != 4 || !IsVersion(lines[0]) || !lines[1].starts_with("https://") || lines[2].size() != 64 ||
        lines[3].size() != 128)
    {
        return std::nullopt;
    }

    Info info{ lines[0], lines[1], lines[2], {} };
    for (size_t i = 0; i < lines[3].size(); i += 2)
    {
        int high = HexValue(lines[3][i]);
        int low = HexValue(lines[3][i + 1]);
        if (high < 0 || low < 0)
            return std::nullopt;
        info.signature.push_back(static_cast<uint8_t>(high * 16 + low));
    }
    return info;
}

bool UpdateManifest::IsNewer(std::string_view version, std::string_view current)
{
    while (!version.empty() || !current.empty())
    {
        uint64_t a = NextPart(version);
        uint64_t b = NextPart(current);
        if (a != b)
            return a > b;
    }
    return false;
}

bool UpdateManifest::VerifySignature(const Info &info, const unsigned char *publicKey, size_t publicKeySize)
{
    if (info.signature.size() != 64)
        return false;
    std::string signedText = info.version + "\n" + info.url + "\n" + info.sha256;
    return UpdateCrypto::VerifyP256(UpdateCrypto::Sha256(signedText.data(), signedText.size()), info.signature, publicKey, publicKeySize);
}

bool UpdateManifest::VerifyWithAnyKey(const Info &info, std::initializer_list<PublicKey> keys)
{
    for (const PublicKey &key : keys)
    {
        if (key.data != nullptr && VerifySignature(info, key.data, key.size))
            return true;
    }
    return false;
}

bool UpdateManifest::IsForChannel(const Info &info, bool diagnosticsBuild)
{
    std::string_view url = info.url;
    size_t end = std::min(url.find_first_of("?#"), url.size());
    url = url.substr(0, end);
    size_t slash = url.rfind('/');
    std::string name(slash == std::string_view::npos ? url : url.substr(slash + 1));
    std::transform(name.begin(), name.end(), name.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; });
    if (!name.ends_with(".exe"))
        return false;
    if (diagnosticsBuild)
        return name.ends_with("-diagnostics.exe");
    return name.find("diagnostics") == std::string::npos;
}

bool UpdateManifest::IsForMac(const Info &info)
{
    std::string_view url = info.url;
    url = url.substr(0, std::min(url.find_first_of("?#"), url.size()));
    return url.substr(url.rfind('/') + 1).starts_with("TapCorrect-Mac-") && url.ends_with(".zip");
}

std::string UpdateManifest::Sha256Hex(const void *data, size_t size)
{
    static const char kDigits[] = "0123456789abcdef";
    std::string hex;
    for (uint8_t byte : UpdateCrypto::Sha256(data, size))
    {
        hex += kDigits[byte >> 4];
        hex += kDigits[byte & 15];
    }
    return hex;
}
