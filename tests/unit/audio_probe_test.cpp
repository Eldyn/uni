#include <doctest/doctest.h>
#include <match/modload/audio_probe.hpp>
#include <match/modload/sound_definition_keys.hpp>

#include <span>
#include <string_view>

#include "audio_fixtures.hpp"

using namespace match::modload;

namespace {

AudioProbeResult Probe(const test_audio::Bytes& bytes,
                       std::string_view extension) {
    return ProbeAudio(std::span<const std::uint8_t>(bytes.data(), bytes.size()),
                      extension);
}

}  // namespace

TEST_CASE("audio probe reads AAC-LC MP4") {
    const auto result = Probe(test_audio::AacFile(), "m4a");
    CHECK(result.ok);
    CHECK(result.codec == AudioCodec::aac);
    CHECK(result.duration_ms == 1240);
    CHECK(result.rate_hz == 44100);
    CHECK(result.channels == 2);
}

TEST_CASE("audio probe reads 64-bit box sizes") {
    const auto result =
        Probe(test_audio::AacFile(1000, 500, 0x40, true), "m4a");
    CHECK(result.ok);
    CHECK(result.duration_ms == 500);
}

TEST_CASE("audio probe rejects a non-AAC object type") {
    const auto result = Probe(test_audio::AacFile(1000, 1240, 0x41), "m4a");
    CHECK_FALSE(result.ok);
    CHECK(result.error == sound_keys::kErrFormat);
}

TEST_CASE("audio probe rejects an ALAC sample entry") {
    test_audio::Bytes bytes = test_audio::AacFile();
    for (std::size_t index = 0; index + 3 < bytes.size(); ++index) {
        if (bytes[index] == 'm' && bytes[index + 1] == 'p'
            && bytes[index + 2] == '4' && bytes[index + 3] == 'a') {
            bytes[index] = 'a';
            bytes[index + 1] = 'l';
            bytes[index + 2] = 'a';
            bytes[index + 3] = 'c';
            break;
        }
    }
    const auto result = Probe(bytes, "m4a");
    CHECK_FALSE(result.ok);
    CHECK(result.error == sound_keys::kErrFormat);
}

TEST_CASE("audio probe rejects a truncated MP4") {
    test_audio::Bytes bytes = test_audio::AacFile();
    bytes.resize(bytes.size() / 2);
    const auto result = Probe(bytes, "m4a");
    CHECK_FALSE(result.ok);
}

TEST_CASE("audio probe rejects a polyglot MP4") {
    test_audio::Bytes bytes = test_audio::AacFile();
    const test_audio::Bytes html = {'<', 'h', 't', 'm', 'l', '>'};
    test_audio::Append(bytes, html);
    // The extra bytes are outside every box, so the container no longer ends
    // at a box boundary and is rejected rather than guessed at.
    const auto result = Probe(bytes, "m4a");
    CHECK_FALSE(result.ok);
}

TEST_CASE("audio probe reads Ogg Opus") {
    const auto result = Probe(test_audio::OpusFile(), "ogg");
    CHECK(result.ok);
    CHECK(result.codec == AudioCodec::opus);
    CHECK(result.duration_ms == 1000);
    CHECK(result.rate_hz == 48000);
    CHECK(result.channels == 2);
}

TEST_CASE("audio probe rejects a 90 second Opus file") {
    const auto result = Probe(test_audio::OpusFile(48'000 * 90), "ogg");
    CHECK(result.ok);
    CHECK(result.duration_ms > sound_keys::kMaxDurationMs);
}

TEST_CASE("audio probe rejects a non-Opus Ogg stream") {
    test_audio::Bytes bytes = test_audio::OpusFile();
    for (std::size_t index = 0; index + 3 < bytes.size(); ++index) {
        if (bytes[index] == 'O' && bytes[index + 1] == 'p'
            && bytes[index + 2] == 'u' && bytes[index + 3] == 's') {
            bytes[index] = 'V';
            bytes[index + 1] = 'o';
            bytes[index + 2] = 'r';
            bytes[index + 3] = 'b';
            break;
        }
    }
    const auto result = Probe(bytes, "ogg");
    CHECK_FALSE(result.ok);
    CHECK(result.error == sound_keys::kErrFormat);
}

TEST_CASE("audio probe rejects unknown extensions") {
    const auto result = Probe(test_audio::OpusFile(), "wav");
    CHECK_FALSE(result.ok);
    CHECK(result.error == sound_keys::kErrExtension);
}
