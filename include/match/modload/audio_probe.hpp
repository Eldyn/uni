#pragma once

#include <cstdint>
#include <span>
#include <string_view>

/**
 * @file audio_probe.hpp
 * @brief Header-only probe for the two accepted mod audio formats.
 *
 * The probe reads container headers only. It never decodes and never reads
 * `mdat`. A file it cannot parse is rejected, not guessed: a parser that accepts
 * what it does not understand is how a 90 s file becomes a large decoded
 * buffer.
 *
 * `.m4a` must be ISO BMFF with a `ftyp` box, a `moov` box carrying `mvhd` and
 * an audio track whose `stsd` entry is `mp4a` with an `esds` object type
 * `0x40` (AAC-LC). `.ogg` must be Ogg with `OpusHead` in the first page.
 */

namespace match::modload {

enum class AudioCodec { aac, opus };

struct AudioProbeResult {
    bool ok = false;
    AudioCodec codec = AudioCodec::aac;
    int duration_ms = 0;
    int rate_hz = 0;
    int channels = 0;
    /// One of the `asset.sound.*` codes when `ok` is false.
    std::string_view error;
};

/**
 * @brief Probe `bytes`, which must be the content of a file with `extension`
 *        (`m4a` or `ogg`, without the dot).
 */
AudioProbeResult ProbeAudio(std::span<const std::uint8_t> bytes,
                            std::string_view extension);

}  // namespace match::modload
