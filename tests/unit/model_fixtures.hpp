#pragma once

#include <cstdint>
#include <string>

/**
 * @file model_fixtures.hpp
 * @brief Byte fixtures shared by the model probe and mod-loader tests.
 */

namespace uni_test {

inline void AppendLe32(std::string& out, std::uint32_t value) {
    out.push_back(static_cast<char>(value & 0xFF));
    out.push_back(static_cast<char>((value >> 8) & 0xFF));
    out.push_back(static_cast<char>((value >> 16) & 0xFF));
    out.push_back(static_cast<char>((value >> 24) & 0xFF));
}

/** @brief A valid GLB: header plus one JSON chunk, no BIN chunk. */
inline std::string MinimalGlb() {
    std::string json = R"({"asset":{"version":"2.0"}})";
    while (json.size() % 4 != 0) json.push_back(' ');
    std::string glb;
    AppendLe32(glb, 0x46546C67);  // "glTF"
    AppendLe32(glb, 2);
    AppendLe32(glb, static_cast<std::uint32_t>(12 + 8 + json.size()));
    AppendLe32(glb, static_cast<std::uint32_t>(json.size()));
    AppendLe32(glb, 0x4E4F534A);  // "JSON"
    glb += json;
    return glb;
}

/** @brief A valid self-contained .gltf with an embedded buffer. */
inline std::string EmbeddedGltf() {
    return R"({"asset":{"version":"2.0"},"buffers":[)"
           R"({"byteLength":4,"uri":"data:application/octet-stream;base64,AAAAAA=="}]})";
}

/** @brief A .gltf whose buffer points at a sibling .bin file. */
inline std::string ExternalGltf() {
    return R"({"asset":{"version":"2.0"},"buffers":[)"
           R"({"byteLength":4,"uri":"dice.bin"}]})";
}

}  // namespace uni_test
