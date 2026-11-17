#include "match/modload/model_probe.hpp"

#include <nlohmann/json.hpp>

#include <cstddef>
#include <string>
#include <string_view>

namespace match::modload {

namespace {

constexpr std::string_view kFormat = "asset.model.format";
constexpr std::string_view kExternal = "asset.model.external";
constexpr std::uint32_t kGlbMagic = 0x46546C67;
constexpr std::uint32_t kGlbJsonChunk = 0x4E4F534A;

ModelProbeResult Fail(std::string_view error) { return {false, error}; }

std::uint32_t ReadLe32(std::span<const std::uint8_t> bytes, std::size_t off) {
    return static_cast<std::uint32_t>(bytes[off])
        | (static_cast<std::uint32_t>(bytes[off + 1]) << 8)
        | (static_cast<std::uint32_t>(bytes[off + 2]) << 16)
        | (static_cast<std::uint32_t>(bytes[off + 3]) << 24);
}

ModelProbeResult ProbeGlb(std::span<const std::uint8_t> bytes) {
    constexpr std::size_t kHeaderBytes = 12;
    constexpr std::size_t kChunkHeaderBytes = 8;
    if (bytes.size() < kHeaderBytes + kChunkHeaderBytes) return Fail(kFormat);
    if (ReadLe32(bytes, 0) != kGlbMagic) return Fail(kFormat);
    if (ReadLe32(bytes, 4) != 2) return Fail(kFormat);
    if (ReadLe32(bytes, 8) != static_cast<std::uint32_t>(bytes.size())) {
        return Fail(kFormat);
    }
    const std::uint32_t json_length = ReadLe32(bytes, kHeaderBytes);
    if (json_length == 0 || json_length % 4 != 0) return Fail(kFormat);
    if (ReadLe32(bytes, kHeaderBytes + 4) != kGlbJsonChunk) {
        return Fail(kFormat);
    }
    if (kHeaderBytes + kChunkHeaderBytes + json_length > bytes.size()) {
        return Fail(kFormat);
    }
    return {true, {}};
}

bool EmbeddedUri(const nlohmann::json& item) {
    const auto uri = item.find("uri");
    if (uri == item.end()) return false;
    return uri->is_string()
        && uri->get_ref<const std::string&>().starts_with("data:");
}

ModelProbeResult ProbeGltf(std::span<const std::uint8_t> bytes) {
    const std::string text(reinterpret_cast<const char*>(bytes.data()),
                           bytes.size());
    const nlohmann::json document =
        nlohmann::json::parse(text, nullptr, false);
    if (document.is_discarded() || !document.is_object()) return Fail(kFormat);
    const auto asset = document.find("asset");
    if (asset == document.end() || !asset->is_object()
        || asset->value("version", std::string()) != "2.0") {
        return Fail(kFormat);
    }
    const auto buffers = document.find("buffers");
    if (buffers != document.end()) {
        if (!buffers->is_array()) return Fail(kFormat);
        for (const nlohmann::json& buffer : *buffers) {
            if (!buffer.is_object()) return Fail(kFormat);
            if (!EmbeddedUri(buffer)) return Fail(kExternal);
        }
    }
    const auto images = document.find("images");
    if (images != document.end()) {
        if (!images->is_array()) return Fail(kFormat);
        for (const nlohmann::json& image : *images) {
            if (!image.is_object()) return Fail(kFormat);
            const auto uri = image.find("uri");
            if (uri == image.end()) continue;  // a bufferView image
            if (!uri->is_string()
                || !uri->get_ref<const std::string&>().starts_with("data:")) {
                return Fail(kExternal);
            }
        }
    }
    return {true, {}};
}

}  // namespace

ModelProbeResult ProbeModel(std::span<const std::uint8_t> bytes,
                            std::string_view extension) {
    if (extension == "glb") return ProbeGlb(bytes);
    if (extension == "gltf") return ProbeGltf(bytes);
    return Fail(kFormat);
}

}  // namespace match::modload
