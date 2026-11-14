#pragma once

#include <cstdint>
#include <span>
#include <string_view>

/**
 * @file model_probe.hpp
 * @brief Structural probe for the two accepted mod model formats.
 *
 * The probe reads the container envelope only; it never renders. A `.glb` must
 * carry the glTF magic, version 2, a length that matches the file size and a
 * non-empty JSON chunk. A `.gltf` must be a version 2 JSON document whose
 * buffers and images are embedded `data:` URIs: the asset route serves one file
 * by content hash, so an external `.bin` or texture can never resolve.
 *
 * A file the probe cannot prove self-contained is rejected, not guessed.
 */

namespace match::modload {

struct ModelProbeResult {
    bool ok = false;
    /// One of `asset.model.format` or `asset.model.external` when `ok` is false.
    std::string_view error;
};

/**
 * @brief Probe `bytes`, which must be the content of a file with `extension`
 *        (`glb` or `gltf`, without the dot).
 */
ModelProbeResult ProbeModel(std::span<const std::uint8_t> bytes,
                            std::string_view extension);

}  // namespace match::modload
