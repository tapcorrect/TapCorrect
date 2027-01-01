#include "../common/update_crypto.h"

#import <CommonCrypto/CommonDigest.h>
#import <Foundation/Foundation.h>
#import <Security/Security.h>

#include <algorithm>

namespace
{
    // One of a signature's two numbers in ASN.1: no zeros in front, but one
    // where the number would look negative.
    void AppendNumber(NSMutableData *out, const uint8_t *number, size_t size)
    {
        while (size > 1 && *number == 0)
            ++number, --size;
        const bool pad = (*number & 0x80) != 0;
        const uint8_t head[] = { 0x02, static_cast<uint8_t>(size + (pad ? 1 : 0)), 0x00 };
        [out appendBytes:head length:pad ? 3 : 2];
        [out appendBytes:number length:size];
    }
}

UpdateCrypto::Hash UpdateCrypto::Sha256(const void *data, size_t size)
{
    Hash hash{};
    CC_SHA256_CTX context;
    CC_SHA256_Init(&context);
    // In parts: the length of one is a 32-bit number.
    for (const auto *at = static_cast<const uint8_t *>(data); size > 0;)
    {
        const size_t part = std::min<size_t>(size, 1u << 30);
        CC_SHA256_Update(&context, at, static_cast<CC_LONG>(part));
        at += part;
        size -= part;
    }
    CC_SHA256_Final(hash.data(), &context);
    return hash;
}

bool UpdateCrypto::VerifyP256(const Hash &hash, const std::vector<uint8_t> &signature, const unsigned char *publicKey, size_t publicKeySize)
{
    constexpr size_t kHeader = 8;
    if (signature.size() != 64 || publicKeySize != kHeader + 64)
        return false;
    // The point as the Mac wants it: 4, x, y.
    NSMutableData *point = [NSMutableData dataWithBytes:"\x04" length:1];
    [point appendBytes:publicKey + kHeader length:64];
    NSDictionary *attributes = @{
        (__bridge id)kSecAttrKeyType : (__bridge id)kSecAttrKeyTypeECSECPrimeRandom,
        (__bridge id)kSecAttrKeyClass : (__bridge id)kSecAttrKeyClassPublic,
    };
    SecKeyRef key = SecKeyCreateWithData((__bridge CFDataRef)point, (__bridge CFDictionaryRef)attributes, nullptr);
    if (key == nullptr)
        return false;
    NSMutableData *numbers = [NSMutableData data];
    AppendNumber(numbers, signature.data(), 32);
    AppendNumber(numbers, signature.data() + 32, 32);
    const uint8_t head[] = { 0x30, static_cast<uint8_t>(numbers.length) };
    NSMutableData *asn1 = [NSMutableData dataWithBytes:head length:2];
    [asn1 appendData:numbers];
    NSData *digest = [NSData dataWithBytes:hash.data() length:hash.size()];
    const bool valid = SecKeyVerifySignature(key, kSecKeyAlgorithmECDSASignatureDigestX962SHA256, (__bridge CFDataRef)digest,
        (__bridge CFDataRef)asn1, nullptr);
    CFRelease(key);
    return valid;
}
