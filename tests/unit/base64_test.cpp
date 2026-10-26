#include <common/base64.hpp>

#include <doctest/doctest.h>

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

std::vector<uint8_t> Bytes(const std::string& text) {
    return std::vector<uint8_t>(text.begin(), text.end());
}

std::string Text(const std::vector<uint8_t>& bytes) {
    return std::string(bytes.begin(), bytes.end());
}

}  // namespace

TEST_CASE("base64: encodes the RFC 4648 vectors") {
    CHECK(Base64::Encode(Bytes("")) == "");
    CHECK(Base64::Encode(Bytes("f")) == "Zg==");
    CHECK(Base64::Encode(Bytes("fo")) == "Zm8=");
    CHECK(Base64::Encode(Bytes("foo")) == "Zm9v");
    CHECK(Base64::Encode(Bytes("foob")) == "Zm9vYg==");
    CHECK(Base64::Encode(Bytes("fooba")) == "Zm9vYmE=");
    CHECK(Base64::Encode(Bytes("foobar")) == "Zm9vYmFy");
}

TEST_CASE("base64: decodes the RFC 4648 vectors") {
    CHECK(Base64::Decode("").empty());
    CHECK(Text(Base64::Decode("Zg==")) == "f");
    CHECK(Text(Base64::Decode("Zm8=")) == "fo");
    CHECK(Text(Base64::Decode("Zm9v")) == "foo");
    CHECK(Text(Base64::Decode("Zm9vYg==")) == "foob");
    CHECK(Text(Base64::Decode("Zm9vYmE=")) == "fooba");
    CHECK(Text(Base64::Decode("Zm9vYmFy")) == "foobar");
}

TEST_CASE("base64: round-trips every byte value and tail length") {
    std::vector<uint8_t> data;
    for (std::size_t length = 0; length <= 64; ++length) {
        CAPTURE(length);
        CHECK(Base64::Decode(Base64::Encode(data)) == data);
        data.push_back(static_cast<uint8_t>((length * 37 + 11) & 0xFF));
    }
}

TEST_CASE("base64: malformed input fails closed") {
    // Length not a multiple of four, or no padding at all.
    CHECK_THROWS_AS(Base64::Decode("Zg"), std::invalid_argument);
    CHECK_THROWS_AS(Base64::Decode("Zg="), std::invalid_argument);
    CHECK_THROWS_AS(Base64::Decode("Zm9vY"), std::invalid_argument);

    // Padding only in the last quad, and at most two characters.
    CHECK_THROWS_AS(Base64::Decode("===="), std::invalid_argument);
    CHECK_THROWS_AS(Base64::Decode("Z==="), std::invalid_argument);
    CHECK_THROWS_AS(Base64::Decode("Zg=A"), std::invalid_argument);
    CHECK_THROWS_AS(Base64::Decode("Z=g="), std::invalid_argument);
    CHECK_THROWS_AS(Base64::Decode("Zg==="), std::invalid_argument);

    // Characters outside the alphabet.
    CHECK_THROWS_AS(Base64::Decode("Z$=="), std::invalid_argument);
    CHECK_THROWS_AS(Base64::Decode("Zm9v\n"), std::invalid_argument);
    CHECK_THROWS_AS(Base64::Decode("Zm 9"), std::invalid_argument);
}
