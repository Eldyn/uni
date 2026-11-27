#include <doctest/doctest.h>

#include "hand_size_support.hpp"

#include <match/ecs/components.hpp>
#include <match/engine/match_assembler.hpp>
#include <match/engine/match_instance.hpp>
#include <match/modload/mod_loader.hpp>
#include <match/ops/op_helpers.hpp>
#include <match/status.hpp>
#include <match/timers.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

/**
 * @file engine_debt_reaction_test.cpp
 * @brief Debt resolution across draw_stacking and reverse_deflection windows.
 *
 * A winning response leaves the debt on a new seat and re-opens the window.
 * The close must draw that debt once and clear the status; the draw itself
 * ends the holder's turn. Both mods own a default route on the merged window,
 * so a stale route must not draw a seat whose debt is already gone.
 */

namespace fs = std::filesystem;
namespace ecs = match::ecs;
namespace ops = match::ops;
using namespace match::engine;
using namespace match::modload;
using nlohmann::json;

namespace {

struct FakeClock {
    int64_t now = 0;

    match::NowMs Fn() { return [this]() { return now; }; }
};

match::WindowConfig FixedWindow(int64_t ms) {
    match::WindowConfig config;
    config.window_ms = ms;
    config.mode = match::WindowMode::kFixed;
    return config;
}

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
            if (deck.deck_id == "uni:classic") out.deck = deck;
        }
    }
    return !out.deck.deck_id.empty();
}

MatchAssemblyOptions Players(int count, uint64_t seed) {
    MatchAssemblyOptions options;
    options.seed = seed;
    for (int i = 0; i < count; ++i) {
        MatchPlayerSpec spec;
        spec.username = "player" + std::to_string(i);
        options.players.push_back(spec);
    }
    return options;
}

std::unique_ptr<MatchInstance> MakeEngine(Content& content, FakeClock& clock) {
    DeckDef deck = content.deck;
    deck.mods = {"uni", "draw_stacking", "reverse_deflection"};
    AssemblyResult result = MatchAssembler::Assemble(
        content.mods, match::testing::WithHandSize(deck, 7), Players(3, 42));
    REQUIRE(result.ok());
    return std::make_unique<MatchInstance>(std::move(result.assembly),
                                           FixedWindow(1000), clock.Fn());
}

std::size_t HandSize(const MatchInstance& engine, ecs::Entity player) {
    const ecs::Hand* hand = engine.Store().Get<ecs::Hand>(player);
    return hand == nullptr ? 0 : hand->cards.size();
}

void ForceHand(MatchInstance& engine, ecs::Entity player,
               const std::vector<ecs::Entity>& cards) {
    ecs::Hand* hand = engine.Store().Get<ecs::Hand>(player);
    REQUIRE(hand != nullptr);
    for (ecs::Entity card : hand->cards) {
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
                                    const std::string& label,
                                    ecs::Entity excluded = ecs::Entity{}) {
    for (ecs::Entity card : engine.Registries().cards) {
        if (card == excluded) continue;
        const ecs::FaceSpec* face = engine.Store().Get<ecs::FaceSpec>(card);
        if (face != nullptr && face->color == color && face->label == label) {
            return card;
        }
    }
    return std::nullopt;
}

int64_t DebtOf(MatchInstance& engine, ecs::Entity player) {
    const ecs::Status* debt = match::status::Find(
        engine.Store(), player, ops::DrawDebtStatusId(&engine.Registries()));
    return debt == nullptr ? 0 : debt->magnitude;
}

/** @brief Table after player0 opened a blue +2 into two reaction windows. */
struct DebtTable {
    std::unique_ptr<MatchInstance> engine;
    ecs::Entity player0{};
    ecs::Entity player1{};
    ecs::Entity player2{};
    ecs::Entity draw2{};
    ecs::Entity answer{};
};

DebtTable OpenDebt(Content& content, FakeClock& clock,
                   const std::string& answer_label,
                   const std::string& answer_color = "blue",
                   const std::string& penalty_label = "+2",
                   const std::string& penalty_color = "blue",
                   bool choose_wild = false) {
    DebtTable table;
    table.engine = MakeEngine(content, clock);
    MatchInstance& engine = *table.engine;
    table.player0 = *engine.FindPlayer("player0");
    table.player1 = *engine.FindPlayer("player1");
    table.player2 = *engine.FindPlayer("player2");

    const std::optional<ecs::Entity> draw2 =
        FindCard(engine, penalty_color, penalty_label);
    const std::optional<ecs::Entity> answer =
        FindCard(engine, answer_color, answer_label, *draw2);
    const std::optional<ecs::Entity> filler0 = FindCard(engine, "blue", "5");
    const std::optional<ecs::Entity> filler1 = FindCard(engine, "blue", "6");
    const std::optional<ecs::Entity> filler2 = FindCard(engine, "blue", "7");
    REQUIRE(draw2.has_value());
    REQUIRE(answer.has_value());
    REQUIRE(filler0.has_value());
    REQUIRE(filler1.has_value());
    REQUIRE(filler2.has_value());
    table.draw2 = *draw2;
    table.answer = *answer;
    ForceHand(engine, table.player0, {table.draw2, *filler0});
    ForceHand(engine, table.player1, {table.answer, *filler1});
    ForceHand(engine, table.player2, {*filler2});
    engine.Store().Get<ecs::ActiveTypeReq>(engine.Registries().match)->type =
        "blue";
    REQUIRE(engine.PlayCard("player0", table.draw2));
    if (choose_wild) REQUIRE(engine.SubmitInput("player0", "blue"));
    REQUIRE(engine.WindowOpen());
    REQUIRE(DebtOf(engine, table.player1) == (choose_wild ? 4 : 2));
    return table;
}

/** @brief Passes the only responder of the re-opened window. */
void CloseWindow(MatchInstance& engine) {
    const json window = engine.ExportWindow();
    REQUIRE(window["responders"].is_array());
    REQUIRE(window["responders"].size() == 1);
    REQUIRE(engine.PassWindow(window["responders"][0].get<std::string>()));
    CHECK_FALSE(engine.WindowOpen());
}

/** @brief Indices of `cards_drawn` events that pay a debt on `seat`. */
std::vector<std::size_t> DebtDraws(MatchInstance& engine, ecs::Entity seat,
                                   int64_t expected_count) {
    std::vector<std::size_t> indices;
    std::size_t index = 0;
    for (const json& event : engine.Events()) {
        if (event.value("type", "") != "cards_drawn") {
            ++index;
            continue;
        }
        const json& payload = event["payload"];
        const json player = payload.value("player", json(nullptr));
        if (player.is_object()
            && player.value("index", -1)
                   == static_cast<int>(seat.index)
            && payload.value("from_debt", false)
            && payload.value("count", -1) == expected_count) {
            indices.push_back(index);
        }
        ++index;
    }
    return indices;
}

/** @brief Number of `status_removed` events clearing debt on `seat`. */
std::size_t DebtClears(MatchInstance& engine, ecs::Entity seat) {
    std::size_t count = 0;
    for (const json& event : engine.Events()) {
        if (event.value("type", "") != "status_removed") continue;
        const json target = event["payload"].value("target", json(nullptr));
        if (!target.is_object()
            || target.value("index", -1) != static_cast<int>(seat.index)) {
            continue;
        }
        if (event["payload"].value("status_kind", "")
            == ops::DrawDebtStatusId(&engine.Registries())) {
            ++count;
        }
    }
    return count;
}

/** @brief Number of `cards_drawn` events that drew no cards at all. */
std::size_t EmptyDraws(MatchInstance& engine) {
    std::size_t count = 0;
    for (const json& event : engine.Events()) {
        if (event.value("type", "") != "cards_drawn") continue;
        if (event["payload"].value("count", -1) == 0) ++count;
    }
    return count;
}

/** @brief Indices of `turn_skipped` events naming `seat`. */
std::vector<std::size_t> Skips(MatchInstance& engine, ecs::Entity seat) {
    std::vector<std::size_t> indices;
    std::size_t index = 0;
    for (const json& event : engine.Events()) {
        if (event.value("type", "") == "turn_skipped") {
            const json target = event["payload"].value("target",
                                                       json(nullptr));
            if (target.is_object()
                && target.value("index", -1)
                       == static_cast<int>(seat.index)) {
                indices.push_back(index);
            }
        }
        ++index;
    }
    return indices;
}

/** @brief Number of `direction_changed` events. */
std::size_t DirectionChanges(MatchInstance& engine) {
    std::size_t count = 0;
    for (const json& event : engine.Events()) {
        if (event.value("type", "") == "direction_changed") ++count;
    }
    return count;
}

int CurrentDirection(MatchInstance& engine) {
    const ecs::MatchMeta* meta =
        engine.Store().Get<ecs::MatchMeta>(engine.Registries().match);
    REQUIRE(meta != nullptr);
    return static_cast<int>(meta->direction);
}

/** @brief Payload of the last `turn_advance` event, or null. */
json LastTurnAdvance(MatchInstance& engine) {
    json payload = json(nullptr);
    for (const json& event : engine.Events()) {
        if (event.value("type", "") == "turn_advance") {
            payload = event["payload"];
        }
    }
    return payload;
}

/** @brief First index of an event of `type`, or the event count. */
std::size_t FirstEvent(MatchInstance& engine, const std::string& type) {
    std::size_t index = 0;
    for (const json& event : engine.Events()) {
        if (event.value("type", "") == type) return index;
        ++index;
    }
    return index;
}

/** @brief Seat holding the turn, or an invalid entity. */
ecs::Entity CurrentSeat(MatchInstance& engine) {
    for (ecs::Entity seat : engine.Registries().players) {
        const ecs::TurnState* turn = engine.Store().Get<ecs::TurnState>(seat);
        if (turn != nullptr && turn->is_current) return seat;
    }
    return ecs::Entity{};
}

/** @brief Last index of an event of `type`, or the event count. */
std::size_t LastEvent(MatchInstance& engine, const std::string& type) {
    std::size_t found = engine.Events().size();
    std::size_t index = 0;
    for (const json& event : engine.Events()) {
        if (event.value("type", "") == type) found = index;
        ++index;
    }
    return found;
}

}  // namespace

TEST_CASE("engine debt reaction: a reverse answer pays the attacker first") {
    Content content;
    REQUIRE(LoadContent(content));
    FakeClock clock;
    DebtTable table = OpenDebt(content, clock, "reverse", "blue",
                               "jolly_draw4", "white", true);
    MatchInstance& engine = *table.engine;
    const int direction_before = CurrentDirection(engine);

    const std::size_t hand0 = HandSize(engine, table.player0);
    const std::size_t hand1 = HandSize(engine, table.player1);
    REQUIRE(engine.PlayCard("player1", table.answer));
    REQUIRE(engine.WindowOpen());
    CHECK(DebtOf(engine, table.player0) == 4);
    CloseWindow(engine);

    // INFO: the attacker pays the whole debt; the responder draws nothing.
    CHECK(DebtOf(engine, table.player0) == 0);
    CHECK(HandSize(engine, table.player0) == hand0 + 4);
    CHECK(DebtOf(engine, table.player1) == 0);
    CHECK(HandSize(engine, table.player1) == hand1 - 1);
    CHECK(DebtClears(engine, table.player0) == 1);
    const std::vector<std::size_t> draws =
        DebtDraws(engine, table.player0, 4);
    REQUIRE(draws.size() == 1);

    // INFO: draw, then direction, then one advance from the payer.
    const std::size_t reverse_index = FirstEvent(engine, "direction_changed");
    REQUIRE(reverse_index < engine.Events().size());
    CHECK(draws[0] < reverse_index);
    CHECK(DirectionChanges(engine) == 1);
    CHECK(CurrentDirection(engine) == -direction_before);
    CHECK(Skips(engine, table.player0).empty());
    CHECK(Skips(engine, table.player1).empty());
    CHECK(CurrentSeat(engine) == table.player2);
    const json advance = LastTurnAdvance(engine);
    REQUIRE(advance.is_object());
    CHECK(advance.value("direction", 0) == -1);
    CHECK(advance["to"] == json{{"index", table.player2.index},
                                {"generation", table.player2.generation}});
}

TEST_CASE("engine debt reaction: a passed +4 draws before the next seat") {
    Content content;
    REQUIRE(LoadContent(content));
    FakeClock clock;
    DebtTable table = OpenDebt(content, clock, "reverse", "blue",
                               "jolly_draw4", "white", true);
    MatchInstance& engine = *table.engine;
    const int direction_before = CurrentDirection(engine);

    const std::size_t hand1 = HandSize(engine, table.player1);
    REQUIRE(engine.PassWindow("player1"));
    CHECK_FALSE(engine.WindowOpen());

    CHECK(DebtOf(engine, table.player1) == 0);
    CHECK(HandSize(engine, table.player1) == hand1 + 4);
    REQUIRE(DebtDraws(engine, table.player1, 4).size() == 1);
    CHECK(DirectionChanges(engine) == 0);
    CHECK(CurrentDirection(engine) == direction_before);
    CHECK(CurrentSeat(engine) == table.player2);
}

TEST_CASE("engine debt reaction: a stack moves the debt to the next seat") {
    Content content;
    REQUIRE(LoadContent(content));
    FakeClock clock;
    DebtTable table = OpenDebt(content, clock, "+2");
    MatchInstance& engine = *table.engine;
    const int direction_before = CurrentDirection(engine);

    const std::size_t hand1 = HandSize(engine, table.player1);
    const std::size_t hand2 = HandSize(engine, table.player2);
    REQUIRE(engine.PlayCard("player1", table.answer));
    REQUIRE(engine.WindowOpen());
    CHECK(DebtOf(engine, table.player2) == 4);

    CloseWindow(engine);

    CHECK(DebtOf(engine, table.player2) == 0);
    CHECK(HandSize(engine, table.player1) == hand1 - 1);
    CHECK(HandSize(engine, table.player2) == hand2 + 4);
    REQUIRE(DebtDraws(engine, table.player2, 4).size() == 1);
    CHECK(DirectionChanges(engine) == 0);
    CHECK(CurrentDirection(engine) == direction_before);
    CHECK(CurrentSeat(engine) == table.player0);
    CHECK(Skips(engine, table.player1).empty());
    CHECK(Skips(engine, table.player2).empty());
}

TEST_CASE("engine debt reaction: the live draw, skip, reverse sequence") {
    Content content;
    REQUIRE(LoadContent(content));
    FakeClock clock;
    DebtTable table = OpenDebt(content, clock, "reverse");
    MatchInstance& engine = *table.engine;

    const std::size_t hand1 = HandSize(engine, table.player1);
    REQUIRE(engine.PassWindow("player1"));
    CHECK(HandSize(engine, table.player1) == hand1 + 2);
    REQUIRE(DebtDraws(engine, table.player1, 2).size() == 1);
    CHECK(CurrentSeat(engine) == table.player2);

    const std::optional<ecs::Entity> reverse =
        FindCard(engine, "blue", "reverse");
    REQUIRE(reverse.has_value());
    ForceHand(engine, table.player2, {*reverse});
    REQUIRE(engine.PlayCard("player2", *reverse));

    CHECK(DirectionChanges(engine) == 1);
    CHECK(DebtOf(engine, table.player1) == 0);
    CHECK(CurrentSeat(engine) == table.player1);
}

TEST_CASE("engine debt reaction: a stack response resolves the debt once") {
    Content content;
    REQUIRE(LoadContent(content));
    FakeClock clock;
    DebtTable table = OpenDebt(content, clock, "+2");
    MatchInstance& engine = *table.engine;

    REQUIRE(engine.PlayCard("player1", table.answer));
    REQUIRE(engine.WindowOpen());
    CHECK(DebtOf(engine, table.player2) == 4);
    const std::size_t hand0 = HandSize(engine, table.player0);
    const std::size_t hand1 = HandSize(engine, table.player1);
    const std::size_t hand2 = HandSize(engine, table.player2);

    CloseWindow(engine);

    // INFO: the stack carries 2 + 2 on; the new victim draws it once.
    CHECK(DebtOf(engine, table.player2) == 0);
    CHECK(HandSize(engine, table.player2) == hand2 + 4);
    REQUIRE(DebtDraws(engine, table.player2, 4).size() == 1);
    CHECK(DebtClears(engine, table.player2) == 1);
    CHECK(EmptyDraws(engine) == 0);
    CHECK(HandSize(engine, table.player0) == hand0);
    CHECK(DebtOf(engine, table.player0) == 0);
    CHECK(HandSize(engine, table.player1) == hand1);
    CHECK(DebtOf(engine, table.player1) == 0);
    CHECK(Skips(engine, table.player2).empty());
    CHECK(CurrentSeat(engine) == table.player0);
}

TEST_CASE("engine debt reaction: no response still draws and clears") {
    Content content;
    REQUIRE(LoadContent(content));
    FakeClock clock;
    DebtTable table = OpenDebt(content, clock, "reverse");
    MatchInstance& engine = *table.engine;

    const std::size_t hand1 = HandSize(engine, table.player1);
    REQUIRE(engine.PassWindow("player1"));
    CHECK_FALSE(engine.WindowOpen());

    CHECK(DebtOf(engine, table.player1) == 0);
    CHECK(HandSize(engine, table.player1) == hand1 + 2);
    REQUIRE(DebtDraws(engine, table.player1, 2).size() == 1);
    CHECK(EmptyDraws(engine) == 0);
    CHECK(Skips(engine, table.player1).empty());
    CHECK(CurrentSeat(engine) == table.player2);
}

TEST_CASE("engine debt reaction: a +4 response resolves the debt once") {
    Content content;
    REQUIRE(LoadContent(content));
    FakeClock clock;
    DebtTable table = OpenDebt(content, clock, "jolly_draw4", "white");
    MatchInstance& engine = *table.engine;

    const std::size_t hand0 = HandSize(engine, table.player0);
    REQUIRE(engine.PlayCard("player1", table.answer));
    // INFO: the response graph stays undrained, so no colour prompt parks.
    CHECK_FALSE(engine.PendingInput().has_value());
    REQUIRE(engine.WindowOpen());
    CHECK(DebtOf(engine, table.player2) == 6);
    const std::size_t hand1 = HandSize(engine, table.player1);
    const std::size_t hand2 = HandSize(engine, table.player2);

    CloseWindow(engine);

    CHECK(DebtOf(engine, table.player2) == 0);
    CHECK(HandSize(engine, table.player2) == hand2 + 6);
    REQUIRE(DebtDraws(engine, table.player2, 6).size() == 1);
    CHECK(DebtClears(engine, table.player2) == 1);
    CHECK(EmptyDraws(engine) == 0);
    CHECK(HandSize(engine, table.player0) == hand0);
    CHECK(DebtOf(engine, table.player0) == 0);
    CHECK(HandSize(engine, table.player1) == hand1);
    CHECK(DebtOf(engine, table.player1) == 0);
}

TEST_CASE("engine debt reaction: a +2 then +4 chain resolves once") {
    Content content;
    REQUIRE(LoadContent(content));
    FakeClock clock;
    DebtTable table = OpenDebt(content, clock, "+2");
    MatchInstance& engine = *table.engine;

    const std::optional<ecs::Entity> wild4 =
        FindCard(engine, "white", "jolly_draw4");
    const std::optional<ecs::Entity> filler2 = FindCard(engine, "blue", "7");
    REQUIRE(wild4.has_value());
    REQUIRE(filler2.has_value());
    ForceHand(engine, table.player2, {*wild4, *filler2});

    const std::size_t hand0 = HandSize(engine, table.player0);
    REQUIRE(engine.PlayCard("player1", table.answer));
    REQUIRE(engine.WindowOpen());
    CHECK(DebtOf(engine, table.player2) == 4);

    REQUIRE(engine.PlayCard("player2", *wild4));
    CHECK_FALSE(engine.PendingInput().has_value());
    REQUIRE(engine.WindowOpen());
    CHECK(DebtOf(engine, table.player0) == 8);
    const std::size_t hand1 = HandSize(engine, table.player1);
    const std::size_t hand2 = HandSize(engine, table.player2);

    CloseWindow(engine);

    CHECK(DebtOf(engine, table.player0) == 0);
    CHECK(HandSize(engine, table.player0) == hand0 + 8);
    REQUIRE(DebtDraws(engine, table.player0, 8).size() == 1);
    CHECK(DebtClears(engine, table.player0) == 1);
    CHECK(EmptyDraws(engine) == 0);
    CHECK(HandSize(engine, table.player1) == hand1);
    CHECK(DebtOf(engine, table.player1) == 0);
    CHECK(HandSize(engine, table.player2) == hand2);
    CHECK(DebtOf(engine, table.player2) == 0);
}
