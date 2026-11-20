#include "match/modload/shader_probe.hpp"

#include <cstddef>
#include <cstdint>

namespace match::modload {

namespace {

constexpr std::string_view kEncoding = "asset.shader.encoding";
constexpr std::string_view kSize = "asset.shader.size";
constexpr std::string_view kSyntax = "asset.shader.syntax";
constexpr std::size_t kMaxShaderBytes = 64 * 1024;

ShaderProbeResult Fail(std::string_view error) { return {false, error}; }

bool IsContinuation(std::uint8_t byte) { return (byte & 0xC0) == 0x80; }

/** INFO: strict scan; rejects overlongs, surrogates, code points above
 *        U+10FFFF and truncated sequences. */
bool IsValidUtf8(std::string_view text) {
    std::size_t offset = 0;
    while (offset < text.size()) {
        const auto lead = static_cast<std::uint8_t>(text[offset]);
        if (lead < 0x80) {
            ++offset;
            continue;
        }
        std::size_t length = 0;
        std::uint32_t code_point = 0;
        if ((lead & 0xE0) == 0xC0) {
            length = 2;
            code_point = lead & 0x1F;
        } else if ((lead & 0xF0) == 0xE0) {
            length = 3;
            code_point = lead & 0x0F;
        } else if ((lead & 0xF8) == 0xF0) {
            length = 4;
            code_point = lead & 0x07;
        } else {
            return false;
        }
        if (offset + length > text.size()) return false;
        for (std::size_t index = 1; index < length; ++index) {
            const auto next = static_cast<std::uint8_t>(text[offset + index]);
            if (!IsContinuation(next)) return false;
            code_point = (code_point << 6) | (next & 0x3F);
        }
        if (length == 2 && code_point < 0x80) return false;
        if (length == 3 && code_point < 0x800) return false;
        if (length == 4 && code_point < 0x10000) return false;
        if (code_point >= 0xD800 && code_point <= 0xDFFF) return false;
        if (code_point > 0x10FFFF) return false;
        offset += length;
    }
    return true;
}

bool Contains(std::string_view text, std::string_view needle) {
    return text.find(needle) != std::string_view::npos;
}

}  // namespace

ShaderProbeResult ProbeShader(std::string_view bytes) {
    if (bytes.size() > kMaxShaderBytes) return Fail(kSize);
    if (!IsValidUtf8(bytes)) return Fail(kEncoding);
    if (!Contains(bytes, "vec4 modFragment(")) return Fail(kSyntax);
    for (const std::string_view forbidden :
         {"#version", "#extension", "#include", "void main"}) {
        if (Contains(bytes, forbidden)) return Fail(kSyntax);
    }
    return {true, {}};
}

}  // namespace match::modload
