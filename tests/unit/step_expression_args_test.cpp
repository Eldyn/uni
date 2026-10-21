#include <doctest/doctest.h>

#include <match/modload/rule_schema.hpp>
#include <match/modload/step_compiler.hpp>
#include <match/ops/op_helpers.hpp>
#include <match/resolver.hpp>

#include <nlohmann/json.hpp>

#include <memory>
#include <vector>

namespace modload = match::modload;

using match::ecs::BudgetLedger;
using match::ecs::EntityStore;
using match::ecs::EventBus;
using match::modload::BehaviorGraph;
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

namespace {

OpResult Capture(EntityStore&, const OpArgs& args, OpContext&) {
    nlohmann::json value = nlohmann::json::object();
    if (const nlohmann::json* n = args.Find("n"); n != nullptr) {
        value["n"] = *n;
    }
    value["targets"] = args.EntitiesOrEmpty("target").size();
    OpResult result = OpResult::Resolved(value);
    result.events.push_back(match::ops::MakeEvent("captured", value));
    return result;
}

struct Fixture {
    EntityStore store;
    EventBus bus;
    BudgetLedger budgets;
    ConditionRegistry conditions;
    OpRuntime runtime;
    Resolver resolver{store, runtime, bus, budgets, conditions};
    ResolutionFrame frame;
    SelectorContext context;

    Fixture() {
        const match::ecs::Entity match = store.Create();
        store.Add(match, match::ecs::MatchMeta{});
        const match::ecs::Entity seat = store.Create();
        match::ecs::PlayerInfo info;
        info.username = "ana";
        info.seat = 0;
        store.Add(seat, info);
        store.Add(seat, match::ecs::Hand{});
        context.self = seat;
        runtime.Register("draw_cards", &Capture);
        runtime.Register("skip_turn", &Capture);
    }
};

std::shared_ptr<const match::expr::Node> Parse(const char* source) {
    match::expr::ParseResult parsed = match::expr::ParseExpression(source);
    return std::shared_ptr<const match::expr::Node>(std::move(parsed.root));
}

}  // namespace

TEST_CASE("step args: an int expression is evaluated before the op") {
    Fixture fixture;
    BehaviorGraph graph;
    graph.nodes = nlohmann::json::array({
        {{"id", "s0"}, {"op", "draw_cards"},
         {"args", {{"target", "@self"}, {"n", {{"$expression", "1 + 2"}}}}}}});
    graph.expressions["s0#arg.n"] = Parse("1 + 2");
    const ResolveResult result =
        fixture.resolver.Resolve(graph, "m", fixture.context, fixture.frame);
    REQUIRE(result.status == ResolveStatus::kComplete);
    REQUIRE(result.events.size() == 1);
    CHECK(result.events[0]["payload"]["n"] == 3);
}

TEST_CASE("step args: a step result is bound as a variable") {
    Fixture fixture;
    fixture.runtime.Register("reverse_direction",
                             [](EntityStore&, const OpArgs&, OpContext&) {
                                 return OpResult::Resolved(int64_t{7});
                             });
    BehaviorGraph graph;
    graph.nodes = nlohmann::json::array({
        {{"id", "r1"}, {"op", "reverse_direction"}, {"next", "s1"}},
        {{"id", "s1"}, {"op", "draw_cards"},
         {"args", {{"target", "@self"}, {"n", {{"$expression", "$r1"}}}}}}});
    graph.expressions["s1#arg.n"] = Parse("$r1");
    const ResolveResult result =
        fixture.resolver.Resolve(graph, "m", fixture.context, fixture.frame);
    REQUIRE(result.status == ResolveStatus::kComplete);
    REQUIRE(result.events.size() == 1);
    CHECK(result.events[0]["payload"]["n"] == 7);
}

TEST_CASE("step args: a compiled renamed selector and count run") {
    Fixture fixture;
    const modload::StepCompileResult compiled = modload::CompileSteps(
        nlohmann::json::parse(
            R"([{"draw_cards": {"target": "@next", "count": "@next.hand_size / 2"}}])"),
        modload::RuleSchema("play"), "rules/x.json", "/steps");
    REQUIRE(compiled.diagnostics.empty());
    const ResolveResult result =
        fixture.resolver.Resolve(compiled.graph, "m", fixture.context,
                                 fixture.frame);
    REQUIRE(result.status == ResolveStatus::kComplete);
    REQUIRE(result.events.size() == 1);
    CHECK(result.events[0]["payload"]["targets"] == 1);
    CHECK(result.events[0]["payload"]["n"] == 0);
}

TEST_CASE("step args: a selector expression binds entities") {
    Fixture fixture;
    BehaviorGraph graph;
    graph.nodes = nlohmann::json::array({
        {{"id", "s0"}, {"op", "skip_turn"},
         {"args", {{"target", {{"$expression", "@self"}}}}}}});
    graph.expressions["s0#arg.target"] = Parse("@self");
    const ResolveResult result =
        fixture.resolver.Resolve(graph, "m", fixture.context, fixture.frame);
    REQUIRE(result.status == ResolveStatus::kComplete);
    REQUIRE(result.events.size() == 1);
    CHECK(result.events[0]["payload"]["targets"] == 1);
}
