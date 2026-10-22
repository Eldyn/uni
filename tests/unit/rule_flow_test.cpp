#include <doctest/doctest.h>

#include <match/ecs/components.hpp>
#include <match/expr/parser.hpp>
#include <match/modload/rule_schema.hpp>
#include <match/modload/step_compiler.hpp>
#include <match/ops/op_helpers.hpp>
#include <match/resolver.hpp>

#include <nlohmann/json.hpp>

#include <cstdint>
#include <iostream>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

using nlohmann::json;
namespace modload = match::modload;

namespace {

using match::ecs::BudgetLedger;
using match::ecs::EntityStore;
using match::ecs::EventBus;
using match::ecs::RngState;
using match::ops::OpArgs;
using match::ops::OpContext;
using match::ops::OpResult;
using match::ops::OpRuntime;
using match::ops::ResolutionFrame;
using match::resolver::ConditionRegistry;
using match::resolver::ResolveResult;
using match::resolver::Resolver;
using match::resolver::ResolveStatus;
using match::resolver::SelectorContext;

/** @brief Sends everything the logger prints into a string. */
class LogCapture {
public:
    LogCapture() : previous_(std::cout.rdbuf(buffer_.rdbuf())) {}
    ~LogCapture() { std::cout.rdbuf(previous_); }
    LogCapture(const LogCapture&) = delete;
    LogCapture& operator=(const LogCapture&) = delete;

    std::string Text() const { return buffer_.str(); }

private:
    std::ostringstream buffer_;
    std::streambuf* previous_;
};

/** @brief Records the integer arg `n` as a `captured` event. */
OpResult CaptureN(EntityStore&, const OpArgs& args, OpContext&) {
    OpResult result = OpResult::Resolved();
    json n = 0;
    if (const json* found = args.Find("n"); found != nullptr) n = *found;
    result.events.push_back(
        match::ops::MakeEvent("captured", json{{"n", n}}));
    return result;
}

/** @brief One resolver chain over a fixed match and seat. */
struct FlowFixture {
    EntityStore store;
    EventBus bus;
    BudgetLedger budgets;
    ConditionRegistry conditions;
    OpRuntime runtime;
    Resolver resolver;
    ResolutionFrame frame;
    SelectorContext context;
    match::ecs::Entity match;
    match::ecs::Entity seat;

    FlowFixture()
        : resolver(store, runtime, bus, budgets, conditions, json::object()) {
        match = store.Create();
        store.Add(match, match::ecs::MatchMeta{});
        seat = store.Create();
        match::ecs::PlayerInfo info;
        info.username = "ana";
        info.seat = 0;
        store.Add(seat, info);
        store.Add(seat, match::ecs::Hand{});
        context.self = seat;
        runtime.Register("draw_cards", &CaptureN);
    }

    void AddRng(uint64_t seed) { store.Add(match, RngState{seed, 0}); }

    void DealCards(int count) {
        match::ecs::Hand* hand = store.Get<match::ecs::Hand>(seat);
        REQUIRE(hand != nullptr);
        for (int i = 0; i < count; ++i) hand->cards.push_back(store.Create());
    }

    uint64_t RngDraws() const {
        const RngState* rng = store.Get<RngState>(match);
        return rng == nullptr ? 0 : rng->op_counter;
    }

    const ResolveResult Run(const modload::BehaviorGraph& graph) {
        return resolver.Resolve(graph, "m", context, frame);
    }
};

std::shared_ptr<const match::expr::Node> Parse(const char* source) {
    match::expr::ParseResult parsed = match::expr::ParseExpression(source);
    REQUIRE(parsed.root != nullptr);
    return std::shared_ptr<const match::expr::Node>(std::move(parsed.root));
}

/** @brief The `n` payload of every captured event, in emit order. */
std::vector<int64_t> Captured(const ResolveResult& result) {
    std::vector<int64_t> values;
    for (const json& event : result.events) {
        if (event.value("type", std::string()) != "captured") continue;
        values.push_back(event["payload"]["n"].get<int64_t>());
    }
    return values;
}

}  // namespace

TEST_CASE("flow: if compiles to a branch with an expression condition") {
    const modload::StepCompileResult result = modload::CompileSteps(
        json::parse(R"([
            {"if": {"when": "@next.hand_size > 3",
                    "then": [{"advance_turn": {}}],
                    "else": [{"reverse_direction": {}}]}},
            {"draw_cards": {"target": "@self", "count": 1}}
        ])"),
        modload::RuleSchema("play"), "rules/x.json", "/steps");
    REQUIRE(result.diagnostics.empty());
    REQUIRE(result.graph.nodes.size() == 4);
    CHECK(result.graph.nodes[0]["cases"][0]["when_key"] == "s0#when");
    CHECK(result.graph.conditions.contains("s0#when"));
    CHECK(result.graph.nodes[0]["cases"][0]["next"] == "s1");
    CHECK(result.graph.nodes[0]["else"] == "s2");
    CHECK_FALSE(result.graph.nodes[3].contains("next"));
}

TEST_CASE("flow: randomize compiles weighted branches") {
    const modload::StepCompileResult result = modload::CompileSteps(
        json::parse(R"([
            {"randomize": {"branches": [
                {"weight": 1, "steps": [{"advance_turn": {}}]},
                {"weight": 3, "steps": [{"reverse_direction": {}}]}]}}
        ])"),
        modload::RuleSchema("play"), "rules/x.json", "/steps");
    REQUIRE(result.diagnostics.empty());
    REQUIRE(result.graph.nodes.size() == 3);
    CHECK(result.graph.nodes[0]["randomize"][0]["weight"] == 1);
    CHECK(result.graph.nodes[0]["randomize"][1]["weight"] == 3);
    CHECK(result.graph.nodes[0]["randomize"][1]["next"] == "s2");
}

TEST_CASE("flow: let binds a checked value for a later step") {
    const modload::StepCompileResult result = modload::CompileSteps(
        json::parse(R"([
            {"let": {"name": "half", "value": "@next.hand_size / 2"}},
            {"draw_cards": {"target": "@next", "count": "$half"}}
        ])"),
        modload::RuleSchema("play"), "rules/x.json", "/steps");
    REQUIRE(result.diagnostics.empty());
    CHECK(result.graph.nodes[0]["let"]["name"] == "half");
    CHECK(result.graph.expressions.contains("s0#let"));
    CHECK(result.graph.nodes[0]["next"] == "s1");
    CHECK(result.graph.nodes[1]["args"]["n"] == json{{"$expression", "$half"}});
}

TEST_CASE("flow: a zero weight is rejected") {
    const modload::StepCompileResult result = modload::CompileSteps(
        json::parse(
            R"([{"randomize": {"branches": [{"weight": 0, "steps": []}]}}])"),
        modload::RuleSchema("play"), "rules/x.json", "/steps");
    REQUIRE_FALSE(result.diagnostics.empty());

    const modload::StepCompileResult empty = modload::CompileSteps(
        json::parse(R"([{"randomize": {"branches": []}}])"),
        modload::RuleSchema("play"), "rules/x.json", "/steps");
    REQUIRE_FALSE(empty.diagnostics.empty());
}

TEST_CASE("flow: a randomize weight total that overflows int64 is rejected") {
    const modload::StepCompileResult overflow = modload::CompileSteps(
        json::parse(R"([{"randomize": {"branches": [
            {"weight": 9223372036854775807, "steps": []},
            {"weight": 9223372036854775807, "steps": []}]}}])"),
        modload::RuleSchema("play"), "rules/x.json", "/steps");
    REQUIRE_FALSE(overflow.diagnostics.empty());
    CHECK(overflow.diagnostics[0].message.find("overflow")
          != std::string::npos);
}

TEST_CASE("flow: nested if in randomize compiles in source order") {
    const modload::StepCompileResult result = modload::CompileSteps(
        json::parse(R"([
            {"randomize": {"branches": [
                {"weight": 1, "steps": [
                    {"if": {"when": "1 == 1",
                            "then": [{"advance_turn": {}}],
                            "else": [{"reverse_direction": {}}]}}]},
                {"weight": 1, "steps": [
                    {"draw_cards": {"target": "@self", "count": 1}}]}]}}
        ])"),
        modload::RuleSchema("play"), "rules/x.json", "/steps");
    REQUIRE(result.diagnostics.empty());
    REQUIRE(result.graph.nodes.size() == 5);
    CHECK(result.graph.nodes[0]["randomize"][0]["next"] == "s1");
    CHECK(result.graph.nodes[0]["randomize"][1]["next"] == "s4");
    CHECK(result.graph.nodes[1]["cases"][0]["when_key"] == "s1#when");
    CHECK(result.graph.nodes[1]["cases"][0]["next"] == "s2");
    CHECK(result.graph.nodes[1]["else"] == "s3");
    CHECK(result.graph.conditions.contains("s1#when"));
    CHECK(result.graph.nodes[2]["op"] == "advance_turn");
    CHECK(result.graph.nodes[4]["op"] == "draw_cards");
}

TEST_CASE("flow: an if whose then is not an array is rejected") {
    const modload::StepCompileResult result = modload::CompileSteps(
        json::parse(R"([{"if": {"when": "1 == 1", "then": 5}}])"),
        modload::RuleSchema("play"), "rules/x.json", "/steps");
    REQUIRE_FALSE(result.diagnostics.empty());
    bool mentions_array = false;
    for (const match::expr::Diagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.message.find("array") != std::string::npos) {
            mentions_array = true;
        }
    }
    CHECK(mentions_array);
}

TEST_CASE("flow: let shadows an existing variable with the new type") {
    // `$from` is a string on the `play` hook. Rebinding it to an int only
    // compiles if later siblings see the new binding.
    const modload::StepCompileResult result = modload::CompileSteps(
        json::parse(R"([
            {"let": {"name": "from", "value": "1 + 1"}},
            {"draw_cards": {"target": "@self", "count": "$from"}}
        ])"),
        modload::RuleSchema("play"), "rules/x.json", "/steps");
    REQUIRE(result.diagnostics.empty());
    CHECK(result.graph.nodes[0]["let"]["name"] == "from");
    CHECK(result.graph.nodes[1]["args"]["n"] == json{{"$expression", "$from"}});
}

TEST_CASE("flow: if runs the branch its condition selects") {
    const modload::StepCompileResult compiled = modload::CompileSteps(
        json::parse(R"([
            {"if": {"when": "@self.hand_size > 1",
                    "then": [{"draw_cards": {"target": "@self", "count": 1}}],
                    "else": [{"draw_cards": {"target": "@self", "count": 2}}]}},
            {"draw_cards": {"target": "@self", "count": 9}}
        ])"),
        modload::RuleSchema("play"), "rules/x.json", "/steps");
    REQUIRE(compiled.diagnostics.empty());

    FlowFixture holds;
    holds.DealCards(2);
    const ResolveResult then_result = holds.Run(compiled.graph);
    REQUIRE(then_result.status == ResolveStatus::kComplete);
    CHECK(Captured(then_result) == std::vector<int64_t>{1, 9});

    FlowFixture empty;
    const ResolveResult else_result = empty.Run(compiled.graph);
    REQUIRE(else_result.status == ResolveStatus::kComplete);
    CHECK(Captured(else_result) == std::vector<int64_t>{2, 9});
}

TEST_CASE("flow: let binds a value the next step reads") {
    FlowFixture fixture;
    modload::BehaviorGraph graph;
    graph.nodes = json::array({
        {{"id", "s0"}, {"let", {{"name", "half"}, {"expr_key", "s0#let"}}},
         {"next", "s1"}},
        {{"id", "s1"}, {"op", "draw_cards"},
         {"args", {{"target", "@self"}, {"n", {{"$expression", "$half"}}}}}}});
    graph.expressions["s0#let"] = Parse("4 / 2");
    graph.expressions["s1#arg.n"] = Parse("$half");

    const ResolveResult result = fixture.Run(graph);
    REQUIRE(result.status == ResolveStatus::kComplete);
    REQUIRE(result.events.size() == 1);
    CHECK(result.events[0]["payload"]["n"] == 2);
}

TEST_CASE("flow: a let evaluation error warns and continues") {
    FlowFixture fixture;
    modload::BehaviorGraph graph;
    graph.nodes = json::array({
        {{"id", "s0"}, {"let", {{"name", "half"}, {"expr_key", "s0#let"}}},
         {"next", "s1"}},
        {{"id", "s1"}, {"op", "draw_cards"},
         {"args", {{"target", "@self"}, {"n", 7}}}}});
    graph.expressions["s0#let"] = Parse("1 / 0");

    LogCapture log;
    const ResolveResult result = fixture.Run(graph);
    REQUIRE(result.status == ResolveStatus::kComplete);
    CHECK(Captured(result) == std::vector<int64_t>{7});
    CHECK(log.Text().find("WARN") != std::string::npos);
    CHECK(log.Text().find("division_by_zero") != std::string::npos);
    CHECK(log.Text().find("ERROR") == std::string::npos);
}

TEST_CASE("flow: shadowing a let at run time uses the latest value") {
    const modload::StepCompileResult compiled = modload::CompileSteps(
        json::parse(R"([
            {"let": {"name": "half", "value": "4 / 2"}},
            {"let": {"name": "half", "value": "10"}},
            {"draw_cards": {"target": "@self", "count": "$half"}}
        ])"),
        modload::RuleSchema("play"), "rules/x.json", "/steps");
    REQUIRE(compiled.diagnostics.empty());

    FlowFixture fixture;
    const ResolveResult result = fixture.Run(compiled.graph);
    REQUIRE(result.status == ResolveStatus::kComplete);
    CHECK(Captured(result) == std::vector<int64_t>{10});
}

TEST_CASE("flow: randomize without rng state warns and takes no branch") {
    const modload::StepCompileResult compiled = modload::CompileSteps(
        json::parse(R"([{"randomize": {"branches": [
            {"weight": 1, "steps": [
                {"draw_cards": {"target": "@self", "count": 1}}]}]}}])"),
        modload::RuleSchema("play"), "rules/x.json", "/steps");
    REQUIRE(compiled.diagnostics.empty());

    FlowFixture fixture;
    LogCapture log;
    const ResolveResult result = fixture.Run(compiled.graph);
    REQUIRE(result.status == ResolveStatus::kComplete);
    CHECK(result.events.empty());
    CHECK(result.terminal_node == "s0");
    CHECK(log.Text().find("WARN") != std::string::npos);
    CHECK(log.Text().find("randomize") != std::string::npos);
    CHECK(log.Text().find("rng_state") != std::string::npos);
}

TEST_CASE("flow: randomize picks exactly one branch and consumes one draw") {
    const modload::StepCompileResult compiled = modload::CompileSteps(
        json::parse(R"([{"randomize": {"branches": [
            {"weight": 1, "steps": [
                {"draw_cards": {"target": "@self", "count": 1}}]},
            {"weight": 1, "steps": [
                {"draw_cards": {"target": "@self", "count": 2}}]}]}}])"),
        modload::RuleSchema("play"), "rules/x.json", "/steps");
    REQUIRE(compiled.diagnostics.empty());

    std::set<int64_t> seen;
    for (uint64_t seed = 0; seed < 32; ++seed) {
        FlowFixture fixture;
        fixture.AddRng(seed);
        const ResolveResult result = fixture.Run(compiled.graph);
        REQUIRE(result.status == ResolveStatus::kComplete);
        const std::vector<int64_t> chosen = Captured(result);
        REQUIRE(chosen.size() == 1);
        CHECK(fixture.RngDraws() == 1);
        seen.insert(chosen.front());
    }
    CHECK(seen == std::set<int64_t>{1, 2});
}
