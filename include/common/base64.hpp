#pragma once
#include <openssl/evp.h>

#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace Base64 {

namespace Detail {

inline bool IsAlphabet(char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
           (c >= '0' && c <= '9') || c == '+' || c == '/';
}

}  // namespace Detail

//  Takes arbitrary binary data and returns its base64 representation.
//  Every 3 input bytes → 4 output characters; '=' padding fills the tail.

// @param data   Raw bytes to encode.
// @returns      Base64-encoded ASCII string.
// @throws       std::length_error when the input cannot be addressed as an int.
inline std::string Encode(const std::vector<uint8_t>& data) {
    if (data.empty()) return {};
    if (data.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        throw std::length_error("base64::Encode: input is too large");
    }

    std::string out(((data.size() + 2) / 3) * 4, '\0');
    const int written =
        EVP_EncodeBlock(reinterpret_cast<unsigned char*>(out.data()), data.data(),
                        static_cast<int>(data.size()));
    if (written < 0) {
        throw std::invalid_argument("base64::Encode: OpenSSL rejected the input");
    }
    out.resize(static_cast<std::size_t>(written));
    return out;
}

//  Inverse of Encode. EVP_DecodeBlock is laxer than the old hand-written
//  decoder (it tolerates stray data after padding), so the alphabet and the
//  padding placement are validated here before delegating.

// @param encoded   Base64 string (may include '=' padding).
// @returns         Decoded raw bytes.
// @throws          std::invalid_argument if `encoded` contains illegal chars,
//                  has a length that is not a multiple of 4, or pads anything
//                  but the last one or two characters.
inline std::vector<uint8_t> Decode(const std::string& encoded) {
    if (encoded.empty()) return {};
    if (encoded.size() % 4 != 0) {
        throw std::invalid_argument("base64::Decode: length must be a multiple of 4");
    }
    if (encoded.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        throw std::invalid_argument("base64::Decode: input is too large");
    }

    const std::size_t pad_start = encoded.find('=');
    const std::size_t data_len = pad_start == std::string::npos ? encoded.size() : pad_start;
    const std::size_t padding = encoded.size() - data_len;

    if (padding > 2 || (padding != 0 && (data_len % 4) + padding != 4)) {
        throw std::invalid_argument("base64::Decode: invalid padding");
    }
    for (std::size_t i = 0; i < data_len; ++i) {
        if (!Detail::IsAlphabet(encoded[i])) {
            throw std::invalid_argument(
                std::string("base64::Decode: invalid character '") + encoded[i] + "'");
        }
    }
    for (std::size_t i = data_len; i < encoded.size(); ++i) {
        if (encoded[i] != '=') {
            throw std::invalid_argument("base64::Decode: data after padding");
        }
    }

    std::vector<uint8_t> out((encoded.size() / 4) * 3);
    const int written = EVP_DecodeBlock(
        out.data(), reinterpret_cast<const unsigned char*>(encoded.data()),
        static_cast<int>(encoded.size()));
    if (written < 0) {
        throw std::invalid_argument("base64::Decode: OpenSSL rejected the input");
    }
    out.resize(static_cast<std::size_t>(written) - padding);
    return out;
}

}  // namespace Base64
