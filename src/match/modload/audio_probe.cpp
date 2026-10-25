#include "match/modload/audio_probe.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>

#include "match/modload/sound_definition_keys.hpp"

namespace match::modload {

namespace {

using Bytes = std::span<const std::uint8_t>;

constexpr std::size_t kBoxHeaderBytes = 8;
constexpr std::size_t kAudioSampleEntryBytes = 36;
constexpr int kOpusGranuleRate = 48'000;

bool ReadU16(Bytes bytes, std::size_t offset, std::uint16_t& value) {
    if (offset > bytes.size() || bytes.size() - offset < 2) return false;
    value = static_cast<std::uint16_t>(bytes[offset]) << 8 |
            static_cast<std::uint16_t>(bytes[offset + 1]);
    return true;
}

bool ReadU32(Bytes bytes, std::size_t offset, std::uint32_t& value) {
    if (offset > bytes.size() || bytes.size() - offset < 4) return false;
    value = static_cast<std::uint32_t>(bytes[offset]) << 24 |
            static_cast<std::uint32_t>(bytes[offset + 1]) << 16 |
            static_cast<std::uint32_t>(bytes[offset + 2]) << 8 |
            static_cast<std::uint32_t>(bytes[offset + 3]);
    return true;
}

bool ReadU64(Bytes bytes, std::size_t offset, std::uint64_t& value) {
    if (offset > bytes.size() || bytes.size() - offset < 8) return false;
    std::uint32_t high = 0;
    std::uint32_t low = 0;
    if (!ReadU32(bytes, offset, high) || !ReadU32(bytes, offset + 4, low)) {
        return false;
    }
    value = static_cast<std::uint64_t>(high) << 32 | low;
    return true;
}

bool TypeIs(Bytes bytes, std::size_t offset, std::string_view type) {
    if (offset > bytes.size() || bytes.size() - offset < type.size()) {
        return false;
    }
    for (std::size_t index = 0; index < type.size(); ++index) {
        if (bytes[offset + index] != static_cast<std::uint8_t>(type[index])) {
            return false;
        }
    }
    return true;
}

struct Box {
    std::string_view type;
    std::size_t payload = 0;
    std::size_t end = 0;
};

/// Read the box at `offset`. Rejects sizes that leave the parent.
bool ReadBox(Bytes bytes, std::size_t offset, std::size_t limit, Box& box) {
    if (offset > limit || limit > bytes.size()) return false;
    if (limit - offset < kBoxHeaderBytes) return false;
    std::uint32_t size32 = 0;
    if (!ReadU32(bytes, offset, size32)) return false;
    std::size_t header = kBoxHeaderBytes;
    std::uint64_t size = size32;
    if (size32 == 1) {
        if (limit - offset < 16) return false;
        if (!ReadU64(bytes, offset + 8, size)) return false;
        header = 16;
    } else if (size32 == 0) {
        size = limit - offset;
    }
    if (size < header || size > limit - offset) return false;
    if (offset + 4 > bytes.size()) return false;
    box.type = std::string_view(
        reinterpret_cast<const char*>(bytes.data() + offset + 4), 4);
    box.payload = offset + header;
    box.end = offset + static_cast<std::size_t>(size);
    return true;
}

/// Find the first direct child of `[begin, end)` with `type`.
bool FindChild(Bytes bytes, std::size_t begin, std::size_t end,
               std::string_view type, Box& found) {
    std::size_t offset = begin;
    while (offset < end) {
        Box box;
        if (!ReadBox(bytes, offset, end, box)) return false;
        if (box.type == type) {
            found = box;
            return true;
        }
        if (box.end <= offset) return false;
        offset = box.end;
    }
    return false;
}

/// Walk the box path `moov/trak/mdia/minf/stbl/stsd` and return its payload.
bool FindStsd(Bytes bytes, const Box& moov, Box& stsd) {
    Box trak;
    if (!FindChild(bytes, moov.payload, moov.end, "trak", trak)) return false;
    Box mdia;
    if (!FindChild(bytes, trak.payload, trak.end, "mdia", mdia)) return false;
    Box minf;
    if (!FindChild(bytes, mdia.payload, mdia.end, "minf", minf)) return false;
    Box stbl;
    if (!FindChild(bytes, minf.payload, minf.end, "stbl", stbl)) return false;
    return FindChild(bytes, stbl.payload, stbl.end, "stsd", stsd);
}

/// Read `mvhd` (version 0 or 1) into duration milliseconds.
bool ReadMvhd(Bytes bytes, const Box& mvhd, int& duration_ms) {
    if (mvhd.payload >= mvhd.end) return false;
    const std::uint8_t version = bytes[mvhd.payload];
    std::uint32_t timescale = 0;
    std::uint64_t duration = 0;
    if (version == 0) {
        if (!ReadU32(bytes, mvhd.payload + 12, timescale)) return false;
        std::uint32_t duration32 = 0;
        if (!ReadU32(bytes, mvhd.payload + 16, duration32)) return false;
        duration = duration32;
    } else if (version == 1) {
        if (!ReadU32(bytes, mvhd.payload + 20, timescale)) return false;
        if (!ReadU64(bytes, mvhd.payload + 24, duration)) return false;
    } else {
        return false;
    }
    if (timescale == 0 || duration == 0) return false;
    const std::uint64_t millis = duration * 1000 / timescale;
    duration_ms = static_cast<int>(std::min<std::uint64_t>(
        millis, static_cast<std::uint64_t>(sound_keys::kMaxDurationMs) + 1));
    return true;
}

/// Parse a list of MPEG-4 descriptors, looking for object type 0x40 (AAC-LC).
bool ParseEsDescriptors(Bytes bytes, std::size_t offset, std::size_t end,
                        int depth, bool& aac_lc) {
    if (depth > 4) return false;
    while (offset < end) {
        const std::uint8_t tag = bytes[offset++];
        std::size_t length = 0;
        bool length_ok = false;
        for (int index = 0; index < 4; ++index) {
            if (offset >= end) return false;
            const std::uint8_t byte = bytes[offset++];
            length = length << 7 | (byte & 0x7f);
            if ((byte & 0x80) == 0) {
                length_ok = true;
                break;
            }
        }
        if (!length_ok || length > end - offset) return false;
        const std::size_t body = offset;
        const std::size_t body_end = body + length;
        if (tag == 0x03) {
            if (length < 3) return false;
            std::size_t cursor = body + 2;
            const std::uint8_t flags = bytes[cursor++];
            if ((flags & 0x80) != 0) cursor += 2;
            if ((flags & 0x40) != 0) {
                if (cursor >= body_end) return false;
                cursor += 1 + bytes[cursor];
            }
            if ((flags & 0x20) != 0) cursor += 2;
            if (cursor > body_end) return false;
            if (!ParseEsDescriptors(bytes, cursor, body_end, depth + 1,
                                    aac_lc)) {
                return false;
            }
        } else if (tag == 0x04) {
            if (length < 1) return false;
            // 0x40 is MPEG-4 AAC-LC. Anything else (ALAC, HE-AAC with explicit
            // signalling, MP3) is not accepted.
            if (bytes[body] == 0x40) aac_lc = true;
        }
        if (body_end <= offset) return false;
        offset = body_end;
    }
    return true;
}

/// Find the `esds` child inside an AudioSampleEntry and check AAC-LC.
bool EntryIsAacLc(Bytes bytes, std::size_t entry_start, std::size_t entry_end) {
    std::uint16_t version = 0;
    if (!ReadU16(bytes, entry_start + 16, version)) return false;
    std::size_t child = entry_start + kAudioSampleEntryBytes;
    if (version == 1) child += 16;
    if (version == 2) return false;
    while (child + kBoxHeaderBytes <= entry_end) {
        Box box;
        if (!ReadBox(bytes, child, entry_end, box)) return false;
        if (box.type == "esds") {
            if (box.payload + 4 > box.end) return false;
            bool aac_lc = false;
            if (!ParseEsDescriptors(bytes, box.payload + 4, box.end, 0,
                                    aac_lc)) {
                return false;
            }
            return aac_lc;
        }
        if (box.end <= child) return false;
        child = box.end;
    }
    return false;
}

/// Read the first audio sample entry of `stsd` (`mp4a`) and its facts.
bool ReadStsd(Bytes bytes, const Box& stsd, int& rate_hz, int& channels,
              bool& aac_lc) {
    if (stsd.payload + 8 > stsd.end) return false;
    std::uint32_t entry_count = 0;
    if (!ReadU32(bytes, stsd.payload + 4, entry_count)) return false;
    if (entry_count == 0) return false;
    const std::size_t entry_start = stsd.payload + 8;
    Box entry;
    if (!ReadBox(bytes, entry_start, stsd.end, entry)) return false;
    if (entry.type != "mp4a") return false;
    std::uint16_t channel_count = 0;
    std::uint32_t sample_rate = 0;
    if (!ReadU16(bytes, entry_start + 24, channel_count)) return false;
    if (!ReadU32(bytes, entry_start + 32, sample_rate)) return false;
    channels = channel_count;
    rate_hz = static_cast<int>(sample_rate >> 16);
    aac_lc = EntryIsAacLc(bytes, entry_start, entry.end);
    return true;
}

AudioProbeResult Fail(std::string_view code, AudioCodec codec) {
    AudioProbeResult result;
    result.codec = codec;
    result.error = code;
    return result;
}

AudioProbeResult ProbeIsoBmff(Bytes bytes) {
    Box first;
    if (!ReadBox(bytes, 0, bytes.size(), first) || first.type != "ftyp") {
        return Fail(sound_keys::kErrMagic, AudioCodec::aac);
    }
    Box moov;
    bool saw_moov = false;
    std::size_t offset = 0;
    while (offset < bytes.size()) {
        Box box;
        if (!ReadBox(bytes, offset, bytes.size(), box)) {
            // Trailing bytes outside any box are a polyglot, not a container.
            return Fail(sound_keys::kErrMagic, AudioCodec::aac);
        }
        if (box.type == "moov") {
            moov = box;
            saw_moov = true;
        }
        if (box.end <= offset) return Fail(sound_keys::kErrMagic, AudioCodec::aac);
        offset = box.end;
    }
    if (offset != bytes.size() || !saw_moov) {
        return Fail(sound_keys::kErrFormat, AudioCodec::aac);
    }
    Box mvhd;
    int duration_ms = 0;
    if (!FindChild(bytes, moov.payload, moov.end, "mvhd", mvhd)
        || !ReadMvhd(bytes, mvhd, duration_ms)) {
        return Fail(sound_keys::kErrDuration, AudioCodec::aac);
    }
    Box stsd;
    if (!FindStsd(bytes, moov, stsd)) {
        return Fail(sound_keys::kErrFormat, AudioCodec::aac);
    }
    int rate_hz = 0;
    int channels = 0;
    bool aac_lc = false;
    if (!ReadStsd(bytes, stsd, rate_hz, channels, aac_lc)) {
        return Fail(sound_keys::kErrFormat, AudioCodec::aac);
    }
    if (!aac_lc) return Fail(sound_keys::kErrFormat, AudioCodec::aac);
    AudioProbeResult result;
    result.ok = true;
    result.codec = AudioCodec::aac;
    result.duration_ms = duration_ms;
    result.rate_hz = rate_hz;
    result.channels = channels;
    return result;
}

std::uint16_t ReadLeU16(Bytes bytes, std::size_t offset) {
    return static_cast<std::uint16_t>(bytes[offset]) |
           static_cast<std::uint16_t>(bytes[offset + 1]) << 8;
}

std::uint32_t ReadLeU32(Bytes bytes, std::size_t offset) {
    return static_cast<std::uint32_t>(bytes[offset]) |
           static_cast<std::uint32_t>(bytes[offset + 1]) << 8 |
           static_cast<std::uint32_t>(bytes[offset + 2]) << 16 |
           static_cast<std::uint32_t>(bytes[offset + 3]) << 24;
}

std::uint64_t ReadLeU64(Bytes bytes, std::size_t offset) {
    std::uint64_t value = 0;
    for (int index = 7; index >= 0; --index) {
        value = value << 8 | bytes[offset + static_cast<std::size_t>(index)];
    }
    return value;
}

AudioProbeResult ProbeOgg(Bytes bytes) {
    if (bytes.size() < 27 || !TypeIs(bytes, 0, "OggS")) {
        return Fail(sound_keys::kErrMagic, AudioCodec::opus);
    }
    if (bytes[4] != 0) return Fail(sound_keys::kErrFormat, AudioCodec::opus);
    const std::size_t first_segments = bytes[26];
    if (first_segments == 0 || 27 + first_segments > bytes.size()) {
        return Fail(sound_keys::kErrFormat, AudioCodec::opus);
    }
    std::size_t payload = 0;
    for (std::size_t index = 0; index < first_segments; ++index) {
        payload += bytes[27 + index];
    }
    const std::size_t payload_start = 27 + first_segments;
    if (payload < 19 || payload_start + payload > bytes.size()) {
        return Fail(sound_keys::kErrFormat, AudioCodec::opus);
    }
    if (!TypeIs(bytes, payload_start, "OpusHead")) {
        return Fail(sound_keys::kErrFormat, AudioCodec::opus);
    }
    const std::uint8_t version = bytes[payload_start + 8];
    if (version != 1) return Fail(sound_keys::kErrFormat, AudioCodec::opus);
    const int channels = bytes[payload_start + 9];
    const std::uint16_t pre_skip = ReadLeU16(bytes, payload_start + 10);
    std::uint32_t input_rate = ReadLeU32(bytes, payload_start + 12);

    std::size_t offset = 0;
    std::uint64_t last_granule = 0;
    bool saw_page = false;
    while (offset < bytes.size()) {
        if (bytes.size() - offset < 27) {
            return Fail(sound_keys::kErrFormat, AudioCodec::opus);
        }
        if (!TypeIs(bytes, offset, "OggS")) {
            return Fail(sound_keys::kErrMagic, AudioCodec::opus);
        }
        if (bytes[offset + 4] != 0) {
            return Fail(sound_keys::kErrFormat, AudioCodec::opus);
        }
        const std::size_t segments = bytes[offset + 26];
        if (bytes.size() - offset < 27 + segments) {
            return Fail(sound_keys::kErrFormat, AudioCodec::opus);
        }
        std::size_t page_payload = 0;
        for (std::size_t index = 0; index < segments; ++index) {
            page_payload += bytes[offset + 27 + index];
        }
        const std::size_t next = offset + 27 + segments + page_payload;
        if (next > bytes.size() || next <= offset) {
            return Fail(sound_keys::kErrFormat, AudioCodec::opus);
        }
        last_granule = ReadLeU64(bytes, offset + 6);
        saw_page = true;
        offset = next;
    }
    if (!saw_page || last_granule == 0) {
        return Fail(sound_keys::kErrDuration, AudioCodec::opus);
    }
    if (last_granule <= pre_skip) {
        return Fail(sound_keys::kErrDuration, AudioCodec::opus);
    }
    const std::uint64_t samples = last_granule - pre_skip;
    const std::uint64_t millis = samples * 1000 / kOpusGranuleRate;
    if (millis == 0) return Fail(sound_keys::kErrDuration, AudioCodec::opus);
    if (input_rate == 0) input_rate = kOpusGranuleRate;

    AudioProbeResult result;
    result.ok = true;
    result.codec = AudioCodec::opus;
    result.duration_ms = static_cast<int>(std::min<std::uint64_t>(
        millis, static_cast<std::uint64_t>(sound_keys::kMaxDurationMs) + 1));
    result.rate_hz = static_cast<int>(input_rate);
    result.channels = channels;
    return result;
}

}  // namespace

AudioProbeResult ProbeAudio(Bytes bytes, std::string_view extension) {
    if (extension == "m4a") return ProbeIsoBmff(bytes);
    if (extension == "ogg") return ProbeOgg(bytes);
    return Fail(sound_keys::kErrExtension, AudioCodec::aac);
}

}  // namespace match::modload
