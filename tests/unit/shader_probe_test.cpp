#include <doctest/doctest.h>

#include <string>

#include "match/modload/shader_probe.hpp"

namespace {

constexpr std::string_view kValid =
    "vec4 modFragment(vec2 uv, vec4 face) {\n"
    "    return face * vec4(1.0, 0.5, 0.5, 1.0);\n"
    "}\n";

}  // namespace

TEST_CASE("shader probe accepts the contract source") {
    const auto probe = match::modload::ProbeShader(kValid);
    CHECK(probe.ok);
}

TEST_CASE("shader probe requires the modFragment signature") {
    const auto probe = match::modload::ProbeShader(
        "vec4 notTheContract(vec2 uv, vec4 face) { return face; }");
    REQUIRE_FALSE(probe.ok);
    CHECK(probe.error == "asset.shader.syntax");
}

TEST_CASE("shader probe rejects engine-owned directives") {
    for (const std::string directive :
         {"#version 300 es\n", "#extension GL_OES_standard_derivatives : enable\n",
          "#include <common>\n", "void main() {}\n"}) {
        const std::string source = directive + std::string(kValid);
        const auto probe = match::modload::ProbeShader(source);
        CHECK_FALSE(probe.ok);
        CHECK(probe.error == "asset.shader.syntax");
    }
}

TEST_CASE("shader probe rejects invalid UTF-8") {
    std::string source(kValid);
    source.push_back(static_cast<char>(0xC3));
    const auto probe = match::modload::ProbeShader(source);
    REQUIRE_FALSE(probe.ok);
    CHECK(probe.error == "asset.shader.encoding");
}

TEST_CASE("shader probe rejects an oversized source") {
    std::string source(64 * 1024 + 1, 'a');
    const auto probe = match::modload::ProbeShader(source);
    REQUIRE_FALSE(probe.ok);
    CHECK(probe.error == "asset.shader.size");
}
