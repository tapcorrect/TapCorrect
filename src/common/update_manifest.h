#pragma once

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// update.txt, what an installed copy reads to find an update: version, URL
// of the installer, its SHA-256 and a signature over those three lines. The
// signature is ours, not a code-signing certificate's: it says an update came
// from whoever holds the key, whatever the host
// serves.
namespace UpdateManifest
{
    struct Info
    {
        std::string version;
        std::string url;
        std::string sha256; // lowercase hex
        std::vector<uint8_t> signature; // r and s, 32 bytes each
    };

    std::optional<Info> Parse(std::string_view text);
    // Dotted numbers, compared part by part; a missing part is 0.
    bool IsNewer(std::string_view version, std::string_view current);
    bool VerifySignature(const Info &info, const unsigned char *publicKey, size_t publicKeySize);
    struct PublicKey
    {
        const unsigned char *data;
        size_t size;
    };
    // Whether any of the trusted keys signed it: the main key and a reserve
    // kept apart, so losing or retiring one never locks installed copies out.
    bool VerifyWithAnyKey(const Info &info, std::initializer_list<PublicKey> keys);
    // Whether the installer a manifest names is one of this build's channel.
    // Both channels are signed with the same key and the signature doesn't
    // name a channel, but the installer's file name, part of the signed URL,
    // does: the diagnostics build's installers end in "-diagnostics.exe",
    // the regular build's never mention diagnostics. Without this check the
    // signed manifest of one channel, served in place of the other's, would
    // install the other build.
    bool IsForChannel(const Info &info, bool diagnosticsBuild);
    // The same for the Mac, whose manifest names "TapCorrect-Mac-*.zip".
    bool IsForMac(const Info &info);
    std::string Sha256Hex(const void *data, size_t size);
}
