#include <doctest/doctest.h>
#include <match/modload/model_probe.hpp>

#include <cstdint>
#include <span>
#include <string>
#include <string_view>

#include "model_fixtures.hpp"

using namespace match::modload;

namespace {

ModelProbeResult Probe(const std::string& bytes, std::string_view extension) {
    const auto* data = reinterpret_cast<const std::uint8_t*>(bytes.data());
    return ProbeModel(std::span<const std::uint8_t>(data, bytes.size()),
                      extension);
}

}  // namespace

TEST_SUITE("model probe") {
TEST_CASE("accepts a minimal glb") {
    CHECK(Probe(uni_test::MinimalGlb(), "glb").ok);
}

TEST_CASE("rejects a glb with a bad envelope") {
    std::string bad = uni_test::MinimalGlb();
    bad[0] = 'x';
    CHECK(Probe(bad, "glb").error == "asset.model.format");

    bad = uni_test::MinimalGlb();
    bad[4] = 1;
    CHECK(Probe(bad, "glb").error == "asset.model.format");

    bad = uni_test::MinimalGlb();
    bad.pop_back();
    CHECK(Probe(bad, "glb").error == "asset.model.format");

    bad = uni_test::MinimalGlb();
    bad[16] = 'x';
    CHECK(Probe(bad, "glb").error == "asset.model.format");
}

TEST_CASE("accepts a self-contained gltf") {
    CHECK(Probe(uni_test::EmbeddedGltf(), "gltf").ok);
}

TEST_CASE("rejects a gltf with an external buffer") {
    const ModelProbeResult result = Probe(uni_test::ExternalGltf(), "gltf");
    CHECK_FALSE(result.ok);
    CHECK(result.error == "asset.model.external");
}

TEST_CASE("rejects a gltf with an external image") {
    const std::string json =
        R"({"asset":{"version":"2.0"},"images":[{"uri":"dice.png"}]})";
    const ModelProbeResult result = Probe(json, "gltf");
    CHECK_FALSE(result.ok);
    CHECK(result.error == "asset.model.external");
}

TEST_CASE("rejects malformed gltf json") {
    const ModelProbeResult result = Probe("{not json", "gltf");
    CHECK_FALSE(result.ok);
    CHECK(result.error == "asset.model.format");
}

TEST_CASE("rejects an unknown extension") {
    CHECK(Probe(uni_test::MinimalGlb(), "glb2").error == "asset.model.format");
}
}  // TEST_SUITE
