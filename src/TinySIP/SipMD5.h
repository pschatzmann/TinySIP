#pragma once
// Minimal MD5 (RFC 1321). Needed for SIP digest authentication (RFC 2617/3261).

#include <stddef.h>
#include <Arduino.h>
#include <stdint.h>
#include <string.h>

namespace tinysip {

/**
 * @brief MD5 message digest (RFC 1321), used by digest authentication.
 *
 * Call reset(), add the data with update(), then finish() writes the 16 bytes;
 * hexDigest() gives the text form.
 */
class SipMD5 {
 public:
  /// Starts a new digest.
  SipMD5() { reset(); }

  /// Starts a new digest, discarding the data added so far.
  void reset() {
    state[0] = 0x67452301;
    state[1] = 0xefcdab89;
    state[2] = 0x98badcfe;
    state[3] = 0x10325476;
    bitCount = 0;
    bufLen = 0;
  }

  /// Adds len bytes to the digest.
  void update(const uint8_t* data, size_t len) {
    bitCount += (uint64_t)len * 8;
    while (len > 0) {
      size_t n = 64 - bufLen;
      if (n > len) n = len;
      memcpy(buf + bufLen, data, n);
      bufLen += n;
      data += n;
      len -= n;
      if (bufLen == 64) {
        transform(buf);
        bufLen = 0;
      }
    }
  }

  /// Writes the 16 byte digest.
  void finish(uint8_t digest[16]) {
    uint64_t bits = bitCount;
    uint8_t pad = 0x80;
    update(&pad, 1);
    uint8_t zero = 0;
    while (bufLen != 56) update(&zero, 1);
    uint8_t lenBytes[8];
    for (int i = 0; i < 8; i++) lenBytes[i] = (uint8_t)(bits >> (8 * i));
    update(lenBytes, 8);
    for (int i = 0; i < 4; i++) {
      for (int j = 0; j < 4; j++) {
        digest[i * 4 + j] = (uint8_t)(state[i] >> (8 * j));
      }
    }
  }

  /// MD5 of s as 32 lower case hex characters
  static String hexDigest(const String& s) {
    SipMD5 md5;
    md5.update((const uint8_t*)s.c_str(), s.length());
    uint8_t d[16];
    md5.finish(d);
    static const char* hexChars = "0123456789abcdef";
    String out;
    for (int i = 0; i < 16; i++) {
      out += hexChars[d[i] >> 4];
      out += hexChars[d[i] & 0xF];
    }
    return out;
  }

 private:
  static uint32_t rotl(uint32_t x, int c) { return (x << c) | (x >> (32 - c)); }

  void transform(const uint8_t block[64]) {
    static const uint32_t K[64] = {
        0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a,
        0xa8304613, 0xfd469501, 0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be,
        0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821, 0xf61e2562, 0xc040b340,
        0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
        0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8,
        0x676f02d9, 0x8d2a4c8a, 0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c,
        0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70, 0x289b7ec6, 0xeaa127fa,
        0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
        0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92,
        0xffeff47d, 0x85845dd1, 0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1,
        0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391};
    static const uint8_t S[4][4] = {{7, 12, 17, 22}, {5, 9, 14, 20}, {4, 11, 16, 23}, {6, 10, 15, 21}};

    uint32_t M[16];
    for (int i = 0; i < 16; i++) {
      M[i] = (uint32_t)block[i * 4] | ((uint32_t)block[i * 4 + 1] << 8) |
             ((uint32_t)block[i * 4 + 2] << 16) | ((uint32_t)block[i * 4 + 3] << 24);
    }

    uint32_t A = state[0], B = state[1], C = state[2], D = state[3];
    for (int i = 0; i < 64; i++) {
      uint32_t F;
      int g;
      int round = i / 16;
      if (round == 0) {
        F = (B & C) | (~B & D);
        g = i;
      } else if (round == 1) {
        F = (D & B) | (~D & C);
        g = (5 * i + 1) % 16;
      } else if (round == 2) {
        F = B ^ C ^ D;
        g = (3 * i + 5) % 16;
      } else {
        F = C ^ (B | ~D);
        g = (7 * i) % 16;
      }
      F = F + A + K[i] + M[g];
      A = D;
      D = C;
      C = B;
      B = B + rotl(F, S[round][i % 4]);
    }
    state[0] += A;
    state[1] += B;
    state[2] += C;
    state[3] += D;
  }

  uint32_t state[4];
  uint64_t bitCount;
  uint8_t buf[64];
  size_t bufLen;
};

}  // namespace tinysip
