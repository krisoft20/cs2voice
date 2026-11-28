#include "pch.h"

#include <bcrypt.h>

#include "platform/crypt.h"

namespace crypt {
    struct gcm_t {
        BCRYPT_ALG_HANDLE alg = nullptr;
        BCRYPT_KEY_HANDLE key = nullptr;
    };

    bool random(void* dst, size_t n) {
        return BCryptGenRandom(nullptr, (PUCHAR)dst, (ULONG)n, BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
    }

    bool derive(const std::string& password, const uint8_t salt[16], uint32_t iterations, uint8_t key[32]) {
        BCRYPT_ALG_HANDLE alg = nullptr;
        if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG) != 0)
            return false;
        NTSTATUS st = BCryptDeriveKeyPBKDF2(alg, (PUCHAR)password.data(), (ULONG)password.size(), (PUCHAR)salt, 16, iterations, key, 32, 0);
        BCryptCloseAlgorithmProvider(alg, 0);
        return st == 0;
    }

    gcm_t* open(const uint8_t key[32]) {
        auto g = new gcm_t();
        bool ok = BCryptOpenAlgorithmProvider(&g->alg, BCRYPT_AES_ALGORITHM, nullptr, 0) == 0 &&
                  BCryptSetProperty(g->alg, BCRYPT_CHAINING_MODE, (PUCHAR)BCRYPT_CHAIN_MODE_GCM, sizeof(BCRYPT_CHAIN_MODE_GCM), 0) == 0 &&
                  BCryptGenerateSymmetricKey(g->alg, &g->key, nullptr, 0, (PUCHAR)key, 32, 0) == 0;
        if (!ok) {
            close(g);
            return nullptr;
        }
        return g;
    }

    void close(gcm_t* g) {
        if (!g)
            return;
        if (g->key)
            BCryptDestroyKey(g->key);
        if (g->alg)
            BCryptCloseAlgorithmProvider(g->alg, 0);
        delete g;
    }

    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info_of(const uint8_t nonce[12], const void* aad, size_t aad_len, uint8_t* tag) {
        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
        BCRYPT_INIT_AUTH_MODE_INFO(info);
        info.pbNonce = (PUCHAR)nonce;
        info.cbNonce = 12;
        info.pbAuthData = (PUCHAR)aad;
        info.cbAuthData = (ULONG)aad_len;
        info.pbTag = tag;
        info.cbTag = 16;
        return info;
    }

    bool seal(gcm_t* g, const uint8_t nonce[12], const void* aad, size_t aad_len, uint8_t* data, size_t len, uint8_t tag[16]) {
        auto info = info_of(nonce, aad, aad_len, tag);
        ULONG out = 0;
        return BCryptEncrypt(g->key, data, (ULONG)len, &info, nullptr, 0, data, (ULONG)len, &out, 0) == 0 && out == len;
    }

    bool unseal(gcm_t* g, const uint8_t nonce[12], const void* aad, size_t aad_len, uint8_t* data, size_t len, const uint8_t tag[16]) {
        uint8_t t[16];
        memcpy(t, tag, 16);
        auto info = info_of(nonce, aad, aad_len, t);
        ULONG out = 0;
        return BCryptDecrypt(g->key, data, (ULONG)len, &info, nullptr, 0, data, (ULONG)len, &out, 0) == 0 && out == len;
    }
}
