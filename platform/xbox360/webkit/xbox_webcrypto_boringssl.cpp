#include "config.h"
#include "ExceptionOr.h"

#include "CryptoAlgorithmAESCTR.h"
#include "CryptoAlgorithmAESGCM.h"
#include "CryptoAlgorithmAESKW.h"
#include "CryptoAlgorithmAesCtrParams.h"
#include "CryptoAlgorithmAesGcmParams.h"
#include "CryptoAlgorithmECDH.h"
#include "CryptoAlgorithmECDSA.h"
#include "CryptoAlgorithmEcdsaParams.h"
#include "CryptoAlgorithmHKDF.h"
#include "CryptoAlgorithmHMAC.h"
#include "CryptoAlgorithmHkdfParams.h"
#include "CryptoKeyAES.h"
#include "CryptoKeyEC.h"
#include "CryptoKeyHMAC.h"
#include "CryptoKeyRaw.h"
#include <openssl/aes.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/hkdf.h>
#include <openssl/hmac.h>
#include <cstring>

namespace WebCore {

static const EVP_MD* boringsslMd(CryptoAlgorithmIdentifier id)
{
    switch (id) {
    case CryptoAlgorithmIdentifier::SHA_1: return EVP_sha1();
    case CryptoAlgorithmIdentifier::SHA_256: return EVP_sha256();
    case CryptoAlgorithmIdentifier::SHA_384: return EVP_sha384();
    case CryptoAlgorithmIdentifier::SHA_512: return EVP_sha512();
    default: return nullptr;
    }
}

static const EVP_CIPHER* aesGcmCipher(size_t keyLen)
{
    if (keyLen == 16) return EVP_aes_128_gcm();
    if (keyLen == 24) return EVP_aes_192_gcm();
    if (keyLen == 32) return EVP_aes_256_gcm();
    return nullptr;
}

static const EVP_CIPHER* aesCtrCipher(size_t keyLen)
{
    if (keyLen == 16) return EVP_aes_128_ctr();
    if (keyLen == 24) return EVP_aes_192_ctr();
    if (keyLen == 32) return EVP_aes_256_ctr();
    return nullptr;
}

// --- AES-GCM ---
ExceptionOr<Vector<uint8_t>> CryptoAlgorithmAESGCM::platformEncrypt(const CryptoAlgorithmAesGcmParams& params, const CryptoKeyAES& key, const Vector<uint8_t>& plainText)
{
    const EVP_CIPHER* cipher = aesGcmCipher(key.key().size());
    uint8_t tagBits = params.tagLength.value_or(128);
    if (!cipher || (tagBits % 8) || tagBits < 32 || tagBits > 128)
        return Exception { ExceptionCode::OperationError };
    size_t tagBytes = tagBits / 8;

    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    if (!ctx)
        return Exception { ExceptionCode::OperationError };

    Vector<uint8_t> out(plainText.size() + tagBytes);
    int len1 = 0, len2 = 0;
    const auto& iv = params.ivVector();
    const auto& aad = params.additionalDataVector();

    bool ok = EVP_EncryptInit_ex(ctx, cipher, nullptr, nullptr, nullptr) == 1
        && EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, static_cast<int>(iv.size()), nullptr) == 1
        && EVP_EncryptInit_ex(ctx, nullptr, nullptr, key.key().span().data(), iv.span().data()) == 1
        && (aad.isEmpty() || EVP_EncryptUpdate(ctx, nullptr, &len1, aad.span().data(), static_cast<int>(aad.size())) == 1)
        && (plainText.isEmpty() || EVP_EncryptUpdate(ctx, out.mutableSpan().data(), &len1, plainText.span().data(), static_cast<int>(plainText.size())) == 1)
        && EVP_EncryptFinal_ex(ctx, out.mutableSpan().data() + len1, &len2) == 1
        && EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, static_cast<int>(tagBytes), out.mutableSpan().data() + len1 + len2) == 1;
    EVP_CIPHER_CTX_free(ctx);
    if (!ok)
        return Exception { ExceptionCode::OperationError };
    out.shrink(static_cast<size_t>(len1 + len2) + tagBytes);
    return out;
}

ExceptionOr<Vector<uint8_t>> CryptoAlgorithmAESGCM::platformDecrypt(const CryptoAlgorithmAesGcmParams& params, const CryptoKeyAES& key, const Vector<uint8_t>& cipherText)
{
    const EVP_CIPHER* cipher = aesGcmCipher(key.key().size());
    uint8_t tagBits = params.tagLength.value_or(128);
    if (!cipher || (tagBits % 8) || tagBits < 32 || tagBits > 128)
        return Exception { ExceptionCode::OperationError };
    size_t tagBytes = tagBits / 8;
    if (cipherText.size() < tagBytes)
        return Exception { ExceptionCode::OperationError };
    size_t dataLen = cipherText.size() - tagBytes;

    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    if (!ctx)
        return Exception { ExceptionCode::OperationError };

    Vector<uint8_t> out(dataLen);
    int len1 = 0, len2 = 0;
    const auto& iv = params.ivVector();
    const auto& aad = params.additionalDataVector();
    Vector<uint8_t> tag(std::span<const uint8_t>(cipherText.span().data() + dataLen, tagBytes));

    bool ok = EVP_DecryptInit_ex(ctx, cipher, nullptr, nullptr, nullptr) == 1
        && EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, static_cast<int>(iv.size()), nullptr) == 1
        && EVP_DecryptInit_ex(ctx, nullptr, nullptr, key.key().span().data(), iv.span().data()) == 1
        && (aad.isEmpty() || EVP_DecryptUpdate(ctx, nullptr, &len1, aad.span().data(), static_cast<int>(aad.size())) == 1)
        && (dataLen == 0 || EVP_DecryptUpdate(ctx, out.mutableSpan().data(), &len1, cipherText.span().data(), static_cast<int>(dataLen)) == 1)
        && EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, static_cast<int>(tagBytes), tag.mutableSpan().data()) == 1
        && EVP_DecryptFinal_ex(ctx, out.mutableSpan().data() + len1, &len2) == 1;
    EVP_CIPHER_CTX_free(ctx);
    if (!ok)
        return Exception { ExceptionCode::OperationError };
    out.shrink(static_cast<size_t>(len1 + len2));
    return out;
}

// --- AES-CTR ---
ExceptionOr<Vector<uint8_t>> CryptoAlgorithmAESCTR::platformEncrypt(const CryptoAlgorithmAesCtrParams& params, const CryptoKeyAES& key, const Vector<uint8_t>& plainText)
{
    const EVP_CIPHER* cipher = aesCtrCipher(key.key().size());
    if (!cipher || params.counterVector().size() != 16)
        return Exception { ExceptionCode::OperationError };
    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    if (!ctx)
        return Exception { ExceptionCode::OperationError };
    Vector<uint8_t> out(plainText.size() + 16);
    int len1 = 0, len2 = 0;
    bool ok = EVP_EncryptInit_ex(ctx, cipher, nullptr, key.key().span().data(), params.counterVector().span().data()) == 1
        && (plainText.isEmpty() || EVP_EncryptUpdate(ctx, out.mutableSpan().data(), &len1, plainText.span().data(), static_cast<int>(plainText.size())) == 1)
        && EVP_EncryptFinal_ex(ctx, out.mutableSpan().data() + len1, &len2) == 1;
    EVP_CIPHER_CTX_free(ctx);
    if (!ok)
        return Exception { ExceptionCode::OperationError };
    out.shrink(static_cast<size_t>(len1 + len2));
    return out;
}

ExceptionOr<Vector<uint8_t>> CryptoAlgorithmAESCTR::platformDecrypt(const CryptoAlgorithmAesCtrParams& params, const CryptoKeyAES& key, const Vector<uint8_t>& cipherText)
{
    return platformEncrypt(params, key, cipherText);
}

// --- AES-KW ---
ExceptionOr<Vector<uint8_t>> CryptoAlgorithmAESKW::platformWrapKey(const CryptoKeyAES& key, const Vector<uint8_t>& data)
{
    if (data.size() < 16 || (data.size() % 8))
        return Exception { ExceptionCode::OperationError };
    AES_KEY aesKey;
    if (AES_set_encrypt_key(key.key().span().data(), static_cast<unsigned>(key.key().size() * 8), &aesKey) != 0)
        return Exception { ExceptionCode::OperationError };
    Vector<uint8_t> out(data.size() + 8);
    int r = AES_wrap_key(&aesKey, nullptr, out.mutableSpan().data(), data.span().data(), data.size());
    if (r < 0)
        return Exception { ExceptionCode::OperationError };
    out.shrink(static_cast<size_t>(r));
    return out;
}

ExceptionOr<Vector<uint8_t>> CryptoAlgorithmAESKW::platformUnwrapKey(const CryptoKeyAES& key, const Vector<uint8_t>& data)
{
    if (data.size() < 24 || (data.size() % 8))
        return Exception { ExceptionCode::OperationError };
    AES_KEY aesKey;
    if (AES_set_decrypt_key(key.key().span().data(), static_cast<unsigned>(key.key().size() * 8), &aesKey) != 0)
        return Exception { ExceptionCode::OperationError };
    Vector<uint8_t> out(data.size() - 8);
    int r = AES_unwrap_key(&aesKey, nullptr, out.mutableSpan().data(), data.span().data(), data.size());
    if (r < 0)
        return Exception { ExceptionCode::OperationError };
    out.shrink(static_cast<size_t>(r));
    return out;
}

// --- HMAC ---
ExceptionOr<Vector<uint8_t>> CryptoAlgorithmHMAC::platformSign(const CryptoKeyHMAC& key, const Vector<uint8_t>& data)
{
    const EVP_MD* md = boringsslMd(key.hashAlgorithmIdentifier());
    if (!md)
        return Exception { ExceptionCode::NotSupportedError };
    unsigned char mac[EVP_MAX_MD_SIZE];
    unsigned macLen = 0;
    if (!HMAC(md, key.key().span().data(), key.key().size(), data.span().data(), data.size(), mac, &macLen))
        return Exception { ExceptionCode::OperationError };
    return Vector<uint8_t>(std::span<const uint8_t>(mac, macLen));
}

ExceptionOr<bool> CryptoAlgorithmHMAC::platformVerify(const CryptoKeyHMAC& key, const Vector<uint8_t>& signature, const Vector<uint8_t>& data)
{
    auto expected = platformSign(key, data);
    if (expected.hasException())
        return expected.releaseException();
    auto mac = expected.releaseReturnValue();
    if (mac.size() != signature.size())
        return false;
    return CRYPTO_memcmp(mac.span().data(), signature.span().data(), mac.size()) == 0;
}

// --- HKDF ---
ExceptionOr<Vector<uint8_t>> CryptoAlgorithmHKDF::platformDeriveBits(const CryptoAlgorithmHkdfParams& params, const CryptoKeyRaw& key, size_t length)
{
    if (!length || (length % 8))
        return Exception { ExceptionCode::OperationError };
    const EVP_MD* md = boringsslMd(params.hashIdentifier);
    if (!md)
        return Exception { ExceptionCode::NotSupportedError };
    Vector<uint8_t> out(length / 8);
    if (!HKDF(out.mutableSpan().data(), out.size(), md,
            key.key().span().data(), key.key().size(),
            params.saltVector().span().data(), params.saltVector().size(),
            params.infoVector().span().data(), params.infoVector().size()))
        return Exception { ExceptionCode::OperationError };
    return out;
}

// ECDSA / ECDH / CryptoKeyEC are provided by upstream WebCore crypto/openssl/*OpenSSL.cpp

} // namespace WebCore
