#include <doctest/doctest.h>

#include <match/modload/binding_definition_keys.hpp>
#include <match/modload/shader_probe.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

/**
 * @file bomb_acceptance_test.cpp
 * @brief Pins the bomb acceptance criteria C1-C8 and the rule order of C9.
 *
 * Reads `mods/test` directly, so a content regression fails the backend suite
 * without a browser. The animated look itself is C12, the owner's call.
 */

namespace fs = std::filesystem;
namespace keys = match::modload::binding_keys;
using nlohmann::json;

namespace {

fs::path ProjectRoot() {
    fs::path path(__FILE__);
    while (!path.empty()) {
        std::error_code error;
        if (fs::is_directory(path / "contract" / "schemas", error)) {
            return path;
        }
        const fs::path parent = path.parent_path();
        if (parent == path) break;
        path = parent;
    }
    return {};
}

std::string ReadText(const fs::path& path) {
    std::ifstream in(path);
    REQUIRE_MESSAGE(in.good(), "cannot read " << path);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

json ReadJson(const fs::path& path) {
    return json::parse(ReadText(path));
}

const json& BombPresentation() {
    static const json presentation =
        ReadJson(ProjectRoot() / "mods" / "test" / "presentations"
                 / "bomb_chosen.json");
    return presentation;
}

/** The beats of the first case. */
const json& Beats() {
    return BombPresentation()["binding"]["cases"].at(0)["present"]["beats"];
}

/** One step of the presentation in play order: beats in series, and inside a
 *  beat the authored `atS` (default 0) then file order. */
struct PlacedStep {
    std::size_t beat = 0;
    double at_s = 0;
    json step;
};

std::vector<PlacedStep> StepsInPlayOrder() {
    std::vector<PlacedStep> placed;
    const json& beats = Beats();
    for (std::size_t index = 0; index < beats.size(); ++index) {
        std::vector<PlacedStep> beat_steps;
        for (const json& step : beats.at(index)) {
            const double at_s = step.value("atS", 0.0);
            beat_steps.push_back(PlacedStep{index, at_s, step});
        }
        std::stable_sort(beat_steps.begin(), beat_steps.end(),
                         [](const PlacedStep& left, const PlacedStep& right) {
                             return left.at_s < right.at_s;
                         });
        placed.insert(placed.end(), beat_steps.begin(), beat_steps.end());
    }
    return placed;
}

std::vector<json> Emitters() {
    std::vector<json> emitters;
    for (const PlacedStep& placed : StepsInPlayOrder()) {
        if (placed.step.value("op", std::string()) != "emitParticles") continue;
        const json& payload = placed.step["payload"];
        if (payload.contains("particles")) emitters.push_back(payload["particles"]);
    }
    return emitters;
}

}  // namespace

TEST_CASE("bomb acceptance C1: the entity shader carries the face token") {
    const fs::path root = ProjectRoot();
    REQUIRE_FALSE(root.empty());
    const json entity =
        ReadJson(root / "mods" / "test" / "entities" / "bomb_visual.json");
    const json& components = entity.at("components");
    REQUIRE(components.contains("visual.shader"));
    const json& shader = components.at("visual.shader");
    CHECK(shader.value("shader", std::string()) == "bomb");
    CHECK(shader.value("face", std::string()) == "bomb_sprite");

    // The client carrier feeds the shader sampler from the resolved asset.
    const std::string source = ReadText(
        root / "frontend" / "src" / "lib" / "components" / "game" / "three"
        / "EntityShader.svelte");
    CHECK(source.find("visual.face") != std::string::npos);
    CHECK(source.find("assetTextures.getImage") != std::string::npos);
    CHECK(source.find("uFace") != std::string::npos);
    CHECK(source.find("faceUniform.value = face") != std::string::npos);
}

TEST_CASE("bomb acceptance C2: the bundle declares a probe-clean fragment") {
    const fs::path root = ProjectRoot();
    REQUIRE_FALSE(root.empty());
    const fs::path bundle = root / "mods" / "test" / "assets" / "bomb";
    const json index = ReadJson(bundle / "index.json");
    const json& slots = index.at("slots");
    REQUIRE(slots.contains("shader"));
    bool names_fragment = false;
    for (const json& entry : slots.at("shader")) {
        if (entry.value("file", std::string()) == "bomb.frag") names_fragment = true;
    }
    CHECK(names_fragment);
    const fs::path fragment = bundle / "bomb.frag";
    REQUIRE(fs::exists(fragment));
    const match::modload::ShaderProbeResult probe =
        match::modload::ProbeShader(ReadText(fragment));
    CAPTURE(probe.error);
    CHECK(probe.ok);
}

TEST_CASE("bomb acceptance C3: the fragment wraps the face through a lens") {
    const fs::path root = ProjectRoot();
    REQUIRE_FALSE(root.empty());
    const std::string shader =
        ReadText(root / "mods" / "test" / "assets" / "bomb" / "bomb.frag");
    CHECK(shader.find("uFace") != std::string::npos);
    CHECK(shader.find("uVelocity") != std::string::npos);
    CHECK(shader.find("uTravel") != std::string::npos);
    // Lenient radial term: the barrel/fisheye remap needs a radius and a
    // squared distance, not one exact expression.
    CHECK(shader.find("lens") != std::string::npos);
    CHECK(shader.find("r2") != std::string::npos);
    CHECK(shader.find("bent") != std::string::npos);
}

TEST_CASE("bomb acceptance C4: the flight arcs, spins, scales and lands high") {
    bool saw_wind_up = false;
    bool saw_flight = false;
    for (const PlacedStep& placed : StepsInPlayOrder()) {
        if (placed.step.value("op", std::string()) != "moveEntity") continue;
        const json& payload = placed.step["payload"];
        const bool arc = payload.value("arc", false);
        if (!arc) {
            saw_wind_up = true;
            continue;
        }
        saw_flight = true;
        CAPTURE(payload.dump());
        CHECK(payload.contains("to"));
        CHECK(payload.value("spinDeg", 0.0) > 0.0);
        CHECK(payload.contains("scaleFrom"));
        CHECK(payload.contains("scaleTo"));
        REQUIRE(payload.contains("offset"));
        REQUIRE(payload.at("offset").size() == 3);
        CHECK(payload.at("offset").at(1).get<double>() > 0.0);
        CHECK(payload.value("height", 0.0) > 0.0);
    }
    CHECK(saw_wind_up);
    CHECK(saw_flight);
}

TEST_CASE("bomb acceptance C5/C7: impact, hand reaction, then despawn") {
    const std::vector<PlacedStep> steps = StepsInPlayOrder();
    const auto first_of = [&steps](const std::string& op) -> long {
        for (std::size_t index = 0; index < steps.size(); ++index) {
            if (steps[index].step.value("op", std::string()) == op) {
                return static_cast<long>(index);
            }
        }
        return -1;
    };
    long spawn = -1;
    long wind_up = -1;
    long flight = -1;
    for (std::size_t index = 0; index < steps.size(); ++index) {
        const json& step = steps[index].step;
        if (spawn < 0 && step.value("op", std::string()) == "spawnEntity") {
            spawn = static_cast<long>(index);
        }
        if (step.value("op", std::string()) != "moveEntity") continue;
        const json& payload = step["payload"];
        if (payload.value("arc", false)) {
            if (flight < 0) flight = static_cast<long>(index);
        } else if (wind_up < 0) {
            wind_up = static_cast<long>(index);
        }
    }
    const long flash = first_of("screenFlash");
    const long jolt = first_of("handJolt");
    const long despawn = first_of("despawnEntity");
    INFO("spawn=" << spawn << " wind_up=" << wind_up << " flight=" << flight
                  << " flash=" << flash << " jolt=" << jolt
                  << " despawn=" << despawn);
    REQUIRE(spawn >= 0);
    REQUIRE(wind_up >= 0);
    REQUIRE(flight >= 0);
    REQUIRE(flash >= 0);
    REQUIRE(jolt >= 0);
    REQUIRE(despawn >= 0);
    CHECK(spawn < wind_up);
    CHECK(wind_up < flight);
    CHECK(flight < flash);
    CHECK(flash < jolt);
    CHECK(jolt < despawn);

    // C7: every hand op addresses the seat the payload names.
    for (const PlacedStep& placed : steps) {
        if (placed.step.value("op", std::string()) != "handJolt") continue;
        CHECK(placed.step.value("target", std::string())
              == "seat:$payload.target");
    }
    // The impact beat carries the burst and the sound next to the flash.
    bool impact_has_sound = false;
    bool impact_has_particles = false;
    for (const json& step : Beats().at(steps.at(static_cast<std::size_t>(flash)).beat)) {
        if (step.value("op", std::string()) == "emitSound") impact_has_sound = true;
        if (step.value("op", std::string()) == "emitParticles") impact_has_particles = true;
    }
    CHECK(impact_has_sound);
    CHECK(impact_has_particles);
}

TEST_CASE("bomb acceptance C6: two graded additive bursts") {
    const std::vector<json> emitters = Emitters();
    REQUIRE(emitters.size() >= 2);
    int additive = 0;
    int non_dot = 0;
    bool jitter = false;
    bool grows = false;
    std::vector<std::string> colours;
    for (const json& emitter : emitters) {
        if (emitter.value("additive", false)) ++additive;
        const std::string shape = emitter.value("shape", std::string("dot"));
        if (shape != "dot") ++non_dot;
        if (emitter.value("speedJitter", 0.0) > 0.0
            || emitter.value("sizeJitter", 0.0) > 0.0) {
            jitter = true;
        }
        if (emitter.value("grow", 0.0) > 0.0) grows = true;
        if (emitter.value("additive", false)) {
            colours.push_back(emitter.value("color", std::string()));
        }
    }
    CHECK(additive >= 2);
    CHECK(non_dot >= 2);
    CHECK(jitter);
    CHECK(grows);
    std::sort(colours.begin(), colours.end());
    colours.erase(std::unique(colours.begin(), colours.end()), colours.end());
    CHECK(colours.size() >= 2);
}

TEST_CASE("bomb acceptance C8: the impact flashes red for every viewer") {
    const std::vector<PlacedStep> steps = StepsInPlayOrder();
    const json* flash = nullptr;
    for (const PlacedStep& placed : steps) {
        if (placed.step.value("op", std::string()) == "screenFlash") {
            flash = &placed.step;
            break;
        }
    }
    REQUIRE(flash != nullptr);
    const std::string colour = flash->at("payload").value("color", std::string());
    REQUIRE(colour.size() == 7);
    REQUIRE(colour.front() == '#');
    const long value = std::stol(colour.substr(1), nullptr, 16);
    const long red = (value >> 16) & 0xff;
    const long green = (value >> 8) & 0xff;
    const long blue = value & 0xff;
    CAPTURE(colour);
    CHECK(red >= 0x80);
    CHECK(red > green);
    CHECK(red > blue);
    CHECK(std::find(keys::kBeatOps.begin(), keys::kBeatOps.end(),
                    "screenFlash") != keys::kBeatOps.end());
    CHECK(std::find(keys::kBeatOps.begin(), keys::kBeatOps.end(), "handJolt")
          != keys::kBeatOps.end());
}

TEST_CASE("bomb acceptance C9: the rule emits the reaction before the draw") {
    // INFO: the real-match ordering (+2 draw, no wire change) is pinned by
    //       engine_bomb_test; here the rule file names the emission before the
    //       draw step, so the accepted data cannot reorder them.
    const fs::path root = ProjectRoot();
    REQUIRE_FALSE(root.empty());
    const json rule =
        ReadJson(root / "mods" / "test" / "rules" / "bomb_choose_player.json");
    const json& steps = rule.at("rule").at("steps");
    long emitted = -1;
    long drawn = -1;
    for (std::size_t index = 0; index < steps.size(); ++index) {
        const json& step = steps.at(index);
        if (emitted < 0 && step.contains("emit_event")
            && step.at("emit_event").value("event", std::string())
                   == "test:bomb_chosen") {
            emitted = static_cast<long>(index);
        }
        if (drawn < 0 && step.contains("draw_cards")) {
            drawn = static_cast<long>(index);
        }
    }
    REQUIRE(emitted >= 0);
    REQUIRE(drawn >= 0);
    CHECK(emitted < drawn);
}
