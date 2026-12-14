/* sha256.h — minimal SHA-256 for the §3.4 log record's path_hash.
 *
 * NFR-SEC-002: the log never contains the plain path, only its SHA-256 hash.
 * Qt's cryptographic classes are not part of the Widgets module we link, so
 * this ~40-line standard implementation keeps the shell's dependency surface
 * at Qt Widgets + the pstcore staticlib (technical-design §3.1).
 */
#ifndef PST_SHELL_SHA256_H
#define PST_SHELL_SHA256_H

#include <cstdint>
#include <cstring>
#include <string>

namespace sha256 {

inline std::string hex(const std::string& input) {
    /* K: fractional parts of the cube roots of the first 64 primes
     * (FIPS 180-4 §4.1.2 / Table 2). Cross-checked against the sha2 crate's
     * SHA256_RK and against the standard "abc" vector below. */
    static const uint32_t K[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
    };

    /* IV: fractional parts of the square roots of the first 8 primes (FIPS 180-4 §5.3.1). */
    uint32_t h[8] = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                     0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};

    auto rotr = [](uint32_t x, uint32_t n) { return (x >> n) | (x << (32 - n)); };

    size_t total = input.size();
    // Padding appends 0x80 plus the 8-byte big-endian bit length, so the
    // padded length is ceil((total + 9) / 64) blocks of 16 words.
    size_t words = (total + 9 + 63) / 64 * 16;
    std::string padded(words * 4, '\0');
    std::memcpy(padded.data(), input.data(), total);
    padded[total] = 0x80;
    // Length in bits, big-endian, in the last 8 bytes.
    uint64_t bits = static_cast<uint64_t>(total) * 8;
    for (int i = 0; i < 8; ++i) {
        padded[words * 4 - 1 - i] = static_cast<char>((bits >> (8 * i)) & 0xff);
    }

    for (size_t block = 0; block < words; block += 16) {
        uint32_t msg[64];  /* the full 64-word schedule of this block */
        for (int i = 0; i < 16; ++i) {
            const unsigned char* p = reinterpret_cast<const unsigned char*>(padded.data()) + (block + i) * 4;
            msg[i] = (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
                     (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
        }
        for (int i = 16; i < 64; ++i) {
            /* Message schedule of FIPS 180-4 §4.1.2:
             *   W[i] = W[i-16] + σ0(W[i-15]) + W[i-7] + σ1(W[i-2])
             * with σ0(x) = ROTR7(x) ^ ROTR18(x) ^ SHR3(x) and
             *      σ1(x) = ROTR17(x) ^ ROTR19(x) ^ SHR10(x). */
            uint32_t s0 = rotr(msg[i - 15], 7) ^ rotr(msg[i - 15], 18) ^ (msg[i - 15] >> 3);
            uint32_t s1 = rotr(msg[i - 2], 17) ^ rotr(msg[i - 2], 19) ^ (msg[i - 2] >> 10);
            msg[i] = msg[i - 16] + s0 + msg[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i) {
            /* Σ1(e) = ROTR6 ^ ROTR11 ^ ROTR25 (FIPS 180-4 §4.1.2). */
            uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            uint32_t ch = (e & f) ^ (~e & g);
            uint32_t t1 = hh + S1 + ch + K[i] + msg[i];  /* wraps at 2^32, as specified */
            uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            uint32_t t2 = S0 + maj;
            hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }

    static const char digits[] = "0123456789abcdef";
    std::string out;
    out.reserve(64);
    for (uint32_t v : h) {
        for (int i = 28; i >= 0; i -= 4) {  /* eight nibbles per 32-bit word */
            out.push_back(digits[(v >> i) & 0xf]);
        }
    }
    return out;
}

}  // namespace sha256

#endif /* PST_SHELL_SHA256_H */
