#include <doctest/doctest.h>

#include <match/ecs/components.hpp>
#include <match/engine/window_options.hpp>
#include <match/modload/rule_schema.hpp>
#include <match/modload/step_compiler.hpp>
#include <match/resolver.hpp>

#include <nlohmann/json.hpp>

#include <cstdint>
#include <string>
#include <vector>

using nlohmann::json;
namespace modload = match::modload;

namespace {

using match::ecs::BudgetLedger;
using match::ecs::Entity;
using match::ecs::EntityStore;
using match::ecs::EventBus;
using match::ecs::PlayerInfo;
using match::modload::BehaviorGraph;
using match::ops::OpRuntime;
using match::ops::ResolutionFrame;
using match::resolver::ConditionRegistry;
using match::resolver::ResolveResult;
using match::resolver::Resolver;
using match::resolver::ResolverConfig;
using match::resolver::ResolveStatus;
using match::resolver::SelectorContext;

Entity AddPlayer(EntityStore& store, const std::string& name, uint32_t seat) {
    const Entity entity = store.Create();
    PlayerInfo info;
    info.username = name;
    info.seat = seat;
    store.Add(entity, info);
    return entity;
}

/** @brief A resolver with two seats, enough to walk a window node. */
struct WindowFixture {
    EntityStore store;
    EventBus bus{std::vector<std::string>{"m"}};
    BudgetLedger budgets;
    ConditionRegistry conditions;
    OpRuntime runtime;
    Resolver resolver;
    ResolutionFrame frame;
    SelectorContext context;
    Entity self = AddPlayer(store, "ana", 0);
    Entity other = AddPlayer(store, "bo", 1);

    WindowFixture()
        : resolver(store, runtime, bus, budgets, conditions, json::object(),
                   ResolverConfig{}) {
        context.self = self;
    }

    ResolveResult Run(const BehaviorGraph& graph) {
        return resolver.Resolve(graph, "m", context, frame);
    }
};

BehaviorGraph MakeGraph(json nodes) {
    BehaviorGraph graph;
    graph.nodes = std::move(nodes);
    graph.raw = json{{"nodes", graph.nodes}};
    return graph;
}

const json kOneDraw = json{{"draw_cards", {{"target", "@self"}, {"count", 1}}}};

/** @brief One `open_window` step plus a following draw, as a step list. */
json OpenWindowSteps(const json& body) {
    return json::array({json{{"open_window", body}}, kOneDraw});
}

}  // namespace

TEST_CASE("window options: hold_turn and deflect are pure predicates") {
    match::resolver::WindowRequest request;
    request.hold_turn = true;
    request.duration_ms = 1500;
    request.deflect = true;
    CHECK(match::engine::WindowRequestHoldMs(request, 5000) == 1500);
    CHECK(match::engine::WindowRequestDeflects(request));
    request.hold_turn = false;
    request.duration_ms.reset();
    request.deflect = false;
    CHECK_FALSE(match::engine::WindowRequestHoldMs(request, 5000).has_value());
    CHECK_FALSE(match::engine::WindowRequestDeflects(request));
}

TEST_CASE("window options: hold_turn falls back and jump_in keeps its hold") {
    match::resolver::WindowRequest request;
    request.hold_turn = true;
    CHECK(match::engine::WindowRequestHoldMs(request, 5000) == 5000);
    request.duration_ms = 750;
    CHECK(match::engine::WindowRequestHoldMs(request, 5000) == 750);
    request.hold_turn = false;
    CHECK_FALSE(match::engine::WindowRequestHoldMs(request, 5000).has_value());

    // INFO: the legacy jump-in window still holds, with or without its own
    //       duration override.
    request.kind = match::ecs::kJumpInWindowKind;
    CHECK(match::engine::WindowRequestHoldMs(request, 5000) == 750);
    request.duration_ms.reset();
    CHECK(match::engine::WindowRequestHoldMs(request, 5000) == 5000);

    request.kind = "reverse_deflection";
    CHECK_FALSE(match::engine::WindowRequestHoldMs(request, 5000).has_value());
}

TEST_CASE("open_window: compiles branches and window fields") {
    const modload::StepCompileResult result = modload::CompileSteps(
        json::parse(R"([
            {"open_window": {
                "responders": "@next",
                "respond_with": {"any_tag": "uni:stackable"},
                "duration_ms": 1500, "reopen": true, "hold_turn": true,
                "deflect": true,
                "if_nobody_responds": [{"advance_turn": {}}],
                "if_someone_responds": [{"reverse_direction": {}}]}},
            {"draw_cards": {"target": "@self", "count": 1}}
        ])"),
        modload::RuleSchema("play"), "rules/x.json", "/steps");
    REQUIRE(result.diagnostics.empty());
    REQUIRE(result.graph.nodes.size() == 4);
    const json& node = result.graph.nodes[0];
    CHECK(node["id"] == "s0");
    CHECK(node["default"] == "s1");
    const json& window = node["window"];
    CHECK(window["responders"] == json{{"$expression", "@next"}});
    CHECK(window["filter_digest"] == "response");
    CHECK(window["respond_with"] == json{{"any_tag", "uni:stackable"}});
    CHECK(window["duration_ms"] == 1500);
    CHECK(window["reopen"] == true);
    CHECK(window["hold_turn"] == true);
    CHECK(window["deflect"] == true);
    CHECK(node["on_response"].contains("response"));
    CHECK(node["on_response"]["response"] == "s2");
}

TEST_CASE("open_window: duration_ms accepts an int expression") {
    const modload::StepCompileResult result = modload::CompileSteps(
        json::parse(R"([
            {"open_window": {
                "responders": "@next", "duration_ms": "1000 + 500",
                "if_nobody_responds": [],
                "if_someone_responds": []}}
        ])"),
        modload::RuleSchema("play"), "rules/x.json", "/steps");
    REQUIRE(result.diagnostics.empty());
    CHECK(result.graph.nodes[0]["window"]["duration_ms"]
          == json{{"$expression", "1000 + 500"}});
    CHECK(result.graph.expressions.contains("s0#arg.duration_ms"));
}

TEST_CASE("open_window: duration_ms accepts the canonical expression object") {
    const modload::StepCompileResult result = modload::CompileSteps(
        json::parse(R"([
            {"open_window": {
                "responders": "@next",
                "duration_ms": {"expression": "1000 + 500"}}}
        ])"),
        modload::RuleSchema("play"), "rules/x.json", "/steps");
    REQUIRE(result.diagnostics.empty());
    CHECK(result.graph.nodes[0]["window"]["duration_ms"]
          == json{{"$expression", "1000 + 500"}});
    CHECK(result.graph.expressions.contains("s0#arg.duration_ms"));
}

TEST_CASE("open_window: the responder branch can read $response and $responder") {
    const modload::ExprTypeMap card_properties{
        {"uni:stunned", match::expr::Type::kBool}};
    const modload::StepCompileResult result = modload::CompileSteps(
        json::parse(R"([
            {"open_window": {
                "responders": "@next",
                "if_nobody_responds": [],
                "if_someone_responds": [
                    {"set": "$response.uni:stunned = true"},
                    {"let": {"name": "who", "value": "$responder"}},
                    {"let": {"name": "seat_index", "value": "$responder.seat"}}]}}
        ])"),
        modload::RuleSchema("play", {}, card_properties), "rules/x.json",
        "/steps");
    REQUIRE(result.diagnostics.empty());
    CHECK(result.graph.assignments.contains("s1#set"));
    CHECK(result.graph.expressions.contains("s2#let"));
    CHECK(result.graph.expressions.contains("s3#let"));
}

TEST_CASE("open_window: responder bindings do not leak to siblings") {
    for (const std::string& name : {"responder", "response"}) {
        json steps = json::array({
            json{{"open_window", {{"responders", "@next"}}}},
            json{{"let", {{"name", "leaked"}, {"value", "$" + name}}}}});
        const modload::StepCompileResult result = modload::CompileSteps(
            steps, modload::RuleSchema("play"), "rules/x.json", "/steps");
        REQUIRE(result.diagnostics.size() == 1);
        CHECK(result.diagnostics[0].pointer == "/steps/1/let/value");
        CHECK(result.diagnostics[0].message.find("unknown variable $" + name)
              != std::string::npos);
    }
}

TEST_CASE("open_window: empty branches route to the following step or stop") {
    const modload::StepCompileResult both_empty =
        modload::CompileSteps(OpenWindowSteps(json{{"responders", "@next"}}),
                              modload::RuleSchema("play"), "rules/x.json",
                              "/steps");
    REQUIRE(both_empty.diagnostics.empty());
    REQUIRE(both_empty.graph.nodes.size() == 2);
    CHECK(both_empty.graph.nodes[0]["default"] == "s1");
    // INFO: the responder route is always emitted, even when the branch is
    //       empty: it falls through to the following step.
    CHECK(both_empty.graph.nodes[0]["on_response"]["response"] == "s1");

    const modload::StepCompileResult omitted = modload::CompileSteps(
        json::array({json{{"open_window", {{"responders", "@next"}}}}}),
        modload::RuleSchema("play"), "rules/x.json", "/steps");
    REQUIRE(omitted.diagnostics.empty());
    REQUIRE(omitted.graph.nodes.size() == 1);
    // INFO: a terminal window omits `default` and stops on an empty response.
    CHECK_FALSE(omitted.graph.nodes[0].contains("default"));
    CHECK(omitted.graph.nodes[0]["on_response"]["response"] == "");

    const modload::StepCompileResult nobody_only = modload::CompileSteps(
        OpenWindowSteps(json{{"responders", "@next"},
                             {"if_nobody_responds",
                              json::array({json{{"advance_turn", json::object()}}})}}),
        modload::RuleSchema("play"), "rules/x.json", "/steps");
    REQUIRE(nobody_only.diagnostics.empty());
    REQUIRE(nobody_only.graph.nodes.size() == 3);
    CHECK(nobody_only.graph.nodes[0]["default"] == "s1");
    // INFO: a winner must not fall into the nobody branch.
    CHECK(nobody_only.graph.nodes[0]["on_response"]["response"] == "s2");
    CHECK(nobody_only.graph.nodes[1]["next"] == "s2");

    const modload::StepCompileResult someone_only = modload::CompileSteps(
        OpenWindowSteps(
            json{{"responders", "@next"},
                 {"if_someone_responds",
                  json::array({json{{"reverse_direction", json::object()}}})}}),
        modload::RuleSchema("play"), "rules/x.json", "/steps");
    REQUIRE(someone_only.diagnostics.empty());
    REQUIRE(someone_only.graph.nodes.size() == 3);
    CHECK(someone_only.graph.nodes[0]["default"] == "s2");
    CHECK(someone_only.graph.nodes[0]["on_response"]["response"] == "s1");
    CHECK(someone_only.graph.nodes[1]["next"] == "s2");
}

TEST_CASE("open_window: a terminal window compiles without a default route") {
    const auto compile = [](const json& body) {
        return modload::CompileSteps(
            json::array({json{{"open_window", body}}}),
            modload::RuleSchema("play"), "rules/x.json", "/steps");
    };

    const modload::StepCompileResult bare = compile({{"responders", "@others"}});
    REQUIRE(bare.diagnostics.empty());
    REQUIRE(bare.graph.nodes.size() == 1);
    CHECK_FALSE(bare.graph.nodes[0].contains("default"));

    const modload::StepCompileResult someone = compile(
        {{"responders", "@others"},
         {"if_someone_responds",
          json::array({json{{"advance_turn", json::object()}}})}});
    REQUIRE(someone.diagnostics.empty());
    REQUIRE(someone.graph.nodes.size() == 2);
    CHECK_FALSE(someone.graph.nodes[0].contains("default"));
    CHECK(someone.graph.nodes[0]["on_response"]["response"] == "s1");
}

TEST_CASE("open_window: the nobody branch cannot read the response bindings") {
    for (const std::string& name : {"responder", "response"}) {
        json let = json::object();
        let["let"] = json{{"name", "who"}, {"value", "$" + name}};
        json window = json::object();
        window["open_window"] = json{{"responders", "@next"},
                                     {"if_nobody_responds",
                                      json::array({let})}};
        const modload::StepCompileResult result = modload::CompileSteps(
            json::array({window, json{{"advance_turn", json::object()}}}),
            modload::RuleSchema("play"), "rules/x.json", "/steps");
        REQUIRE(result.diagnostics.size() == 1);
        CHECK(result.diagnostics[0].pointer
              == "/steps/0/open_window/if_nobody_responds/0/let/value");
        CHECK(result.diagnostics[0].message.find("unknown variable $" + name)
              != std::string::npos);
    }

    // INFO: an empty someone branch still compiles, and a sibling step still
    //       cannot see the bindings.
    json empty_window = json::object();
    empty_window["open_window"] = json{{"responders", "@next"},
                                       {"if_someone_responds", json::array()}};
    const modload::StepCompileResult empty =
        modload::CompileSteps(json::array({empty_window}),
                              modload::RuleSchema("play"), "rules/x.json",
                              "/steps");
    CHECK(empty.diagnostics.empty());
}

TEST_CASE("open_window: malformed responders are pointer-specific") {
    const auto compile = [](const json& body) {
        return modload::CompileSteps(
            json::array({json{{"open_window", body}}}),
            modload::RuleSchema("play"), "rules/x.json", "/steps");
    };

    const modload::StepCompileResult missing = compile(json::object());
    REQUIRE(missing.diagnostics.size() == 1);
    CHECK(missing.diagnostics[0].pointer
          == "/steps/0/open_window/responders");
    CHECK(missing.diagnostics[0].message
          == "step 'open_window' requires a 'responders' selector");

    const modload::StepCompileResult not_string = compile({{"responders", 5}});
    REQUIRE(not_string.diagnostics.size() == 1);
    CHECK(not_string.diagnostics[0].pointer
          == "/steps/0/open_window/responders");
    CHECK(not_string.diagnostics[0].message
          == "step 'open_window' requires a 'responders' selector");

    const modload::StepCompileResult card_set =
        compile({{"responders", "@self.hand"}});
    REQUIRE(card_set.diagnostics.size() == 1);
    CHECK(card_set.diagnostics[0].pointer
          == "/steps/0/open_window/responders");
    CHECK(card_set.diagnostics[0].message
          == "window responders must select a seat or a seat set");

    const modload::StepCompileResult string_value =
        compile({{"responders", "$event"}});
    REQUIRE(string_value.diagnostics.size() == 1);
    CHECK(string_value.diagnostics[0].pointer
          == "/steps/0/open_window/responders");
}

TEST_CASE("open_window: malformed duration_ms is pointer-specific") {
    const auto compile = [](const json& duration) {
        return modload::CompileSteps(
            json::array({json{{"open_window",
                               {{"responders", "@next"},
                                {"duration_ms", duration}}}}}),
            modload::RuleSchema("play"), "rules/x.json", "/steps");
    };

    for (const json& value :
         {json(-5), json(1.5), json(true), json(nullptr),
          json{{"expression", 5}}, json{{"$expression", "1000 + 500"}}}) {
        const modload::StepCompileResult result = compile(value);
        REQUIRE(result.diagnostics.size() == 1);
        CHECK(result.diagnostics[0].pointer
              == "/steps/0/open_window/duration_ms");
        CHECK(result.diagnostics[0].message
              == "duration_ms must be a non-negative integer or an expression");
    }

    const modload::StepCompileResult wrong_type = compile("true");
    REQUIRE(wrong_type.diagnostics.size() == 1);
    CHECK(wrong_type.diagnostics[0].pointer
          == "/steps/0/open_window/duration_ms");
    CHECK(wrong_type.diagnostics[0].message.find("expected int")
          != std::string::npos);
}

TEST_CASE("open_window: hold_turn, deflect and reopen must be booleans") {
    for (const char* flag : {"hold_turn", "deflect", "reopen"}) {
        for (const json& value : {json(1), json("yes"), json(nullptr)}) {
            const modload::StepCompileResult result = modload::CompileSteps(
                json::array({json{{"open_window",
                                   {{"responders", "@next"}, {flag, value}}}}}),
                modload::RuleSchema("play"), "rules/x.json", "/steps");
            REQUIRE(result.diagnostics.size() == 1);
            CHECK(result.diagnostics[0].pointer
                  == std::string("/steps/0/open_window/") + flag);
            CHECK(result.diagnostics[0].message
                  == std::string("window ") + flag + " must be a boolean");
        }
    }
}

TEST_CASE("open_window: response branches must be arrays") {
    const modload::StepCompileResult someone = modload::CompileSteps(
        json::array({json{{"open_window",
                           {{"responders", "@next"},
                            {"if_someone_responds", 5}}}}}),
        modload::RuleSchema("play"), "rules/x.json", "/steps");
    bool shaped = false;
    bool summary = false;
    for (const match::expr::Diagnostic& diagnostic : someone.diagnostics) {
        if (diagnostic.pointer == "/steps/0/open_window/if_someone_responds"
            && diagnostic.message == "steps must be an array") {
            shaped = true;
        }
        if (diagnostic.pointer == "/steps/0/open_window"
            && diagnostic.message
                   == "if_nobody_responds/if_someone_responds must be arrays") {
            summary = true;
        }
    }
    CHECK(shaped);
    CHECK(summary);

    const modload::StepCompileResult nobody = modload::CompileSteps(
        json::array({json{{"open_window",
                           {{"responders", "@next"},
                            {"if_nobody_responds", "later"}}}}}),
        modload::RuleSchema("play"), "rules/x.json", "/steps");
    shaped = false;
    for (const match::expr::Diagnostic& diagnostic : nobody.diagnostics) {
        if (diagnostic.pointer == "/steps/0/open_window/if_nobody_responds"
            && diagnostic.message == "steps must be an array") {
            shaped = true;
        }
    }
    CHECK(shaped);
}

TEST_CASE("open_window: an unknown argument is rejected") {
    const modload::StepCompileResult result = modload::CompileSteps(
        json::array({json{{"open_window",
                           {{"responders", "@next"}, {"duration", 500}}}}}),
        modload::RuleSchema("play"), "rules/x.json", "/steps");
    REQUIRE(result.diagnostics.size() == 1);
    CHECK(result.diagnostics[0].pointer == "/steps/0/open_window/duration");
    CHECK(result.diagnostics[0].message
          == "unknown argument 'duration' for step 'open_window'");
}

TEST_CASE("open_window: kind compiles as a presentation label") {
    const auto compile = [](const json& body) {
        return modload::CompileSteps(
            json::array({json{{"open_window", body}}}),
            modload::RuleSchema("play"), "rules/x.json", "/steps");
    };

    const modload::StepCompileResult labelled = compile(
        {{"responders", "@next"}, {"kind", "jump_in"}, {"duration_ms", 800}});
    REQUIRE(labelled.diagnostics.empty());
    CHECK(labelled.graph.nodes[0]["window"]["kind"] == "jump_in");
    CHECK(labelled.graph.nodes[0]["window"]["duration_ms"] == 800);

    const modload::StepCompileResult unlabelled =
        compile({{"responders", "@next"}});
    REQUIRE(unlabelled.diagnostics.empty());
    CHECK_FALSE(unlabelled.graph.nodes[0]["window"].contains("kind"));
    CHECK_FALSE(
        unlabelled.graph.nodes[0]["window"].contains("duration_ms"));
}

TEST_CASE("open_window: a malformed kind is pointer-specific") {
    const auto compile = [](const json& kind) {
        return modload::CompileSteps(
            json::array({json{{"open_window",
                               {{"responders", "@next"}, {"kind", kind}}}}}),
            modload::RuleSchema("play"), "rules/x.json", "/steps");
    };

    for (const json& value :
         {json("Jump_In"), json(""), json("has space"), json(5), json(true),
          json(nullptr), json(std::string(33, 'a'))}) {
        CAPTURE(value.dump());
        const modload::StepCompileResult result = compile(value);
        REQUIRE(result.diagnostics.size() == 1);
        CHECK(result.diagnostics[0].pointer == "/steps/0/open_window/kind");
        CHECK(result.diagnostics[0].message
              == "window kind must match ^[a-z0-9_:.-]{1,32}$");
    }

    const modload::StepCompileResult longest =
        compile(std::string(32, 'a'));
    CHECK(longest.diagnostics.empty());
    CHECK(longest.graph.nodes[0]["window"]["kind"] == std::string(32, 'a'));
}

TEST_CASE("open_window: a canonical jump_in kind still holds without hold_turn") {
    const modload::StepCompileResult compiled = modload::CompileSteps(
        json::array({json{{"open_window",
                           {{"responders", "@others"}, {"kind", "jump_in"}}}}}),
        modload::RuleSchema("play"), "rules/x.json", "/steps");
    REQUIRE(compiled.diagnostics.empty());

    WindowFixture fixture;
    const ResolveResult pause = fixture.Run(compiled.graph);
    REQUIRE(pause.status == ResolveStatus::kWindow);
    REQUIRE(pause.window.has_value());
    CHECK(pause.window->kind == "jump_in");
    CHECK_FALSE(pause.window->hold_turn);
    // INFO: omitting `duration_ms` is the env window; the jump_in primitive
    //       still arms the hold until 8b-2 removes the legacy fallback.
    CHECK_FALSE(pause.window->duration_ms.has_value());
    CHECK(match::engine::WindowRequestHoldMs(*pause.window, 5000) == 5000);

    const modload::StepCompileResult timed = modload::CompileSteps(
        json::array({json{{"open_window",
                           {{"responders", "@others"},
                            {"kind", "jump_in"},
                            {"duration_ms", 800}}}}}),
        modload::RuleSchema("play"), "rules/x.json", "/steps");
    REQUIRE(timed.diagnostics.empty());
    WindowFixture timed_fixture;
    const ResolveResult timed_pause = timed_fixture.Run(timed.graph);
    REQUIRE(timed_pause.status == ResolveStatus::kWindow);
    REQUIRE(timed_pause.window.has_value());
    CHECK(timed_pause.window->duration_ms == 800);
    CHECK(match::engine::WindowRequestHoldMs(*timed_pause.window, 5000) == 800);
}

TEST_CASE("open_window: accepts compiles to a stored expression key") {
    const modload::StepCompileResult compiled = modload::CompileSteps(
        json::array({json{{"open_window",
                           {{"responders", "@others"},
                            {"accepts", "$response.kind == 'uni:red_5'"}}}}}),
        modload::RuleSchema("play"), "rules/x.json", "/steps");
    REQUIRE(compiled.diagnostics.empty());
    const json& window = compiled.graph.nodes[0]["window"];
    CHECK(window["accepts"]
          == json{{"$expression", "$response.kind == 'uni:red_5'"}});
    CHECK(window["accepts_key"] == "s0#arg.accepts");
    CHECK(compiled.graph.expressions.contains("s0#arg.accepts"));

    WindowFixture fixture;
    const ResolveResult pause = fixture.Run(compiled.graph);
    REQUIRE(pause.status == ResolveStatus::kWindow);
    REQUIRE(pause.window.has_value());
    REQUIRE(pause.window->accepts != nullptr);
}

TEST_CASE("open_window: StepWindow carries hold_turn, deflect and duration") {
    WindowFixture fixture;
    const BehaviorGraph graph = MakeGraph(json::array(
        {json{{"id", "w0"},
              {"window",
               {{"responders", "@others"},
                {"filter_digest", "response"},
                {"duration_ms", 1200},
                {"hold_turn", true},
                {"deflect", true}}},
              {"default", "n1"}},
         json{{"id", "n1"}, {"op", "advance_turn"}, {"args", json::object()}}}));

    const ResolveResult pause = fixture.Run(graph);
    REQUIRE(pause.status == ResolveStatus::kWindow);
    REQUIRE(pause.window.has_value());
    CHECK(pause.window->hold_turn);
    CHECK(pause.window->deflect);
    CHECK(pause.window->duration_ms == 1200);
    CHECK(pause.window->filter_digest == "response");
}

TEST_CASE("open_window: StepWindow evaluates compiled selector and duration args") {
    const modload::StepCompileResult compiled = modload::CompileSteps(
        json::parse(R"([
            {"open_window": {
                "responders": "@others", "duration_ms": "1000 + 200",
                "hold_turn": true, "deflect": false,
                "if_nobody_responds": [], "if_someone_responds": []}}
        ])"),
        modload::RuleSchema("play"), "rules/x.json", "/steps");
    REQUIRE(compiled.diagnostics.empty());

    WindowFixture fixture;
    const ResolveResult pause = fixture.Run(compiled.graph);
    REQUIRE(pause.status == ResolveStatus::kWindow);
    REQUIRE(pause.window.has_value());
    CHECK(pause.window->duration_ms == 1200);
    CHECK(pause.window->hold_turn);
    CHECK_FALSE(pause.window->deflect);
    REQUIRE(pause.window->responders.size() == 1);
    CHECK(pause.window->responders[0].index == fixture.other.index);
    CHECK(pause.window->responders_selector.empty());
}

TEST_CASE("open_window: a hand-built non-boolean flag is ignored") {
    WindowFixture fixture;
    const BehaviorGraph graph = MakeGraph(json::array(
        {json{{"id", "w0"},
              {"window",
               {{"responders", "@others"},
                {"duration_ms", 900},
                {"hold_turn", "yes"},
                {"deflect", 1}}},
              {"default", "n1"}},
         json{{"id", "n1"}, {"op", "advance_turn"}, {"args", json::object()}}}));

    const ResolveResult pause = fixture.Run(graph);
    REQUIRE(pause.status == ResolveStatus::kWindow);
    REQUIRE(pause.window.has_value());
    CHECK_FALSE(pause.window->hold_turn);
    CHECK_FALSE(pause.window->deflect);
    CHECK(pause.window->duration_ms == 900);
}

TEST_CASE("open_window: hand-built ignored fields do not throw") {
    WindowFixture fixture;
    const BehaviorGraph graph = MakeGraph(json::array(
        {json{{"id", "w0"},
              {"window",
               {{"responders", json{{"selector", "@others"}}},
                {"duration_ms", -5},
                {"reopen", "yes"}}},
              {"default", "n1"}},
         json{{"id", "n1"}, {"op", "advance_turn"}, {"args", json::object()}}}));

    const ResolveResult pause = fixture.Run(graph);
    REQUIRE(pause.status == ResolveStatus::kWindow);
    REQUIRE(pause.window.has_value());
    CHECK_FALSE(pause.window->duration_ms.has_value());
    CHECK(pause.window->responders.empty());
    CHECK(pause.window->raw["window"]["reopen"] == "yes");
}

TEST_CASE("open_window: a missing parsed arg is a hard resolver error") {
    WindowFixture fixture;
    const BehaviorGraph responders = MakeGraph(json::array(
        {json{{"id", "w0"},
              {"window", {{"responders", {{"$expression", "@others"}}}}},
              {"default", "n0"}}}));
    const ResolveResult no_responders = fixture.Run(responders);
    CHECK(no_responders.status == ResolveStatus::kError);
    CHECK(no_responders.error.find("no parsed responders") != std::string::npos);

    const BehaviorGraph duration = MakeGraph(json::array(
        {json{{"id", "w0"},
              {"window",
               {{"responders", "@others"},
                {"duration_ms", {{"$expression", "1000 + 200"}}}}},
              {"default", "n0"}}}));
    const ResolveResult no_duration = fixture.Run(duration);
    CHECK(no_duration.status == ResolveStatus::kError);
    CHECK(no_duration.error.find("no parsed duration_ms") != std::string::npos);
}
