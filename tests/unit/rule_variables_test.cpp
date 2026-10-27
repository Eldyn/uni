#include <doctest/doctest.h>

#include <match/ecs/hooks.hpp>
#include <match/engine/match_assembler.hpp>
#include <match/engine/rule_context.hpp>
#include <match/modload/event_catalogue.hpp>
#include <match/modload/vocabulary.hpp>
#include <match/ops/ops.hpp>
#include <match/resolver.hpp>

#include <nlohmann/json.hpp>

#include <memory>
#include <string>
#include <utility>

#include "rule_test_support.hpp"

/**
 * @file rule_variables_test.cpp
 * @brief Runtime binding of event and window rule variables.
 *
 * Every case drives the production path: `BindEventVariables` over a real
 * `HookPayload`, `MatchAssembly::RunSystem` (payload -> context -> frame ->
 * graph), `Resolver::ResumeWindow` for a window route, and
 * `Resolver::ResumeInput` for a prompt answer. A branch over
 * `testing::FrameFactProbe` routes on the facts the engine bound, so the
 * assertions observe the frame the graph actually sees.
 */

using match::ecs::HookId;
using match::ecs::HookPayload;
using match::ecs::HookPhase;
using match::ops::ResolutionFrame;
using match::resolver::ResolveResult;
using match::resolver::ResolveStatus;

namespace ecs = match::ecs;

namespace {

using nlohmann::json;

using match::engine::MatchAssembly;
using match::engine::ModSystem;
using match::modload::BehaviorGraph;

/** @brief Resolved value that carries a `tag` event, for route assertions. */
match::ops::OpResult TagOp(ecs::EntityStore&, const match::ops::OpArgs& args,
                           match::ops::OpContext&) {
    const json* tag = args.Find("tag");
    match::ops::OpResult result = match::ops::OpResult::Resolved();
    result.events.push_back(
        json{{"type", "synthetic"},
             {"tag", tag != nullptr ? *tag : json(nullptr)}});
    return result;
}

/** @brief Resolved op carrying `args.value`, so `$<step id>` can bind it. */
match::ops::OpResult ValueOp(ecs::EntityStore&,
                             const match::ops::OpArgs& args,
                             match::ops::OpContext&) {
    const json* value = args.Find("value");
    return match::ops::OpResult::Resolved(value != nullptr ? *value
                                                           : json(nullptr));
}

/** @brief Park on `kNeedsInput` with a prompt envelope. */
match::ops::OpResult NeedInput(ecs::EntityStore&,
                               const match::ops::OpArgs&,
                               match::ops::OpContext& ctx) {
    ctx.input_request = match::ops::InputRequest{};
    ctx.input_request->kind = "choose_color";
    return match::ops::OpResult::NeedsInput(json{{"kind", "choose_color"}});
}

/** @brief Park on a `choose_player` prompt, whose answer is a username. */
match::ops::OpResult NeedPlayerInput(ecs::EntityStore&,
                                     const match::ops::OpArgs&,
                                     match::ops::OpContext& ctx) {
    ctx.input_request = match::ops::InputRequest{};
    ctx.input_request->kind = "choose_player";
    return match::ops::OpResult::NeedsInput(json{{"kind", "choose_player"}});
}

BehaviorGraph MakeGraph(json nodes) {
    BehaviorGraph graph;
    graph.nodes = std::move(nodes);
    graph.raw = json{{"nodes", graph.nodes}};
    return graph;
}

/** @brief Branch on `checks`, then tag the taken route `OK` / `BAD`. */
BehaviorGraph ProbeGraph(const json& checks) {
    return MakeGraph(json::array(
        {json{{"id", "probe"},
              {"cases",
               json::array({json{{"when", json{{"test_frame_facts", checks}}},
                                 {"next", "ok"}}})},
              {"else", "bad"}},
         json{{"id", "ok"},
              {"op", "test_tag"},
              {"args", json{{"tag", "OK"}}}},
         json{{"id", "bad"},
              {"op", "test_tag"},
              {"args", json{{"tag", "BAD"}}}}}));
}

/** @brief The `synthetic` tag the last run emitted, or empty. */
std::string LastTag(const MatchAssembly& assembly) {
    if (assembly.runs.empty()) return {};
    for (const json& event : assembly.runs.back().events) {
        if (event.value("type", std::string()) != "synthetic") continue;
        const auto tag = event.find("tag");
        if (tag != event.end() && tag->is_string()) {
            return tag->get<std::string>();
        }
    }
    return {};
}

/** @brief A `play` payload as the engine emits it. */
HookPayload PlayPayload(int card_index, int card_gen, int player_index,
                        int player_gen, const std::string& from) {
    HookPayload payload;
    payload.hook = HookId{"play", HookPhase::kAfter};
    payload.data =
        json{{"card", {{"index", card_index}, {"generation", card_gen}}},
             {"player", {{"index", player_index}, {"generation", player_gen}}},
             {"from", {{"kind", from}}}};
    return payload;
}

/** @brief `{fact, equals}` checks for every variable a play payload binds. */
json PlayChecks(int card_index, int card_gen, int player_index,
                int player_gen, const std::string& from) {
    return json::array(
        {json{{"fact", "event"}, {"equals", "after:play"}},
         json{{"fact", "played"},
              {"equals",
               json{{"kind", "card"},
                    {"index", card_index},
                    {"generation", card_gen}}}},
         json{{"fact", "player"},
              {"equals",
               json{{"kind", "seat"},
                    {"index", player_index},
                    {"generation", player_gen}}}},
         json{{"fact", "from"}, {"equals", from}}});
}

/** @brief A `MatchAssembly` wired for a synthetic system (test setup). */
std::unique_ptr<MatchAssembly> MakeAssembly() {
    auto assembly = std::make_unique<MatchAssembly>();
    assembly->resolver = std::make_unique<match::resolver::Resolver>(
        assembly->store, assembly->runtime, assembly->bus, assembly->budget,
        assembly->conditions, nlohmann::json::object());
    assembly->conditions.Register("test_frame_facts",
                                  &match::engine::testing::FrameFactProbe);
    assembly->runtime.Register("test_tag", &TagOp);
    return assembly;
}

/** @brief Append a `after:play` system and return its index. */
std::size_t AddSystem(MatchAssembly& assembly, BehaviorGraph graph) {
    ModSystem system;
    system.mod_id = "test";
    system.registration_index = 0;
    system.hook = HookId{"play", HookPhase::kAfter};
    system.source_id = "test:probe";
    system.graph = std::move(graph);
    const std::size_t index = assembly.systems.size();
    assembly.systems.push_back(std::move(system));
    return index;
}

/** @brief A bare resolver over its own store, bus and registries. */
struct ResolverWorld {
    ecs::EntityStore store;
    ecs::BudgetLedger budget;
    ecs::EventBus bus{std::vector<std::string>{"m"}};
    match::resolver::ConditionRegistry conditions;
    match::ops::OpRuntime runtime;
    std::unique_ptr<match::resolver::Resolver> resolver;

    ResolverWorld() {
        runtime.Register("test_tag", &TagOp);
        runtime.Register("test_value", &ValueOp);
        runtime.Register("test_need", &NeedInput);
        runtime.Register("test_need_player", &NeedPlayerInput);
        conditions.Register("test_frame_facts",
                            &match::engine::testing::FrameFactProbe);
        resolver = std::make_unique<match::resolver::Resolver>(
            store, runtime, bus, budget, conditions, nlohmann::json::object());
    }
};

/** @brief The `synthetic` tag a resolve emitted, or empty. */
std::string TagOf(const ResolveResult& result) {
    for (const json& event : result.events) {
        if (event.value("type", std::string()) != "synthetic") continue;
        const auto tag = event.find("tag");
        if (tag != event.end() && tag->is_string()) {
            return tag->get<std::string>();
        }
    }
    return "";
}

}  // namespace

TEST_CASE("rule variables: a play payload binds its catalogue variables") {
    const match::modload::EventBinding* binding =
        match::modload::FindEventBinding("play");
    REQUIRE(binding != nullptr);

    ResolutionFrame frame;
    match::engine::BindEventVariables(*binding, PlayPayload(7, 1, 2, 4, "hand"),
                                      frame);

    const json* played = frame.FindFact("played");
    REQUIRE(played != nullptr);
    CHECK(*played == json{{"kind", "card"}, {"index", 7}, {"generation", 1}});
    const json* player = frame.FindFact("player");
    REQUIRE(player != nullptr);
    CHECK(*player == json{{"kind", "seat"}, {"index", 2}, {"generation", 4}});
    CHECK(*frame.FindFact("from") == "hand");

    // INFO: the facts come from the payload, never from a hard-coded shape.
    ResolutionFrame other;
    match::engine::BindEventVariables(
        *binding, PlayPayload(9, 3, 5, 6, "deck"), other);
    CHECK(*other.FindFact("played")
          == json{{"kind", "card"}, {"index", 9}, {"generation", 3}});
    CHECK(*other.FindFact("player")
          == json{{"kind", "seat"}, {"index", 5}, {"generation", 6}});
    CHECK(*other.FindFact("from") == "deck");

    // INFO: a key the payload omits binds nothing rather than a placeholder.
    HookPayload missing;
    missing.hook = HookId{"play", HookPhase::kAfter};
    missing.data = json{{"player", {{"index", 2}, {"generation", 4}}}};
    ResolutionFrame sparse;
    match::engine::BindEventVariables(*binding, missing, sparse);
    CHECK(sparse.FindFact("played") == nullptr);
    CHECK(sparse.FindFact("from") == nullptr);
    CHECK(sparse.FindFact("player") != nullptr);
}

TEST_CASE("rule variables: a malformed generation binds nothing") {
    const match::modload::EventBinding* binding =
        match::modload::FindEventBinding("play");
    REQUIRE(binding != nullptr);

    // INFO: each value is present but unparseable into a uint32 generation;
    //       falling back to 0 would name a live generation, so the variable
    //       must stay unbound while its siblings still bind.
    for (const json& generation : json::array({"bad", 3.0, -1,
                                              int64_t{4294967296},
                                              uint64_t{4294967296}})) {
        CAPTURE(generation.dump());
        HookPayload payload;
        payload.hook = HookId{"play", HookPhase::kAfter};
        payload.data =
            json{{"card", {{"index", 7}, {"generation", generation}}},
                 {"player", {{"index", 2}, {"generation", 4}}},
                 {"from", {{"kind", "hand"}}}};
        ResolutionFrame frame;
        match::engine::BindEventVariables(*binding, payload, frame);
        CHECK(frame.FindFact("played") == nullptr);
        CHECK(frame.FindFact("player") != nullptr);
        CHECK(*frame.FindFact("from") == "hand");
    }

    // INFO: an out-of-range index is rejected the same way.
    HookPayload bad_index;
    bad_index.hook = HookId{"play", HookPhase::kAfter};
    bad_index.data = json{{"card", {{"index", -1}, {"generation", 1}}}};
    ResolutionFrame frame;
    match::engine::BindEventVariables(*binding, bad_index, frame);
    CHECK(frame.FindFact("played") == nullptr);
}

TEST_CASE("rule variables: RunSystem binds the payload's catalogue variables") {
    std::unique_ptr<MatchAssembly> assembly = MakeAssembly();
    const std::size_t index =
        AddSystem(*assembly, ProbeGraph(PlayChecks(3, 5, 1, 9, "hand")));

    HookPayload plays_hand = PlayPayload(3, 5, 1, 9, "hand");
    assembly->RunSystem(index, plays_hand);
    REQUIRE(assembly->runs.size() == 1);
    CHECK(LastTag(*assembly) == "OK");

    // INFO: a different payload changes what the same graph sees.
    HookPayload plays_deck = PlayPayload(4, 6, 2, 10, "deck");
    assembly->RunSystem(index, plays_deck);
    REQUIRE(assembly->runs.size() == 2);
    CHECK(LastTag(*assembly) == "BAD");

    // INFO: and a graph expecting the second payload's values routes OK, so
    //       the facts carry generations and indices the payload supplied.
    const std::size_t matching =
        AddSystem(*assembly, ProbeGraph(PlayChecks(4, 6, 2, 10, "deck")));
    HookPayload replay = PlayPayload(4, 6, 2, 10, "deck");
    assembly->RunSystem(matching, replay);
    REQUIRE(assembly->runs.size() == 3);
    CHECK(LastTag(*assembly) == "OK");
}

TEST_CASE("rule variables: a window route binds responder, response and event") {
    ResolverWorld world;
    const ecs::Entity responder{3, 7};
    const ecs::Entity response{5, 2};

    match::resolver::SelectorContext context;
    context.responder = responder;
    context.response = response;
    context.event = "after:play";

    const json checks = json::array(
        {json{{"fact", "event"}, {"equals", "after:play"}},
         json{{"fact", "responder"},
              {"equals", match::ops::EntityFactJson(responder, "seat")}},
         json{{"fact", "response"},
              {"equals", match::ops::EntityFactJson(response, "card")}}});
    const BehaviorGraph graph = ProbeGraph(checks);

    ResolutionFrame frame;
    const ResolveResult pause;
    const ResolveResult result = world.resolver->ResumeWindow(
        graph, "m", context, frame, pause, "probe");

    CHECK(result.status == ResolveStatus::kComplete);
    CHECK(TagOf(result) == "OK");
    // INFO: the facts carry the generation `EntityFactJson` encoded.
    const json* bound = frame.FindFact("response");
    REQUIRE(bound != nullptr);
    CHECK(*bound == json{{"kind", "card"}, {"index", 5}, {"generation", 2}});
    CHECK(*frame.FindFact("responder")
          == json{{"kind", "seat"}, {"index", 3}, {"generation", 7}});
    CHECK(*frame.FindFact("event") == "after:play");
}

TEST_CASE("rule variables: a response outside a window route is unbound") {
    ResolverWorld world;
    match::resolver::SelectorContext context;
    context.responder = ecs::Entity{3, 7};
    context.response = ecs::Entity{5, 2};
    context.event = "after:play";
    REQUIRE_FALSE(context.in_window);

    const BehaviorGraph graph =
        MakeGraph(json::array({json{{"id", "n0"},
                                    {"op", "test_tag"},
                                    {"args", json{{"tag", "DONE"}}}}}));
    ResolutionFrame frame;
    const ResolveResult result =
        world.resolver->Resolve(graph, "m", context, frame);

    CHECK(result.status == ResolveStatus::kComplete);
    // INFO: `$response` and `$responder` are gated exactly like `@responder`.
    CHECK(frame.FindFact("response") == nullptr);
    CHECK(frame.FindFact("responder") == nullptr);
    CHECK(*frame.FindFact("event") == "after:play");
}

TEST_CASE("rule variables: a prompt binds its answer, never its envelope") {
    ResolverWorld world;
    const BehaviorGraph graph = MakeGraph(json::array(
        {json{{"id", "ask"},
              {"op", "test_need"},
              {"args", json::object()},
              {"next", "after"}},
         json{{"id", "after"},
              {"op", "test_tag"},
              {"args", json{{"tag", "DONE"}}}}}));

    match::resolver::SelectorContext context;
    ResolutionFrame frame;
    const ResolveResult paused =
        world.resolver->Resolve(graph, "m", context, frame);
    REQUIRE(paused.status == ResolveStatus::kNeedsInput);
    // INFO: the pause's result is the prompt envelope; it must not bind.
    CHECK(frame.FindFact("ask") == nullptr);

    const ResolveResult resumed = world.resolver->ResumeInput(
        graph, "m", context, frame, paused, json("red"));
    CHECK(resumed.status == ResolveStatus::kComplete);
    CHECK(TagOf(resumed) == "DONE");
    const json* answer = frame.FindFact("ask");
    REQUIRE(answer != nullptr);
    CHECK(*answer == "red");
}

TEST_CASE("rule variables: a choose_player answer binds the seat, not the username") {
    ResolverWorld world;
    ecs::Entity bo = world.store.Create();
    ecs::PlayerInfo info;
    info.username = "bo";
    info.seat = 1;
    world.store.Add(bo, info);

    const BehaviorGraph graph = MakeGraph(json::array(
        {json{{"id", "ask"},
              {"op", "test_need_player"},
              {"args", json::object()},
              {"next", "after"}},
         json{{"id", "after"},
              {"op", "test_tag"},
              {"args", json{{"tag", "DONE"}}}}}));

    match::resolver::SelectorContext context;
    ResolutionFrame frame;
    const ResolveResult paused =
        world.resolver->Resolve(graph, "m", context, frame);
    REQUIRE(paused.status == ResolveStatus::kNeedsInput);
    REQUIRE(paused.resume.has_value());
    CHECK(paused.resume->prompt_kind == "choose_player");

    const ResolveResult resumed = world.resolver->ResumeInput(
        graph, "m", context, frame, paused, json("bo"));
    CHECK(resumed.status == ResolveStatus::kComplete);
    CHECK(TagOf(resumed) == "DONE");
    // INFO: the step id is the seat entity fact, so a selector arg accepts it.
    const json* answer = frame.FindFact("ask");
    REQUIRE(answer != nullptr);
    CHECK(*answer == match::ops::EntityFactJson(bo, "seat"));
    // INFO: the legacy selector sugar still points at the same seat.
    const std::vector<ecs::Entity>* chosen = frame.FindSelector("@choose_player");
    REQUIRE(chosen != nullptr);
    CHECK(*chosen == std::vector<ecs::Entity>{bo});
    // INFO: the raw answer stays on the prompt value for `from_prompt`.
    const json* prompt = frame.FindPromptValue("ask");
    REQUIRE(prompt != nullptr);
    CHECK(*prompt == "bo");
}

TEST_CASE("rule variables: a choose_player answer naming no seat binds no fact") {
    ResolverWorld world;
    const BehaviorGraph graph = MakeGraph(json::array(
        {json{{"id", "ask"},
              {"op", "test_need_player"},
              {"args", json::object()},
              {"next", "after"}},
         json{{"id", "after"},
              {"op", "test_tag"},
              {"args", json{{"tag", "DONE"}}}}}));

    match::resolver::SelectorContext context;
    ResolutionFrame frame;
    const ResolveResult paused =
        world.resolver->Resolve(graph, "m", context, frame);
    REQUIRE(paused.status == ResolveStatus::kNeedsInput);

    const ResolveResult resumed = world.resolver->ResumeInput(
        graph, "m", context, frame, paused, json("ghost"));
    CHECK(resumed.status == ResolveStatus::kComplete);
    // INFO: no seat means no fact, so a step that reads `$ask` skips.
    CHECK(frame.FindFact("ask") == nullptr);
    CHECK(frame.FindSelector("@choose_player") == nullptr);
}

TEST_CASE("rule variables: a reserved step id binds nothing") {
    ResolverWorld world;
    const BehaviorGraph graph = MakeGraph(json::array(
        {json{{"id", "player"},
              {"op", "test_value"},
              {"args", json{{"value", "clobber"}}},
              {"next", "kept"}},
         json{{"id", "kept"},
              {"op", "test_value"},
              {"args", json{{"value", "kept-value"}}}}}));

    match::resolver::SelectorContext context;
    ResolutionFrame frame;
    const ResolveResult result =
        world.resolver->Resolve(graph, "m", context, frame);

    CHECK(result.status == ResolveStatus::kComplete);
    // INFO: `player` is a catalogue variable; the step must not shadow it.
    CHECK(frame.FindFact("player") == nullptr);
    const json* kept = frame.FindFact("kept");
    REQUIRE(kept != nullptr);
    CHECK(*kept == "kept-value");
}
