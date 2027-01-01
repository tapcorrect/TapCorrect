#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

// What update_manifest needs from the system's cryptography:
// update_crypto_windows.cpp, mac/update_crypto.mm.
namespace UpdateCrypto
{
    using Hash = std::array<uint8_t, 32>;
    Hash Sha256(const void *data, size_t size);
    // signature: r and s, 32 bytes each. publicKey: a BCRYPT_ECCPUBLIC_BLOB
    // (8 bytes of header, then x and y).
    bool VerifyP256(const Hash &hash, const std::vector<uint8_t> &signature, const unsigned char *publicKey, size_t publicKeySize);
}
