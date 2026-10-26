#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

/**
 * @file audio_fixtures.hpp
 * @brief Minimal synthetic containers for the loader and probe tests.
 *
 * The bytes are structurally valid headers with no audio payload. The probe
 * reads headers only, so these are enough to exercise every accept/reject path
 * without shipping binary fixtures.
 */

namespace test_audio {

using Bytes = std::vector<std::uint8_t>;

inline void AppendU16(Bytes& out, std::uint16_t value) {
    out.push_back(static_cast<std::uint8_t>(value >> 8));
    out.push_back(static_cast<std::uint8_t>(value));
}

inline void AppendU32(Bytes& out, std::uint32_t value) {
    out.push_back(static_cast<std::uint8_t>(value >> 24));
    out.push_back(static_cast<std::uint8_t>(value >> 16));
    out.push_back(static_cast<std::uint8_t>(value >> 8));
    out.push_back(static_cast<std::uint8_t>(value));
}

inline void AppendU64(Bytes& out, std::uint64_t value) {
    AppendU32(out, static_cast<std::uint32_t>(value >> 32));
    AppendU32(out, static_cast<std::uint32_t>(value));
}

inline void AppendType(Bytes& out, std::string_view type) {
    for (const char ch : type) out.push_back(static_cast<std::uint8_t>(ch));
}

inline Bytes Box(std::string_view type, const Bytes& payload) {
    Bytes out;
    AppendU32(out, static_cast<std::uint32_t>(payload.size() + 8));
    AppendType(out, type);
    out.insert(out.end(), payload.begin(), payload.end());
    return out;
}

inline Bytes Box64(std::string_view type, const Bytes& payload) {
    Bytes out;
    AppendU32(out, 1);
    AppendType(out, type);
    AppendU64(out, static_cast<std::uint64_t>(payload.size() + 16));
    out.insert(out.end(), payload.begin(), payload.end());
    return out;
}

inline void Append(Bytes& out, const Bytes& part) {
    out.insert(out.end(), part.begin(), part.end());
}

inline Bytes EsDescriptor(std::uint8_t object_type) {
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

inline Bytes AacFile(std::uint32_t timescale = 1000,
                     std::uint32_t duration = 1240,
                     std::uint8_t object_type = 0x40,
                     bool use_64_bit_moov = false,
                     std::uint32_t sample_rate = 44100,
                     std::uint16_t channels = 2) {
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
    entry.resize(6, 0);  // reserved
    AppendU16(entry, 1);  // data reference index
    AppendU16(entry, 0);  // version
    AppendU16(entry, 0);  // revision
    AppendU32(entry, 0);  // vendor
    AppendU16(entry, channels);
    AppendU16(entry, 16);  // sample size
    AppendU16(entry, 0);  // pre_defined
    AppendU16(entry, 0);  // reserved
    AppendU32(entry, sample_rate << 16);  // sample rate, 16.16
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

inline void AppendLe16(Bytes& out, std::uint16_t value) {
    out.push_back(static_cast<std::uint8_t>(value));
    out.push_back(static_cast<std::uint8_t>(value >> 8));
}

inline void AppendLe32(Bytes& out, std::uint32_t value) {
    out.push_back(static_cast<std::uint8_t>(value));
    out.push_back(static_cast<std::uint8_t>(value >> 8));
    out.push_back(static_cast<std::uint8_t>(value >> 16));
    out.push_back(static_cast<std::uint8_t>(value >> 24));
}

inline void AppendLe64(Bytes& out, std::uint64_t value) {
    for (int index = 0; index < 8; ++index) {
        out.push_back(static_cast<std::uint8_t>(value >> (8 * index)));
    }
}

inline Bytes OggPage(std::uint64_t granule, const Bytes& payload) {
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

inline Bytes OpusHead(int channels = 2, std::uint32_t input_rate = 48000) {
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

inline Bytes OpusFile(std::uint64_t duration_samples = 48000) {
    Bytes out;
    Append(out, OggPage(0, OpusHead()));
    Append(out, OggPage(duration_samples + 312, Bytes{0xfc}));
    return out;
}

}  // namespace test_audio
