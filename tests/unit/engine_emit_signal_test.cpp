#include <doctest/doctest.h>

#include <match/engine/match_assembler.hpp>
#include <match/engine/match_instance.hpp>
#include <match/ecs/components.hpp>
#include <match/modload/mod_loader.hpp>
#include <match/modload/rule_schema.hpp>
#include <match/modload/step_compiler.hpp>
#include <match/ops/op_helpers.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

/**
 * @file engine_emit_signal_test.cpp
 * @brief A canonical `emit_signal` step produces the legacy `signal` packet.
 *
 * The untyped packet verb is the one shipped content calls; the test runs the
 * canonical step next to a hand-built legacy node on the same hook and compares
 * the resulting `signal` descriptor, so the two surfaces cannot drift.
 */

namespace fs = std::filesystem;
namespace ecs = match::ecs;
namespace ops = match::ops;
using namespace match::engine;
using namespace match::modload;
using nlohmann::json;

namespace {

fs::path ProjectRoot() {
    fs::path path(__FILE__);
    while (!path.empty()) {
        std::error_code error;
        if (fs::is_directory(path / "contract" / "schemas", error)) {
            return path;
        }
        fs::path parent = path.parent_path();
        if (parent == path) break;
        path = parent;
    }
    return {};
}

struct Content {
    std::vector<LoadedMod> mods;
    DeckDef classic;
};

Content LoadContent() {
    Content content;
    LoadResult load = ScanModsDirectory((ProjectRoot() / "mods").string());
    REQUIRE(load.ok());
    content.mods = std::move(load.mods);
    for (const LoadedMod& mod : content.mods) {
        for (const DeckDef& deck : mod.decks) {
            if (deck.deck_id == "uni:classic") content.classic = deck;
        }
    }
    REQUIRE_FALSE(content.classic.deck_id.empty());
    return content;
}

std::unique_ptr<MatchInstance> MakeEngine(Content& content) {
    DeckDef deck = content.classic;
    deck.mods = {"uni"};
    MatchAssemblyOptions options;
    options.starting_cards = 7;
    options.seed = 42;
    for (int index = 0; index < 3; ++index) {
        MatchPlayerSpec spec;
        spec.username = "player" + std::to_string(index);
        options.players.push_back(spec);
    }
    AssemblyResult result =
        MatchAssembler::Assemble(content.mods, deck, options);
    REQUIRE_MESSAGE(result.ok(), "assembly failed");
    return std::make_unique<MatchInstance>(std::move(result.assembly),
                                           match::WindowConfig{},
                                           [] { return 0; });
}

/** @brief Subscribe one graph to the match's `after:play` hook. */
void AttachSystem(MatchInstance& engine, BehaviorGraph graph,
                  const std::string& source_id) {
    MatchAssembly& assembly = engine.Assembly();
    ModSystem system;
    system.mod_id = "test";
    system.registration_index = 0;
    system.hook = ecs::HookId{"play", ecs::HookPhase::kAfter};
    system.source_id = source_id;
    system.graph = std::move(graph);
    const std::size_t index = assembly.systems.size();
    assembly.systems.push_back(std::move(system));
    assembly.bus.Subscribe(
        "test", 0, assembly.systems[index].hook,
        [&assembly, index](ecs::HookPayload& payload) {
            assembly.RunSystem(index, payload);
        });
}

/** @brief One legal numbered card matching the active colour. */
std::optional<ecs::Entity> LegalNumbered(MatchInstance& engine) {
    const json active = engine.ExportState()["active_type"];
    REQUIRE(active.is_string());
    const ecs::PileContents* discard = engine.Store().Get<ecs::PileContents>(
        engine.Registries().discard_pile);
    for (ecs::Entity card : engine.Registries().cards) {
        if (discard != nullptr && !discard->cards.empty()
            && card == discard->cards.back()) {
            continue;
        }
        const ecs::FaceSpec* face = engine.Store().Get<ecs::FaceSpec>(card);
        if (face == nullptr || face->color != active.get<std::string>()
            || face->label.size() != 1
            || std::isdigit(static_cast<unsigned char>(face->label[0])) == 0) {
            continue;
        }
        const ecs::CardBehavior* behavior =
            engine.Store().Get<ecs::CardBehavior>(card);
        if (behavior != nullptr && !behavior->triggers.empty()) continue;
        return card;
    }
    return std::nullopt;
}

void ForceHand(MatchInstance& engine, ecs::Entity player, ecs::Entity card) {
    ecs::Hand* hand = engine.Store().Get<ecs::Hand>(player);
    REQUIRE(hand != nullptr);
    for (ecs::Entity existing : hand->cards) {
        ops::MoveCardToZone(engine.Store(), existing,
                            ecs::ZoneRef{ecs::ZoneKind::kDrawPile,
                                         ecs::Entity{}});
    }
    ops::MoveCardToZone(engine.Store(), card,
                        ecs::ZoneRef{ecs::ZoneKind::kHand, player});
}

std::vector<json> SignalsNamed(const MatchInstance& engine,
                               const std::string& name) {
    std::vector<json> found;
    for (const json& event : engine.Events()) {
        if (event.value("type", "") != "signal") continue;
        const json& payload = event["payload"];
        if (payload.value("name", "") == name) found.push_back(payload);
    }
    return found;
}

BehaviorGraph LegacySignalGraph(const std::string& name, const json& payload) {
    BehaviorGraph graph;
    graph.nodes = json::array(
        {json{{"id", "n0"},
              {"op", "emit_signal"},
              {"args", json{{"name", name}, {"payload", payload}}}}});
    graph.raw = json{{"nodes", graph.nodes}};
    return graph;
}

BehaviorGraph CanonicalSignalGraph(const std::string& name,
                                   const json& payload) {
    json step = json{{"emit_signal", json{{"name", name}}}};
    if (!payload.is_null()) step["emit_signal"]["payload"] = payload;
    const StepCompileResult compiled = CompileSteps(
        json::array({step}), RuleSchema("play"), "rules/x.json", "/steps");
    REQUIRE(compiled.diagnostics.empty());
    return compiled.graph;
}

}  // namespace

TEST_CASE("engine emit_signal: the canonical step emits the legacy packet") {
    Content content = LoadContent();
    std::unique_ptr<MatchInstance> engine = MakeEngine(content);

    const std::string name = "task8b1:signal";
    const json payload = json{{"source", "graph"}};
    AttachSystem(*engine, LegacySignalGraph(name, payload), "test:legacy");
    AttachSystem(*engine, CanonicalSignalGraph(name, payload),
                 "test:canonical");

    const ecs::Entity player0 = *engine->FindPlayer("player0");
    const std::optional<ecs::Entity> card = LegalNumbered(*engine);
    REQUIRE(card.has_value());
    ForceHand(*engine, player0, *card);
    REQUIRE(engine->PlayCard("player0", *card));

    const std::vector<json> signals = SignalsNamed(*engine, name);
    REQUIRE(signals.size() == 2);
    CHECK(signals[0] == signals[1]);
    CHECK(signals[0] == json{{"name", name}, {"payload", payload}});
}

TEST_CASE("engine emit_signal: a missing payload is an empty object") {
    Content content = LoadContent();
    std::unique_ptr<MatchInstance> engine = MakeEngine(content);
    AttachSystem(*engine, CanonicalSignalGraph("task8b1:empty", json()),
                 "test:canonical");

    const ecs::Entity player0 = *engine->FindPlayer("player0");
    const std::optional<ecs::Entity> card = LegalNumbered(*engine);
    REQUIRE(card.has_value());
    ForceHand(*engine, player0, *card);
    REQUIRE(engine->PlayCard("player0", *card));

    const std::vector<json> signals = SignalsNamed(*engine, "task8b1:empty");
    REQUIRE(signals.size() == 1);
    CHECK(signals[0]["payload"] == json::object());
}
