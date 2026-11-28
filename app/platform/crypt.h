#pragma once

namespace crypt {
    const uint32_t KDF_ITERATIONS = 600000;

    bool random(void* dst, size_t n);
    bool derive(const std::string& password, const uint8_t salt[16], uint32_t iterations, uint8_t key[32]);

    struct gcm_t;
    gcm_t* open(const uint8_t key[32]);
    void close(gcm_t* g);
    bool seal(gcm_t* g, const uint8_t nonce[12], const void* aad, size_t aad_len, uint8_t* data, size_t len, uint8_t tag[16]);
    bool unseal(gcm_t* g, const uint8_t nonce[12], const void* aad, size_t aad_len, uint8_t* data, size_t len, const uint8_t tag[16]);
}
