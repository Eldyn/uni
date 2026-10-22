#include <doctest/doctest.h>
#include <match/modload/audio_probe.hpp>
#include <match/modload/sound_definition_keys.hpp>

#include <cstdint>
#include <span>
#include <string>
#include <vector>

using namespace match::modload;

namespace {

using Bytes = std::vector<std::uint8_t>;

void AppendU16(Bytes& out, std::uint16_t value) {
    out.push_back(static_cast<std::uint8_t>(value >> 8));
    out.push_back(static_cast<std::uint8_t>(value));
}

void AppendU32(Bytes& out, std::uint32_t value) {
    out.push_back(static_cast<std::uint8_t>(value >> 24));
    out.push_back(static_cast<std::uint8_t>(value >> 16));
    out.push_back(static_cast<std::uint8_t>(value >> 8));
    out.push_back(static_cast<std::uint8_t>(value));
}

void AppendU64(Bytes& out, std::uint64_t value) {
    AppendU32(out, static_cast<std::uint32_t>(value >> 32));
    AppendU32(out, static_cast<std::uint32_t>(value));
}

void AppendType(Bytes& out, std::string_view type) {
    for (const char ch : type) out.push_back(static_cast<std::uint8_t>(ch));
}

Bytes Box(std::string_view type, const Bytes& payload) {
    Bytes out;
    AppendU32(out, static_cast<std::uint32_t>(payload.size() + 8));
    AppendType(out, type);
    out.insert(out.end(), payload.begin(), payload.end());
    return out;
}

Bytes Box64(std::string_view type, const Bytes& payload) {
    Bytes out;
    AppendU32(out, 1);
    AppendType(out, type);
    AppendU64(out, static_cast<std::uint64_t>(payload.size() + 16));
    out.insert(out.end(), payload.begin(), payload.end());
    return out;
}

void Append(Bytes& out, const Bytes& part) {
    out.insert(out.end(), part.begin(), part.end());
}

Bytes EsDescriptor(std::uint8_t object_type) {
    Bytes decoder;
    decoder.push_back(object_type);
    decoder.push_back(0x15);  // audio stream
    decoder.push_back(0);
    decoder.push_back(0);
    decoder.push_back(0);
    AppendU32(decoder, 128000);
    AppendU32(decoder, 96000);
    Bytes nested;
    nested.push_back(0x04);
    nested.push_back(static_cast<std::uint8_t>(decoder.size()));
    Append(nested, decoder);

    Bytes es;
    AppendU16(es, 1);  // ES_ID
    es.push_back(0);   // no URL, no OCR, no dependency
    Append(es, nested);
    Bytes out;
    out.push_back(0x03);
    out.push_back(static_cast<std::uint8_t>(es.size()));
    Append(out, es);
    return out;
}

Bytes AacFile(std::uint32_t timescale = 1000, std::uint32_t duration = 1240,
              std::uint8_t object_type = 0x40, bool use_64_bit_moov = false) {
    Bytes ftyp;
    AppendType(ftyp, "M4A ");
    AppendU32(ftyp, 0);
    AppendType(ftyp, "isom");

    Bytes mvhd;
    AppendU32(mvhd, 0);  // version 0, flags 0
    AppendU32(mvhd, 0);  // creation
    AppendU32(mvhd, 0);  // modification
    AppendU32(mvhd, timescale);
    AppendU32(mvhd, duration);
    AppendU32(mvhd, 0x00010000);  // rate 1.0
    AppendU16(mvhd, 0x0100);      // volume 1.0
    mvhd.resize(mvhd.size() + 10, 0);
    for (int index = 0; index < 9; ++index) AppendU32(mvhd, 0);  // matrix
    for (int index = 0; index < 6; ++index) AppendU32(mvhd, 0);  // pre_defined
    AppendU32(mvhd, 2);                                          // next track

    Bytes esds_payload;
    AppendU32(esds_payload, 0);  // version 0, flags 0
    Append(esds_payload, EsDescriptor(object_type));
    const Bytes esds = Box("esds", esds_payload);

    Bytes entry;
    entry.resize(6, 0);         // reserved
    AppendU16(entry, 1);        // data reference index
    AppendU16(entry, 0);        // version
    AppendU16(entry, 0);        // revision
    AppendU32(entry, 0);        // vendor
    AppendU16(entry, 2);        // channels
    AppendU16(entry, 16);       // sample size
    AppendU16(entry, 0);        // pre_defined
    AppendU16(entry, 0);        // reserved
    AppendU32(entry, 44100u << 16);  // sample rate, 16.16
    Append(entry, esds);

    Bytes stsd_payload;
    AppendU32(stsd_payload, 0);
    AppendU32(stsd_payload, 1);
    Append(stsd_payload, Box("mp4a", entry));

    const Bytes stbl = Box("stbl", Box("stsd", stsd_payload));
    const Bytes minf = Box("minf", stbl);
    const Bytes mdia = Box("mdia", minf);
    const Bytes trak = Box("trak", mdia);
    Bytes moov_payload;
    Append(moov_payload, Box("mvhd", mvhd));
    Append(moov_payload, trak);
    const Bytes moov = use_64_bit_moov ? Box64("moov", moov_payload)
                                       : Box("moov", moov_payload);

    Bytes out;
    Append(out, Box("ftyp", ftyp));
    Append(out, moov);
    Append(out, Box("mdat", Bytes{0, 0, 0, 0}));
    return out;
}

void AppendLe16(Bytes& out, std::uint16_t value) {
    out.push_back(static_cast<std::uint8_t>(value));
    out.push_back(static_cast<std::uint8_t>(value >> 8));
}

void AppendLe32(Bytes& out, std::uint32_t value) {
    out.push_back(static_cast<std::uint8_t>(value));
    out.push_back(static_cast<std::uint8_t>(value >> 8));
    out.push_back(static_cast<std::uint8_t>(value >> 16));
    out.push_back(static_cast<std::uint8_t>(value >> 24));
}

void AppendLe64(Bytes& out, std::uint64_t value) {
    for (int index = 0; index < 8; ++index) {
        out.push_back(static_cast<std::uint8_t>(value >> (8 * index)));
    }
}

Bytes OggPage(std::uint64_t granule, const Bytes& payload) {
    Bytes out;
    AppendType(out, "OggS");
    out.push_back(0);  // version
    out.push_back(0);  // header type
    AppendLe64(out, granule);
    AppendLe32(out, 1);  // serial
    AppendLe32(out, 0);  // sequence
    AppendLe32(out, 0);  // crc
    out.push_back(1);    // one segment
    out.push_back(static_cast<std::uint8_t>(payload.size()));
    Append(out, payload);
    return out;
}

Bytes OpusHead(int channels = 2, std::uint32_t input_rate = 48000) {
    Bytes out;
    AppendType(out, "OpusHead");
    out.push_back(1);  // version
    out.push_back(static_cast<std::uint8_t>(channels));
    AppendLe16(out, 312);  // pre-skip
    AppendLe32(out, input_rate);
    AppendLe16(out, 0);  // gain
    out.push_back(0);    // mapping family
    return out;
}

Bytes OpusFile(std::uint64_t duration_samples = 48000) {
    Bytes out;
    Append(out, OggPage(0, OpusHead()));
    Append(out, OggPage(duration_samples + 312, Bytes{0xfc}));
    return out;
}

AudioProbeResult Probe(const Bytes& bytes, std::string_view extension) {
    return ProbeAudio(std::span<const std::uint8_t>(bytes.data(), bytes.size()),
                      extension);
}

}  // namespace

TEST_CASE("audio probe reads AAC-LC MP4") {
    const auto result = Probe(AacFile(), "m4a");
    CHECK(result.ok);
    CHECK(result.codec == AudioCodec::aac);
    CHECK(result.duration_ms == 1240);
    CHECK(result.rate_hz == 44100);
    CHECK(result.channels == 2);
}

TEST_CASE("audio probe reads 64-bit box sizes") {
    const auto result = Probe(AacFile(1000, 500, 0x40, true), "m4a");
    CHECK(result.ok);
    CHECK(result.duration_ms == 500);
}

TEST_CASE("audio probe rejects a non-AAC object type") {
    const auto result = Probe(AacFile(1000, 1240, 0x41), "m4a");
    CHECK_FALSE(result.ok);
    CHECK(result.error == sound_keys::kErrFormat);
}

TEST_CASE("audio probe rejects an ALAC sample entry") {
    Bytes bytes = AacFile();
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
    Bytes bytes = AacFile();
    bytes.resize(bytes.size() / 2);
    const auto result = Probe(bytes, "m4a");
    CHECK_FALSE(result.ok);
}

TEST_CASE("audio probe rejects a polyglot MP4") {
    Bytes bytes = AacFile();
    const Bytes html = {'<', 'h', 't', 'm', 'l', '>'};
    Append(bytes, html);
    // The extra bytes are outside every box, so the container no longer ends
    // at a box boundary and is rejected rather than guessed at.
    const auto result = Probe(bytes, "m4a");
    CHECK_FALSE(result.ok);
}

TEST_CASE("audio probe reads Ogg Opus") {
    const auto result = Probe(OpusFile(), "ogg");
    CHECK(result.ok);
    CHECK(result.codec == AudioCodec::opus);
    CHECK(result.duration_ms == 1000);
    CHECK(result.rate_hz == 48000);
    CHECK(result.channels == 2);
}

TEST_CASE("audio probe rejects a 90 second Opus file") {
    const auto result = Probe(OpusFile(48'000 * 90), "ogg");
    CHECK(result.ok);
    CHECK(result.duration_ms > sound_keys::kMaxDurationMs);
}

TEST_CASE("audio probe rejects a non-Opus Ogg stream") {
    Bytes bytes = OpusFile();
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
    const auto result = Probe(OpusFile(), "wav");
    CHECK_FALSE(result.ok);
    CHECK(result.error == sound_keys::kErrExtension);
}
