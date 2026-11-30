/**
******************************************************************************
* Xenia : Xbox 360 Emulator Research Project                                 *
******************************************************************************
* Copyright 2022 Ben Vanik. All rights reserved.                             *
* Released under the BSD license - see LICENSE in the root for more details. *
******************************************************************************
*/

#include <algorithm>
#include <bit>
#include <random>
#include <vector>

#include "xenia/kernel/xboxkrnl/xboxkrnl_crypt.h"

#include "xenia/base/logging.h"
#include "xenia/base/platform.h"
#include "xenia/kernel/kernel_state.h"
#include "xenia/kernel/util/shim_utils.h"
#include "xenia/kernel/xboxkrnl/xboxkrnl_private.h"

#include "third_party/crypto/TinySHA1.hpp"
#include "third_party/crypto/des/des.cpp"
#include "third_party/crypto/des/des.h"
#include "third_party/crypto/des/des3.h"
#include "third_party/crypto/des/descbc.h"
#include "third_party/crypto/sha256.cpp"
#include "third_party/crypto/sha256.h"
#include "xenia/kernel/xboxkrnl/xecrypt_rsa.h"

extern "C" {
#include "third_party/FFmpeg/libavutil/md5.h"
#include "third_party/FFmpeg/libavutil/mem.h"
#include "third_party/FFmpeg/libavutil/sha512.h"
#include "third_party/aes_128/aes.h"
}

namespace xe {
namespace kernel {
namespace xboxkrnl {

struct XECRYPT_RC4_STATE {
  uint8_t S[256];  // 0x0
  uint8_t i;       // 0x100
  uint8_t j;       // 0x101
};
static_assert_size(XECRYPT_RC4_STATE, 0x102);

struct XECRYPT_SHA_STATE {
  xe::be<uint32_t> count;     // 0x0
  xe::be<uint32_t> state[5];  // 0x4
  uint8_t buffer[64];         // 0x18
};
static_assert_size(XECRYPT_SHA_STATE, 0x58);

struct XECRYPT_HMACSHA_STATE {
  XECRYPT_SHA_STATE sha_state[2];
};
static_assert_size(XECRYPT_HMACSHA_STATE, 0xB0);

struct XECRYPT_ROTSUM_STATE {
  xe::be<uint64_t> data[4];
};
static_assert_size(XECRYPT_ROTSUM_STATE, 0x20);

// TODO: Size of this struct hasn't been confirmed yet.
struct XECRYPT_SHA256_STATE {
  xe::be<uint32_t> count;     // 0x0
  xe::be<uint32_t> state[8];  // 0x4
  uint8_t buffer[64];         // 0x24
};

// TODO: Size of this struct hasn't been confirmed yet.
struct XECRYPT_SHA512_STATE {
  xe::be<uint32_t> count;     // 0x0
  uint32_t pad;               // 0x4
  xe::be<uint64_t> state[8];  // 0x8
  uint8_t buffer[128];        // 0x48
};

struct SHA512_STATE {
  uint8_t digest_len;
  uint64_t count;
  uint8_t buffer[128];
  uint64_t state[8];
};

struct XECRYPT_MD5_STATE {
  xe::be<uint32_t> count;     // 0x0
  xe::be<uint32_t> state[4];  // 0x4, A to D
  uint8_t buffer[64];         // 0x14
};
static_assert_size(XECRYPT_MD5_STATE, 0x54);

struct MD5_STATE {
  uint64_t len;
  uint8_t block[64];
  uint32_t ABCD[4];
};

struct XECRYPT_RSA {
  xe::be<uint32_t> size;  // size of modulus in 8 byte units
  xe::be<uint32_t> public_exponent;
  xe::be<uint64_t> pad_8;

  // followed by modulus, followed by any private-key data
};
static_assert_size(XECRYPT_RSA, 0x10);

struct XECRYPT_SIG {
  xe::be<uint64_t> aqwPad[0x1C];
  xe::be<uint8_t> one;
  uint8_t salt[0xA];
  uint8_t hash[0x14];
  xe::be<uint8_t> end;
};
static_assert_size(XECRYPT_SIG, 0x100);  // size 256

struct XECRYPT_DES_STATE {
  uint32_t keytab[16][2];
};

struct XECRYPT_DES3_STATE {
  XECRYPT_DES_STATE des_state[3];
};

struct XECRYPT_AES_STATE {
  uint8_t keytabenc[11][4][4];  // 0x0
  uint8_t keytabdec[11][4][4];  // 0xB0
};
static_assert_size(XECRYPT_AES_STATE, 0x160);

// Keys
// TODO: Array of keys we need

// Console Serial Number Key - unimplemented
static constexpr uint8_t key14[] = {'0', '1', '2', '3', '4', '5',
                                    '6', '7', '8', '9', '1', '0'};  // string

// Motherboard serial number key. XeFu builds the original Xbox HD key from it.
static constexpr uint8_t key15[] = {'0', '1', '2', '3', '4', '5',
                                    '6', '7', '8', '9', '1', '0'};

// Retail key 0x19
static constexpr uint8_t key19[] = {0xE1, 0xBC, 0x15, 0x9C, 0x73, 0xB1,
                                    0xEA, 0xE9, 0xAB, 0x31, 0x70, 0xF3,
                                    0xAD, 0x47, 0xEB, 0xF3};

// Devkit key 0x19
static constexpr uint8_t key19_devkit[] = {0xDA, 0xB6, 0x9A, 0xD9, 0x8E, 0x28,
                                           0x76, 0x4F, 0x97, 0x7E, 0xE2, 0x48,
                                           0x7E, 0x4F, 0x3F, 0x68};

const uint8_t* XeKeysGetKeyData(uint32_t idx, bool devkit) {
  if (idx != 0x19) {
    return nullptr;
  }

  return devkit ? key19_devkit : key19;
}

// Pirs Public Key
struct XECRYPT_RSAPUB_2048 {
  XECRYPT_RSA Rsa;
  xe::be<uint64_t> aqwM[0x20];
};
static_assert_size(XECRYPT_RSAPUB_2048, 0x110);

static constexpr uint8_t key39[] = {                 // pirs_retail_public
    0x00, 0x00, 0x00, 0x20,                          // cqw
    0x00, 0x00, 0x00, 0x03,                          // dwPubExp
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,  // qwReserved
    // aqwM
    0xE6, 0x3B, 0x32, 0xB2, 0x8D, 0x9E, 0x9E, 0xE7, 0x9D, 0xFC, 0x5C, 0x72,
    0x41, 0x94, 0x58, 0x47, 0xDE, 0x0D, 0x18, 0x40, 0x72, 0xD6, 0xE3, 0x46,
    0x8E, 0xBA, 0x8E, 0xBC, 0x1A, 0x90, 0xAC, 0x20, 0xBA, 0x03, 0x85, 0xB5,
    0x1A, 0x3E, 0x25, 0xF9, 0xA6, 0x58, 0xEB, 0xB6, 0xA3, 0xC4, 0xA3, 0xEE,
    0xB2, 0xB0, 0xAE, 0x97, 0x69, 0xEB, 0xFE, 0x71, 0xFC, 0x02, 0xAB, 0x77,
    0xBA, 0xC8, 0xE6, 0x74, 0xE6, 0x7C, 0x63, 0x0E, 0xAF, 0x4C, 0xF7, 0xE7,
    0x11, 0x4A, 0x80, 0x24, 0x72, 0x05, 0x7A, 0x63, 0xD0, 0xF8, 0x91, 0x02,
    0xA6, 0xE7, 0x7D, 0x77, 0xC5, 0xA7, 0x9B, 0x08, 0x11, 0x2E, 0xA0, 0x64,
    0x45, 0x60, 0x46, 0xBC, 0x36, 0xE1, 0x17, 0x71, 0xBE, 0x66, 0x49, 0x2F,
    0xAE, 0x20, 0xA4, 0x76, 0x9C, 0x27, 0x51, 0xCF, 0x4B, 0x34, 0x7A, 0x35,
    0xBC, 0xA4, 0xAA, 0x1C, 0x47, 0x4B, 0xF4, 0x97, 0x22, 0x4E, 0x13, 0x24,
    0xD3, 0xC1, 0x57, 0xDF, 0x4D, 0x84, 0xB9, 0x18, 0x97, 0x99, 0xAC, 0x00,
    0xB3, 0x3D, 0x03, 0x25, 0x60, 0xC8, 0x7A, 0x59, 0xFE, 0x48, 0xFF, 0x28,
    0x3D, 0x10, 0xBB, 0x9E, 0x09, 0x06, 0x2A, 0x61, 0x20, 0x2C, 0xF8, 0x72,
    0xEB, 0x87, 0xE6, 0xD1, 0xFB, 0xB3, 0x66, 0xFC, 0x4A, 0x02, 0xAE, 0xD4,
    0xD8, 0x37, 0xCF, 0xA6, 0x32, 0x25, 0x79, 0x36, 0x0E, 0xF4, 0xED, 0x19,
    0xA2, 0x10, 0x27, 0x96, 0x2F, 0x9F, 0xA9, 0x3D, 0xA4, 0x37, 0x30, 0x11,
    0x51, 0x83, 0xBD, 0xF7, 0xC7, 0xE5, 0xCE, 0xAA, 0xEC, 0xDE, 0x48, 0xA0,
    0x84, 0xF7, 0xB0, 0xF6, 0x4B, 0x8E, 0xF0, 0x89, 0xBD, 0x47, 0x7C, 0x90,
    0xDD, 0x88, 0x12, 0x17, 0x40, 0xD2, 0x4E, 0xA6, 0xC6, 0x11, 0x04, 0x1B,
    0x57, 0xA8, 0x68, 0xB4, 0x61, 0xF4, 0x1B, 0xC6, 0x8B, 0xE8, 0xD9, 0x20,
    0xF2, 0x05, 0xE0, 0x70};

const static std::map<uint16_t, std::span<const uint8_t>> key_vault = {
    {0x14, key14},
    {0x15, key15},
    {0x19, key19},
    {0x39, key39},
};

enum X_KEY_INDEX : uint32_t {
  MANUFACTURING_MODE = 0x0,
  ALTERNATE_KEY_VAULT = 0x1,
  RESTRICTED_PRIVILEGES_FLAGS = 0x2,
  RESERVED_BYTE3 = 0x3,
  ODD_FEATURES = 0x4,
  ODD_AUTHTYPE = 0x5,
  RESTRICTED_HVEXT_LOADER = 0x6,
  POLICY_FLASH_SIZE = 0x7,
  POLICY_BUILTIN_USBMU_SIZE = 0x8,
  RESERVED_DWORD4 = 0x9,
  RESTRICTED_PRIVILEGES = 0xA,
  RESERVED_QWORD2 = 0xB,
  RESERVED_QWORD3 = 0xC,
  RESERVED_QWORD4 = 0xD,
  RESERVED_KEY1 = 0xE,
  RESERVED_KEY2 = 0xF,
  RESERVED_KEY3 = 0x10,
  RESERVED_KEY4 = 0x11,
  RESERVED_RANDOM_KEY1 = 0x12,
  RESERVED_RANDOM_KEY2 = 0x13,
  CONSOLE_SERIAL_NUMBER = 0x14,
  MOBO_SERIAL_NUMBER = 0x15,
  GAME_REGION = 0x16,
  CONSOLE_OBFUSCATION_KEY = 0x17,
  KEY_OBFUSCATION_KEY = 0x18,
  ROAMABLE_OBFUSCATION_KEY = 0x19,
  DVD_KEY = 0x1A,
  PRIMARY_ACTIVATION_KEY = 0x1B,
  SECONDARY_ACTIVATION_KEY = 0x1C,
  GLOBAL_DEVICE_2DES_KEY1 = 0x1D,
  GLOBAL_DEVICE_2DES_KEY2 = 0x1E,
  WIRELESS_CONTROLLER_MS_2DES_KEY1 = 0x1F,
  WIRELESS_CONTROLLER_MS_2DES_KEY2 = 0x20,
  WIRED_WEBCAM_MS_2DES_KEY1 = 0x21,
  WIRED_WEBCAM_MS_2DES_KEY2 = 0x22,
  WIRED_CONTROLLER_MS_2DES_KEY1 = 0x23,
  WIRED_CONTROLLER_MS_2DES_KEY2 = 0x24,
  MEMORY_UNIT_MS_2DES_KEY1 = 0x25,
  MEMORY_UNIT_MS_2DES_KEY2 = 0x26,
  OTHER_XSM3_DEVICE_MS_2DES_KEY1 = 0x27,
  OTHER_XSM3_DEVICE_MS_2DES_KEY2 = 0x28,
  WIRELESS_CONTROLLER_3P_2DES_KEY1 = 0x29,
  WIRELESS_CONTROLLER_3P_2DES_KEY2 = 0x2A,
  WIRED_WEBCAM_3P_2DES_KEY1 = 0x2B,
  WIRED_WEBCAM_3P_2DES_KEY2 = 0x2C,
  WIRED_CONTROLLER_3P_2DES_KEY1 = 0x2D,
  WIRED_CONTROLLER_3P_2DES_KEY2 = 0x2E,
  MEMORY_UNIT_3P_2DES_KEY1 = 0x2F,
  MEMORY_UNIT_3P_2DES_KEY2 = 0x30,
  OTHER_XSM3_DEVICE_3P_2DES_KEY1 = 0x31,
  OTHER_XSM3_DEVICE_3P_2DES_KEY2 = 0x32,
  CONSOLE_PRIVATE_KEY = 0x33,
  XEIKA_PRIVATE_KEY = 0x34,
  CARDEA_PRIVATE_KEY = 0x35,
  CONSOLE_CERTIFICATE = 0x36,
  XEIKA_CERTIFICATE = 0x37,
  CARDEA_CERTIFICATE = 0x38,
  MAX_KEY_INDEX = 0x39,
  // constant keys
  CONSTANT_PIRS_KEY = 0x39,
  CONSTANT_ALT_MASTER_KEY = 0x3A,
  CONSTANT_ALT_LIVE_KEY = 0x3B,
  CONSTANT_MASTER_KEY = 0x3C,
  CONSTANT_LIVE_KEY = 0x3D,
  CONSTANT_XB1_GREEN_KEY = 0x3E,
  CONSTANT_SATA_DISK_SECURITY_KEY = 0x3F,
  CONSTANT_DEVICE_REVOCATION_KEY = 0x40,
  CONSTANT_XMACS_KEY = 0x41,
  CONSTANT_REVOCATION_LIST_NONCE = 0x42,
  CONSTANT_CROSS_PLATFORM_SYSLINK_KEY = 0x43,
  // special keys
  SPECIAL_KEY_VAULT_SIGNATURE = 0x44,
  SPECIAL_SECROM_DIGEST = 0x45,
  SPECIAL_SECDATA = 0x46,
  SPECIAL_DVD_FIRMWARE_KEY = 0x47,
  SPECIAL_DEBUG_UNLOCK = 0x48,
  MAX_CONSTANT_INDEX = 0x49,
  // title keys
  TITLE_KEYS_BASE = 0xE0,
  TITLE_KEYS_LIMIT = 0xE8,
  TITLE_KEYS_RESET = 0xF0,
  // secured keys
  SECURED_DATA_BASE = 0x1000,
  SECURED_DATA_LIMIT = 0x2000,
};

// https://github.com/emoose/ExCrypt/blob/master/src/exkeys.cpp#L7
std::map<uint32_t, std::tuple<uint32_t, uint32_t>> X_Key_Properties = {
    {MANUFACTURING_MODE, {0x8, 0x1}},
    {ALTERNATE_KEY_VAULT, {0x9, 0x1}},
    {RESTRICTED_PRIVILEGES_FLAGS, {0xA, 0x1}},
    {RESERVED_BYTE3, {0xB, 0x1}},
    {ODD_FEATURES, {0xC, 0x2}},
    {ODD_AUTHTYPE, {0xE, 0x2}},
    {RESTRICTED_HVEXT_LOADER, {0x10, 0x4}},
    {POLICY_FLASH_SIZE, {0x14, 0x4}},
    {POLICY_BUILTIN_USBMU_SIZE, {0x18, 0x4}},
    {RESERVED_DWORD4, {0x1C, 0x4}},
    {RESTRICTED_PRIVILEGES, {0x20, 0x8}},
    {RESERVED_QWORD2, {0x28, 0x8}},
    {RESERVED_QWORD3, {0x30, 0x8}},
    {RESERVED_QWORD4, {0x38, 0x8}},
    {RESERVED_KEY1, {0x40, 0x10}},
    {RESERVED_KEY2, {0x50, 0x10}},
    {RESERVED_KEY3, {0x60, 0x10}},
    {RESERVED_KEY4, {0x70, 0x10}},
    {RESERVED_RANDOM_KEY1, {0x80, 0x10}},
    {RESERVED_RANDOM_KEY2, {0x90, 0x10}},
    {CONSOLE_SERIAL_NUMBER, {0xA0, 0xC}},
    {MOBO_SERIAL_NUMBER, {0xAC, 0xC}},
    {GAME_REGION, {0xB8, 0x2}},
    // 6 bytes padding
    {CONSOLE_OBFUSCATION_KEY, {0xC0, 0x10}},
    {KEY_OBFUSCATION_KEY, {0xD0, 0x10}},
    {ROAMABLE_OBFUSCATION_KEY, {0xE0, 0x10}},
    {DVD_KEY, {0xF0, 0x10}},
    {PRIMARY_ACTIVATION_KEY, {0x100, 0x18}},
    {SECONDARY_ACTIVATION_KEY, {0x118, 0x10}},
    {GLOBAL_DEVICE_2DES_KEY1, {0x128, 0x10}},
    {GLOBAL_DEVICE_2DES_KEY2, {0x138, 0x10}},
    {WIRELESS_CONTROLLER_MS_2DES_KEY1, {0x148, 0x10}},
    {WIRELESS_CONTROLLER_MS_2DES_KEY2, {0x158, 0x10}},
    {WIRED_WEBCAM_MS_2DES_KEY1, {0x168, 0x10}},
    {WIRED_WEBCAM_MS_2DES_KEY2, {0x178, 0x10}},
    {WIRED_CONTROLLER_MS_2DES_KEY1, {0x188, 0x10}},
    {WIRED_CONTROLLER_MS_2DES_KEY2, {0x198, 0x10}},
    {MEMORY_UNIT_MS_2DES_KEY1, {0x1A8, 0x10}},
    {MEMORY_UNIT_MS_2DES_KEY2, {0x1B8, 0x10}},
    {OTHER_XSM3_DEVICE_MS_2DES_KEY1, {0x1C8, 0x10}},
    {OTHER_XSM3_DEVICE_MS_2DES_KEY2, {0x1D8, 0x10}},
    {WIRELESS_CONTROLLER_3P_2DES_KEY1, {0x1E8, 0x10}},
    {WIRELESS_CONTROLLER_3P_2DES_KEY2, {0x1F8, 0x10}},
    {WIRED_WEBCAM_3P_2DES_KEY1, {0x208, 0x10}},
    {WIRED_WEBCAM_3P_2DES_KEY2, {0x218, 0x10}},
    {WIRED_CONTROLLER_3P_2DES_KEY1, {0x228, 0x10}},
    {WIRED_CONTROLLER_3P_2DES_KEY2, {0x238, 0x10}},
    {MEMORY_UNIT_3P_2DES_KEY1, {0x248, 0x10}},
    {MEMORY_UNIT_3P_2DES_KEY2, {0x258, 0x10}},
    {OTHER_XSM3_DEVICE_3P_2DES_KEY1, {0x268, 0x10}},
    {OTHER_XSM3_DEVICE_3P_2DES_KEY2, {0x278, 0x10}},
    {CONSOLE_PRIVATE_KEY, {0x288, 0x1D0}},
    {XEIKA_PRIVATE_KEY, {0x458, 0x390}},
    {CARDEA_PRIVATE_KEY, {0x7E8, 0x1D0}},
    {CONSOLE_CERTIFICATE, {0x9B8, 0x1A8}},
    {XEIKA_CERTIFICATE, {0xB60, 0x1288}},
    {SPECIAL_KEY_VAULT_SIGNATURE, {0x1DF8, 0x100}},
    {CARDEA_CERTIFICATE, {0x1EE8, 0x2108}},
};

static const uint8_t xe_key_obfuscation_key[16] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};

#pragma pack(push, 1)
struct XE_CONSOLE_ID {
  union {
    struct {
      uint8_t RefurbBits : 4;
      uint8_t ManufactureMonth : 4;
      uint32_t ManufactureYear : 4;
      uint32_t MacIndex3 : 8;
      uint32_t MacIndex4 : 8;
      uint32_t MacIndex5 : 8;
      uint32_t Crc : 4;
    };
    uint8_t Data[5];
  };
};
#pragma pack(pop)

struct X_CONSOLE_PUBLIC_KEY {
  uint8_t public_exponent[0x4];  // 0x0 sz:0x4
  uint8_t modulus[0x80];         // 0x4 sz:0x80
};  // size 132
static_assert_size(X_CONSOLE_PUBLIC_KEY, 0x84);

enum XConsoleType : uint32_t {
  Invalid = 0,
  Devkit = 1,
  Retail = 2,
  Testkit = 0x40000001,
  RecoveredDevkit = 0x80000001,
  Pre1888Devkit = 0x80000002
};

struct XE_CONSOLE_CERTIFICATE {
  xe::be<uint16_t> cert_size;               // 0x0 sz:0x2
  XE_CONSOLE_ID console_id;                 // 0x2 sz:0x5
  uint8_t console_part_number[11];          // 0x7 sz:0xB
  uint8_t reserved[4];                      // 0x12 sz:0x4
  xe::be<uint16_t> privileges;              // 0x16 sz:0x2
  xe::be<XConsoleType> console_type;        // 0x18 sz:0x4
  uint8_t manufacture_date[8];              // 0x1C sz:0x8
  X_CONSOLE_PUBLIC_KEY console_public_key;  // 0x24 sz:0x84
  XECRYPT_SIG signature;                    // 0xA8 sz:0x100
};  // size 424
static_assert_size(XE_CONSOLE_CERTIFICATE, 0x1A8);

struct XE_CONSOLE_SIGNATURE {
  XE_CONSOLE_CERTIFICATE console_certificate;
  uint8_t signature[0x80];
};
static_assert_size(XE_CONSOLE_SIGNATURE, 0x228);

void XeCryptRc4Key_entry(pointer_t<XECRYPT_RC4_STATE> rc4_ctx, lpvoid_t key,
                         dword_t key_size) {
  // Setup RC4 state
  rc4_ctx->i = rc4_ctx->j = 0;
  for (uint32_t x = 0; x < 0x100; x++) {
    rc4_ctx->S[x] = (uint8_t)x;
  }

  uint32_t idx = 0;
  for (uint32_t x = 0; x < 0x100; x++) {
    idx = (idx + rc4_ctx->S[x] + key[x % key_size]) % 0x100;
    uint8_t temp = rc4_ctx->S[idx];
    rc4_ctx->S[idx] = rc4_ctx->S[x];
    rc4_ctx->S[x] = temp;
  }
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptRc4Key, kNone, kImplemented);

void XeCryptRc4Ecb_entry(pointer_t<XECRYPT_RC4_STATE> rc4_ctx, lpvoid_t data,
                         dword_t size) {
  // Crypt data
  for (uint32_t idx = 0; idx < size; idx++) {
    rc4_ctx->i = (rc4_ctx->i + 1) % 0x100;
    rc4_ctx->j = (rc4_ctx->j + rc4_ctx->S[rc4_ctx->i]) % 0x100;
    uint8_t temp = rc4_ctx->S[rc4_ctx->i];
    rc4_ctx->S[rc4_ctx->i] = rc4_ctx->S[rc4_ctx->j];
    rc4_ctx->S[rc4_ctx->j] = temp;

    uint8_t a = data[idx];
    uint8_t b =
        rc4_ctx->S[(rc4_ctx->S[rc4_ctx->i] + rc4_ctx->S[rc4_ctx->j]) % 0x100];
    data[idx] = (uint8_t)(a ^ b);
  }
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptRc4Ecb, kNone, kImplemented);

void XeCryptRc4_entry(lpvoid_t key, dword_t key_size, lpvoid_t data,
                      dword_t size) {
  XECRYPT_RC4_STATE rc4_ctx;
  XeCryptRc4Key_entry(&rc4_ctx, key, key_size);
  XeCryptRc4Ecb_entry(&rc4_ctx, data, size);
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptRc4, kNone, kImplemented);

void InitSha1(sha1::SHA1* sha, const XECRYPT_SHA_STATE* state) {
  uint32_t digest[5];
  std::ranges::copy(state->state, digest);

  sha->init(digest, state->buffer, state->count);
}

void StoreSha1(const sha1::SHA1* sha, XECRYPT_SHA_STATE* state) {
  std::copy_n(sha->getDigest(), xe::countof(state->state), state->state);

  state->count = static_cast<uint32_t>(sha->getByteCount());
  std::copy_n(sha->getBlock(), sha->getBlockByteIndex(), state->buffer);
}

void XeCryptShaInit_entry(pointer_t<XECRYPT_SHA_STATE> sha_state) {
  sha_state.Zero();

  sha_state->state[0] = 0x67452301;
  sha_state->state[1] = 0xEFCDAB89;
  sha_state->state[2] = 0x98BADCFE;
  sha_state->state[3] = 0x10325476;
  sha_state->state[4] = 0xC3D2E1F0;
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptShaInit, kNone, kImplemented);

void XeCryptShaUpdate_entry(pointer_t<XECRYPT_SHA_STATE> sha_state,
                            lpvoid_t input, dword_t input_size) {
  sha1::SHA1 sha;
  InitSha1(&sha, sha_state);

  sha.processBytes(input, input_size);

  StoreSha1(&sha, sha_state);
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptShaUpdate, kNone, kImplemented);

void XeCryptShaFinal_entry(pointer_t<XECRYPT_SHA_STATE> sha_state,
                           pointer_t<uint8_t> out, dword_t out_size) {
  sha1::SHA1 sha;
  InitSha1(&sha, sha_state);

  uint8_t digest[0x14];
  sha.finalize(digest);

  std::copy_n(digest, std::min<size_t>(xe::countof(digest), out_size),
              static_cast<uint8_t*>(out));
  std::copy_n(sha.getDigest(), xe::countof(sha_state->state), sha_state->state);
  // The console pads in place, so the last block it compressed is left in the
  // context buffer, not the message tail. Only shows up when a title finalizes
  // the same context twice and the padding needed a second block, where the
  // tail no longer survives the first call.
  std::copy_n(sha.getBlock(), xe::countof(sha_state->buffer),
              sha_state->buffer);
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptShaFinal, kNone, kImplemented);

void XeCryptSha_entry(lpvoid_t input_1, dword_t input_1_size, lpvoid_t input_2,
                      dword_t input_2_size, lpvoid_t input_3,
                      dword_t input_3_size, lpvoid_t output,
                      dword_t output_size) {
  sha1::SHA1 sha;

  if (input_1 && input_1_size) {
    sha.processBytes(input_1, input_1_size);
  }
  if (input_2 && input_2_size) {
    sha.processBytes(input_2, input_2_size);
  }
  if (input_3 && input_3_size) {
    sha.processBytes(input_3, input_3_size);
  }

  uint8_t digest[0x14];
  sha.finalize(digest);
  std::copy_n(digest, std::min<size_t>(xe::countof(digest), output_size),
              output.as<uint8_t*>());
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptSha, kNone, kImplemented);

void XeCryptHmacShaInit_entry(pointer_t<XECRYPT_HMACSHA_STATE> sha_state_ptr,
                              lpvoid_t key_ptr, dword_t key_size) {
  sha_state_ptr.Zero();

  const uint8_t* key_data_ptr = key_ptr.as<uint8_t*>();
  const uint32_t key_size_ = key_size > 64 ? 64 : key_size.value();

  XeCryptShaInit_entry(sha_state_ptr->sha_state);
  XeCryptShaInit_entry(&sha_state_ptr->sha_state[1]);

  std::array<uint8_t, 64> key_1 = {};
  std::array<uint8_t, 64> key_2 = {};

  std::copy_n(key_data_ptr, key_size_, key_1.begin());
  std::copy_n(key_data_ptr, key_size_, key_2.begin());

  // The pads cover the whole block, not just the key.
  for (size_t i = 0; i < key_1.size(); i++) {
    key_1[i] ^= 0x5C;
    key_2[i] ^= 0x36;
  }

  XeCryptShaUpdate_entry(sha_state_ptr->sha_state, key_2.data(),
                         static_cast<uint32_t>(key_2.size()));
  XeCryptShaUpdate_entry(&sha_state_ptr->sha_state[1], key_1.data(),
                         static_cast<uint32_t>(key_1.size()));
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptHmacShaInit, kNone, kImplemented);

void XeCryptHmacShaUpdate_entry(pointer_t<XECRYPT_HMACSHA_STATE> sha_state_ptr,
                                lpvoid_t input, dword_t input_size) {
  XeCryptShaUpdate_entry(sha_state_ptr->sha_state, input, input_size);
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptHmacShaUpdate, kNone, kImplemented);

void XeCryptHmacShaFinal_entry(pointer_t<XECRYPT_HMACSHA_STATE> sha_state_ptr,
                               pointer_t<uint8_t> out, dword_t out_size) {
  XeCryptShaFinal_entry(sha_state_ptr->sha_state, nullptr, 0);
  XeCryptShaUpdate_entry(&sha_state_ptr->sha_state[1],
                         sha_state_ptr->sha_state->state,
                         sizeof(XECRYPT_SHA_STATE::state));
  XeCryptShaFinal_entry(&sha_state_ptr->sha_state[1], out, out_size);
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptHmacShaFinal, kNone, kImplemented);

void XeCryptMd5_entry(lpvoid_t input_1, dword_t input_1_size, lpvoid_t input_2,
                      dword_t input_2_size, lpvoid_t input_3,
                      dword_t input_3_size, lpvoid_t output,
                      dword_t output_size) {
  AVMD5* md5 = av_md5_alloc();
  av_md5_init(md5);

  if (input_1 && input_1_size) {
    av_md5_update(md5, input_1, input_1_size);
  }

  if (input_2 && input_2_size) {
    av_md5_update(md5, input_2, input_2_size);
  }

  if (input_3 && input_3_size) {
    av_md5_update(md5, input_3, input_3_size);
  }

  uint8_t digest[16];
  av_md5_final(md5, digest);
  av_free(md5);

  std::copy_n(digest, std::min<size_t>(xe::countof(digest), output_size),
              output.as<uint8_t*>());
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptMd5, kNone, kImplemented);

void XeCryptSha256Init_entry(pointer_t<XECRYPT_SHA256_STATE> sha_state) {
  sha_state.Zero();

  sha_state->state[0] = 0x6a09e667;
  sha_state->state[1] = 0xbb67ae85;
  sha_state->state[2] = 0x3c6ef372;
  sha_state->state[3] = 0xa54ff53a;
  sha_state->state[4] = 0x510e527f;
  sha_state->state[5] = 0x9b05688c;
  sha_state->state[6] = 0x1f83d9ab;
  sha_state->state[7] = 0x5be0cd19;
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptSha256Init, kNone, kImplemented);

// The SHA-256 and SHA-512 Finals pad the context in place with a 32-bit bit
// count and leave the count alone, so the state words end up as the hash. The
// last block compressed stays in the buffer, not the message tail, which only
// shows when a title finalizes the same context twice after the padding needed
// a second block.
template <size_t kBlockSize, typename Update>
void PadShaInPlace(uint32_t count, Update&& update) {
  constexpr size_t kLengthSize = kBlockSize / 8;
  constexpr size_t kLengthStart = kBlockSize - kLengthSize;
  const size_t used = count % kBlockSize;
  const size_t length_offset =
      (used < kLengthStart ? kLengthStart : kLengthStart + kBlockSize) - used;

  uint8_t padding[kBlockSize + kLengthSize] = {0x80};
  xe::store_and_swap<uint32_t>(
      padding + length_offset + kLengthSize - sizeof(uint32_t), count << 3);

  update(padding, length_offset);
  // Fed on its own, the length always completes the block in the buffer.
  // Together with the padding, a block that starts empty would be compressed
  // straight from the padding and never reach the buffer.
  update(padding + length_offset, kLengthSize);
}

void LoadSha256(sha256::SHA256* sha, const XECRYPT_SHA256_STATE* state) {
  std::ranges::copy(state->state, sha->getHashValues());
  std::ranges::copy(state->buffer, sha->getBuffer());
  sha->setTotalSize(state->count);
}

void StoreSha256(sha256::SHA256* sha, XECRYPT_SHA256_STATE* state) {
  std::copy_n(sha->getHashValues(), xe::countof(state->state), state->state);
  std::copy_n(sha->getBuffer(), xe::countof(state->buffer), state->buffer);
  state->count = static_cast<uint32_t>(sha->getTotalSize());
}

void XeCryptSha256Update_entry(pointer_t<XECRYPT_SHA256_STATE> sha_state,
                               lpvoid_t input, dword_t input_size) {
  sha256::SHA256 sha;
  LoadSha256(&sha, sha_state);

  sha.add(input, input_size);

  StoreSha256(&sha, sha_state);
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptSha256Update, kNone, kImplemented);

void XeCryptSha256Final_entry(pointer_t<XECRYPT_SHA256_STATE> sha_state,
                              pointer_t<uint8_t> out, dword_t out_size) {
  const uint32_t count = sha_state->count;
  sha256::SHA256 sha;
  LoadSha256(&sha, sha_state);

  PadShaInPlace<sha256::SHA256::BlockSize>(
      count, [&](const uint8_t* data, size_t size) { sha.add(data, size); });

  StoreSha256(&sha, sha_state);
  sha_state->count = count;

  // The state words are big-endian, so their bytes are the digest.
  std::copy_n(reinterpret_cast<const uint8_t*>(sha_state->state),
              std::min<size_t>(sizeof(sha_state->state), out_size),
              static_cast<uint8_t*>(out));
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptSha256Final, kNone, kImplemented);

void XeCryptSha256_entry(lpvoid_t input_1, dword_t input_1_size,
                         lpvoid_t input_2, dword_t input_2_size,
                         lpvoid_t input_3, dword_t input_3_size,
                         lpvoid_t output, dword_t output_size) {
  sha256::SHA256 sha;

  if (input_1 && input_1_size) {
    sha.add(input_1, input_1_size);
  }
  if (input_2 && input_2_size) {
    sha.add(input_2, input_2_size);
  }
  if (input_3 && input_3_size) {
    sha.add(input_3, input_3_size);
  }

  uint8_t hash[32];
  sha.getHash(hash);
  std::copy_n(hash, std::min<size_t>(xe::countof(hash), output_size),
              output.as<uint8_t*>());
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptSha256, kNone, kImplemented);

void XeCryptSha512Init_entry(pointer_t<XECRYPT_SHA512_STATE> sha_state) {
  sha_state.Zero();

  sha_state->state[0] = 0x6a09e667f3bcc908;
  sha_state->state[1] = 0xbb67ae8584caa73b;
  sha_state->state[2] = 0x3c6ef372fe94f82b;
  sha_state->state[3] = 0xa54ff53a5f1d36f1;
  sha_state->state[4] = 0x510e527fade682d1;
  sha_state->state[5] = 0x9b05688c2b3e6c1f;
  sha_state->state[6] = 0x1f83d9abfb41bd6b;
  sha_state->state[7] = 0x5be0cd19137e2179;
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptSha512Init, kNone, kImplemented);

// AVSHA512 is opaque in the header, so the context goes through SHA512_STATE,
// which mirrors its layout.
AVSHA512* LoadSha512(const XECRYPT_SHA512_STATE* state) {
  AVSHA512* sha = av_sha512_alloc();
  av_sha512_init(sha, 512);

  SHA512_STATE* sha2 = reinterpret_cast<SHA512_STATE*>(sha);
  std::ranges::copy(state->state, sha2->state);
  std::ranges::copy(state->buffer, sha2->buffer);
  sha2->count = state->count;
  return sha;
}

// Copies the context back to the guest and frees it.
void StoreSha512(AVSHA512* sha, XECRYPT_SHA512_STATE* state) {
  const SHA512_STATE* sha2 = reinterpret_cast<const SHA512_STATE*>(sha);
  std::copy_n(sha2->state, xe::countof(state->state), state->state);
  std::copy_n(sha2->buffer, xe::countof(state->buffer), state->buffer);
  state->count = static_cast<uint32_t>(sha2->count);
  av_free(sha);
}

void XeCryptSha512Update_entry(pointer_t<XECRYPT_SHA512_STATE> sha_state,
                               lpvoid_t input, dword_t input_size) {
  AVSHA512* sha = LoadSha512(sha_state);

  av_sha512_update(sha, input, input_size);

  StoreSha512(sha, sha_state);
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptSha512Update, kNone, kImplemented);

void XeCryptSha512Final_entry(pointer_t<XECRYPT_SHA512_STATE> sha_state,
                              pointer_t<uint8_t> out, dword_t out_size) {
  const uint32_t count = sha_state->count;
  AVSHA512* sha = LoadSha512(sha_state);

  PadShaInPlace<128>(count, [&](const uint8_t* data, size_t size) {
    av_sha512_update(sha, data, size);
  });

  StoreSha512(sha, sha_state);
  sha_state->count = count;

  // The state words are big-endian, so their bytes are the digest.
  std::copy_n(reinterpret_cast<const uint8_t*>(sha_state->state),
              std::min<size_t>(sizeof(sha_state->state), out_size),
              static_cast<uint8_t*>(out));
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptSha512Final, kNone, kImplemented);

void XeCryptMd5Init_entry(pointer_t<XECRYPT_MD5_STATE> md5_state) {
  md5_state.Zero();

  md5_state->state[0] = 0x67452301;
  md5_state->state[1] = 0xefcdab89;
  md5_state->state[2] = 0x98badcfe;
  md5_state->state[3] = 0x10325476;
}

// FFmpeg keeps the state words from D to A.
static void LoadMd5(AVMD5* md5, const XECRYPT_MD5_STATE* md5_state) {
  MD5_STATE* internal = reinterpret_cast<MD5_STATE*>(md5);
  std::ranges::reverse_copy(md5_state->state, internal->ABCD);
  std::ranges::copy(md5_state->buffer, internal->block);
  internal->len = md5_state->count;
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptMd5Init, kNone, kImplemented);

void XeCryptMd5Update_entry(pointer_t<XECRYPT_MD5_STATE> md5_state,
                            lpvoid_t input, dword_t input_size) {
  AVMD5* md5 = av_md5_alloc();
  LoadMd5(md5, md5_state);

  av_md5_update(md5, input, input_size);

  const MD5_STATE* internal = reinterpret_cast<const MD5_STATE*>(md5);
  std::ranges::reverse_copy(internal->ABCD, md5_state->state);
  std::ranges::copy(internal->block, md5_state->buffer);
  md5_state->count = static_cast<uint32_t>(internal->len);

  av_free(md5);
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptMd5Update, kNone, kImplemented);

void XeCryptMd5Final_entry(pointer_t<XECRYPT_MD5_STATE> md5_state,
                           pointer_t<uint8_t> out, dword_t out_size) {
  AVMD5* md5 = av_md5_alloc();
  LoadMd5(md5, md5_state);

  uint8_t hash[16];
  av_md5_final(md5, hash);
  av_free(md5);

  std::copy_n(hash, std::min<size_t>(xe::countof(hash), out_size),
              static_cast<uint8_t*>(out));
  // The digest is left in the state words.
  std::ranges::copy(hash, reinterpret_cast<uint8_t*>(md5_state->state));
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptMd5Final, kNone, kImplemented);

// Byteswaps each 8 bytes
void XeCryptBnQw_SwapDwQwLeBe_entry(pointer_t<uint64_t> qw_inp,
                                    pointer_t<uint64_t> qw_out, dword_t size) {
  xe::copy_and_swap<uint64_t>(qw_out, qw_inp, size);
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptBnQw_SwapDwQwLeBe, kNone, kImplemented);

void XeCryptBnQw_Copy_entry(lpqword_t source, lpqword_t dest,
                            dword_t num_qwords) {
  std::memmove(dest, source, 8 * num_qwords);
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptBnQw_Copy, kNone, kImplemented);

dword_result_t XeCryptBnQwNeRsaPubCrypt_entry(pointer_t<uint64_t> qw_a,
                                              pointer_t<uint64_t> qw_b,
                                              pointer_t<XECRYPT_RSA> rsa) {
  uint32_t num_qwords = rsa->size;
  uint32_t exponent = rsa->public_exponent;
  const uint8_t* input_bytes = reinterpret_cast<const uint8_t*>(&qw_a[0]);
  uint8_t* output_bytes = reinterpret_cast<uint8_t*>(&qw_b[0]);
  const uint8_t* mod_bytes =
      reinterpret_cast<const uint8_t*>(&rsa[1]);  // modulus follows header

  return XeCryptBnQwNeRsaPubCrypt(input_bytes, output_bytes, mod_bytes,
                                  num_qwords, exponent);
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptBnQwNeRsaPubCrypt, kNone, kImplemented);

// Builds the signature block that XeCryptBnQwBeSigVerify compares against, as a
// XeCryptBnQwNe number. Based on ExCrypt (github.com/emoose/ExCrypt).
void XeCryptBnQwBeSigFormat_entry(pointer_t<XECRYPT_SIG> sig, lpvoid_t hash,
                                  lpvoid_t salt) {
  // Built as a big-endian number: zero padding, 1, the salt, a hash of the
  // inputs, then 0xBC
  uint8_t block[sizeof(XECRYPT_SIG)] = {};
  block[0xE0] = 1;
  std::memcpy(&block[0xE1], salt, 0xA);
  block[0xFF] = 0xBC;

  XeCryptSha_entry(block, 8, hash, 0x14, salt, 0xA, &block[0xEB], 0x14);

  // Everything before the hash is encrypted with it
  XeCryptRc4_entry(&block[0xEB], 0x14, block, 0xEB);
  block[0] &= 0x7F;

  // Reverse the qword order
  uint8_t* out = reinterpret_cast<uint8_t*>(sig.host_address());
  for (size_t i = 0; i < sizeof(block) / 8; i++) {
    std::memcpy(out + i * 8, block + sizeof(block) - (i + 1) * 8, 8);
  }
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptBnQwBeSigFormat, kNone, kImplemented);

dword_result_t XeCryptBnQwBeSigVerify_entry(pointer_t<XECRYPT_SIG> sig,
                                            lpvoid_t hash, lpstring_t salt,
                                            pointer_t<XECRYPT_RSA> rsa) {
  // hash from XeCryptRotSumSha
  // known salts are "XBOX360SVC", "XBOX360XTT", "TDBXBOX36O"
  return true;
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptBnQwBeSigVerify, kNone, kStub);

qword_result_t XeCryptBnQwNeModInv_entry(qword_t input) {
  uint64_t intermediate = input;
  // Compute the 2-adic of qw such that: result = -1 + input^2
  uint64_t result = (intermediate * 3) ^ 2;
  intermediate = 1 - (result * intermediate);

  // Raise it to another 32 such that: result = -1 + input^64
  for (uint32_t i = 5; i < 32; i <<= 1) {
    result = result * (intermediate + 1);
    intermediate = intermediate * intermediate;
  }

  // Done
  result = result * (intermediate + 1);
  return result;
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptBnQwNeModInv, kNone, kImplemented);

// Montgomery multiplication: out = a * b / 2^(64 * size) mod modulus, where
// inverse is modulus[0]^-1 mod 2^64 from XeCryptBnQwNeModInv. Like the kernel,
// this keeps the sums of a * b and m * modulus apart and subtracts them at the
// end, adding the modulus back unless the first sum is larger.
void XeCryptBnQwNeModMul_entry(lpqword_t qw_a, lpqword_t qw_b, lpqword_t qw_out,
                               qword_t inverse, lpqword_t modulus,
                               dword_t size) {
  using xecrypt::bignum::u128;
  using xecrypt::bignum::u128_add;
  using xecrypt::bignum::u128_from;
  using xecrypt::bignum::u128_mul64;

  const uint32_t n = size;
  if (!n) {
    return;
  }

  std::vector<uint64_t> ab(n), mn(n);
  for (uint32_t i = 0; i < n; i++) {
    uint64_t b = qw_b[i];
    // Makes the low qwords of both sums equal, so they drop out of the shift
    uint64_t m = (ab[0] - mn[0] + b * uint64_t(qw_a[0])) * uint64_t(inverse);

    uint64_t ab_carry = 0;
    uint64_t mn_carry = 0;
    for (uint32_t j = 0; j < n; j++) {
      u128 t = u128_add(u128_add(u128_mul64(b, qw_a[j]), ab[j]), ab_carry);
      u128 u = u128_add(u128_add(u128_mul64(m, modulus[j]), mn[j]), mn_carry);
      if (j) {
        ab[j - 1] = t.lo;
        mn[j - 1] = u.lo;
      }
      ab_carry = t.hi;
      mn_carry = u.hi;
    }
    ab[n - 1] = ab_carry;
    mn[n - 1] = mn_carry;
  }

  bool greater = false;
  for (uint32_t i = n; i-- > 0;) {
    if (ab[i] != mn[i]) {
      greater = ab[i] > mn[i];
      break;
    }
  }

  // Inputs are only read above, so the output can overlap them
  uint64_t carry = 0;
  uint64_t borrow = 0;
  for (uint32_t i = 0; i < n; i++) {
    u128 sum = u128_add(
        u128_add(u128_from(ab[i]), greater ? 0 : uint64_t(modulus[i])), carry);
    carry = sum.hi;
    uint64_t diff = sum.lo - mn[i];
    uint64_t next_borrow = sum.lo < mn[i] || diff < borrow;
    qw_out[i] = diff - borrow;
    borrow = next_borrow;
  }
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptBnQwNeModMul, kNone, kImplemented);

// Builds a PKCS #1 v1.5 signature block for a SHA-1 hash, stored as a
// little-endian number. format selects the DigestInfo: 0 is the standard
// one, 1 omits the NULL parameters and 2 leaves it out.
// Based on ExCrypt (github.com/emoose/ExCrypt).
static void XeCryptPkcs1Format(const uint8_t* hash, uint32_t format,
                               uint8_t* sig, uint32_t sig_size) {
  // Reversed DigestInfo prefixes, each ending with the 0x00 separator
  static constexpr uint8_t kDigestInfo0[] = {0x14, 0x04, 0x00, 0x05, 0x1A, 0x02,
                                             0x03, 0x0E, 0x2B, 0x05, 0x06, 0x09,
                                             0x30, 0x21, 0x30, 0x00};
  static constexpr uint8_t kDigestInfo1[] = {0x14, 0x04, 0x1A, 0x02, 0x03,
                                             0x0E, 0x2B, 0x05, 0x06, 0x07,
                                             0x30, 0x1F, 0x30, 0x00};

  std::memset(sig, 0xFF, sig_size);

  if (sig_size < 39 || sig_size > 512) {
    return;
  }

  sig[sig_size - 1] = 0;
  sig[sig_size - 2] = 1;
  std::reverse_copy(hash, hash + 0x14, sig);

  switch (format) {
    case 0:
      std::ranges::copy(kDigestInfo0, sig + 0x14);
      break;
    case 1:
      std::ranges::copy(kDigestInfo1, sig + 0x14);
      break;
    case 2:
      sig[0x14] = 0;
      break;
  }
}

void XeCryptBnDwLePkcs1Format_entry(lpvoid_t hash, dword_t format, lpvoid_t sig,
                                    dword_t sig_size) {
  XeCryptPkcs1Format(hash, format, sig, sig_size);
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptBnDwLePkcs1Format, kNone, kImplemented);

dword_result_t XeCryptBnDwLePkcs1Verify_entry(lpvoid_t hash, lpvoid_t sig,
                                              dword_t size) {
  if (size < 39 || size > 512) {
    return false;
  }

  // Byte 0x16 is 0x00 in type 0 and 0x1A in type 1.
  const uint8_t* sig_data = sig.as<const uint8_t*>();
  uint32_t format = 0;
  if (sig_data[0x16] != 0) {
    format = sig_data[0x16] == 0x1A ? 1 : 2;
  }

  std::vector<uint8_t> expected(size);
  XeCryptPkcs1Format(hash, format, expected.data(), size);
  return std::memcmp(expected.data(), sig_data, size) == 0;
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptBnDwLePkcs1Verify, kNone, kImplemented);

void XeCryptRandom_entry(lpvoid_t buf, dword_t buf_size) {
  uint8_t* buf_data = buf.as<uint8_t*>();

  thread_local std::mt19937_64 gen(std::random_device{}());
  std::uniform_int_distribution<uint16_t> dist(
      0, std::numeric_limits<uint8_t>::max());

  std::generate(buf_data, buf_data + buf_size,
                [&]() { return static_cast<uint8_t>(dist(gen)); });
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptRandom, kNone, kImplemented);

void XeCryptDesKey_entry(pointer_t<XECRYPT_DES_STATE> state_ptr,
                         lpqword_t key) {
  DES des(key[0]);

  std::memcpy(state_ptr->keytab, des.get_sub_key(), 128);
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptDesKey, kNone, kImplemented);

void XeCryptDesEcb_entry(pointer_t<XECRYPT_DES_STATE> state_ptr, lpqword_t inp,
                         lpqword_t out, dword_t encrypt) {
  DES des(reinterpret_cast<uint64_t*>(state_ptr->keytab));
  if (encrypt) {
    *out = des.encrypt(*inp);
  } else {
    *out = des.decrypt(*inp);
  }
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptDesEcb, kNone, kImplemented);

void XeCryptDesCbc_entry(pointer_t<XECRYPT_DES_STATE> state_ptr, lpqword_t inp,
                         dword_t inp_size, lpqword_t out, lpqword_t feed,
                         dword_t encrypt) {
  DES des(reinterpret_cast<uint64_t*>(state_ptr->keytab));

  // DES can only do 8-byte chunks at a time!
  assert_true(inp_size % 8 == 0);

  uint64_t last_block = *feed;
  for (uint32_t i = 0; i < inp_size / 8; i++) {
    uint64_t block = inp[i];
    if (encrypt) {
      last_block = des.encrypt(block ^ last_block);
      out[i] = last_block;
    } else {
      out[i] = des.decrypt(block) ^ last_block;
      last_block = block;
    }
  }

  *feed = last_block;
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptDesCbc, kNone, kImplemented);

// Sets bit 0 to make the parity odd
void XeCryptDesParity_entry(lpvoid_t inp, dword_t inp_size, lpvoid_t out_ptr) {
  const uint8_t* in = inp.as<const uint8_t*>();
  uint8_t* out = out_ptr.as<uint8_t*>();

  // DES::set_parity counts the parity bit itself, so compute it from the
  // upper 7 bits only.
  for (uint32_t i = 0; i < inp_size; i++) {
    uint8_t parity = in[i] & 0xFE;
    parity ^= parity >> 4;
    parity ^= parity >> 2;
    parity ^= parity >> 1;

    out[i] = (in[i] & 0xFE) | (~parity & 1);
  }
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptDesParity, kNone, kImplemented);

void XeCryptDes3Key_entry(pointer_t<XECRYPT_DES3_STATE> state_ptr,
                          lpqword_t key) {
  DES3 des3(key[0], key[1], key[2]);
  DES* des = des3.getDES();

  // Store our DES state into the state.
  for (int i = 0; i < 3; i++) {
    std::memcpy(state_ptr->des_state[i].keytab, des[i].get_sub_key(), 128);
  }
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptDes3Key, kNone, kImplemented);

void XeCryptDes3Ecb_entry(pointer_t<XECRYPT_DES3_STATE> state_ptr,
                          lpqword_t inp, lpqword_t out, dword_t encrypt) {
  DES3 des3(reinterpret_cast<ui64*>(state_ptr->des_state[0].keytab),
            reinterpret_cast<ui64*>(state_ptr->des_state[1].keytab),
            reinterpret_cast<ui64*>(state_ptr->des_state[2].keytab));

  if (encrypt) {
    *out = des3.encrypt(*inp);
  } else {
    *out = des3.decrypt(*inp);
  }
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptDes3Ecb, kNone, kImplemented);

void XeCryptDes3Cbc_entry(pointer_t<XECRYPT_DES3_STATE> state_ptr,
                          lpqword_t inp, dword_t inp_size, lpqword_t out,
                          lpqword_t feed, dword_t encrypt) {
  DES3 des3(reinterpret_cast<ui64*>(state_ptr->des_state[0].keytab),
            reinterpret_cast<ui64*>(state_ptr->des_state[1].keytab),
            reinterpret_cast<ui64*>(state_ptr->des_state[2].keytab));

  // DES can only do 8-byte chunks at a time!
  assert_true(inp_size % 8 == 0);

  uint64_t last_block = *feed;
  for (uint32_t i = 0; i < inp_size / 8; i++) {
    uint64_t block = inp[i];
    if (encrypt) {
      last_block = des3.encrypt(block ^ last_block);
      out[i] = last_block;
    } else {
      out[i] = des3.decrypt(block) ^ last_block;
      last_block = block;
    }
  }

  *feed = last_block;
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptDes3Cbc, kNone, kImplemented);

static inline uint8_t xeXeCryptAesMul2(uint8_t a) {
  return (a & 0x80) ? ((a << 1) ^ 0x1B) : (a << 1);
}

void XeCryptAesKey_entry(pointer_t<XECRYPT_AES_STATE> state_ptr, lpvoid_t key) {
  aes_key_schedule_128(key, reinterpret_cast<uint8_t*>(state_ptr->keytabenc));
  // Decryption key schedule not needed by openluopworld/aes_128, but generated
  // to fill the context structure properly.
  // Stored in the same round order as the encryption round keys.
  std::memcpy(state_ptr->keytabdec[0], state_ptr->keytabenc[0], 16);
  // Inverse MixColumns.
  for (uint32_t i = 1; i < 10; ++i) {
    const uint8_t* enc =
        reinterpret_cast<const uint8_t*>(state_ptr->keytabenc[i]);
    uint8_t* dec = reinterpret_cast<uint8_t*>(state_ptr->keytabdec[i]);
    uint8_t t, u, v;
    t = enc[0] ^ enc[1] ^ enc[2] ^ enc[3];
    dec[0] = t ^ enc[0] ^ xeXeCryptAesMul2(enc[0] ^ enc[1]);
    dec[1] = t ^ enc[1] ^ xeXeCryptAesMul2(enc[1] ^ enc[2]);
    dec[2] = t ^ enc[2] ^ xeXeCryptAesMul2(enc[2] ^ enc[3]);
    dec[3] = t ^ enc[3] ^ xeXeCryptAesMul2(enc[3] ^ enc[0]);
    u = xeXeCryptAesMul2(xeXeCryptAesMul2(enc[0] ^ enc[2]));
    v = xeXeCryptAesMul2(xeXeCryptAesMul2(enc[1] ^ enc[3]));
    t = xeXeCryptAesMul2(u ^ v);
    dec[0] ^= t ^ u;
    dec[1] ^= t ^ v;
    dec[2] ^= t ^ u;
    dec[3] ^= t ^ v;
    t = enc[4] ^ enc[5] ^ enc[6] ^ enc[7];
    dec[4] = t ^ enc[4] ^ xeXeCryptAesMul2(enc[4] ^ enc[5]);
    dec[5] = t ^ enc[5] ^ xeXeCryptAesMul2(enc[5] ^ enc[6]);
    dec[6] = t ^ enc[6] ^ xeXeCryptAesMul2(enc[6] ^ enc[7]);
    dec[7] = t ^ enc[7] ^ xeXeCryptAesMul2(enc[7] ^ enc[4]);
    u = xeXeCryptAesMul2(xeXeCryptAesMul2(enc[4] ^ enc[6]));
    v = xeXeCryptAesMul2(xeXeCryptAesMul2(enc[5] ^ enc[7]));
    t = xeXeCryptAesMul2(u ^ v);
    dec[4] ^= t ^ u;
    dec[5] ^= t ^ v;
    dec[6] ^= t ^ u;
    dec[7] ^= t ^ v;
    t = enc[8] ^ enc[9] ^ enc[10] ^ enc[11];
    dec[8] = t ^ enc[8] ^ xeXeCryptAesMul2(enc[8] ^ enc[9]);
    dec[9] = t ^ enc[9] ^ xeXeCryptAesMul2(enc[9] ^ enc[10]);
    dec[10] = t ^ enc[10] ^ xeXeCryptAesMul2(enc[10] ^ enc[11]);
    dec[11] = t ^ enc[11] ^ xeXeCryptAesMul2(enc[11] ^ enc[8]);
    u = xeXeCryptAesMul2(xeXeCryptAesMul2(enc[8] ^ enc[10]));
    v = xeXeCryptAesMul2(xeXeCryptAesMul2(enc[9] ^ enc[11]));
    t = xeXeCryptAesMul2(u ^ v);
    dec[8] ^= t ^ u;
    dec[9] ^= t ^ v;
    dec[10] ^= t ^ u;
    dec[11] ^= t ^ v;
    t = enc[12] ^ enc[13] ^ enc[14] ^ enc[15];
    dec[12] = t ^ enc[12] ^ xeXeCryptAesMul2(enc[12] ^ enc[13]);
    dec[13] = t ^ enc[13] ^ xeXeCryptAesMul2(enc[13] ^ enc[14]);
    dec[14] = t ^ enc[14] ^ xeXeCryptAesMul2(enc[14] ^ enc[15]);
    dec[15] = t ^ enc[15] ^ xeXeCryptAesMul2(enc[15] ^ enc[12]);
    u = xeXeCryptAesMul2(xeXeCryptAesMul2(enc[12] ^ enc[14]));
    v = xeXeCryptAesMul2(xeXeCryptAesMul2(enc[13] ^ enc[15]));
    t = xeXeCryptAesMul2(u ^ v);
    dec[12] ^= t ^ u;
    dec[13] ^= t ^ v;
    dec[14] ^= t ^ u;
    dec[15] ^= t ^ v;
  }
  std::memcpy(state_ptr->keytabdec[10], state_ptr->keytabenc[10], 16);
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptAesKey, kNone, kImplemented);

void XeCryptAesEcb_entry(pointer_t<XECRYPT_AES_STATE> state_ptr,
                         lpvoid_t inp_ptr, lpvoid_t out_ptr, dword_t encrypt) {
  const uint8_t* keytab =
      reinterpret_cast<const uint8_t*>(state_ptr->keytabenc);
  if (encrypt) {
    aes_encrypt_128(keytab, inp_ptr, out_ptr);
  } else {
    aes_decrypt_128(keytab, inp_ptr, out_ptr);
  }
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptAesEcb, kNone, kImplemented);

void XeCryptAesCbc_entry(pointer_t<XECRYPT_AES_STATE> state_ptr,
                         lpvoid_t inp_ptr, dword_t inp_size, lpvoid_t out_ptr,
                         lpvoid_t feed_ptr, dword_t encrypt) {
  const uint8_t* keytab =
      reinterpret_cast<const uint8_t*>(state_ptr->keytabenc);
  const uint8_t* inp = inp_ptr.as<const uint8_t*>();
  uint8_t* out = out_ptr.as<uint8_t*>();
  uint8_t* feed = feed_ptr.as<uint8_t*>();
  // Only whole blocks are processed, a partial last block is left alone.
  const uint32_t size = inp_size & ~15u;
  if (encrypt) {
    for (uint32_t i = 0; i < size; i += 16) {
      for (uint32_t j = 0; j < 16; ++j) {
        feed[j] ^= inp[j];
      }
      aes_encrypt_128(keytab, feed, feed);
      std::memcpy(out, feed, 16);
      inp += 16;
      out += 16;
    }
  } else {
    for (uint32_t i = 0; i < size; i += 16) {
      // In case inp == out.
      uint8_t tmp[16];
      std::memcpy(tmp, inp, 16);
      aes_decrypt_128(keytab, inp, out);
      for (uint32_t j = 0; j < 16; ++j) {
        out[j] ^= feed[j];
      }
      std::memcpy(feed, tmp, 16);
      inp += 16;
      out += 16;
    }
  }
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptAesCbc, kNone, kImplemented);

void XeCryptHmacSha_entry(lpvoid_t key, dword_t key_size_in, lpvoid_t inp_1,
                          dword_t inp_1_size, lpvoid_t inp_2,
                          dword_t inp_2_size, lpvoid_t inp_3,
                          dword_t inp_3_size, lpvoid_t out, dword_t out_size) {
  // XeCryptHmacShaInit uses only the first block of a longer key, as the
  // console does, instead of hashing it.
  XECRYPT_HMACSHA_STATE state;
  XeCryptHmacShaInit_entry(&state, key, key_size_in);
  XeCryptHmacShaUpdate_entry(&state, inp_1, inp_1_size);
  XeCryptHmacShaUpdate_entry(&state, inp_2, inp_2_size);
  XeCryptHmacShaUpdate_entry(&state, inp_3, inp_3_size);
  XeCryptHmacShaFinal_entry(&state, out.as<uint8_t*>(), out_size);
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptHmacSha, kNone, kImplemented);

dword_result_t XeCryptHmacShaVerify_entry(lpvoid_t key, dword_t key_size,
                                          lpvoid_t inp_1, dword_t inp_1_size,
                                          lpvoid_t inp_2, dword_t inp_2_size,
                                          lpvoid_t inp_3, dword_t inp_3_size,
                                          lpvoid_t ver, dword_t ver_size) {
  uint8_t digest[0x14];
  XeCryptHmacSha_entry(key, key_size, inp_1, inp_1_size, inp_2, inp_2_size,
                       inp_3, inp_3_size, digest, sizeof(digest));

  const size_t compare_size = std::min<size_t>(sizeof(digest), ver_size);
  return std::memcmp(digest, ver, compare_size) == 0;
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptHmacShaVerify, kNone, kImplemented);

void XeCryptHmacMd5_entry(lpvoid_t key, dword_t key_size_in, lpvoid_t inp_1,
                          dword_t inp_1_size, lpvoid_t inp_2,
                          dword_t inp_2_size, lpvoid_t inp_3,
                          dword_t inp_3_size, lpvoid_t out, dword_t out_size) {
  uint8_t kpad_i[0x40];
  uint8_t kpad_o[0x40];
  std::memset(kpad_i, 0x36, 0x40);
  std::memset(kpad_o, 0x5C, 0x40);

  // Assumed to truncate long keys like XeCryptHmacSha.
  const uint32_t key_size = std::min<uint32_t>(key_size_in, 0x40);
  const uint8_t* key_data = key.as<const uint8_t*>();
  for (uint32_t i = 0; i < key_size; i++) {
    kpad_i[i] ^= key_data[i];
    kpad_o[i] ^= key_data[i];
  }

  AVMD5* md5 = av_md5_alloc();

  // Inner
  av_md5_init(md5);
  av_md5_update(md5, kpad_i, sizeof(kpad_i));
  if (inp_1 && inp_1_size) {
    av_md5_update(md5, inp_1, inp_1_size);
  }
  if (inp_2 && inp_2_size) {
    av_md5_update(md5, inp_2, inp_2_size);
  }
  if (inp_3 && inp_3_size) {
    av_md5_update(md5, inp_3, inp_3_size);
  }

  uint8_t digest[16];
  av_md5_final(md5, digest);

  // Outer
  av_md5_init(md5);
  av_md5_update(md5, kpad_o, sizeof(kpad_o));
  av_md5_update(md5, digest, sizeof(digest));
  av_md5_final(md5, digest);
  av_free(md5);

  std::copy_n(digest, std::min<size_t>(xe::countof(digest), out_size),
              out.as<uint8_t*>());
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptHmacMd5, kNone, kImplemented);

dword_result_t XeKeysGetKeyProperties_entry(dword_t key) {
  if (X_Key_Properties.contains(key)) {
    auto& key_info = X_Key_Properties.at(key);
    return std::get<1>(key_info);
  }
  XELOGW("Key 0x{:04X} not implemented", static_cast<uint16_t>(key));
  return 0;
}
DECLARE_XBOXKRNL_EXPORT1(XeKeysGetKeyProperties, kNone, kImplemented);

dword_result_t XeKeysGetKey_entry(word_t key, lpvoid_t key_buffer,
                                  lpdword_t key_length) {
  // The console private key can't be read and indices past the key table
  // fail. The exact status codes aren't verified.
  if (key == CONSOLE_PRIVATE_KEY) {
    return X_STATUS_ACCESS_DENIED;
  }

  if (key >= SECURED_DATA_LIMIT) {
    return X_STATUS_INVALID_PARAMETER;
  }

  if (key_vault.contains(key)) {
    std::span<const uint8_t> key_needed = key_vault.at(key);

    // Only a buffer of exactly the key's size is accepted.
    if (*key_length != key_needed.size()) {
      return X_STATUS_BUFFER_TOO_SMALL;
    }

    std::memcpy(key_buffer, key_needed.data(), key_needed.size());
    *key_length = static_cast<uint32_t>(key_needed.size());
  } else {
    XELOGW("Key 0x{:04X} not implemented", static_cast<uint16_t>(key));
  }

  return X_STATUS_SUCCESS;
}
DECLARE_XBOXKRNL_EXPORT1(XeKeysGetKey, kNone, kSketchy);

dword_result_t XeKeysHmacSha_entry(dword_t key_num, lpvoid_t inp_1,
                                   dword_t inp_1_size, lpvoid_t inp_2,
                                   dword_t inp_2_size, lpvoid_t inp_3,
                                   dword_t inp_3_size, lpvoid_t out,
                                   dword_t out_size) {
  const uint8_t* key = nullptr;
  if (key_num == 0x19) {
    key = key19;
  }

  if (key) {
    XeCryptHmacSha_entry((void*)key, 0x10, inp_1, inp_1_size, inp_2, inp_2_size,
                         inp_3, inp_3_size, out, out_size);

    return X_STATUS_SUCCESS;
  }

  return X_STATUS_UNSUCCESSFUL;
}
DECLARE_XBOXKRNL_EXPORT1(XeKeysHmacSha, kNone, kImplemented);

// Adds and subtracts each big-endian qword into a 256-bit rotating checksum.
// Based on ExCrypt (github.com/emoose/ExCrypt).
static void XeCryptRotSum(XECRYPT_ROTSUM_STATE* rotsum, const uint8_t* data,
                          uint32_t size) {
  uint64_t sum[4];
  std::ranges::copy(rotsum->data, sum);

  for (uint32_t i = 0; i < size / 8; i++) {
    const uint64_t value = xe::load_and_swap<uint64_t>(data + i * 8);

    sum[1] += value;
    sum[3] -= value;
    if (sum[1] < value) {
      sum[0]++;
    }
    if (sum[3] > value) {
      sum[2]--;
    }

    sum[1] = std::rotl(sum[1], 29);
    sum[3] = std::rotl(sum[3], 31);
  }

  std::ranges::copy(sum, rotsum->data);
}

void XeCryptRotSumSha_entry(lpvoid_t inp_1, dword_t inp_1_size, lpvoid_t inp_2,
                            dword_t inp_2_size, lpvoid_t out,
                            dword_t out_size) {
  XECRYPT_ROTSUM_STATE rotsum = {};
  XeCryptRotSum(&rotsum, inp_1, inp_1_size);
  XeCryptRotSum(&rotsum, inp_2, inp_2_size);

  XECRYPT_SHA_STATE sha;
  XeCryptShaInit_entry(&sha);

  XeCryptShaUpdate_entry(&sha, &rotsum, sizeof(rotsum));
  XeCryptShaUpdate_entry(&sha, &rotsum, sizeof(rotsum));
  XeCryptShaUpdate_entry(&sha, inp_1, inp_1_size);
  XeCryptShaUpdate_entry(&sha, inp_2, inp_2_size);

  for (auto& value : rotsum.data) {
    value = ~value.get();
  }

  XeCryptShaUpdate_entry(&sha, &rotsum, sizeof(rotsum));
  XeCryptShaUpdate_entry(&sha, &rotsum, sizeof(rotsum));

  XeCryptShaFinal_entry(&sha, out.as<uint8_t*>(), out_size);
}
DECLARE_XBOXKRNL_EXPORT1(XeCryptRotSumSha, kNone, kImplemented);

dword_result_t XeKeysAesCbcUsingKey_entry(lpvoid_t obscured_key,
                                          lpvoid_t inp_ptr, dword_t inp_size,
                                          lpvoid_t out_ptr, lpvoid_t feed_ptr,
                                          dword_t encrypt) {
  uint8_t key[16];

  // Deobscure key
  XECRYPT_AES_STATE aes;
  XeCryptAesKey_entry(&aes, (uint8_t*)xe_key_obfuscation_key);
  XeCryptAesEcb_entry(&aes, obscured_key, key, 0);

  // Run CBC using deobscured key
  XeCryptAesKey_entry(&aes, key);
  XeCryptAesCbc_entry(&aes, inp_ptr, inp_size, out_ptr, feed_ptr, encrypt);

  return X_STATUS_SUCCESS;
}
DECLARE_XBOXKRNL_EXPORT1(XeKeysAesCbcUsingKey, kNone, kImplemented);

dword_result_t XeKeysObscureKey_entry(lpvoid_t input, lpvoid_t output) {
  // Based on HvxKeysObscureKey
  // Seems to encrypt input with per-console KEY_OBFUSCATION_KEY (key 0x18)

  XECRYPT_AES_STATE aes;
  XeCryptAesKey_entry(&aes, (uint8_t*)xe_key_obfuscation_key);
  XeCryptAesEcb_entry(&aes, input, output, 1);

  return X_STATUS_SUCCESS;
}
DECLARE_XBOXKRNL_EXPORT1(XeKeysObscureKey, kNone, kImplemented);

dword_result_t XeKeysHmacShaUsingKey_entry(lpvoid_t obscured_key,
                                           lpvoid_t inp_1, dword_t inp_1_size,
                                           lpvoid_t inp_2, dword_t inp_2_size,
                                           lpvoid_t inp_3, dword_t inp_3_size,
                                           lpvoid_t out, dword_t out_size) {
  if (!obscured_key) {
    return X_STATUS_INVALID_PARAMETER;
  }

  uint8_t key[16];

  // Deobscure key
  XECRYPT_AES_STATE aes;
  XeCryptAesKey_entry(&aes, (uint8_t*)xe_key_obfuscation_key);
  XeCryptAesEcb_entry(&aes, obscured_key, key, 0);

  XeCryptHmacSha_entry(key, 0x10, inp_1, inp_1_size, inp_2, inp_2_size, inp_3,
                       inp_3_size, out, out_size);
  return X_STATUS_SUCCESS;
}
DECLARE_XBOXKRNL_EXPORT1(XeKeysHmacShaUsingKey, kNone, kImplemented);

dword_result_t XeKeysGetConsoleType_entry(lpdword_t type_out) {
  *type_out = Retail;
  return 0;
}
DECLARE_XBOXKRNL_EXPORT1(XeKeysGetConsoleType, kNone, kImplemented);

dword_result_t XeKeysGetConsoleID_entry(pointer_t<XE_CONSOLE_ID> raw_bytes,
                                        lpstring_t hex_string) {
  // We dont care about KV or using official keys
  if (raw_bytes) {
    raw_bytes.Zero();
    raw_bytes->RefurbBits = 0b0011;
    raw_bytes->ManufactureMonth = 0b1001;
    raw_bytes->ManufactureYear = 0b0001;
    raw_bytes->MacIndex3 = 0b01000000;
    raw_bytes->MacIndex4 = 0b01100110;
    raw_bytes->MacIndex5 = 0b01111110;
    raw_bytes->Crc = 0b0000;
  }
  if (hex_string) {
    std::string key = "245149100000";
    std::memcpy(hex_string, key.c_str(), 0xC);
  }
  return X_STATUS_SUCCESS;
}
DECLARE_XBOXKRNL_EXPORT1(XeKeysGetConsoleID, kNone, kImplemented);

dword_result_t XeKeysConsolePrivateKeySign_entry(
    lpvoid_t hash, pointer_t<XE_CONSOLE_CERTIFICATE> output) {
  if (!hash) {
    return false;
  }

  if (!output) {
    return false;
  }

  output.Zero();
  output->console_id.RefurbBits = 0b0011;
  output->console_id.ManufactureMonth = 0b1001;
  output->console_id.ManufactureYear = 0b0001;
  output->console_id.MacIndex3 = 0b01000000;
  output->console_id.MacIndex4 = 0b01100110;
  output->console_id.MacIndex5 = 0b01111110;
  output->console_id.Crc = 0b0000;
  output->console_type = Retail;
  output->manufacture_date[0] = 2;
  output->manufacture_date[1] = 0;
  output->manufacture_date[2] = 0;
  output->manufacture_date[3] = 5;
  output->manufacture_date[4] = 1;
  output->manufacture_date[5] = 1;
  output->manufacture_date[6] = 2;
  output->manufacture_date[7] = 2;
  return true;
}
DECLARE_XBOXKRNL_EXPORT1(XeKeysConsolePrivateKeySign, kNone, kSketchy);

}  // namespace xboxkrnl
}  // namespace kernel
}  // namespace xe

DECLARE_XBOXKRNL_EMPTY_REGISTER_EXPORTS(Crypt);
