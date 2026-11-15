#include <doctest/doctest.h>

#include "hand_size_support.hpp"

#include <match/ecs/components.hpp>
#include <match/engine/match_assembler.hpp>
#include <match/engine/match_instance.hpp>
#include <match/modload/mod_loader.hpp>
#include <match/modload/semantic_validator.hpp>
#include <match/ops/op_helpers.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

/**
 * @file task_8b1_compose_test.cpp
 * @brief End-to-end composition proof for the 8b-1 surfaces.
 *
 * The fixture mod under `tests/fixtures/task_8b1_compose/` is loaded through
 * the real `ScanModsDirectory` + `SemanticValidator`, assembled by
 * `MatchAssembler`, and driven through `MatchInstance`: a prompt answers the
 * active colour and a seat, the rule draws for that seat, `playable` and
 * `outcome_is` branch, `emit_signal` reports, and a canonical window opens
 * with a kind, hold, deflect and an `accepts` filter. Two mutations patch the
 * second rule by step verb and step id.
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
        if (fs::is_directory(path / "contract" / "schemas", error)) return path;
        fs::path parent = path.parent_path();
        if (parent == path) break;
        path = parent;
    }
    return {};
}

fs::path SchemaDir() { return ProjectRoot() / "contract" / "schemas"; }

fs::path ComposeRoot() {
    return ProjectRoot() / "tests" / "fixtures" / "task_8b1_compose";
}

fs::path InvalidRoot() {
    return ProjectRoot() / "tests" / "fixtures" / "task_8b1_compose_invalid";
}

bool HasError(const std::vector<LoadError>& errors, const std::string& check,
              const std::string& pointer = std::string()) {
    for (const LoadError& error : errors) {
        if (error.check != check) continue;
        if (pointer.empty() || error.path.find(pointer) != std::string::npos) {
            return true;
        }
    }
    return false;
}

bool HasMessage(const std::vector<LoadError>& errors, const std::string& check,
                const std::string& needle) {
    for (const LoadError& error : errors) {
        if (error.check == check
            && error.message.find(needle) != std::string::npos) {
            return true;
        }
    }
    return false;
}

std::string Diagnostics(const std::vector<LoadError>& errors) {
    std::string out;
    for (const LoadError& error : errors) {
        out += error.check + " " + error.path + ": " + error.message + "\n";
    }
    return out;
}

std::string Warnings(const std::vector<LoadWarning>& warnings) {
    std::string out;
    for (const LoadWarning& warning : warnings) {
        out += warning.check + " " + warning.path + ": " + warning.message
               + "\n";
    }
    return out;
}

const DeckDef* FindDeck(const LoadedMod& mod, const std::string& deck_id) {
    for (const DeckDef& deck : mod.decks) {
        if (deck.deck_id == deck_id) return &deck;
    }
    return nullptr;
}

const RuleDef* FindRule(const LoadedMod& mod, const std::string& rule_id) {
    for (const RuleDef& rule : mod.rules) {
        if (rule.rule_id == rule_id) return &rule;
    }
    return nullptr;
}

const json* FindNode(const BehaviorGraph& graph, const std::string& id) {
    for (const json& node : graph.nodes) {
        if (node.value("id", std::string()) == id) return &node;
    }
    return nullptr;
}

std::vector<std::string> SignalNames(const BehaviorGraph& graph) {
    std::vector<std::string> names;
    for (const json& node : graph.nodes) {
        if (node.value("op", std::string()) != "emit_signal") continue;
        const auto args = node.find("args");
        if (args == node.end() || !args->is_object()) continue;
        names.push_back(args->value("name", std::string()));
    }
    return names;
}

std::unique_ptr<MatchInstance> Assemble(const LoadedMod& mod,
                                        const DeckDef& deck) {
    MatchAssemblyOptions options;
    options.seed = 20261026;
    for (int index = 0; index < 3; ++index) {
        MatchPlayerSpec spec;
        spec.username = "player" + std::to_string(index);
        options.players.push_back(std::move(spec));
    }
    std::vector<LoadedMod> mods;
    mods.push_back(mod);
    AssemblyResult result = MatchAssembler::Assemble(mods, match::testing::WithHandSize(deck, 2), options);
    INFO((result.error.has_value() ? result.error->message
                                   : std::string("assembly failed")));
    REQUIRE(result.ok());
    return std::make_unique<MatchInstance>(std::move(result.assembly));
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

std::vector<ecs::Entity> CardsByKind(const MatchInstance& engine,
                                     const std::string& kind) {
    std::vector<ecs::Entity> cards;
    for (ecs::Entity card : engine.Registries().cards) {
        const ecs::CardIdentity* identity =
            engine.Store().Get<ecs::CardIdentity>(card);
        if (identity != nullptr && identity->kind_id == kind) {
            cards.push_back(card);
        }
    }
    return cards;
}

std::size_t HandSize(const MatchInstance& engine, ecs::Entity player) {
    const ecs::Hand* hand = engine.Store().Get<ecs::Hand>(player);
    return hand == nullptr ? 0 : hand->cards.size();
}

const json* FindEvent(const MatchInstance& engine, const std::string& type) {
    for (const json& event : engine.Events()) {
        if (event.is_object() && event.value("type", std::string()) == type) {
            return &event;
        }
    }
    return nullptr;
}

std::size_t CountEvents(const MatchInstance& engine, const std::string& type) {
    std::size_t count = 0;
    for (const json& event : engine.Events()) {
        if (event.is_object() && event.value("type", std::string()) == type) {
            ++count;
        }
    }
    return count;
}

std::vector<json> SignalsNamed(const MatchInstance& engine,
                               const std::string& name) {
    std::vector<json> found;
    for (const json& event : engine.Events()) {
        if (!event.is_object() || event.value("type", std::string()) != "signal") {
            continue;
        }
        const json payload =
            event.contains("payload") ? event["payload"] : json::object();
        if (payload.value("name", std::string()) == name) {
            found.push_back(payload);
        }
    }
    return found;
}

struct Fixture {
    LoadedMod mod;
    DeckDef deck;
};

Fixture LoadComposeFixture() {
    LoadResult load = ScanModsDirectory(ComposeRoot().string());
    INFO(Diagnostics(load.errors));
    REQUIRE(load.ok());
    INFO(Warnings(load.warnings));
    CHECK(load.warnings.empty());
    REQUIRE(load.mods.size() == 1);

    SemanticValidator validator(SchemaDir());
    const std::vector<LoadError> errors = validator.ValidateMod(load.mods[0]);
    INFO(Diagnostics(errors));
    CHECK(errors.empty());
    const std::vector<LoadWarning> warnings = validator.WarningsOf(load.mods[0]);
    INFO(Warnings(warnings));
    CHECK(warnings.empty());

    REQUIRE(load.mods[0].decks.size() == 1);
    const DeckDef* deck = FindDeck(load.mods[0], "uni:compose");
    REQUIRE(deck != nullptr);
    return Fixture{std::move(load.mods[0]), *deck};
}

/** @brief Play the opener and answer both prompts; leaves the window open. */
void DriveDrawToWindow(MatchInstance& engine, const std::string& color,
                      const std::string& responder) {
    REQUIRE(engine.DrawCard("player0"));
    const std::optional<json> color_prompt = engine.PendingInput();
    REQUIRE(color_prompt.has_value());
    CHECK((*color_prompt)["kind"] == "choose_color");
    REQUIRE(engine.SubmitInput("player0", color));
    const std::optional<json> player_prompt = engine.PendingInput();
    REQUIRE(player_prompt.has_value());
    CHECK((*player_prompt)["kind"] == "choose_player");
    REQUIRE(engine.SubmitInput("player0", responder));
    REQUIRE(engine.WindowOpen());
}

void MoveToDrawTop(MatchInstance& engine, ecs::Entity card) {
    REQUIRE(ops::MoveCardToZone(
        engine.Store(), card,
        ecs::ZoneRef{ecs::ZoneKind::kDrawPile, ecs::Entity{}}));
}

void MoveToDiscardTop(MatchInstance& engine, ecs::Entity card) {
    REQUIRE(ops::MoveCardToZone(
        engine.Store(), card,
        ecs::ZoneRef{ecs::ZoneKind::kDiscardPile, ecs::Entity{}}));
}

}  // namespace

TEST_CASE("8b1 compose: the fixture loads, compiles and verifies clean") {
    Fixture fixture = LoadComposeFixture();
    const LoadedMod& mod = fixture.mod;

    REQUIRE(mod.rules.size() == 2);
    REQUIRE(mod.mutations.size() == 2);
    REQUIRE(mod.tables.size() == 1);
    CHECK(mod.tables[0].table_id == "uni:favours");

    const RuleDef* compose = FindRule(mod, "uni:compose");
    REQUIRE(compose != nullptr);
    REQUIRE(compose->hooks.size() == 1);
    const BehaviorGraph& graph = compose->hooks[0].graph;

    const json* color_prompt = FindNode(graph, "pick_color");
    REQUIRE(color_prompt != nullptr);
    CHECK((*color_prompt)["op"] == "prompt");
    CHECK((*color_prompt)["args"]["kind"] == "choose_color");

    const json* player_prompt = FindNode(graph, "pick_player");
    REQUIRE(player_prompt != nullptr);
    CHECK((*player_prompt)["op"] == "prompt");
    CHECK((*player_prompt)["args"]["kind"] == "choose_player");

    const json* draw = FindNode(graph, "deal");
    REQUIRE(draw != nullptr);
    CHECK((*draw)["op"] == "draw_cards");

    const json* roll = FindNode(graph, "roll");
    REQUIRE(roll != nullptr);
    CHECK((*roll)["op"] == "roll_table");
    CHECK((*roll)["args"]["table"] == "favours");

    bool saw_set = false;
    for (const json& node : graph.nodes) {
        if (node.contains("set_key")) saw_set = true;
    }
    CHECK(saw_set);

    const std::vector<std::string> signals = SignalNames(graph);
    for (const char* name : {"compose_playable", "compose_unplayable",
                             "compose_six", "compose_other"}) {
        CAPTURE(name);
        CHECK(std::find(signals.begin(), signals.end(), name) != signals.end());
    }

    const json* window = FindNode(graph, "reaction");
    REQUIRE(window != nullptr);
    const json& spec = (*window)["window"];
    CHECK(spec["kind"] == "jump_in");
    CHECK(spec["hold_turn"] == true);
    CHECK(spec["deflect"] == true);
    CHECK(spec["duration_ms"] == 800);
    CHECK(spec["accepts_key"] == "reaction#arg.accepts");
    CHECK(graph.expressions.count("reaction#arg.accepts") == 1);

    const RuleDef* patched = FindRule(mod, "uni:patch_me");
    REQUIRE(patched != nullptr);
    REQUIRE(patched->hooks.size() == 1);
}

TEST_CASE("8b1 compose: mutations patch the target rule by verb and by id") {
    Fixture fixture = LoadComposeFixture();
    std::unique_ptr<MatchInstance> engine =
        Assemble(fixture.mod, fixture.deck);

    const ecs::Entity player0 = *engine->FindPlayer("player0");
    const std::vector<ecs::Entity> red = CardsByKind(*engine, "uni:red_one");
    REQUIRE_FALSE(red.empty());
    ForceHand(*engine, player0, {red.front()});
    const std::size_t before = HandSize(*engine, player0);

    REQUIRE(engine->PlayCard("player0", red.front()));

    // INFO: the authored `draw_cards 1` became `draw_cards 2`; the played card
    //       leaves the hand, so the net hand growth is one.
    CHECK(HandSize(*engine, player0) == before + 1);
    CHECK(SignalsNamed(*engine, "compose_kept").size() == 1);
    CHECK(SignalsNamed(*engine, "compose_removed").empty());
}

TEST_CASE("8b1 compose: prompt, playable, outcome and window resolve end to end") {
    Fixture fixture = LoadComposeFixture();
    std::unique_ptr<MatchInstance> engine =
        Assemble(fixture.mod, fixture.deck);
    // INFO: the fixture mod ships no legality rule, so install the colour and
    //       value deny that `playable($card)` reads through the pipeline.
    ecs::PlayRestriction* pipeline = engine->Store().Get<ecs::PlayRestriction>(
        engine->Registries().match);
    REQUIRE(pipeline != nullptr);
    ecs::RestrictionEntry mismatch;
    mismatch.id = "test:match_type_or_value";
    mismatch.phase = ecs::RestrictionPhase::kDeny;
    mismatch.condition = json{
        {"none_of", json::array({json{{"plays_matches_active", json::object()}},
                                 json{{"plays_matches_top", json::object()}}})}};
    pipeline->entries.push_back(std::move(mismatch));

    const ecs::Entity player0 = *engine->FindPlayer("player0");
    const ecs::Entity player1 = *engine->FindPlayer("player1");
    const ecs::Entity player2 = *engine->FindPlayer("player2");
    const std::vector<ecs::Entity> red = CardsByKind(*engine, "uni:red_one");
    const std::vector<ecs::Entity> blue = CardsByKind(*engine, "uni:blue_two");
    const std::vector<ecs::Entity> top =
        CardsByKind(*engine, "uni:red_three");
    REQUIRE(red.size() >= 2);
    REQUIRE(blue.size() >= 2);
    REQUIRE_FALSE(top.empty());

    // INFO: the opener's colour is seeded from the initial discard, so answer
    //       the opposite colour; that is the only way the set step can change
    //       the table token.
    const json initial = engine->ExportState()["active_type"];
    const std::string answer =
        initial.is_string() && initial == "blue" ? "red" : "blue";
    const ecs::Entity drawn = answer == "blue" ? red[0] : blue[0];
    const ecs::Entity eligible = red[1];
    const ecs::Entity ineligible = answer == "blue" ? blue[0] : blue[1];
    const ecs::Entity discard_top = top.front();

    ForceHand(*engine, player1, {ineligible, eligible});
    ForceHand(*engine, player2, {});
    ForceHand(*engine, player0, {drawn});
    // INFO: the discard top is red label 3, so the drawn card matches neither
    //       the prompted colour nor the top label.
    MoveToDrawTop(*engine, drawn);
    MoveToDiscardTop(*engine, discard_top);
    REQUIRE(HandSize(*engine, player2) == 0);

    DriveDrawToWindow(*engine, answer, "player2");

    CHECK(engine->ExportState()["active_type"] == answer);
    const json* color = FindEvent(*engine, "active_type_changed");
    REQUIRE(color != nullptr);
    CHECK((*color)["payload"]["color"] == answer);

    // INFO: `choose_player` bound a seat, so `draw_cards` targeted player2.
    CHECK(HandSize(*engine, player2) == 1);

    // INFO: the drawn card is neither the active colour nor the discard top's
    //       label, so `playable($card)` is false.
    CHECK(SignalsNamed(*engine, "compose_unplayable").size() == 1);
    CHECK(SignalsNamed(*engine, "compose_playable").empty());

    // INFO: the single-entry table always rolls `six`.
    CHECK(SignalsNamed(*engine, "compose_six").size() == 1);
    CHECK(SignalsNamed(*engine, "compose_other").empty());

    const json* opened = FindEvent(*engine, "window_opened");
    REQUIRE(opened != nullptr);
    const json& body = (*opened)["payload"];
    CHECK(body["kind"] == "jump_in");
    CHECK(body["duration_ms"] == 800);
    CHECK(body["hold_ms"] == 800);

    // INFO: the accepts expression admits player1's red card only.
    CHECK_FALSE(engine->CanRespondWindow(player1, ineligible));
    CHECK_FALSE(engine->RespondWindow("player1", ineligible));
    CHECK(engine->WindowOpen());
    CHECK(CountEvents(*engine, "window_responded") == 0);

    CHECK(engine->CanRespondWindow(player1, eligible));
    REQUIRE(engine->RespondWindow("player1", eligible));
}

TEST_CASE("8b1 compose: a matching prompt colour makes the drawn card playable") {
    Fixture fixture = LoadComposeFixture();
    std::unique_ptr<MatchInstance> engine =
        Assemble(fixture.mod, fixture.deck);

    const ecs::Entity player0 = *engine->FindPlayer("player0");
    const std::vector<ecs::Entity> red = CardsByKind(*engine, "uni:red_one");
    const std::vector<ecs::Entity> blue = CardsByKind(*engine, "uni:blue_two");
    REQUIRE_FALSE(red.empty());
    REQUIRE_FALSE(blue.empty());
    const ecs::Entity drawn = blue.front();
    const ecs::Entity discard_top = red.front();

    ForceHand(*engine, player0, {drawn});
    MoveToDrawTop(*engine, drawn);
    MoveToDiscardTop(*engine, discard_top);

    DriveDrawToWindow(*engine, "blue", "player1");

    CHECK(engine->ExportState()["active_type"] == "blue");
    CHECK(SignalsNamed(*engine, "compose_playable").size() == 1);
    CHECK(SignalsNamed(*engine, "compose_unplayable").empty());
}

TEST_CASE("8b1 compose failure: an accepts miss rejects the response") {
    Fixture fixture = LoadComposeFixture();
    std::unique_ptr<MatchInstance> engine =
        Assemble(fixture.mod, fixture.deck);

    const ecs::Entity player0 = *engine->FindPlayer("player0");
    const ecs::Entity player1 = *engine->FindPlayer("player1");
    const std::vector<ecs::Entity> red = CardsByKind(*engine, "uni:red_one");
    const std::vector<ecs::Entity> blue = CardsByKind(*engine, "uni:blue_two");
    REQUIRE(red.size() >= 2);
    REQUIRE(blue.size() >= 2);

    ForceHand(*engine, player1, {blue.front()});
    ForceHand(*engine, player0, {red.front()});
    MoveToDrawTop(*engine, red.front());
    MoveToDiscardTop(*engine, blue[1]);
    DriveDrawToWindow(*engine, "red", "player1");

    // INFO: player1's blue card is outside the `accepts` predicate.
    CHECK_FALSE(engine->CanRespondWindow(player1, blue.front()));
    CHECK_FALSE(engine->RespondWindow("player1", blue.front()));
    CHECK(engine->WindowOpen());
    CHECK(CountEvents(*engine, "window_responded") == 0);
}

TEST_CASE("8b1 compose failure: an unknown prompt kind is a load error") {
    const LoadResult load =
        ScanModsDirectory((InvalidRoot() / "unknown_prompt").string());
    INFO(Diagnostics(load.errors));
    INFO(Warnings(load.warnings));

    CHECK_FALSE(load.ok());
    CHECK(HasError(load.errors, "step.invalid", "#/rule/steps/1/set"));
    CHECK(HasMessage(load.errors, "step.invalid", "unknown variable $pick"));
}

TEST_CASE("8b1 compose failure: a card-id mutation target is a load error") {
    const LoadResult load =
        ScanModsDirectory((InvalidRoot() / "bad_mutation").string());
    INFO(Diagnostics(load.errors));
    INFO(Warnings(load.warnings));
    REQUIRE(load.mods.size() == 1);

    SemanticValidator validator(SchemaDir());
    const std::vector<LoadError> errors = validator.ValidateMod(load.mods[0]);
    INFO(Diagnostics(errors));
    CHECK(HasError(errors, "mutation.target", "#/mutation/target"));
    CHECK(HasMessage(errors, "mutation.target", "card id"));
}
