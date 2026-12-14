#include "esphome/core/alloc_helpers.h"
#include "esphome/core/log.h"
#include "esphome/components/ble_device_base/ble_aes_ccm.h"
#include "miot_decrypt.h"

namespace esphome {
namespace miot {

static const char *const TAG = "miot_decrypt";

// CCM* star decryption (no authentication tag) via AES-CTR.
// Nonce is 13 bytes (FrameControl + product_id + random_number + mac[5]),
// so L = 15 - 13 = 2, flags byte = L - 1 = 1.
static bool ccm_star_decrypt(const uint8_t key[16], const uint8_t *nonce, size_t nonce_len,
                             const uint8_t *ciphertext, size_t ct_len, uint8_t *plaintext) {
  if (nonce_len != 13) {
    ESP_LOGW(TAG, "ccm_star_decrypt: unexpected nonce_len=%u", (unsigned) nonce_len);
    return false;
  }

  uint8_t block[16] = {0};
  block[0] = 0x01;  // L - 1 = 1 (L = 2 bytes counter)
  memcpy(block + 1, nonce, 13);

  uint16_t counter = 1;  // CCM* starts counter at 1
  uint8_t keystream[16];

  for (size_t i = 0; i < ct_len; i += 16) {
    block[14] = (counter >> 8) & 0xFF;
    block[15] = counter & 0xFF;
    ble_device_base::aes128_encrypt_block(key, block, keystream);
    counter++;
    const size_t n = ct_len - i < 16 ? ct_len - i : 16;
    for (size_t j = 0; j < n; j++)
      plaintext[i + j] = ciphertext[i + j] ^ keystream[j];
  }
  return true;
}

static bool decrypt_mibeacon45(MiBeacon &mib, const uint8_t *bindkey) {
  const uint8_t *data = mib.object.data.data();
  size_t size = mib.object.data.size();

  if (size > sizeof(RawBLEObject)) {
    MIOT_LOGW(TAG, "Encrypted data is too large", mib.mac_address);
    return false;
  }

  struct {
    uint8_t mac[6];
    uint16_t product_id;
    uint32_t random_number;
  } PACKED nonce;

  memcpy(nonce.mac, mac_reverse(mib.mac_address), sizeof(nonce.mac));
  nonce.product_id = mib.product_id;
  nonce.random_number = mib.random_number;

  const uint8_t *iv = reinterpret_cast<const uint8_t *>(&nonce);
  const size_t iv_len = sizeof(nonce);
  const uint8_t add[] = {0x11};
  const size_t add_len = sizeof(add);
  const uint8_t *tag = reinterpret_cast<const uint8_t *>(&mib.message_integrity_check);
  const size_t tag_len = sizeof(mib.message_integrity_check);
  uint8_t result[sizeof(RawBLEObject)];

  bool ret = ble_device_base::aes_ccm_auth_decrypt(bindkey, iv, iv_len, add, add_len, data, size,
                                                   result, tag, tag_len);

  if (!ret) {
    MIOT_LOGW(TAG, "aes_ccm_auth_decrypt failed", mib.mac_address);
    ESP_LOGW(TAG, " mac: " MIOT_ADDR_STR, MIOT_ADDR_HEX_REVERSE(nonce.mac));
    char hex_buf[format_hex_pretty_size(sizeof(bindkey_t))];
    format_hex_pretty_to(hex_buf, sizeof(hex_buf), bindkey, sizeof(bindkey_t));
    ESP_LOGW(TAG, " key: %s", hex_buf);
    char iv_buf[format_hex_pretty_size(sizeof(nonce))];
    format_hex_pretty_to(iv_buf, sizeof(iv_buf), iv, iv_len);
    ESP_LOGW(TAG, " iv: %s", iv_buf);
    char data_buf[format_hex_pretty_size(sizeof(RawBLEObject))];
    format_hex_pretty_to(data_buf, sizeof(data_buf), data, size);
    ESP_LOGW(TAG, " data: %s", data_buf);
    return false;
  }

  mib.object = BLEObject(reinterpret_cast<RawBLEObject *>(result));
  return true;
}

static bool decrypt_mibeacon23(MiBeacon &mib, const uint8_t *bindkey) {
  const uint8_t *data = mib.object.data.data();
  size_t size = mib.object.data.size();

  if (size > sizeof(RawBLEObject)) {
    MIOT_LOGW(TAG, "Encrypted data is too large", mib.mac_address);
    return false;
  }

  // key format is: bindkey[:6] "8d3d3c97" bindkey[6:]
  bindkey_t key = {0, 0, 0, 0, 0, 0, 0x8d, 0x3d, 0x3c, 0x97, 0, 0, 0, 0, 0, 0};
  memcpy(key + 0x0, bindkey + 0, 6);
  memcpy(key + 0xA, bindkey + 6, 6);

  struct {
    FrameControl frame_control;
    uint16_t product_id;
    uint32_t random_number;
    uint8_t mac[5];  // only 5 bytes of mac
  } PACKED nonce;

  memcpy(nonce.mac, &mib.mac_address, sizeof(nonce.mac));
  nonce.frame_control = mib.frame_control;
  nonce.product_id = mib.product_id;
  nonce.random_number = mib.random_number;

  const uint8_t *iv = reinterpret_cast<const uint8_t *>(&nonce);
  const size_t iv_len = sizeof(nonce);
  uint8_t result[sizeof(RawBLEObject)] = {};

  // CCM* star: no authentication tag, decrypt via AES-CTR.
  bool ret = ccm_star_decrypt(key, iv, iv_len, data, size, result);

  if (!ret) {
    MIOT_LOGW(TAG, "ccm_star_decrypt failed", mib.mac_address);
    char hex_buf[format_hex_pretty_size(sizeof(bindkey_t))];
    format_hex_pretty_to(hex_buf, sizeof(hex_buf), key, sizeof(bindkey_t));
    ESP_LOGW(TAG, " key: %s", hex_buf);
    char iv_buf[format_hex_pretty_size(sizeof(nonce))];
    format_hex_pretty_to(iv_buf, sizeof(iv_buf), iv, iv_len);
    ESP_LOGW(TAG, " iv: %s", iv_buf);
    char data_buf[format_hex_pretty_size(sizeof(RawBLEObject))];
    format_hex_pretty_to(data_buf, sizeof(data_buf), data, size);
    ESP_LOGW(TAG, " data: %s", data_buf);
    return false;
  }

  auto obj = reinterpret_cast<RawBLEObject *>(result);
  if (obj->data_len > size - sizeof(obj->data_len)) {
    MIOT_LOGW(TAG, "decrypt_mibeacon23 failed", mib.mac_address);
    return false;
  }

  mib.object = BLEObject(obj);
  return true;
}

bool decrypt_mibeacon(MiBeacon &mib, const uint8_t *bindkey) {
  if (mib.frame_control.version > 3) {
    return decrypt_mibeacon45(mib, bindkey);
  }
  return decrypt_mibeacon23(mib, bindkey);
}

}  // namespace miot
}  // namespace esphome
