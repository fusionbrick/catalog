#pragma once

#include <esp_idf_version.h>
#if ESP_IDF_VERSION_MAJOR >= 6
#include <psa/crypto.h>
#else
#include <mbedtls/md.h>
#endif

// Same HMAC-SHA256 and key bytes for camera registration and network commands.
inline bool fbHmacSha256(const char *key, size_t keyLen, const char *message,
                         size_t messageLen, unsigned char (&out)[32]) {
  const auto *secret = reinterpret_cast<const unsigned char *>(key);
  const auto *input = reinterpret_cast<const unsigned char *>(message);
  if (!keyLen) return false;
#if ESP_IDF_VERSION_MAJOR >= 6
  if (psa_crypto_init() != PSA_SUCCESS) return false;
  constexpr psa_algorithm_t alg = PSA_ALG_HMAC(PSA_ALG_SHA_256);
  psa_key_attributes_t attributes = PSA_KEY_ATTRIBUTES_INIT;
  psa_set_key_type(&attributes, PSA_KEY_TYPE_HMAC);
  psa_set_key_usage_flags(&attributes, PSA_KEY_USAGE_SIGN_MESSAGE);
  psa_set_key_algorithm(&attributes, alg);
  psa_key_id_t id = 0;
  const auto imported = psa_import_key(&attributes, secret, keyLen, &id);
  psa_reset_key_attributes(&attributes);
  if (imported != PSA_SUCCESS) return false;
  size_t len = 0;
  const auto result = psa_mac_compute(id, alg, input, messageLen, out, sizeof(out), &len);
  const auto removed = psa_destroy_key(id);
  return result == PSA_SUCCESS && removed == PSA_SUCCESS && len == sizeof(out);
#else
  const auto *md = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
  return md && mbedtls_md_hmac(md, secret, keyLen, input, messageLen, out) == 0;
#endif
}
