#include "update_crypto.h"

#include <windows.h>
#include <bcrypt.h>

UpdateCrypto::Hash UpdateCrypto::Sha256(const void *data, size_t size)
{
    Hash hash{};
    BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, static_cast<PUCHAR>(const_cast<void *>(data)),
        static_cast<ULONG>(size), hash.data(), static_cast<ULONG>(hash.size()));
    return hash;
}

bool UpdateCrypto::VerifyP256(const Hash &hash, const std::vector<uint8_t> &signature, const unsigned char *publicKey, size_t publicKeySize)
{
    BCRYPT_KEY_HANDLE key = nullptr;
    if (!BCRYPT_SUCCESS(BCryptImportKeyPair(BCRYPT_ECDSA_P256_ALG_HANDLE, nullptr, BCRYPT_ECCPUBLIC_BLOB, &key,
        const_cast<PUCHAR>(publicKey), static_cast<ULONG>(publicKeySize), 0)))
    {
        return false;
    }
    const bool valid = BCRYPT_SUCCESS(BCryptVerifySignature(key, nullptr, const_cast<PUCHAR>(hash.data()), static_cast<ULONG>(hash.size()),
        const_cast<PUCHAR>(signature.data()), static_cast<ULONG>(signature.size()), 0));
    BCryptDestroyKey(key);
    return valid;
}
