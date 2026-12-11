// Legacy SA-MP auth response, ported from open.mp's client-side SAMPRakNet.cpp (MPL-2.0).
#include "samp_auth.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace samp {
namespace {

uint32_t rotl(uint32_t value, int shift) {
    return (value << shift) | (value >> (32 - shift));
}

std::array<uint8_t, 20> sha1(const std::string& input) {
    uint32_t h0 = 0x67452301;
    uint32_t h1 = 0xEFCDAB89;
    uint32_t h2 = 0x98BADCFE;
    uint32_t h3 = 0x10325476;
    uint32_t h4 = 0xC3D2E1F0;

    const uint64_t bit_length = static_cast<uint64_t>(input.size()) * 8;
    std::vector<uint8_t> message(input.begin(), input.end());
    message.push_back(0x80);
    while (message.size() % 64 != 56)
        message.push_back(0);
    for (int shift = 56; shift >= 0; shift -= 8)
        message.push_back(static_cast<uint8_t>(bit_length >> shift));

    for (std::size_t offset = 0; offset < message.size(); offset += 64) {
        uint32_t words[80];
        for (int index = 0; index < 16; ++index) {
            const std::size_t base = offset + static_cast<std::size_t>(index) * 4;
            words[index] = (static_cast<uint32_t>(message[base]) << 24) |
                           (static_cast<uint32_t>(message[base + 1]) << 16) |
                           (static_cast<uint32_t>(message[base + 2]) << 8) |
                           static_cast<uint32_t>(message[base + 3]);
        }
        for (int index = 16; index < 80; ++index)
            words[index] = rotl(words[index - 3] ^ words[index - 8] ^ words[index - 14] ^
                                    words[index - 16],
                                1);

        uint32_t a = h0;
        uint32_t b = h1;
        uint32_t c = h2;
        uint32_t d = h3;
        uint32_t e = h4;
        for (int index = 0; index < 80; ++index) {
            uint32_t function = 0;
            uint32_t constant = 0;
            if (index < 20) {
                function = (b & c) | ((~b) & d);
                constant = 0x5A827999;
            } else if (index < 40) {
                function = b ^ c ^ d;
                constant = 0x6ED9EBA1;
            } else if (index < 60) {
                function = (b & c) | (b & d) | (c & d);
                constant = 0x8F1BBCDC;
            } else {
                function = b ^ c ^ d;
                constant = 0xCA62C1D6;
            }
            const uint32_t temporary = rotl(a, 5) + function + e + constant + words[index];
            e = d;
            d = c;
            c = rotl(b, 30);
            b = a;
            a = temporary;
        }
        h0 += a;
        h1 += b;
        h2 += c;
        h3 += d;
        h4 += e;
    }

    std::array<uint8_t, 20> digest{};
    const uint32_t state[5] = {h0, h1, h2, h3, h4};
    for (std::size_t index = 0; index < 5; ++index) {
        digest[index * 4] = static_cast<uint8_t>(state[index] >> 24);
        digest[index * 4 + 1] = static_cast<uint8_t>(state[index] >> 16);
        digest[index * 4 + 2] = static_cast<uint8_t>(state[index] >> 8);
        digest[index * 4 + 3] = static_cast<uint8_t>(state[index]);
    }
    return digest;
}

constexpr uint8_t kTransform[100] = {
    0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48,
    0x44, 0x52, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x80, 0x08, 0x06, 0x00, 0x00,
    0x00, 0xE4, 0xB5, 0xB7, 0x0A, 0x00, 0x00, 0x00, 0x09, 0x70, 0x48, 0x59, 0x73, 0x00,
    0x00, 0x0B, 0x13, 0x00, 0x00, 0x0B, 0x13, 0x01, 0x00, 0x9A, 0x9C, 0x18, 0x00, 0x00,
    0x00, 0x04, 0x67, 0x41, 0x4D, 0x41, 0x00, 0x00, 0xB1, 0x8E, 0x7C, 0xFB, 0x51, 0x93,
    0x00, 0x00, 0x00, 0x20, 0x63, 0x48, 0x52, 0x4D, 0x00, 0x00, 0x7A, 0x25, 0x00, 0x00,
    0x80, 0x83, 0x00, 0x00, 0xF9, 0xFF, 0x00, 0x00, 0x80, 0xE9, 0x00, 0x00, 0x75, 0x30,
    0x00, 0x00};

constexpr uint8_t kSalt[20] = {0xFF, 0x25, 0x34, 0x39, 0x4D, 0x00, 0x90,
                               0x90, 0x90, 0x90, 0x56, 0x57, 0x50, 0x8B,
                               0x44, 0x24, 0x14, 0x8D, 0x0C, 0x80};

constexpr uint8_t kXorValues[4] = {0x2F, 0x45, 0x6F, 0xDB};

}  // namespace

std::string compute_auth_response(const std::string& challenge) {
    if (challenge.size() > 255)
        return {};

    const std::array<uint8_t, 20> digest = sha1(challenge);
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string output(40, '0');
    for (std::size_t index = 0; index < digest.size(); ++index) {
        uint8_t value = digest[(index & ~static_cast<std::size_t>(3)) + 3 - (index & 3)];
        for (uint8_t entry : kTransform)
            value ^= entry ^ kXorValues[index / 5];
        value ^= kSalt[index];
        output[index * 2] = kHex[value >> 4];
        output[index * 2 + 1] = kHex[value & 15];
    }
    return output;
}

}  // namespace samp
