#include <doctest/doctest.h>

#include <match/modload/rule_schema.hpp>
#include <match/modload/step_compiler.hpp>
#include <match/ops/op_helpers.hpp>
#include <match/resolver.hpp>

#include <nlohmann/json.hpp>

#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace modload = match::modload;

using nlohmann::json;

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

OpResult Capture(EntityStore&, const OpArgs& args, OpContext&) {
    json value = json::object();
    if (const json* n = args.Find("n"); n != nullptr) {
        value["n"] = *n;
    }
    value["targets"] = args.EntitiesOrEmpty("target").size();
    OpResult result = OpResult::Resolved(value);
    result.events.push_back(match::ops::MakeEvent("captured", value));
    return result;
}

/** @brief Echoes the node's args, plus whether `kind` became a selector. */
OpResult EchoArgs(EntityStore&, const OpArgs& args, OpContext&) {
    json value = args.Raw();
    value["targets"] = args.EntitiesOrEmpty("target").size();
    value["kind_selector"] = args.FindEntities("kind") != nullptr;
    value["targets_selector"] = args.FindEntities("target") != nullptr;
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
    Resolver resolver;
    ResolutionFrame frame;
    SelectorContext context;
    match::ecs::Entity match;

    explicit Fixture(json settings = json::object())
        : resolver{store, runtime, bus, budgets, conditions,
                   std::move(settings)} {
        match = store.Create();
        store.Add(match, match::ecs::MatchMeta{});
        const match::ecs::Entity seat = AddPlayer("ana", 0);
        context.self = seat;
        runtime.Register("draw_cards", &Capture);
        runtime.Register("skip_turn", &Capture);
        runtime.Register("prompt", &EchoArgs);
    }

    match::ecs::Entity AddPlayer(const std::string& username, uint32_t seat) {
        const match::ecs::Entity player = store.Create();
        match::ecs::PlayerInfo info;
        info.username = username;
        info.seat = seat;
        store.Add(player, info);
        store.Add(player, match::ecs::Hand{});
        return player;
    }

    void DealCards(match::ecs::Entity player, int count) {
        match::ecs::Hand* hand = store.Get<match::ecs::Hand>(player);
        REQUIRE(hand != nullptr);
        for (int i = 0; i < count; ++i) hand->cards.push_back(store.Create());
    }

    void AddRng(uint64_t seed = 1) {
        store.Add(match, match::ecs::RngState{seed, 0});
    }

    uint64_t RngDraws() const {
        const match::ecs::RngState* rng =
            store.Get<match::ecs::RngState>(match);
        return rng == nullptr ? 0 : rng->op_counter;
    }
};

std::shared_ptr<const match::expr::Node> Parse(const char* source) {
    match::expr::ParseResult parsed = match::expr::ParseExpression(source);
    REQUIRE(parsed.root != nullptr);
    return std::shared_ptr<const match::expr::Node>(std::move(parsed.root));
}

}  // namespace

TEST_CASE("step args: an int expression is evaluated before the op") {
    Fixture fixture;
    BehaviorGraph graph;
    graph.nodes = json::array({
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
    graph.nodes = json::array({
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
    const match::ecs::Entity ben = fixture.AddPlayer("ben", 1);
    fixture.DealCards(ben, 2);
    const modload::StepCompileResult compiled = modload::CompileSteps(
        json::parse(
            R"([{"draw_cards": {"target": "@next", "count": "@next.hand_size"}}])"),
        modload::RuleSchema("play"), "rules/x.json", "/steps");
    REQUIRE(compiled.diagnostics.empty());
    const ResolveResult result =
        fixture.resolver.Resolve(compiled.graph, "m", fixture.context,
                                 fixture.frame);
    REQUIRE(result.status == ResolveStatus::kComplete);
    REQUIRE(result.events.size() == 1);
    // `@next` is ben, not the zero-hand self: both values are non-zero.
    CHECK(result.events[0]["payload"]["targets"] == 1);
    CHECK(result.events[0]["payload"]["n"] == 2);
}

TEST_CASE("step args: a selector expression binds entities") {
    Fixture fixture;
    BehaviorGraph graph;
    graph.nodes = json::array({
        {{"id", "s0"}, {"op", "skip_turn"},
         {"args", {{"target", {{"$expression", "@self"}}}}}}});
    graph.expressions["s0#arg.target"] = Parse("@self");
    const ResolveResult result =
        fixture.resolver.Resolve(graph, "m", fixture.context, fixture.frame);
    REQUIRE(result.status == ResolveStatus::kComplete);
    REQUIRE(result.events.size() == 1);
    CHECK(result.events[0]["payload"]["targets"] == 1);
}

TEST_CASE("step args: an empty set selector skips the step") {
    Fixture fixture;  // one seat, so `@others` selects nobody
    BehaviorGraph graph;
    graph.nodes = json::array({
        {{"id", "s0"}, {"op", "skip_turn"}, {"next", "s1"},
         {"args", {{"target", {{"$expression", "@others"}}}}}},
        {{"id", "s1"}, {"op", "skip_turn"},
         {"args", {{"target", "@self"}}}}});
    graph.expressions["s0#arg.target"] = Parse("@others");
    LogCapture log;
    const ResolveResult result =
        fixture.resolver.Resolve(graph, "m", fixture.context, fixture.frame);
    CHECK(log.Text().find("selects no entities") != std::string::npos);
    REQUIRE(result.status == ResolveStatus::kComplete);
    REQUIRE(result.events.size() == 1);  // only s1 ran
    CHECK(result.events[0]["payload"]["targets"] == 1);
}

TEST_CASE("step args: an unbound @target selects nothing") {
    Fixture fixture;  // no `@target` bound, and not in a window
    BehaviorGraph graph;
    graph.nodes = json::array({
        {{"id", "s0"}, {"op", "skip_turn"},
         {"args", {{"target", {{"$expression", "@target"}}}}}}});
    graph.expressions["s0#arg.target"] = Parse("@target");
    LogCapture log;
    const ResolveResult result =
        fixture.resolver.Resolve(graph, "m", fixture.context, fixture.frame);
    CHECK(log.Text().find("empty_selector") != std::string::npos);
    CHECK(result.status == ResolveStatus::kComplete);
    CHECK(result.events.empty());
}

TEST_CASE("step args: a math error skips the step and continues") {
    Fixture fixture;
    BehaviorGraph graph;
    graph.nodes = json::array({
        {{"id", "s0"}, {"op", "draw_cards"}, {"next", "s1"},
         {"args", {{"target", "@self"}, {"n", {{"$expression", "1 / 0"}}}}}},
        {{"id", "s1"}, {"op", "skip_turn"},
         {"args", {{"target", "@self"}}}}});
    graph.expressions["s0#arg.n"] = Parse("1 / 0");
    LogCapture log;
    const ResolveResult result =
        fixture.resolver.Resolve(graph, "m", fixture.context, fixture.frame);
    CHECK(log.Text().find("division_by_zero") != std::string::npos);
    REQUIRE(result.status == ResolveStatus::kComplete);
    CHECK(result.error.empty());
    REQUIRE(result.events.size() == 1);  // s1 ran, s0 did not
    CHECK(result.events[0]["payload"]["targets"] == 1);
}

TEST_CASE("step args: a skipped step leaves its $id unbound and cascades") {
    Fixture fixture;
    BehaviorGraph graph;
    graph.nodes = json::array({
        {{"id", "s0"}, {"op", "draw_cards"}, {"next", "s1"},
         {"args", {{"target", "@self"}, {"n", {{"$expression", "1 / 0"}}}}}},
        {{"id", "s1"}, {"op", "draw_cards"},
         {"args", {{"target", "@self"}, {"n", {{"$expression", "$s0"}}}}}}});
    graph.expressions["s0#arg.n"] = Parse("1 / 0");
    graph.expressions["s1#arg.n"] = Parse("$s0");
    LogCapture log;
    const ResolveResult result =
        fixture.resolver.Resolve(graph, "m", fixture.context, fixture.frame);
    CHECK(log.Text().find("unbound_variable") != std::string::npos);
    CHECK(result.status == ResolveStatus::kComplete);
    CHECK(result.events.empty());
}

TEST_CASE("step args: a missing compiled expression fails the chain") {
    Fixture fixture;
    BehaviorGraph graph;
    graph.nodes = json::array({
        {{"id", "s0"}, {"op", "draw_cards"},
         {"args", {{"target", "@self"}, {"n", {{"$expression", "1 + 2"}}}}}}});
    // No `s0#arg.n` entry: the loader and the graph disagree structurally.
    const ResolveResult result =
        fixture.resolver.Resolve(graph, "m", fixture.context, fixture.frame);
    REQUIRE(result.status == ResolveStatus::kError);
    CHECK(result.error.find("s0") != std::string::npos);
    CHECK(result.error.find("'n'") != std::string::npos);
}

TEST_CASE("step args: non-object args fail with a precise error") {
    Fixture fixture;
    BehaviorGraph graph;
    graph.nodes = json::array({
        {{"id", "s0"}, {"op", "draw_cards"},
         {"args", json::array({"@self", 2})}}});
    const ResolveResult result =
        fixture.resolver.Resolve(graph, "m", fixture.context, fixture.frame);
    REQUIRE(result.status == ResolveStatus::kError);
    CHECK(result.error.find("s0") != std::string::npos);
    CHECK(result.error.find("not an object") != std::string::npos);
}

TEST_CASE("step args: an evaluated int satisfies a typed getter") {
    Fixture fixture;
    fixture.runtime.Register("draw_cards",
                             [](EntityStore&, const OpArgs& args, OpContext&) {
                                 int64_t value = 0;
                                 const bool typed = args.GetInt("n", value);
                                 json payload = {{"n", value}, {"typed", typed}};
                                 OpResult result = OpResult::Resolved(payload);
                                 result.events.push_back(
                                     match::ops::MakeEvent("captured", payload));
                                 return result;
                             });
    BehaviorGraph graph;
    graph.nodes = json::array({
        {{"id", "s0"}, {"op", "draw_cards"},
         {"args", {{"target", "@self"}, {"n", {{"$expression", "2 + 3"}}}}}}});
    graph.expressions["s0#arg.n"] = Parse("2 + 3");
    const ResolveResult result =
        fixture.resolver.Resolve(graph, "m", fixture.context, fixture.frame);
    REQUIRE(result.status == ResolveStatus::kComplete);
    REQUIRE(result.events.size() == 1);
    CHECK(result.events[0]["payload"]["typed"] == true);
    CHECK(result.events[0]["payload"]["n"] == 5);
}

TEST_CASE("step args: a set selector expression binds every entity") {
    Fixture fixture;
    fixture.AddPlayer("ben", 1);
    BehaviorGraph graph;
    graph.nodes = json::array({
        {{"id", "s0"}, {"op", "skip_turn"},
         {"args", {{"target", {{"$expression", "@all"}}}}}}});
    graph.expressions["s0#arg.target"] = Parse("@all");
    const ResolveResult result =
        fixture.resolver.Resolve(graph, "m", fixture.context, fixture.frame);
    REQUIRE(result.status == ResolveStatus::kComplete);
    REQUIRE(result.events.size() == 1);
    CHECK(result.events[0]["payload"]["targets"] == 2);
}

TEST_CASE("step args: a settings expression reads the deck bag") {
    Fixture fixture{json{{"starting_hand", 4}}};
    const modload::StepCompileResult compiled = modload::CompileSteps(
        json::parse(
            R"([{"draw_cards": {"target": "@self", "count": "@settings.starting_hand"}}])"),
        modload::RuleSchema("play",
                            {{"starting_hand", match::expr::Type::kInt}}),
        "rules/x.json", "/steps");
    REQUIRE(compiled.diagnostics.empty());
    const ResolveResult result =
        fixture.resolver.Resolve(compiled.graph, "m", fixture.context,
                                 fixture.frame);
    REQUIRE(result.status == ResolveStatus::kComplete);
    REQUIRE(result.events.size() == 1);
    CHECK(result.events[0]["payload"]["n"] == 4);
}

TEST_CASE("step args: a prompting node evaluates its expression once") {
    Fixture fixture;
    fixture.AddPlayer("ben", 1);
    fixture.AddRng();
    BehaviorGraph graph;
    graph.nodes = json::array({
        {{"id", "p"}, {"op", "prompt"},
         {"args", {{"kind", "choose_player"},
                   {"target", "@choose_player"},
                   {"timeout", {{"$expression", "@rand.seat"}}}}}}});
    graph.expressions["p#arg.timeout"] = Parse("@rand.seat");
    const ResolveResult pause = fixture.resolver.Resolve(
        graph, "m", fixture.context, fixture.frame);
    REQUIRE(pause.status == ResolveStatus::kNeedsInput);
    REQUIRE(pause.resume.has_value());
    CHECK(fixture.RngDraws() == 0);  // nothing evaluated before the prompt

    const ResolveResult resumed = fixture.resolver.ResumeInput(
        graph, "m", fixture.context, fixture.frame, pause, json("ben"));
    REQUIRE(resumed.status == ResolveStatus::kComplete);
    REQUIRE(resumed.events.size() == 1);
    CHECK(resumed.events[0]["payload"]["timeout"] == 1);  // ben's seat
    CHECK(fixture.RngDraws() == 1);  // exactly one draw for the whole node
}

TEST_CASE("step args: a prompting node can read its own resume-bound seat") {
    Fixture fixture;
    fixture.AddPlayer("ben", 1);
    BehaviorGraph graph;
    graph.nodes = json::array({
        {{"id", "p"}, {"op", "prompt"},
         {"args", {{"kind", "choose_player"},
                   {"target", "@choose_player"},
                   {"default", {{"$expression", "$p.seat"}}}}}}});
    graph.expressions["p#arg.default"] = Parse("$p.seat");
    const ResolveResult pause = fixture.resolver.Resolve(
        graph, "m", fixture.context, fixture.frame);
    // The unbound `$p` must not skip the step before it can prompt.
    REQUIRE(pause.status == ResolveStatus::kNeedsInput);
    const ResolveResult resumed = fixture.resolver.ResumeInput(
        graph, "m", fixture.context, fixture.frame, pause, json("ben"));
    REQUIRE(resumed.status == ResolveStatus::kComplete);
    REQUIRE(resumed.events.size() == 1);
    // INFO: the choose_player answer binds `$p` as the seat entity, so a seat
    //       property reads through it; the raw username stays on the prompt
    //       value for `from_prompt`.
    CHECK(resumed.events[0]["payload"]["default"] == 1);
    CHECK(resumed.events[0]["payload"]["targets"] == 1);
}

TEST_CASE("step args: an expression string is not re-bound as a selector") {
    Fixture fixture;
    BehaviorGraph graph;
    graph.nodes = json::array({
        {{"id", "s0"}, {"op", "prompt"},
         {"args", {{"kind", {{"$expression", "'@self'"}}},
                   {"target", "@self"}}}}});
    graph.expressions["s0#arg.kind"] = Parse("'@self'");
    const ResolveResult result =
        fixture.resolver.Resolve(graph, "m", fixture.context, fixture.frame);
    REQUIRE(result.status == ResolveStatus::kComplete);
    REQUIRE(result.events.size() == 1);
    CHECK(result.events[0]["payload"]["kind"] == "@self");
    CHECK(result.events[0]["payload"]["kind_selector"] == false);
    CHECK(result.events[0]["payload"]["targets_selector"] == true);
    CHECK(result.events[0]["payload"]["targets"] == 1);
}
