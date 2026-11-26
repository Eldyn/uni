#include <doctest/doctest.h>

#include <match/ecs/components.hpp>
#include <match/engine/match_assembler.hpp>
#include <match/engine/match_instance.hpp>
#include <match/modload/mod_loader.hpp>
#include <match/ops/op_helpers.hpp>
#include <match/timers.hpp>

#include <nlohmann/json.hpp>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

/**
 * @file engine_clocks_test.cpp
 * @brief Separate turn and prompt clocks (`MatchInstance::SyncClocks`).
 *
 * The turn clock is armed once per turn and never re-armed by an action inside
 * it; a pending prompt pauses the turn clock and runs its own deadline; the
 * next turn starts from a fresh full clock.
 */

namespace fs = std::filesystem;
namespace ecs = match::ecs;
namespace ops = match::ops;
using namespace match::engine;
using namespace match::modload;

namespace {

using nlohmann::json;

constexpr int64_t kTimeLimitMs = 15'000;

struct FakeClock {
    int64_t now = 0;

    match::NowMs Fn() {
        return [this]() { return now; };
    }
};

fs::path ProjectRoot() {
    fs::path p(__FILE__);
    while (!p.empty()) {
        std::error_code ec;
        if (fs::is_directory(p / "contract" / "schemas", ec)) return p;
        fs::path parent = p.parent_path();
        if (parent == p) break;
        p = parent;
    }
    return {};
}

std::unique_ptr<MatchInstance> MakeUniEngine(
    match::NowMs clock,
    const std::vector<std::string>& active_mods = {"uni"}) {
    LoadResult load = ScanModsDirectory((ProjectRoot() / "mods").string());
    REQUIRE(load.ok());
    DeckDef classic;
    for (const LoadedMod& mod : load.mods) {
        for (const DeckDef& deck : mod.decks) {
            if (deck.deck_id == "uni:classic") classic = deck;
        }
    }
    REQUIRE_FALSE(classic.deck_id.empty());
    classic.mods = active_mods;

    MatchAssemblyOptions options;
    options.seed = 42;
    for (int i = 0; i < 2; ++i) {
        MatchPlayerSpec spec;
        spec.username = "player" + std::to_string(i);
        options.players.push_back(spec);
    }
    AssemblyResult result =
        MatchAssembler::Assemble(load.mods, classic, options);
    REQUIRE(result.ok());
    return std::make_unique<MatchInstance>(std::move(result.assembly),
                                           match::WindowConfig{},
                                           std::move(clock));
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

std::optional<ecs::Entity> FindCard(MatchInstance& engine,
                                    const std::string& color,
                                    const std::string& label) {
    for (ecs::Entity card : engine.Registries().cards) {
        const ecs::FaceSpec* face = engine.Store().Get<ecs::FaceSpec>(card);
        if (face != nullptr && face->color == color && face->label == label) {
            return card;
        }
    }
    return std::nullopt;
}

int64_t PromptDeadline(const MatchInstance& engine) {
    const std::optional<json> pending = engine.PendingInput();
    REQUIRE(pending.has_value());
    return pending->value("deadline_ms", int64_t{0});
}

void SetActiveType(MatchInstance& engine, const std::string& type) {
    ecs::ActiveTypeReq* req = engine.Store().Get<ecs::ActiveTypeReq>(
        engine.Assembly().registries.match);
    REQUIRE(req != nullptr);
    req->type = type;
}

ecs::PileContents* DrawPile(MatchInstance& engine) {
    for (ecs::Entity pile : engine.Store().EntitiesWith<ecs::PileContents>()) {
        ecs::PileContents* contents = engine.Store().Get<ecs::PileContents>(pile);
        if (contents != nullptr && contents->kind == ecs::PileKind::kDraw) {
            return contents;
        }
    }
    return nullptr;
}

bool MoveToDrawTop(MatchInstance& engine, ecs::Entity card) {
    return ops::MoveCardToZone(
        engine.Store(), card,
        ecs::ZoneRef{ecs::ZoneKind::kDrawPile, ecs::Entity{}});
}

std::optional<ecs::Entity> DrawPileCard(MatchInstance& engine,
                                         const std::string& color,
                                         const std::string& label) {
    ecs::PileContents* pile = DrawPile(engine);
    if (pile == nullptr) return std::nullopt;
    for (ecs::Entity card : pile->cards) {
        const ecs::FaceSpec* face = engine.Store().Get<ecs::FaceSpec>(card);
        if (face != nullptr && face->color == color && face->label == label) {
            return card;
        }
    }
    return std::nullopt;
}

int64_t DrawnCardCount(const MatchInstance& engine) {
    int64_t count = 0;
    for (const json& event : engine.Events()) {
        if (event.value("type", std::string()) != "cards_drawn") continue;
        const json body = event.value("payload", json::object());
        count += body.value("count", int64_t{0});
    }
    return count;
}

}  // namespace

TEST_CASE("engine clocks: the turn clock is armed once per turn") {
    FakeClock clock;
    std::unique_ptr<MatchInstance> engine = MakeUniEngine(clock.Fn());

    engine->SyncClocks(kTimeLimitMs);
    CHECK(engine->CurrentTurnDeadlineMs() == kTimeLimitMs);

    clock.now = 4'000;
    engine->SyncClocks(kTimeLimitMs);
    CHECK(engine->CurrentTurnDeadlineMs() == kTimeLimitMs);
}

TEST_CASE("engine clocks: a prompt pauses the turn and runs its own clock") {
    FakeClock clock;
    std::unique_ptr<MatchInstance> engine = MakeUniEngine(clock.Fn());

    const ecs::Entity player0 = *engine->FindPlayer("player0");
    const std::optional<ecs::Entity> wild = FindCard(*engine, "white", "jolly");
    const std::optional<ecs::Entity> filler = FindCard(*engine, "blue", "5");
    REQUIRE(wild.has_value());
    REQUIRE(filler.has_value());
    ForceHand(*engine, player0, {*wild, *filler});
    REQUIRE(engine->GetCurrentPlayerUsername() == "player0");

    engine->SyncClocks(kTimeLimitMs);
    engine->TakeEvents();

    clock.now = 3'000;
    REQUIRE(engine->PlayCard("player0", *wild));
    engine->SyncClocks(kTimeLimitMs);
    CHECK(engine->CurrentTurnDeadlineMs() == 0);
    CHECK(engine->Timers().Turn().RemainingMs() == kTimeLimitMs - 3'000);
    CHECK(PromptDeadline(*engine) == 3'000 + kTimeLimitMs);

    clock.now = 10'000;
    engine->SyncClocks(kTimeLimitMs);
    CHECK(PromptDeadline(*engine) == 3'000 + kTimeLimitMs);

    REQUIRE(engine->SubmitInput("player0", "red"));
    engine->SyncClocks(kTimeLimitMs);
    REQUIRE(engine->GetCurrentPlayerUsername() == "player1");
    CHECK(engine->CurrentTurnDeadlineMs() == 10'000 + kTimeLimitMs);
}

TEST_CASE("engine clocks: a prompt after N draws gets N draw-grace budgets") {
    FakeClock clock;
    std::unique_ptr<MatchInstance> engine = MakeUniEngine(
        clock.Fn(), {"uni", "progressive", "force_play"});

    const ecs::Entity player0 = *engine->FindPlayer("player0");
    const std::optional<ecs::Entity> blue = DrawPileCard(*engine, "blue", "5");
    const std::optional<ecs::Entity> wild = DrawPileCard(*engine, "white", "jolly");
    REQUIRE(blue.has_value());
    REQUIRE(wild.has_value());
    REQUIRE(ops::MoveCardToZone(
        engine->Store(), *blue,
        ecs::ZoneRef{ecs::ZoneKind::kDiscardPile, ecs::Entity{}}));
    REQUIRE(MoveToDrawTop(*engine, *wild));
    SetActiveType(*engine, "blue");

    engine->SyncClocks(kTimeLimitMs);
    engine->TakeEvents();

    clock.now = 3'000;
    REQUIRE(engine->DrawCard("player0"));
    const std::optional<json> pending = engine->PendingInput();
    REQUIRE(pending.has_value());
    CHECK((*pending)["kind"] == "choose_color");
    const int64_t drawn = DrawnCardCount(*engine);
    REQUIRE(drawn > 0);

    engine->SyncClocks(kTimeLimitMs);
    CHECK(PromptDeadline(*engine) == 3'000 + kTimeLimitMs
          + drawn * kPromptDrawGracePerCardMs);
}

TEST_CASE("engine clocks: a prompt without a draw gets no grace") {
    FakeClock clock;
    std::unique_ptr<MatchInstance> engine = MakeUniEngine(clock.Fn());

    const ecs::Entity player0 = *engine->FindPlayer("player0");
    const std::optional<ecs::Entity> wild = FindCard(*engine, "white", "jolly");
    REQUIRE(wild.has_value());
    ForceHand(*engine, player0, {*wild});

    engine->SyncClocks(kTimeLimitMs);
    engine->TakeEvents();

    clock.now = 2'000;
    REQUIRE(engine->PlayCard("player0", *wild));
    REQUIRE(engine->PendingInput().has_value());
    CHECK(DrawnCardCount(*engine) == 0);

    engine->SyncClocks(kTimeLimitMs);
    CHECK(PromptDeadline(*engine) == 2'000 + kTimeLimitMs);
}

TEST_CASE("engine clocks: draw grace counts only the owner's cards and caps") {
    const ecs::Entity owner{3, 0};
    const ecs::Entity other{4, 0};
    const auto drawn = [](ecs::Entity player, int64_t count) {
        return json{{"type", "cards_drawn"},
                    {"payload", json{{"player", json{{"index", player.index},
                                                      {"generation", player.generation}}},
                                      {"count", count}}}};
    };

    const std::vector<json> mixed = {
        drawn(owner, 2), drawn(other, 9), drawn(owner, 1)};
    CHECK(PromptDrawGraceMs(mixed, owner, "alice")
          == 3 * kPromptDrawGracePerCardMs);
    CHECK(PromptDrawGraceMs(mixed, other, "bob") == kPromptDrawGraceCapMs);

    const std::vector<json> many = {drawn(owner, 10)};
    CHECK(PromptDrawGraceMs(many, owner, "alice") == kPromptDrawGraceCapMs);
}
