#include <doctest/doctest.h>

#include "hand_size_support.hpp"

#include <match/ecs/components.hpp>
#include <match/engine/match_assembler.hpp>
#include <match/engine/match_instance.hpp>
#include <match/modload/mod_loader.hpp>
#include <match/ops/op_helpers.hpp>

#include <nlohmann/json.hpp>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

/**
 * @file engine_bomb_test.cpp
 * @brief Behavioural proof for the shipped `test:bomb` card.
 *
 * The bomb lost its legacy kind behaviour in Task 8b-2. Its new rules are
 * `uni:wild_choose_color` (the bomb carries the bare `wild` tag) and
 * `test:bomb_choose_player` (prompt `choose_player` then draw two for that
 * seat). This test drives the real shipped content through MatchInstance:
 * play the bomb, answer the colour and player prompts, and check that the
 * chosen seat draws exactly two cards.
 */

namespace fs = std::filesystem;
namespace ecs = match::ecs;
namespace ops = match::ops;
using namespace match::engine;
using namespace match::ecs;
using namespace match::modload;
using nlohmann::json;

namespace {

match::WindowConfig FixedWindow(int64_t ms) {
    match::WindowConfig config;
    config.window_ms = ms;
    config.mode = match::WindowMode::kFixed;
    return config;
}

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

struct Content {
    std::vector<LoadedMod> mods;
    DeckDef deck;
};

bool LoadContent(Content& out) {
    const fs::path root = ProjectRoot();
    if (root.empty()) return false;
    LoadResult load = ScanModsDirectory((root / "mods").string());
    if (!load.ok()) return false;
    out.mods = std::move(load.mods);
    for (const LoadedMod& mod : out.mods) {
        for (const DeckDef& deck : mod.decks) {
            if (deck.deck_id == "test:classic_bombs") out.deck = deck;
        }
    }
    return !out.deck.deck_id.empty();
}

std::unique_ptr<MatchInstance> AssembleBomb(Content& content, int players,
                                            uint64_t seed) {
    MatchAssemblyOptions options;
    options.seed = seed;
    for (int seat = 0; seat < players; ++seat) {
        MatchPlayerSpec spec;
        spec.username = "player" + std::to_string(seat);
        options.players.push_back(spec);
    }
    AssemblyResult result =
        MatchAssembler::Assemble(content.mods, match::testing::WithHandSize(content.deck, 3), options);
    REQUIRE_MESSAGE(result.ok(), "assembly failed");
    match::NowMs clock = [] { return 0; };
    return std::make_unique<MatchInstance>(std::move(result.assembly),
                                           FixedWindow(1000), clock);
}

std::size_t HandSize(const MatchInstance& engine, ecs::Entity player) {
    const ecs::Hand* hand = engine.Store().Get<ecs::Hand>(player);
    return hand == nullptr ? 0 : hand->cards.size();
}

std::optional<ecs::Entity> FindKindCard(MatchInstance& engine,
                                        const std::string& kind_id) {
    for (ecs::Entity card : engine.Registries().cards) {
        const ecs::CardIdentity* identity =
            engine.Store().Get<ecs::CardIdentity>(card);
        if (identity != nullptr && identity->kind_id == kind_id) return card;
    }
    return std::nullopt;
}

void ForceHand(MatchInstance& engine, ecs::Entity player,
               const std::vector<ecs::Entity>& cards) {
    ecs::Hand* hand = engine.Store().Get<ecs::Hand>(player);
    REQUIRE(hand != nullptr);
    const std::vector<ecs::Entity> existing = hand->cards;
    for (ecs::Entity card : existing) {
        ops::MoveCardToZone(engine.Store(), card,
                            ecs::ZoneRef{ecs::ZoneKind::kDrawPile,
                                         ecs::Entity{}});
    }
    for (ecs::Entity card : cards) {
        ops::MoveCardToZone(engine.Store(), card,
                            ecs::ZoneRef{ecs::ZoneKind::kHand, player});
    }
}

}  // namespace

TEST_CASE("engine bomb: the chosen seat draws two") {
    Content content;
    REQUIRE(LoadContent(content));
    std::unique_ptr<MatchInstance> engine = AssembleBomb(content, 3, 7);
    REQUIRE_FALSE(engine->Registries().cards.empty());

    const ecs::Entity player0 = *engine->FindPlayer("player0");
    const ecs::Entity player1 = *engine->FindPlayer("player1");
    const ecs::Entity player2 = *engine->FindPlayer("player2");

    const std::optional<ecs::Entity> bomb =
        FindKindCard(*engine, "test:bomb");
    REQUIRE(bomb.has_value());
    ForceHand(*engine, player0, {*bomb});

    const std::size_t chosen_before = HandSize(*engine, player1);
    const std::size_t other_before = HandSize(*engine, player2);

    REQUIRE(engine->PlayCard("player0", *bomb));

    // INFO: uni's colour rule and the bomb rule both run; answer whichever
    //       prompt is pending until neither is left.
    bool saw_color = false;
    bool saw_player = false;
    for (int step = 0; step < 2; ++step) {
        const std::optional<json> prompt = engine->PendingInput();
        if (!prompt.has_value() && step == 1) break;
        REQUIRE(prompt.has_value());
        const std::string kind = (*prompt)["kind"].get<std::string>();
        CAPTURE(kind);
        CAPTURE(step);
        if (kind == "choose_color") {
            saw_color = true;
            REQUIRE(engine->SubmitInput("player0", "red"));
        } else if (kind == "choose_player") {
            saw_player = true;
            REQUIRE(engine->SubmitInput("player0", "player1"));
        } else {
            FAIL("unexpected bomb prompt kind " << kind);
        }
    }
    CHECK(saw_color);
    CHECK(saw_player);
    CHECK_FALSE(engine->PendingInput().has_value());

    const std::vector<json> events = engine->TakeEvents();
    bool saw_chosen = false;
    for (const json& event : events) {
        if (event.value("type", std::string()) != "mod_event") continue;
        const json& payload = event["payload"];
        if (payload.value("id", std::string()) != "test:bomb_chosen") continue;
        saw_chosen = true;
        const json& fields = payload["payload"];
        CHECK(fields.value("actor", std::string()) == "player0");
        CHECK(fields.value("target", std::string()) == "player1");
    }
    CHECK(saw_chosen);

    CHECK(HandSize(*engine, player1) == chosen_before + 2);
    CHECK(HandSize(*engine, player2) == other_before);
    CHECK_FALSE(engine->WindowOpen());
}
