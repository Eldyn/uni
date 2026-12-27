#include <doctest/doctest.h>

#include "hand_size_support.hpp"

#include <match/engine/match_assembler.hpp>
#include <match/engine/match_instance.hpp>
#include <match/ecs/components.hpp>
#include <match/expr/parser.hpp>
#include <match/modload/mod_loader.hpp>
#include <match/modload/rule_schema.hpp>
#include <match/modload/step_compiler.hpp>
#include <match/ops/op_helpers.hpp>
#include <match/status.hpp>
#include <match/timers.hpp>

#include <nlohmann/json.hpp>

#include "rule_test_support.hpp"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

/**
 * @file engine_window_test.cpp
 * @brief Response-window flow tests for `match::engine::MatchInstance`
 * .
 *
 * Assembles real matches from the shipped `mods/` tree (plus synthetic
 * `after:play` window systems for the route/eligibility cases) and asserts:
 * a window opens on a draw-penalty play, all-pass early close, timeout default
 * route, first-response-wins with a loser returned, the turn clock pausing and
 * resuming across the window, and responses passing through the restriction
 * pipeline.
 */

namespace fs = std::filesystem;
namespace ecs = match::ecs;
namespace ops = match::ops;
using namespace match::engine;
using namespace match::ecs;
using namespace match::modload;

namespace {

using nlohmann::json;

/** @brief Deterministic wall clock for the window/turn timers. */
struct FakeClock {
    int64_t now = 0;

    match::NowMs Fn() {
        return [this]() { return now; };
    }
};

match::WindowConfig FixedWindow(int64_t ms) {
    match::WindowConfig config;
    config.window_ms = ms;
    config.mode = match::WindowMode::kFixed;
    return config;
}

std::string AssemblyMessage(const AssemblyResult& result) {
    return result.error.has_value() ? result.error->message
                                    : std::string("assembly failed");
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
    DeckDef classic;
};

bool LoadContent(Content& out) {
    const fs::path root = ProjectRoot();
    if (root.empty()) return false;
    LoadResult load = ScanModsDirectory((root / "mods").string());
    if (!load.ok()) return false;
    out.mods = std::move(load.mods);
    for (const LoadedMod& mod : out.mods) {
        for (const DeckDef& deck : mod.decks) {
            if (deck.deck_id == "uni:classic") out.classic = deck;
        }
    }
    return !out.classic.deck_id.empty();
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

std::unique_ptr<MatchInstance> Assemble(
    Content& content, const std::vector<std::string>& mods, int players,
    int cards, uint64_t seed, match::WindowConfig config,
    match::NowMs clock) {
    DeckDef deck = content.classic;
    if (!mods.empty()) deck.mods = mods;
    AssemblyResult result = MatchAssembler::Assemble(content.mods, match::testing::WithHandSize(deck, cards), Players(players, seed));
    REQUIRE_MESSAGE(result.ok(), AssemblyMessage(result));
    return std::make_unique<MatchInstance>(std::move(result.assembly), config,
                                           std::move(clock));
}

std::unique_ptr<MatchInstance> MakeEngine(Content& content, int players,
                                          int cards, uint64_t seed,
                                          match::WindowConfig config,
                                          match::NowMs clock) {
    return Assemble(content, {"uni"}, players, cards, seed, config,
                    std::move(clock));
}

std::size_t HandSize(const MatchInstance& engine, ecs::Entity player) {
    const ecs::Hand* hand = engine.Store().Get<ecs::Hand>(player);
    return hand == nullptr ? 0 : hand->cards.size();
}

std::size_t PileSize(const MatchInstance& engine, ecs::PileKind kind) {
    for (ecs::Entity pile : engine.Store().EntitiesWith<ecs::PileContents>()) {
        const ecs::PileContents* contents =
            engine.Store().Get<ecs::PileContents>(pile);
        if (contents != nullptr && contents->kind == kind) {
            return contents->cards.size();
        }
    }
    return 0;
}

bool PileHas(const MatchInstance& engine, ecs::PileKind kind,
             ecs::Entity card) {
    for (ecs::Entity pile : engine.Store().EntitiesWith<ecs::PileContents>()) {
        const ecs::PileContents* contents =
            engine.Store().Get<ecs::PileContents>(pile);
        if (contents == nullptr || contents->kind != kind) continue;
        return std::find(contents->cards.begin(), contents->cards.end(), card)
            != contents->cards.end();
    }
    return false;
}

std::optional<ecs::Entity> TopDiscard(MatchInstance& engine) {
    const ecs::PileContents* discard = engine.Store().Get<ecs::PileContents>(
        engine.Registries().discard_pile);
    if (discard == nullptr || discard->cards.empty()) return std::nullopt;
    return discard->cards.back();
}

/** @brief Replace a player's hand with exactly `cards` (test setup). */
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

/** @brief `n` numbered cards matching the match's active colour. */
std::vector<ecs::Entity> LegalNumbered(MatchInstance& engine, std::size_t n) {
    std::vector<ecs::Entity> out;
    const json active = engine.ExportState()["active_type"];
    if (!active.is_string()) return out;
    const std::string color = active.get<std::string>();

    const std::optional<ecs::Entity> top = TopDiscard(engine);
    for (ecs::Entity card : engine.Registries().cards) {
        if (out.size() == n) break;
        if (top.has_value() && card == *top) continue;
        const ecs::FaceSpec* face = engine.Store().Get<ecs::FaceSpec>(card);
        if (face == nullptr || face->color != color) continue;
        if (face->label.size() != 1) continue;
        if (std::isdigit(static_cast<unsigned char>(face->label[0])) == 0) {
            continue;
        }
        const ecs::CardBehavior* behavior =
            engine.Store().Get<ecs::CardBehavior>(card);
        if (behavior != nullptr && !behavior->triggers.empty()) continue;
        out.push_back(card);
    }
    return out;
}

/** @brief First card whose face matches `color` + `label`, or nullopt. */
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

const json* FindEvent(const MatchInstance& engine, const std::string& type) {
    for (const json& event : engine.Events()) {
        if (event.is_object() && event.value("type", "") == type) {
            return &event;
        }
    }
    return nullptr;
}

std::size_t CountEvents(const MatchInstance& engine,
                        const std::string& type) {
    std::size_t count = 0;
    for (const json& event : engine.Events()) {
        if (event.is_object() && event.value("type", "") == type) ++count;
    }
    return count;
}

bool HasSignal(const MatchInstance& engine, const std::string& name) {
    for (const json& event : engine.Events()) {
        if (!event.is_object() || event.value("type", "") != "signal") {
            continue;
        }
        const json payload =
            event.contains("payload") ? event["payload"] : json::object();
        if (payload.value("name", "") == name) return true;
    }
    return false;
}

/** @brief First `signal` event carrying `name`, or nullptr. */
const json* FindSignalEvent(const MatchInstance& engine,
                            const std::string& name) {
    for (const json& event : engine.Events()) {
        if (!event.is_object() || event.value("type", "") != "signal") {
            continue;
        }
        const json payload =
            event.contains("payload") ? event["payload"] : json::object();
        if (payload.value("name", "") == name) return &event;
    }
    return nullptr;
}

/** @brief The `cause_event` stamped on `event`; nullopt when it carries none. */
std::optional<int64_t> CauseOf(const json& event) {
    const auto frame = event.find("causal_frame");
    if (frame == event.end() || !frame->is_object()) return std::nullopt;
    const auto cause = frame->find("cause_event");
    if (cause == frame->end() || !cause->is_number_integer()) {
        return std::nullopt;
    }
    return cause->get<int64_t>();
}

/** @brief Behaviour graph: window node `n1` with `emit_signal` routes. */
BehaviorGraph WindowGraph(const json& respond_with,
                          const std::string& filter_digest,
                          const json& duration = json("env")) {
    BehaviorGraph graph;
    json window = json{{"responders", "@others"},
                       {"respond_with", respond_with},
                       {"duration", duration}};
    if (!filter_digest.empty()) window["filter_digest"] = filter_digest;
    const json node =
        json{{"id", "n1"},
             {"window", window},
             {"default", "n2"},
             {"on_response", json{{filter_digest, "n3"}}}};
    graph.nodes = json::array(
        {node,
         json{{"id", "n2"},
              {"op", "emit_signal"},
              {"args", json{{"name", "window:default"}}}},
         json{{"id", "n3"},
              {"op", "emit_signal"},
              {"args", json{{"name", "window:responded"}}}}});
    graph.raw = json{{"nodes", graph.nodes}};
    return graph;
}

/**
 * @brief Behaviour graph: one labelled window over `responders`.
 *
 * Two of these attached to the same hook merge into one group, so a test can
 * give the leader and a follower different responder sets and kinds.
 */
BehaviorGraph KindWindowGraph(const std::string& responders,
                              const std::string& kind) {
    BehaviorGraph graph;
    const json window = json{{"responders", responders},
                             {"respond_with", json::object()},
                             {"duration", json("env")},
                             {"kind", kind}};
    graph.nodes = json::array(
        {json{{"id", "n1"},
              {"window", window},
              {"default", "n2"},
              {"on_response", json{{"any", "n3"}}}},
         json{{"id", "n2"},
              {"op", "emit_signal"},
              {"args", json{{"name", "window:default"}}}},
         json{{"id", "n3"},
              {"op", "emit_signal"},
              {"args", json{{"name", "window:responded"}}}}});
    graph.raw = json{{"nodes", graph.nodes}};
    return graph;
}

/**
 * @brief Behaviour graph: window node `n1` whose default route parks a prompt.
 *
 * The prompt's answer continues into `n4`, so the resumed graph emits
 * `signal` only after `SubmitInput` resolves the parked continuation.
 */
BehaviorGraph WindowPromptGraph(const std::string& prompt_kind,
                                const std::string& signal) {
    BehaviorGraph graph;
    const json window = json{{"responders", "@others"},
                             {"respond_with", json::object()},
                             {"duration", json("env")} };
    graph.nodes = json::array(
        {json{{"id", "n1"},
              {"window", window},
              {"default", "n2"},
              {"on_response", json{{"any", "n3"}}}},
         json{{"id", "n2"},
              {"op", "prompt"},
              {"args", json{{"kind", prompt_kind},
                            {"target", "@current_player"},
                            {"payload",
                             json{{"options", json::array({"red"})}}}}},
              {"next", "n4"}},
         json{{"id", "n3"},
              {"op", "emit_signal"},
              {"args", json{{"name", "window:responded"}}}},
         json{{"id", "n4"},
              {"op", "emit_signal"},
              {"args", json{{"name", signal}}}}});
    graph.raw = json{{"nodes", graph.nodes}};
    return graph;
}

/**
 * @brief Graph: window `n1`; the response route branches on the frame facts.
 *
 * The response route reads `$event`, `$responder` and `$response`, so the
 * signal proves the window resume bound them before the route ran.
 */
BehaviorGraph WindowVarsGraph(const json& checks) {
    BehaviorGraph graph;
    const json window = json{{"responders", "@others"},
                             {"respond_with", json::object()},
                             {"duration", json("env")}};
    graph.nodes = json::array(
        {json{{"id", "n1"},
              {"window", window},
              {"default", "n2"},
              {"on_response", json{{"any", "n3"}}}},
         json{{"id", "n2"},
              {"op", "emit_signal"},
              {"args", json{{"name", "window:vars-missing"}}}},
         json{{"id", "n3"},
              {"cases",
               json::array({json{{"when", json{{"test_frame_facts", checks}}},
                                 {"next", "n4"}}})},
              {"else", "n2"}},
         json{{"id", "n4"},
              {"op", "emit_signal"},
              {"args", json{{"name", "window:vars-ok"}}}}});
    graph.raw = json{{"nodes", graph.nodes}};
    return graph;
}

/**
 * @brief Graph: a `let` binding then a window; the response route checks it.
 *
 * The window route starts a fresh resolution frame, so it only sees `carry`
 * (and the hook facts `$player` / `$played`) when the engine carries the
 * opener's frame facts into the pause and back.
 */
BehaviorGraph WindowCarryGraph(const json& checks) {
    BehaviorGraph graph;
    const json window = json{{"responders", "@others"},
                             {"respond_with", json::object()},
                             {"duration", json("env")}};
    graph.nodes = json::array(
        {json{{"id", "n0"},
              {"let", json{{"name", "carry"}, {"expr_key", "n0#let"}}},
              {"next", "n1"}},
         json{{"id", "n1"},
              {"window", window},
              {"default", "n2"},
              {"on_response", json{{"any", "n3"}}}},
         json{{"id", "n2"},
              {"op", "emit_signal"},
              {"args", json{{"name", "window:carry-missing"}}}},
         json{{"id", "n3"},
              {"cases",
               json::array({json{{"when", json{{"test_frame_facts", checks}}},
                                 {"next", "n4"}}})},
              {"else", "n2"}},
         json{{"id", "n4"},
              {"op", "emit_signal"},
              {"args", json{{"name", "window:carry-ok"}}}}});
    graph.raw = json{{"nodes", graph.nodes}};
    match::expr::ParseResult parsed = match::expr::ParseExpression("1 + 1");
    if (parsed.root) {
        graph.expressions["n0#let"] =
            std::shared_ptr<const match::expr::Node>(std::move(parsed.root));
    }
    return graph;
}

/** @brief Graph: a `let` binding then two windows; the second route checks it.
 *
 * The first window's response route opens the second window, so the second
 * pause is created by the `kWindow` branch of the resume path. Its response
 * route only sees `carry`, `$player` and `$played` when that branch carries
 * the resumed frame's facts into the nested pause.
 */
BehaviorGraph WindowNestedCarryGraph(const json& checks) {
    BehaviorGraph graph;
    const json window = json{{"responders", "@others"},
                             {"respond_with", json::object()},
                             {"duration", json("env")}};
    graph.nodes = json::array(
        {json{{"id", "n0"},
              {"let", json{{"name", "carry"}, {"expr_key", "n0#let"}}},
              {"next", "n1"}},
         json{{"id", "n1"},
              {"window", window},
              {"default", "n2"},
              {"on_response", json{{"any", "n3"}}}},
         json{{"id", "n2"},
              {"op", "emit_signal"},
              {"args", json{{"name", "window:nested-missing"}}}},
         json{{"id", "n3"},
              {"window", window},
              {"default", "n2"},
              {"on_response", json{{"any", "n4"}}}},
         json{{"id", "n4"},
              {"cases",
               json::array({json{{"when", json{{"test_frame_facts", checks}}},
                                 {"next", "n5"}}})},
              {"else", "n2"}},
         json{{"id", "n5"},
              {"op", "emit_signal"},
              {"args", json{{"name", "window:nested-ok"}}}}});
    graph.raw = json{{"nodes", graph.nodes}};
    match::expr::ParseResult parsed = match::expr::ParseExpression("1 + 1");
    if (parsed.root) {
        graph.expressions["n0#let"] =
            std::shared_ptr<const match::expr::Node>(std::move(parsed.root));
    }
    return graph;
}

/** @brief Compile one canonical `open_window` step plus a trailing draw. */
StepCompileResult CompileWindow(const json& body) {
    json steps = json::array();
    steps.push_back(json{{"open_window", body}});
    steps.push_back(json{{"draw_cards", json{{"target", "@self"}, {"count", 1}}}});
    return CompileSteps(steps, RuleSchema("play"), "rules/x.json", "/steps");
}

/**
 * @brief Attach a synthetic window system to the live bus.
 *
 * Mirrors what the engine does for a mod system so the engine's open/collect
 * path runs it exactly as it runs shipped content.
 */
std::size_t AttachWindowSystem(
    MatchInstance& engine, BehaviorGraph graph,
    ecs::HookId hook = ecs::HookId{"play", ecs::HookPhase::kAfter}) {
    MatchAssembly& assembly = engine.Assembly();
    ModSystem system;
    system.mod_id = "test";
    system.registration_index = 0;
    system.hook = hook;
    system.source_id = "test:window";
    system.graph = std::move(graph);
    const std::size_t index = assembly.systems.size();
    assembly.systems.push_back(std::move(system));
    assembly.bus.Subscribe(
        "test", 0, assembly.systems[index].hook,
        [&assembly, index](ecs::HookPayload& payload) {
            assembly.RunSystem(index, payload);
        });
    return index;
}

/** @brief Append an always-matching `allow` restriction (test setup). */
void AllowAllPlays(MatchInstance& engine) {
    ecs::PlayRestriction* pipeline = engine.Store().Get<ecs::PlayRestriction>(
        engine.Registries().match);
    REQUIRE(pipeline != nullptr);
    ecs::RestrictionEntry entry;
    entry.id = "test:allow_all";
    entry.phase = ecs::RestrictionPhase::kAllow;
    entry.condition = json();
    pipeline->entries.push_back(std::move(entry));
}

/** @brief Two cards distinct from `exclude` for the non-current responders. */
std::vector<ecs::Entity> OtherCards(
    MatchInstance& engine, const std::vector<ecs::Entity>& exclude) {
    const std::optional<ecs::Entity> top = TopDiscard(engine);
    std::vector<ecs::Entity> out;
    for (ecs::Entity card : engine.Registries().cards) {
        if (std::find(exclude.begin(), exclude.end(), card) != exclude.end()) {
            continue;
        }
        if (top.has_value() && card == *top) continue;
        out.push_back(card);
        if (out.size() == 2) break;
    }
    return out;
}

/** @brief Two cards of one coloured kind, or nullopt when the deal has none. */
std::optional<std::pair<ecs::Entity, ecs::Entity>> FindDuplicateColouredKind(
    MatchInstance& engine) {
    std::map<std::string, ecs::Entity> seen;
    for (ecs::Entity card : engine.Registries().cards) {
        const std::string kind = ops::CardKindId(engine.Store(), card);
        if (kind.empty()) continue;
        const ecs::FaceSpec* face = engine.Store().Get<ecs::FaceSpec>(card);
        if (face == nullptr || face->color.empty()) continue;
        const auto [found, inserted] = seen.emplace(kind, card);
        if (!inserted && found->second != card) {
            return std::make_pair(found->second, card);
        }
    }
    return std::nullopt;
}

/** @brief The magnitude of `player`'s draw-debt status, 0 when absent. */
int64_t DebtOf(const MatchInstance& engine, ecs::Entity player) {
    const ecs::Status* debt = match::status::Find(
        engine.Store(), player,
        ops::DrawDebtStatusId(&engine.Registries()));
    return debt == nullptr ? 0 : debt->magnitude;
}

}  // namespace

TEST_CASE("engine window: opens on a draw-penalty (+2/+4) play") {
    Content content;
    REQUIRE(LoadContent(content));
    FakeClock clock;
    std::unique_ptr<MatchInstance> engine = Assemble(
        content, {"uni", "draw_stacking"}, 3, 7, 42, FixedWindow(1000),
        clock.Fn());

    const ecs::Entity player0 = *engine->FindPlayer("player0");
    const std::optional<ecs::Entity> draw2 = FindCard(*engine, "red", "+2");
    REQUIRE(draw2.has_value());
    ForceHand(*engine, player0, {*draw2});
    // INFO: make the +2 legal against the active colour, independent of seed.
    engine->Store().Get<ecs::ActiveTypeReq>(engine->Registries().match)->type =
        "red";

    REQUIRE(engine->PlayCard("player0", *draw2));
    CHECK(engine->WindowOpen());
    CHECK(FindEvent(*engine, "window_opened") != nullptr);

    const json window = engine->ExportWindow();
    CHECK(window["open"] == true);
    REQUIRE(window["responders"].is_array());
    CHECK(window["responders"].size() == 1);
    CHECK(window["default_route"] == "s2");
    CHECK(engine->PendingWindow().has_value());
}

TEST_CASE("engine window: all-pass closes early and routes the default") {
    Content content;
    REQUIRE(LoadContent(content));
    FakeClock clock;
    std::unique_ptr<MatchInstance> engine =
        MakeEngine(content, 3, 7, 42, FixedWindow(1000), clock.Fn());
    AttachWindowSystem(*engine, WindowGraph(json::object(), "any"));

    const ecs::Entity player0 = *engine->FindPlayer("player0");
    const std::vector<ecs::Entity> cards = LegalNumbered(*engine, 2);
    REQUIRE(cards.size() == 2);
    ForceHand(*engine, player0, cards);

    REQUIRE(engine->PlayCard("player0", cards[0]));
    REQUIRE(engine->WindowOpen());

    REQUIRE(engine->PassWindow("player1"));
    CHECK(engine->WindowOpen());
    REQUIRE(engine->PassWindow("player2"));

    CHECK_FALSE(engine->WindowOpen());
    const json* close = FindEvent(*engine, "window_closed");
    REQUIRE(close != nullptr);
    CHECK((*close)["payload"]["outcome"] == "all_pass");
    CHECK(HasSignal(*engine, "window:default"));
    CHECK_FALSE(HasSignal(*engine, "window:responded"));
}

TEST_CASE("engine window: a pass reports the member kind, not the group kind") {
    Content content;
    REQUIRE(LoadContent(content));
    FakeClock clock;
    std::unique_ptr<MatchInstance> engine =
        MakeEngine(content, 3, 7, 42, FixedWindow(1000), clock.Fn());
    // INFO: the leader names only the next seat; the follower names both, so
    //       player2 answers a follower member of this merged group.
    AttachWindowSystem(*engine, KindWindowGraph("@next_player", "first_kind"));
    AttachWindowSystem(*engine, KindWindowGraph("@others", "later_kind"));

    const ecs::Entity player0 = *engine->FindPlayer("player0");
    const std::vector<ecs::Entity> cards = LegalNumbered(*engine, 2);
    REQUIRE(cards.size() == 2);
    ForceHand(*engine, player0, cards);

    REQUIRE(engine->PlayCard("player0", cards[0]));
    REQUIRE(engine->WindowOpen());
    CHECK(engine->ExportWindow()["kind"] == "first_kind");

    REQUIRE(engine->PassWindow("player2"));
    const json* passed = nullptr;
    for (const json& event : engine->Events()) {
        if (!event.is_object()) continue;
        if (event.value("type", "") != "window_responded") continue;
        if (event["payload"].value("player", "") != "player2") continue;
        passed = &event;
    }
    REQUIRE(passed != nullptr);
    CHECK((*passed)["payload"]["pass"] == true);
    CHECK((*passed)["payload"]["window_kind"] == "later_kind");
}

TEST_CASE("engine window: timeout routes the default route") {
    Content content;
    REQUIRE(LoadContent(content));
    FakeClock clock;
    std::unique_ptr<MatchInstance> engine =
        MakeEngine(content, 3, 7, 42, FixedWindow(1000), clock.Fn());
    AttachWindowSystem(*engine, WindowGraph(json::object(), "any"));

    const ecs::Entity player0 = *engine->FindPlayer("player0");
    const std::vector<ecs::Entity> cards = LegalNumbered(*engine, 2);
    REQUIRE(cards.size() == 2);
    ForceHand(*engine, player0, cards);

    REQUIRE(engine->PlayCard("player0", cards[0]));
    REQUIRE(engine->WindowOpen());

    clock.now = 1000;
    engine->Tick();

    CHECK_FALSE(engine->WindowOpen());
    const json* close = FindEvent(*engine, "window_closed");
    REQUIRE(close != nullptr);
    CHECK((*close)["payload"]["outcome"] == "timeout");
    CHECK((*close)["payload"]["route"] == "n2");
    CHECK(HasSignal(*engine, "window:default"));
}

TEST_CASE("engine window: a winning route runs inside the response's play chain") {
    Content content;
    REQUIRE(LoadContent(content));
    FakeClock clock;
    std::unique_ptr<MatchInstance> engine =
        MakeEngine(content, 3, 7, 42, FixedWindow(1000), clock.Fn());
    AttachWindowSystem(*engine, WindowGraph(json::object(), "any"));
    AllowAllPlays(*engine);

    const ecs::Entity player0 = *engine->FindPlayer("player0");
    const ecs::Entity player1 = *engine->FindPlayer("player1");
    const std::vector<ecs::Entity> cards = LegalNumbered(*engine, 2);
    REQUIRE(cards.size() == 2);
    ForceHand(*engine, player0, cards);
    const std::vector<ecs::Entity> others = OtherCards(*engine, cards);
    REQUIRE(others.size() == 2);
    ForceHand(*engine, player1, {others[0]});

    REQUIRE(engine->PlayCard("player0", cards[0]));
    REQUIRE(engine->RespondWindow("player1", others[0]));
    REQUIRE(engine->PassWindow("player2"));
    REQUIRE_FALSE(engine->WindowOpen());

    const json* routed = FindSignalEvent(*engine, "window:responded");
    REQUIRE(routed != nullptr);
    std::vector<int64_t> played_ids;
    for (const json& event : engine->Events()) {
        if (event.value("type", "") == "card_played") {
            played_ids.push_back(event["event_id"].get<int64_t>());
        }
    }
    REQUIRE(played_ids.size() == 2);
    CHECK((*routed)["causal_frame"]["cause_event"] == played_ids[1]);
}

TEST_CASE("engine playable: the probe follows the restriction pipeline") {
    Content content;
    REQUIRE(LoadContent(content));
    FakeClock clock;
    std::unique_ptr<MatchInstance> engine =
        MakeEngine(content, 3, 7, 42, FixedWindow(1000), clock.Fn());
    AllowAllPlays(*engine);

    const ecs::Entity player0 = *engine->FindPlayer("player0");
    const std::vector<ecs::Entity> cards = LegalNumbered(*engine, 1);
    REQUIRE(cards.size() == 1);
    ForceHand(*engine, player0, cards);
    REQUIRE(engine->Registries().playable_probe);
    CHECK(engine->Registries().playable_probe(cards[0]));

    // INFO: a deny entry on numbered cards removes them from `playable()`
    //       without touching any C++ colour or label rule.
    ecs::PlayRestriction* pipeline =
        engine->Store().Get<ecs::PlayRestriction>(engine->Registries().match);
    REQUIRE(pipeline != nullptr);
    ecs::RestrictionEntry deny;
    deny.id = "test:deny_numbered";
    deny.phase = ecs::RestrictionPhase::kDeny;
    deny.condition = json{{"plays_tag", {{"tag", "numbered"}}}};
    pipeline->entries.insert(pipeline->entries.begin(), std::move(deny));
    pipeline->entries.erase(
        std::remove_if(pipeline->entries.begin(), pipeline->entries.end(),
                       [](const ecs::RestrictionEntry& entry) {
                           return entry.id == "test:allow_all";
                       }),
        pipeline->entries.end());
    CHECK_FALSE(engine->Registries().playable_probe(cards[0]));
}

TEST_CASE("engine window: first response wins and the loser is returned") {
    Content content;
    REQUIRE(LoadContent(content));
    FakeClock clock;
    std::unique_ptr<MatchInstance> engine =
        MakeEngine(content, 3, 7, 42, FixedWindow(1000), clock.Fn());
    AttachWindowSystem(*engine, WindowGraph(json::object(), "any"));
    AllowAllPlays(*engine);

    const ecs::Entity player0 = *engine->FindPlayer("player0");
    const ecs::Entity player1 = *engine->FindPlayer("player1");
    const ecs::Entity player2 = *engine->FindPlayer("player2");
    const std::vector<ecs::Entity> cards = LegalNumbered(*engine, 2);
    REQUIRE(cards.size() == 2);
    ForceHand(*engine, player0, cards);

    const std::vector<ecs::Entity> others = OtherCards(*engine, cards);
    REQUIRE(others.size() == 2);
    ForceHand(*engine, player1, {others[0]});
    ForceHand(*engine, player2, {others[1]});

    REQUIRE(engine->PlayCard("player0", cards[0]));
    REQUIRE(engine->WindowOpen());

    REQUIRE(engine->RespondWindow("player1", others[0]));
    CHECK(engine->WindowOpen());
    REQUIRE(engine->RespondWindow("player2", others[1]));

    CHECK_FALSE(engine->WindowOpen());
    // INFO: the first response is committed; the loser never left its hand.
    CHECK(PileHas(*engine, ecs::PileKind::kDiscard, others[0]));
    CHECK_FALSE(PileHas(*engine, ecs::PileKind::kDiscard, others[1]));
    CHECK(HandSize(*engine, player2) == 1);
    CHECK(CountEvents(*engine, "window_responded") == 2);

    const json* close = FindEvent(*engine, "window_closed");
    REQUIRE(close != nullptr);
    CHECK((*close)["payload"]["outcome"] == "response");
    CHECK((*close)["payload"]["winner"] == "player1");
    CHECK(HasSignal(*engine, "window:responded"));
}

// ---------------------------------------------------------------------------
// Task 3 fix round 1: the window route resumes with the winning response, so
// `$event`, `$responder` and `$response` are bound before its graph runs.
// ---------------------------------------------------------------------------
TEST_CASE("engine window: the response route binds responder, response and event") {
    Content content;
    REQUIRE(LoadContent(content));
    FakeClock clock;
    std::unique_ptr<MatchInstance> engine =
        MakeEngine(content, 3, 7, 42, FixedWindow(1000), clock.Fn());

    const ecs::Entity player0 = *engine->FindPlayer("player0");
    const ecs::Entity player1 = *engine->FindPlayer("player1");
    const ecs::Entity player2 = *engine->FindPlayer("player2");
    const std::vector<ecs::Entity> cards = LegalNumbered(*engine, 2);
    REQUIRE(cards.size() == 2);
    ForceHand(*engine, player0, cards);
    const std::vector<ecs::Entity> others = OtherCards(*engine, cards);
    REQUIRE(others.size() == 2);
    ForceHand(*engine, player1, {others[0]});
    ForceHand(*engine, player2, {others[1]});

    engine->Assembly().conditions.Register(
        "test_frame_facts", &testing::FrameFactProbe);
    const json checks = json::array(
        {json{{"fact", "event"}, {"equals", "after:play"}},
         json{{"fact", "responder"},
              {"equals", ops::EntityFactJson(player1, "seat")}},
         json{{"fact", "response"},
              {"equals", ops::EntityFactJson(others[0], "card")}}});
    AttachWindowSystem(*engine, WindowVarsGraph(checks));
    AllowAllPlays(*engine);

    REQUIRE(engine->PlayCard("player0", cards[0]));
    REQUIRE(engine->WindowOpen());
    REQUIRE(engine->RespondWindow("player1", others[0]));
    REQUIRE(engine->PassWindow("player2"));

    CHECK_FALSE(engine->WindowOpen());
    CHECK(HasSignal(*engine, "window:vars-ok"));
    CHECK_FALSE(HasSignal(*engine, "window:vars-missing"));
}

// ---------------------------------------------------------------------------
// 8b-1g: the canonical `accepts` expression is evaluated at response time.
// ---------------------------------------------------------------------------
TEST_CASE("engine window: canonical accepts rejects and admits at response time") {
    Content content;
    REQUIRE(LoadContent(content));
    FakeClock clock;
    std::unique_ptr<MatchInstance> engine =
        MakeEngine(content, 3, 7, 42, FixedWindow(1000), clock.Fn());

    const ecs::Entity player0 = *engine->FindPlayer("player0");
    const ecs::Entity player1 = *engine->FindPlayer("player1");
    const std::optional<std::pair<ecs::Entity, ecs::Entity>> duplicate =
        FindDuplicateColouredKind(*engine);
    REQUIRE(duplicate.has_value());
    const ecs::Entity opener_card = duplicate->first;
    const ecs::Entity eligible = duplicate->second;
    const std::string opener_kind =
        ops::CardKindId(engine->Store(), opener_card);
    const ecs::FaceSpec* opener_face =
        engine->Store().Get<ecs::FaceSpec>(opener_card);
    REQUIRE(opener_face != nullptr);
    REQUIRE_FALSE(opener_face->color.empty());
    engine->Store()
        .Get<ecs::ActiveTypeReq>(engine->Registries().match)
        ->type = opener_face->color;

    std::optional<ecs::Entity> ineligible;
    for (ecs::Entity card : engine->Registries().cards) {
        if (card == opener_card || card == eligible) continue;
        if (ops::CardKindId(engine->Store(), card) != opener_kind) {
            ineligible = card;
            break;
        }
    }
    REQUIRE(ineligible.has_value());

    const std::string accepts = "$responder.seat == 1 && $response.kind == '"
                                + opener_kind + "'";
    const StepCompileResult compiled = CompileWindow(
        json{{"responders", "@others"}, {"accepts", accepts},
             {"if_nobody_responds", json::array()},
             {"if_someone_responds", json::array()}});
    REQUIRE(compiled.diagnostics.empty());
    AttachWindowSystem(*engine, compiled.graph);
    AllowAllPlays(*engine);

    ForceHand(*engine, player0, {opener_card});
    ForceHand(*engine, player1, {*ineligible, eligible});
    REQUIRE(engine->PlayCard("player0", opener_card));
    REQUIRE(engine->WindowOpen());

    CHECK_FALSE(engine->CanRespondWindow(player1, *ineligible));
    CHECK_FALSE(engine->RespondWindow("player1", *ineligible));
    CHECK(engine->WindowOpen());
    CHECK(CountEvents(*engine, "window_responded") == 0);

    CHECK(engine->CanRespondWindow(player1, eligible));
    CHECK(engine->RespondWindow("player1", eligible));
}

TEST_CASE("engine window: a canonical window with no filters stays permissive") {
    Content content;
    REQUIRE(LoadContent(content));
    FakeClock clock;
    std::unique_ptr<MatchInstance> engine =
        MakeEngine(content, 3, 7, 42, FixedWindow(1000), clock.Fn());

    const ecs::Entity player0 = *engine->FindPlayer("player0");
    const ecs::Entity player1 = *engine->FindPlayer("player1");
    const std::vector<ecs::Entity> opener = LegalNumbered(*engine, 2);
    REQUIRE(opener.size() == 2);
    const StepCompileResult compiled =
        CompileWindow(json{{"responders", "@others"}});
    REQUIRE(compiled.diagnostics.empty());
    AttachWindowSystem(*engine, compiled.graph);
    AllowAllPlays(*engine);

    ForceHand(*engine, player0, {opener[0]});
    ForceHand(*engine, player1, {opener[1]});
    REQUIRE(engine->PlayCard("player0", opener[0]));
    REQUIRE(engine->WindowOpen());
    CHECK(engine->CanRespondWindow(player1, opener[1]));
    CHECK(engine->RespondWindow("player1", opener[1]));
}

TEST_CASE("engine window: a failing accepts expression rejects the response") {
    Content content;
    REQUIRE(LoadContent(content));
    FakeClock clock;
    std::unique_ptr<MatchInstance> engine =
        MakeEngine(content, 3, 7, 42, FixedWindow(1000), clock.Fn());

    BehaviorGraph graph;
    graph.nodes = json::array(
        {json{{"id", "n0"},
              {"window",
               json{{"responders", "@others"},
                    {"accepts", json{{"$expression",
                                      "$response.no_such_property == 1"}}},
                    {"accepts_key", "n0#arg.accepts"},
                    {"filter_digest", "response"}}},
              {"default", "n1"},
              {"on_response", json{{"response", "n1"}}}},
         json{{"id", "n1"},
              {"op", "emit_signal"},
              {"args", json{{"name", "window:accepted"}}}}});
    graph.raw = json{{"nodes", graph.nodes}};
    match::expr::ParseResult parsed =
        match::expr::ParseExpression("$response.no_such_property == 1");
    REQUIRE(parsed.root != nullptr);
    graph.expressions["n0#arg.accepts"] =
        std::shared_ptr<const match::expr::Node>(std::move(parsed.root));
    AttachWindowSystem(*engine, graph);
    AllowAllPlays(*engine);

    const ecs::Entity player0 = *engine->FindPlayer("player0");
    const ecs::Entity player1 = *engine->FindPlayer("player1");
    const std::vector<ecs::Entity> opener = LegalNumbered(*engine, 2);
    REQUIRE(opener.size() == 2);
    ForceHand(*engine, player0, {opener[0]});
    ForceHand(*engine, player1, {opener[1]});
    REQUIRE(engine->PlayCard("player0", opener[0]));
    REQUIRE(engine->WindowOpen());

    CHECK_FALSE(engine->CanRespondWindow(player1, opener[1]));
    CHECK_FALSE(engine->RespondWindow("player1", opener[1]));
    CHECK(engine->WindowOpen());
    CHECK(CountEvents(*engine, "window_responded") == 0);
    CHECK_FALSE(HasSignal(*engine, "window:accepted"));
}

TEST_CASE("engine window: turn clock pauses while open and resumes on close") {
    Content content;
    REQUIRE(LoadContent(content));
    FakeClock clock;
    std::unique_ptr<MatchInstance> engine =
        MakeEngine(content, 3, 7, 42, FixedWindow(1000), clock.Fn());
    AttachWindowSystem(*engine, WindowGraph(json::object(), "any"));

    const ecs::Entity player0 = *engine->FindPlayer("player0");
    const std::vector<ecs::Entity> cards = LegalNumbered(*engine, 2);
    REQUIRE(cards.size() == 2);
    ForceHand(*engine, player0, cards);

    ecs::TurnState* turn = engine->Store().Get<ecs::TurnState>(player0);
    REQUIRE(turn != nullptr);
    REQUIRE(engine->Timers().Turn().Arm(*turn, 5000));
    CHECK(turn->turn_deadline_ms == 5000);

    REQUIRE(engine->PlayCard("player0", cards[0]));
    REQUIRE(engine->WindowOpen());
    CHECK(turn->turn_deadline_ms == 0);  // INFO: suspended.

    clock.now = 1000;
    engine->Tick();
    CHECK_FALSE(engine->WindowOpen());
    // INFO: Close resumes the turn clock from the close time, but the
    //       timed-out window settles the interrupted play and the turn then
    //       advances. A deadline is only valid for the turn that armed it, so
    //       the outgoing player's resumed deadline is cleared and the incoming
    //       player is unarmed until the controller arms it (fix round 2).
    ecs::TurnState* outgoing_turn =
        engine->Store().Get<ecs::TurnState>(player0);
    const ecs::Entity player1 = *engine->FindPlayer("player1");
    ecs::TurnState* incoming_turn =
        engine->Store().Get<ecs::TurnState>(player1);
    REQUIRE(outgoing_turn != nullptr);
    REQUIRE(incoming_turn != nullptr);
    CHECK(engine->GetCurrentPlayerUsername() == "player1");
    CHECK(outgoing_turn->turn_deadline_ms == 0);
    CHECK(incoming_turn->turn_deadline_ms == 0);
}

TEST_CASE("engine window: responses pass through the restriction pipeline") {
    Content content;
    REQUIRE(LoadContent(content));
    FakeClock clock;
    std::unique_ptr<MatchInstance> engine =
        MakeEngine(content, 3, 7, 42, FixedWindow(1000), clock.Fn());
    AttachWindowSystem(*engine, WindowGraph(json::object(), "any"));

    const ecs::Entity player0 = *engine->FindPlayer("player0");
    const ecs::Entity player1 = *engine->FindPlayer("player1");
    const std::vector<ecs::Entity> cards = LegalNumbered(*engine, 2);
    REQUIRE(cards.size() == 2);
    ForceHand(*engine, player0, cards);
    const std::vector<ecs::Entity> others = OtherCards(*engine, cards);
    REQUIRE(!others.empty());
    ForceHand(*engine, player1, {others[0]});

    REQUIRE(engine->PlayCard("player0", cards[0]));
    REQUIRE(engine->WindowOpen());

    // INFO: uni:turn_order denies the out-of-turn response.
    CHECK_FALSE(engine->RespondWindow("player1", others[0]));
    const json* rejected = FindEvent(*engine, "play_rejected");
    REQUIRE(rejected != nullptr);
    CHECK((*rejected)["payload"]["reason_id"] == "uni:turn_order");
    CHECK(CountEvents(*engine, "window_responded") == 0);

    // INFO: an allow entry rescues the otherwise-denied response.
    AllowAllPlays(*engine);
    CHECK(engine->RespondWindow("player1", others[0]));
    CHECK(CountEvents(*engine, "window_responded") == 1);
}

// ---------------------------------------------------------------------------
// Final-review fix round 2 (C2 regression): a deadline is only valid for the
// turn that armed it. Advancing clears the outgoing and incoming deadlines, so
// a returning player's stale past deadline can never expire their fresh turn.
// ---------------------------------------------------------------------------
TEST_CASE("engine turn deadline: a returning player's stale deadline never skips them") {
    Content content;
    REQUIRE(LoadContent(content));
    FakeClock clock;
    std::unique_ptr<MatchInstance> engine =
        MakeEngine(content, 2, 7, 42, FixedWindow(1000), clock.Fn());

    const ecs::Entity player0 = *engine->FindPlayer("player0");
    const ecs::Entity player1 = *engine->FindPlayer("player1");
    REQUIRE(engine->GetCurrentPlayerUsername() == "player0");

    ecs::TurnState* turn0 = engine->Store().Get<ecs::TurnState>(player0);
    ecs::TurnState* turn1 = engine->Store().Get<ecs::TurnState>(player1);
    REQUIRE(turn0 != nullptr);
    REQUIRE(turn1 != nullptr);
    REQUIRE(engine->Timers().Turn().Arm(*turn0, 5000));
    CHECK(turn0->turn_deadline_ms == 5000);

    // INFO: plant a STALE past deadline on player1 as if it survived from an
    //       earlier turn, then let the clock pass beyond it.
    turn1->turn_deadline_ms = 50;
    clock.now = 100;

    const std::size_t advances_before = CountEvents(*engine, "turn_advance");
    REQUIRE(engine->DrawCard("player0"));
    REQUIRE(engine->GetCurrentPlayerUsername() == "player1");

    // INFO: the advance carries the unarmed incoming turn (0), not player1's
    //       stale past deadline.
    const json* advance = FindEvent(*engine, "turn_advance");
    REQUIRE(advance != nullptr);
    CHECK((*advance)["payload"]["deadline"] == 0);
    CHECK(CountEvents(*engine, "turn_advance") == advances_before + 1);

    ecs::TurnState* turn0_after = engine->Store().Get<ecs::TurnState>(player0);
    ecs::TurnState* turn1_after = engine->Store().Get<ecs::TurnState>(player1);
    REQUIRE(turn0_after != nullptr);
    REQUIRE(turn1_after != nullptr);
    CHECK(turn0_after->turn_deadline_ms == 0);
    CHECK(turn1_after->turn_deadline_ms == 0);

    // INFO: player1 is current and unarmed; Tick must NOT see an expiry and
    //       skip them back to player0.
    engine->Tick();
    CHECK(engine->GetCurrentPlayerUsername() == "player1");
    CHECK(CountEvents(*engine, "turn_advance") == advances_before + 1);
}

TEST_CASE("engine window: integer duration overrides UNI_WINDOW_MS") {
    Content content;
    REQUIRE(LoadContent(content));
    FakeClock clock;
    std::unique_ptr<MatchInstance> engine =
        MakeEngine(content, 3, 7, 42, FixedWindow(7000), clock.Fn());
    AttachWindowSystem(*engine,
                       WindowGraph(json::object(), "any", json(800)));

    const ecs::Entity player0 = *engine->FindPlayer("player0");
    const std::vector<ecs::Entity> cards = LegalNumbered(*engine, 2);
    REQUIRE(cards.size() == 2);
    ForceHand(*engine, player0, cards);

    REQUIRE(engine->PlayCard("player0", cards[0]));
    REQUIRE(engine->WindowOpen());
    REQUIRE(engine->PendingWindow().has_value());
    CHECK(engine->PendingWindow()->duration_ms == 800);
    const json* open = FindEvent(*engine, "window_opened");
    REQUIRE(open != nullptr);
    CHECK((*open)["payload"]["duration_ms"] == 800);
    CHECK((*open)["payload"]["deadline_ms"] == 800);
}

TEST_CASE("engine window: env duration keeps the configured window") {
    Content content;
    REQUIRE(LoadContent(content));
    FakeClock clock;
    std::unique_ptr<MatchInstance> engine =
        MakeEngine(content, 3, 7, 42, FixedWindow(7000), clock.Fn());
    AttachWindowSystem(*engine, WindowGraph(json::object(), "any"));

    const ecs::Entity player0 = *engine->FindPlayer("player0");
    const std::vector<ecs::Entity> cards = LegalNumbered(*engine, 2);
    REQUIRE(cards.size() == 2);
    ForceHand(*engine, player0, cards);

    REQUIRE(engine->PlayCard("player0", cards[0]));
    REQUIRE(engine->WindowOpen());
    CHECK_FALSE(engine->PendingWindow()->duration_ms.has_value());
    const json* open = FindEvent(*engine, "window_opened");
    REQUIRE(open != nullptr);
    CHECK((*open)["payload"]["duration_ms"] == 7000);
}

// ---------------------------------------------------------------------------
// Follow-up 18: a window resumes as part of the play that opened it, so the
// route graph, the events it appends and any prompt it parks keep the
// `card_played` cause of that play (`WindowPause.cause_event`).
// ---------------------------------------------------------------------------
TEST_CASE("engine window: a resumed route keeps the play cause") {
    Content content;
    REQUIRE(LoadContent(content));
    FakeClock clock;
    std::unique_ptr<MatchInstance> engine =
        MakeEngine(content, 3, 7, 42, FixedWindow(1000), clock.Fn());
    AttachWindowSystem(*engine, WindowGraph(json::object(), "any"));

    const ecs::Entity player0 = *engine->FindPlayer("player0");
    const std::vector<ecs::Entity> cards = LegalNumbered(*engine, 2);
    REQUIRE(cards.size() == 2);
    ForceHand(*engine, player0, cards);
    engine->TakeEvents();

    REQUIRE(engine->PlayCard("player0", cards[0]));
    REQUIRE(engine->WindowOpen());
    const json* played = FindEvent(*engine, "card_played");
    REQUIRE(played != nullptr);
    const int64_t played_id = (*played)["event_id"].get<int64_t>();

    REQUIRE(engine->PassWindow("player1"));
    REQUIRE(engine->PassWindow("player2"));
    CHECK_FALSE(engine->WindowOpen());

    // INFO: the default route resumes inside the play that opened the window,
    //       so its event names that play's `card_played`.
    const json* signal = FindSignalEvent(*engine, "window:default");
    REQUIRE(signal != nullptr);
    const std::optional<int64_t> cause = CauseOf(*signal);
    REQUIRE(cause.has_value());
    CHECK(*cause == played_id);
}

TEST_CASE("engine window: a prompt parked by a resumed route keeps the play cause") {
    Content content;
    REQUIRE(LoadContent(content));
    FakeClock clock;
    std::unique_ptr<MatchInstance> engine =
        MakeEngine(content, 3, 7, 42, FixedWindow(1000), clock.Fn());
    AttachWindowSystem(*engine,
                       WindowPromptGraph("window_choice", "window:answered"));

    const ecs::Entity player0 = *engine->FindPlayer("player0");
    const std::vector<ecs::Entity> cards = LegalNumbered(*engine, 2);
    REQUIRE(cards.size() == 2);
    ForceHand(*engine, player0, cards);
    engine->TakeEvents();

    REQUIRE(engine->PlayCard("player0", cards[0]));
    REQUIRE(engine->WindowOpen());
    const json* played = FindEvent(*engine, "card_played");
    REQUIRE(played != nullptr);
    const int64_t played_id = (*played)["event_id"].get<int64_t>();

    REQUIRE(engine->PassWindow("player1"));
    REQUIRE(engine->PassWindow("player2"));
    CHECK_FALSE(engine->WindowOpen());

    // INFO: the default route parks a prompt, so `SubmitInput` resumes it; the
    //       window hands the play cause to that continuation.
    const std::optional<json> pending = engine->PendingInput();
    REQUIRE(pending.has_value());
    CHECK((*pending)["kind"] == "window_choice");
    REQUIRE(engine->SubmitInput("player0", json{{"choice", 1}}));

    const json* answered = FindSignalEvent(*engine, "window:answered");
    REQUIRE(answered != nullptr);
    const std::optional<int64_t> cause = CauseOf(*answered);
    REQUIRE(cause.has_value());
    CHECK(*cause == played_id);
}

TEST_CASE("engine window: a window opened outside a play stamps no cause") {
    Content content;
    REQUIRE(LoadContent(content));
    FakeClock clock;
    std::unique_ptr<MatchInstance> engine =
        MakeEngine(content, 3, 7, 42, FixedWindow(1000), clock.Fn());
    // INFO: a window collected from the draw entry point, which never emits a
    //       `card_played`, so there is no play cause to keep.
    AttachWindowSystem(*engine, WindowGraph(json::object(), "any"),
                       ecs::HookId{"draw", ecs::HookPhase::kAfter});

    const ecs::Entity player0 = *engine->FindPlayer("player0");
    REQUIRE(engine->DrawCard("player0"));
    REQUIRE(engine->WindowOpen());

    REQUIRE(engine->PassWindow("player1"));
    REQUIRE(engine->PassWindow("player2"));
    CHECK_FALSE(engine->WindowOpen());

    const json* signal = FindSignalEvent(*engine, "window:default");
    REQUIRE(signal != nullptr);
    CHECK_FALSE(CauseOf(*signal).has_value());
}

// ---------------------------------------------------------------------------
// Task 11 fix round 1: an empty `if_someone_responds` routes a winner to
// `next`, never into `if_nobody_responds`; a hand-built non-boolean `reopen`
// cannot throw.
// ---------------------------------------------------------------------------
TEST_CASE("engine window: an empty responder branch routes to next, not the default") {
    Content content;
    REQUIRE(LoadContent(content));
    FakeClock clock;
    std::unique_ptr<MatchInstance> engine =
        MakeEngine(content, 3, 7, 42, FixedWindow(1000), clock.Fn());

    const StepCompileResult compiled = CompileSteps(
        json::parse(R"([
            {"open_window": {"responders": "@next",
                "if_nobody_responds": [{"advance_turn": {}}]}},
            {"draw_cards": {"target": "@self", "count": 1}}
        ])"),
        RuleSchema("play"), "rules/x.json", "/steps");
    REQUIRE(compiled.diagnostics.empty());
    AttachWindowSystem(*engine, compiled.graph);
    AllowAllPlays(*engine);

    const ecs::Entity player0 = *engine->FindPlayer("player0");
    const std::vector<ecs::Entity> cards = LegalNumbered(*engine, 2);
    REQUIRE(cards.size() == 2);
    ForceHand(*engine, player0, cards);

    REQUIRE(engine->PlayCard("player0", cards[0]));
    REQUIRE(engine->WindowOpen());

    std::string responder;
    const json window = engine->ExportWindow();
    for (const json& name : window.at("responders")) {
        const std::string candidate = name.get<std::string>();
        if (candidate != "player0") responder = candidate;
    }
    REQUIRE_FALSE(responder.empty());
    const ecs::Entity responder_entity = *engine->FindPlayer(responder);
    const std::vector<ecs::Entity> others = OtherCards(*engine, cards);
    REQUIRE_FALSE(others.empty());
    ForceHand(*engine, responder_entity, {others[0]});

    REQUIRE(engine->RespondWindow(responder, others[0]));
    REQUIRE_FALSE(engine->WindowOpen());

    const json* close = FindEvent(*engine, "window_closed");
    REQUIRE(close != nullptr);
    CHECK((*close)["payload"]["outcome"] == "response");
    // INFO: `s2` is the step after the window (`s1` is the nobody branch).
    CHECK((*close)["payload"]["route"] == "s2");
}

TEST_CASE("engine window: a hand-built non-boolean reopen is ignored") {
    Content content;
    REQUIRE(LoadContent(content));
    FakeClock clock;
    std::unique_ptr<MatchInstance> engine =
        MakeEngine(content, 3, 7, 42, FixedWindow(1000), clock.Fn());

    BehaviorGraph graph;
    graph.nodes = json::array(
        {json{{"id", "w1"},
              {"window",
               {{"responders", "@others"},
                {"respond_with", json::object()},
                {"filter_digest", "any"},
                {"reopen", "yes"},
                {"duration", "env"}}},
              {"default", "n2"},
              {"on_response", {{"any", "n3"}}}},
         json{{"id", "n2"},
              {"op", "emit_signal"},
              {"args", json{{"name", "window:default"}}}},
         json{{"id", "n3"},
              {"op", "emit_signal"},
              {"args", json{{"name", "window:responded"}}}}});
    graph.raw = json{{"nodes", graph.nodes}};
    AttachWindowSystem(*engine, graph);
    AllowAllPlays(*engine);

    const ecs::Entity player0 = *engine->FindPlayer("player0");
    const ecs::Entity player1 = *engine->FindPlayer("player1");
    const ecs::Entity player2 = *engine->FindPlayer("player2");
    const std::vector<ecs::Entity> cards = LegalNumbered(*engine, 2);
    REQUIRE(cards.size() == 2);
    ForceHand(*engine, player0, cards);
    const std::vector<ecs::Entity> others = OtherCards(*engine, cards);
    REQUIRE(others.size() == 2);
    ForceHand(*engine, player1, {others[0]});
    ForceHand(*engine, player2, {others[1]});

    REQUIRE(engine->PlayCard("player0", cards[0]));
    REQUIRE(engine->WindowOpen());
    REQUIRE(engine->RespondWindow("player1", others[0]));
    REQUIRE(engine->PassWindow("player2"));

    CHECK_FALSE(engine->WindowOpen());
    CHECK(HasSignal(*engine, "window:responded"));
    // INFO: a non-boolean `reopen` is ignored rather than throwing, so the
    //       window closes once instead of re-opening.
    CHECK(CountEvents(*engine, "window_opened") == 1);
}

// ---------------------------------------------------------------------------
// Task 7: the window continuation carries the opener's frame facts, and the
// compiled canonical `hold_turn` / `deflect` options reach the engine.
// ---------------------------------------------------------------------------
TEST_CASE("engine window: the resume route keeps the opener's frame facts") {
    Content content;
    REQUIRE(LoadContent(content));
    FakeClock clock;
    std::unique_ptr<MatchInstance> engine =
        MakeEngine(content, 3, 7, 42, FixedWindow(1000), clock.Fn());

    const ecs::Entity player0 = *engine->FindPlayer("player0");
    const ecs::Entity player1 = *engine->FindPlayer("player1");
    const ecs::Entity player2 = *engine->FindPlayer("player2");
    const std::vector<ecs::Entity> cards = LegalNumbered(*engine, 2);
    REQUIRE(cards.size() == 2);
    ForceHand(*engine, player0, cards);
    const std::vector<ecs::Entity> others = OtherCards(*engine, cards);
    REQUIRE(others.size() == 2);
    ForceHand(*engine, player1, {others[0]});
    ForceHand(*engine, player2, {others[1]});

    engine->Assembly().conditions.Register(
        "test_frame_facts", &testing::FrameFactProbe);
    const json checks = json::array(
        {json{{"fact", "event"}, {"equals", "after:play"}},
         json{{"fact", "player"},
              {"equals", ops::EntityFactJson(player0, "seat")}},
         json{{"fact", "played"},
              {"equals", ops::EntityFactJson(cards[0], "card")}},
         json{{"fact", "carry"}, {"equals", 2}}});
    AttachWindowSystem(*engine, WindowCarryGraph(checks));
    AllowAllPlays(*engine);

    REQUIRE(engine->PlayCard("player0", cards[0]));
    REQUIRE(engine->WindowOpen());
    REQUIRE(engine->RespondWindow("player1", others[0]));
    REQUIRE(engine->PassWindow("player2"));

    CHECK_FALSE(engine->WindowOpen());
    CHECK(HasSignal(*engine, "window:carry-ok"));
    CHECK_FALSE(HasSignal(*engine, "window:carry-missing"));
}

TEST_CASE("engine window: a window opened by a resume route keeps the facts") {
    Content content;
    REQUIRE(LoadContent(content));
    FakeClock clock;
    std::unique_ptr<MatchInstance> engine =
        MakeEngine(content, 3, 7, 42, FixedWindow(1000), clock.Fn());

    const ecs::Entity player0 = *engine->FindPlayer("player0");
    const ecs::Entity player1 = *engine->FindPlayer("player1");
    const ecs::Entity player2 = *engine->FindPlayer("player2");
    const std::vector<ecs::Entity> cards = LegalNumbered(*engine, 2);
    REQUIRE(cards.size() == 2);
    ForceHand(*engine, player0, cards);
    const std::vector<ecs::Entity> others = OtherCards(*engine, cards);
    REQUIRE(others.size() == 2);
    // INFO: the same responder answers both windows, so it needs two cards.
    ForceHand(*engine, player1, {others[0], others[1]});
    ForceHand(*engine, player2, {});

    engine->Assembly().conditions.Register(
        "test_frame_facts", &testing::FrameFactProbe);
    const json checks = json::array(
        {json{{"fact", "event"}, {"equals", "after:play"}},
         json{{"fact", "player"},
              {"equals", ops::EntityFactJson(player0, "seat")}},
         json{{"fact", "played"},
              {"equals", ops::EntityFactJson(cards[0], "card")}},
         json{{"fact", "carry"}, {"equals", 2}}});
    AttachWindowSystem(*engine, WindowNestedCarryGraph(checks));
    AllowAllPlays(*engine);

    REQUIRE(engine->PlayCard("player0", cards[0]));
    REQUIRE(engine->WindowOpen());
    REQUIRE(engine->RespondWindow("player1", others[0]));
    REQUIRE(engine->PassWindow("player2"));

    // INFO: the first window's response route opened the nested window.
    REQUIRE(engine->WindowOpen());
    REQUIRE(engine->RespondWindow("player1", others[1]));
    REQUIRE(engine->PassWindow("player2"));

    CHECK_FALSE(engine->WindowOpen());
    CHECK(HasSignal(*engine, "window:nested-ok"));
    CHECK_FALSE(HasSignal(*engine, "window:nested-missing"));
}

TEST_CASE("engine window: a compiled hold_turn window arms hold_ms") {
    Content content;
    REQUIRE(LoadContent(content));
    FakeClock clock;
    std::unique_ptr<MatchInstance> engine =
        MakeEngine(content, 3, 7, 42, FixedWindow(1000), clock.Fn());

    const StepCompileResult compiled = CompileWindow(
        json{{"responders", "@others"},
             {"hold_turn", true},
             {"duration_ms", 400}});
    REQUIRE(compiled.diagnostics.empty());
    AttachWindowSystem(*engine, compiled.graph);

    const ecs::Entity player0 = *engine->FindPlayer("player0");
    const std::vector<ecs::Entity> cards = LegalNumbered(*engine, 1);
    REQUIRE(cards.size() == 1);
    ForceHand(*engine, player0, cards);

    REQUIRE(engine->PlayCard("player0", cards[0]));
    REQUIRE(engine->WindowOpen());
    const json window = engine->ExportWindow();
    CHECK(window["hold_ms"] == 400);
    const ecs::WindowState* state =
        engine->Store().Get<ecs::WindowState>(engine->Registries().match);
    REQUIRE(state != nullptr);
    CHECK(state->hold_ms == 400);
}

TEST_CASE("engine window: a deflect window deflects a reverse response") {
    Content content;
    REQUIRE(LoadContent(content));
    FakeClock clock;
    std::unique_ptr<MatchInstance> engine =
        MakeEngine(content, 3, 7, 42, FixedWindow(1000), clock.Fn());

    const StepCompileResult compiled = CompileWindow(
        json{{"responders", "@others"},
             {"respond_with", json{{"any_tag", json::array({"reverse"})}}},
             {"deflect", true},
             {"duration_ms", 400},
             {"if_someone_responds",
              json::array({json{{"gather_status",
                                 {{"status", "uni:draw_debt"},
                                  {"into", "@attacker"}}}}})}});
    REQUIRE(compiled.diagnostics.empty());
    AttachWindowSystem(*engine, compiled.graph);
    AllowAllPlays(*engine);

    const ecs::Entity player0 = *engine->FindPlayer("player0");
    const ecs::Entity player1 = *engine->FindPlayer("player1");
    const ecs::Entity player2 = *engine->FindPlayer("player2");

    const std::optional<ecs::Entity> reverse = FindCard(*engine, "red", "reverse");
    REQUIRE(reverse.has_value());
    const std::vector<ecs::Entity> cards = LegalNumbered(*engine, 1);
    REQUIRE(cards.size() == 1);
    ForceHand(*engine, player0, cards);
    ForceHand(*engine, player1, {*reverse});
    const std::vector<ecs::Entity> others = OtherCards(*engine, {*reverse, cards[0]});
    REQUIRE(!others.empty());
    ForceHand(*engine, player2, {others[0]});

    // INFO: the victim already carries the debt the deflection moves away.
    match::status::ApplyRequest debt;
    debt.status_id = ops::DrawDebtStatusId(&engine->Registries());
    debt.magnitude = 2;
    debt.has_stack_policy = true;
    debt.stack_policy = ecs::StackPolicy::kAccumulate;
    REQUIRE(match::status::Apply(engine->Store(), player1, debt).applied);

    REQUIRE(engine->PlayCard("player0", cards[0]));
    REQUIRE(engine->WindowOpen());
    REQUIRE(engine->RespondWindow("player1", *reverse));
    REQUIRE(engine->PassWindow("player2"));
    CHECK_FALSE(engine->WindowOpen());

    // INFO: the window's own `gather_status` route moved every other seat's
    //       debt onto the attacker, so the responder is clear.
    CHECK(DebtOf(*engine, player1) == 0);
    CHECK(DebtOf(*engine, player0) == 2);
}

TEST_CASE("engine window: a non-reverse response in a deflect window does not deflect") {
    Content content;
    REQUIRE(LoadContent(content));
    FakeClock clock;
    std::unique_ptr<MatchInstance> engine =
        MakeEngine(content, 3, 7, 42, FixedWindow(1000), clock.Fn());

    const StepCompileResult compiled = CompileWindow(
        json{{"responders", "@others"},
             {"deflect", true},
             {"duration_ms", 400}});
    REQUIRE(compiled.diagnostics.empty());
    AttachWindowSystem(*engine, compiled.graph);
    AllowAllPlays(*engine);

    const ecs::Entity player0 = *engine->FindPlayer("player0");
    const ecs::Entity player1 = *engine->FindPlayer("player1");
    const ecs::Entity player2 = *engine->FindPlayer("player2");

    const std::vector<ecs::Entity> cards = LegalNumbered(*engine, 2);
    REQUIRE(cards.size() == 2);
    ForceHand(*engine, player0, {cards[0]});
    ForceHand(*engine, player1, {cards[1]});
    const std::vector<ecs::Entity> others = OtherCards(*engine, cards);
    REQUIRE(!others.empty());
    ForceHand(*engine, player2, {others[0]});

    match::status::ApplyRequest debt;
    debt.status_id = ops::DrawDebtStatusId(&engine->Registries());
    debt.magnitude = 2;
    debt.has_stack_policy = true;
    debt.stack_policy = ecs::StackPolicy::kAccumulate;
    REQUIRE(match::status::Apply(engine->Store(), player1, debt).applied);

    REQUIRE(engine->PlayCard("player0", cards[0]));
    REQUIRE(engine->WindowOpen());
    REQUIRE(engine->RespondWindow("player1", cards[1]));
    REQUIRE(engine->PassWindow("player2"));
    CHECK_FALSE(engine->WindowOpen());

    // INFO: `WindowDeflectsPenalty` short-circuits on the non-reverse card, so
    //       the debt stays where it was instead of moving to the attacker.
    CHECK(DebtOf(*engine, player1) == 2);
    CHECK(DebtOf(*engine, player0) == 0);
}
