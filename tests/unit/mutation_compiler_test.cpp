#include <doctest/doctest.h>

#include <match/ecs/components.hpp>
#include <match/engine/mutation_compiler.hpp>
#include <match/modload/rule_schema.hpp>
#include <match/modload/step_compiler.hpp>
#include <match/resolver.hpp>

#include <nlohmann/json.hpp>

#include <cstddef>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

/**
 * @file mutation_compiler_test.cpp
 * @brief `CompileMutations` acceptance tests.
 *
 * Every case builds a small graph whose ops log a tag, compiles the ordered
 * step mutations, then either inspects the emitted node shape or walks the
 * result through the real Resolver to assert execution order. A malformed
 * mutation only has to stay inert without corrupting the graph.
 */

namespace {

using match::ecs::BudgetLedger;
using match::ecs::EntityStore;
using match::ecs::EventBus;
using match::engine::CompileMutations;
using match::engine::MutationCompileOptions;
using match::modload::BehaviorGraph;
using match::modload::MutationDef;
using match::ops::OpArgs;
using match::ops::OpContext;
using match::ops::OpResult;
using match::ops::OpRuntime;
using match::ops::ResolutionFrame;
using match::resolver::ConditionRegistry;
using match::resolver::ResolveResult;
using match::resolver::Resolver;
using match::resolver::ResolverConfig;
using match::resolver::SelectorContext;

using nlohmann::json;

BehaviorGraph MakeGraph(json nodes) {
    BehaviorGraph graph;
    graph.nodes = std::move(nodes);
    graph.raw = json{{"nodes", graph.nodes}};
    return graph;
}

json LogNode(const std::string& id, const std::string& tag,
             const std::string& next = std::string()) {
    json node = {{"id", id}, {"op", "synthetic_log"}, {"args", {{"tag", tag}}}};
    if (!next.empty()) node["next"] = next;
    return node;
}

OpResult LogOp(EntityStore&, const OpArgs& args, OpContext&) {
    std::string tag = "?";
    if (const json* value = args.Find("tag");
        value != nullptr && value->is_string()) {
        tag = value->get<std::string>();
    }
    OpResult result = OpResult::Resolved();
    result.events.push_back({{"type", "synthetic"}, {"tag", tag}});
    return result;
}

/** @brief Compile + walk `graph`, returning the comma-joined synthetic tags. */
std::string RunTags(const BehaviorGraph& graph,
                    ConditionRegistry* conditions = nullptr) {
    EntityStore store;
    BudgetLedger ledger;
    EventBus bus({"m"});
    ConditionRegistry local;
    ConditionRegistry& registry = conditions != nullptr ? *conditions : local;
    OpRuntime runtime;
    runtime.Register("synthetic_log", &LogOp);
    Resolver resolver(store, runtime, bus, ledger, registry,
                      nlohmann::json::object(), ResolverConfig{});
    ResolutionFrame frame;
    SelectorContext context;
    ResolveResult result = resolver.Resolve(graph, "m", context, frame);

    std::string joined;
    for (const json& event : result.events) {
        if (event.value("type", std::string()) != "synthetic") continue;
        if (!joined.empty()) joined += ",";
        joined += event.value("tag", std::string());
    }
    return joined;
}

bool HasNodeId(const BehaviorGraph& graph, const std::string& id) {
    for (const json& node : graph.nodes) {
        if (node.value("id", std::string()) == id) return true;
    }
    return false;
}

}  // namespace

// --- v1 step mutations -----------------------------------------------------

namespace {

namespace modload = match::modload;

/** @brief Capture `std::cout` for the lifetime of the object (WARN checks). */
class CaptureLog {
   public:
    CaptureLog() : previous_(std::cout.rdbuf(buffer_.rdbuf())) {}
    ~CaptureLog() { std::cout.rdbuf(previous_); }
    CaptureLog(const CaptureLog&) = delete;
    CaptureLog& operator=(const CaptureLog&) = delete;

    std::string Text() const { return buffer_.str(); }

   private:
    std::stringstream buffer_;
    std::streambuf* previous_;
};

/** @brief Compile authored steps into a rule graph (optionally chained). */
BehaviorGraph CompileRuleSteps(const json& steps,
                               match::expr::Schema schema =
                                   modload::RuleSchema("play"),
                               const std::string& next = std::string()) {
    const modload::StepCompileResult compiled = modload::CompileSteps(
        steps, schema, "rules/x.json", "/steps",
        match::expr::GuardState{}, next);
    REQUIRE(compiled.diagnostics.empty());
    return compiled.graph;
}

/** @brief A v1 step mutation with one action. */
MutationDef StepMutation(const std::string& target, const std::string& action,
                         const std::string& selector, bool by_id, json steps) {
    MutationDef mutation;
    mutation.id = "m";
    mutation.namespace_id = "mod";
    mutation.mutation_id = "mod:m";
    mutation.canonical = true;
    mutation.target = target;
    mutation.action = action;
    if (by_id) {
        mutation.step_id = selector;
    } else {
        mutation.step_verb = selector;
    }
    mutation.steps = std::move(steps);
    mutation.raw = json{{"identifier", "mod:m"}, {"target", target}};
    return mutation;
}

/** @brief Options binding `$rule` and supplying the target rule's schema. */
MutationCompileOptions RuleOptions(
    const std::string& id, std::vector<std::string> tags,
    match::expr::Schema schema = modload::RuleSchema("play")) {
    MutationCompileOptions options;
    options.rule_id = id;
    options.rule_tags = std::move(tags);
    options.step_schema = std::move(schema);
    options.file = "mutations/x.json";
    return options;
}

const json* FindNode(const BehaviorGraph& graph, const std::string& id) {
    for (const json& node : graph.nodes) {
        if (node.value("id", std::string()) == id) return &node;
    }
    return nullptr;
}

const json* FindNodeWithCount(const BehaviorGraph& graph, int64_t count) {
    for (const json& node : graph.nodes) {
        if (!node.is_object() || !node.contains("args")) continue;
        const json& args = node["args"];
        if (!args.is_object() || !args.contains("n")) continue;
        if (!args["n"].is_number_integer()) continue;
        if (args["n"].get<int64_t>() == count) return &node;
    }
    return nullptr;
}

/** @brief A draw_cards op that logs its `n` argument as a synthetic tag. */
OpResult CountLog(EntityStore&, const OpArgs& args, OpContext&) {
    std::string tag = "?";
    if (const json* value = args.Find("n"); value != nullptr) {
        tag = value->is_number_integer()
                  ? std::to_string(value->get<int64_t>())
                  : value->dump();
    }
    OpResult result = OpResult::Resolved();
    result.events.push_back({{"type", "synthetic"}, {"tag", tag}});
    return result;
}

/** @brief An apply_status op that logs its `magnitude` argument. */
OpResult MagnitudeLog(EntityStore&, const OpArgs& args, OpContext&) {
    std::string tag = "?";
    if (const json* value = args.Find("magnitude"); value != nullptr) {
        tag = value->is_number_integer()
                  ? std::to_string(value->get<int64_t>())
                  : value->dump();
    }
    OpResult result = OpResult::Resolved();
    result.events.push_back({{"type", "synthetic"}, {"tag", tag}});
    return result;
}

/** @brief One walk's synthetic tags plus the chain-budget outcome. */
struct Walk {
    std::string tags;
    bool aborted = false;
    std::string aborted_node;
};

/** @brief Compile + walk `graph`, returning tags and whether the walk aborted. */
Walk WalkInts(const BehaviorGraph& graph,
              ConditionRegistry* conditions = nullptr) {
    EntityStore store;
    BudgetLedger ledger;
    EventBus bus({"m"});
    ConditionRegistry local;
    ConditionRegistry& registry = conditions != nullptr ? *conditions : local;
    OpRuntime runtime;
    runtime.Register("draw_cards", &CountLog);
    runtime.Register("apply_status", &MagnitudeLog);
    Resolver resolver(store, runtime, bus, ledger, registry,
                      nlohmann::json::object(), ResolverConfig{});
    ResolutionFrame frame;
    SelectorContext context;
    // INFO: `@self` resolves through a seated player, not a bare entity.
    const match::ecs::Entity seat = store.Create();
    match::ecs::PlayerInfo info;
    info.seat = 0;
    store.Add(seat, std::move(info));
    context.self = seat;
    const ResolveResult result = resolver.Resolve(graph, "m", context, frame);

    Walk walk;
    walk.aborted = result.aborted;
    walk.aborted_node = result.aborted_node;
    for (const json& event : result.events) {
        if (event.value("type", std::string()) != "synthetic") continue;
        if (!walk.tags.empty()) walk.tags += ",";
        walk.tags += event.value("tag", std::string());
    }
    return walk;
}

/** @brief Compile + walk `graph`, returning the comma-joined draw counts. */
std::string RunInts(const BehaviorGraph& graph,
                    ConditionRegistry* conditions = nullptr) {
    return WalkInts(graph, conditions).tags;
}

bool NodeRoutesTo(const json& node, const std::string& target) {
    json copy = node;
    bool found = false;
    const auto visit = [&target, &found](json& value) {
        if (value.is_string() && value.get<std::string>() == target) {
            found = true;
        }
    };
    for (const char* key : {"next", "else", "default", "default_route"}) {
        auto it = copy.find(key);
        if (it != copy.end()) visit(*it);
    }
    auto cases = copy.find("cases");
    if (cases != copy.end() && cases->is_array()) {
        for (json& entry : *cases) {
            if (!entry.is_object()) continue;
            auto next = entry.find("next");
            if (next != entry.end()) visit(*next);
        }
    }
    auto branches = copy.find("branches");
    if (branches != copy.end() && branches->is_array()) {
        for (json& branch : *branches) visit(branch);
    }
    auto respond = copy.find("on_response");
    if (respond != copy.end() && respond->is_object()) {
        for (auto it = respond->begin(); it != respond->end(); ++it) {
            visit(it.value());
        }
    }
    auto window = copy.find("window");
    if (window != copy.end() && window->is_object()) {
        for (const char* key : {"default", "default_route"}) {
            auto it = window->find(key);
            if (it != window->end()) visit(*it);
        }
        auto responses = window->find("on_response");
        if (responses != window->end() && responses->is_object()) {
            for (auto it = responses->begin(); it != responses->end(); ++it) {
                visit(it.value());
            }
        }
    }
    auto randomize = copy.find("randomize");
    if (randomize != copy.end() && randomize->is_array()) {
        for (json& branch : *randomize) {
            if (!branch.is_object()) continue;
            auto next = branch.find("next");
            if (next != branch.end()) visit(*next);
        }
    }
    return found;
}

bool HasRouteTo(const BehaviorGraph& graph, const std::string& target) {
    for (const json& node : graph.nodes) {
        if (NodeRoutesTo(node, target)) return true;
    }
    return false;
}

}  // namespace

TEST_CASE("mutation compiler: a v1 replace_step patches a step by id") {
    const BehaviorGraph original = CompileRuleSteps(json::parse(R"([
        {"id": "one", "draw_cards": {"target": "@self", "count": 1}},
        {"id": "two", "draw_cards": {"target": "@self", "count": 2}}])"));
    MutationDef mutation = StepMutation(
        "has_tag($rule, 'uni:marked')", "replace_step", "one", true,
        json::parse(R"([{"draw_cards": {"target": "@self", "count": 9}}])"));

    const BehaviorGraph out = CompileMutations(
        original, {&mutation}, RuleOptions("base:r", {"uni:marked"}));
    CHECK(RunInts(out) == "9,2");

    // INFO: the target expression binds $rule's tags; an unmatched rule is
    //       untouched, and matching tags do not depend on the rule id.
    const BehaviorGraph other = CompileMutations(
        original, {&mutation}, RuleOptions("base:r", {"uni:other"}));
    CHECK(RunInts(other) == "1,2");
}

TEST_CASE("mutation compiler: a v1 step selector matches by verb") {
    const BehaviorGraph original = CompileRuleSteps(json::parse(R"([
        {"id": "one", "draw_cards": {"target": "@self", "count": 1}},
        {"id": "two", "draw_cards": {"target": "@self", "count": 2}}])"));
    MutationDef mutation = StepMutation(
        "has_tag($rule, 'uni:marked')", "replace_step", "draw_cards", false,
        json::parse(R"([{"draw_cards": {"target": "@self", "count": 9}}])"));

    std::string log;
    BehaviorGraph out;
    {
        CaptureLog capture;
        out = CompileMutations(original, {&mutation},
                               RuleOptions("base:r", {"uni:marked"}));
        log = capture.Text();
    }
    CHECK(RunInts(out) == "9,2");
    CHECK(log.find("matches more than one step") != std::string::npos);
}

TEST_CASE("mutation compiler: remove_step removes the guard node and routes") {
    const BehaviorGraph original = CompileRuleSteps(json::parse(R"([
        {"id": "g", "when": "1 == 1",
         "draw_cards": {"target": "@self", "count": 1}},
        {"draw_cards": {"target": "@self", "count": 2}}])"));
    REQUIRE(FindNode(original, "g#guard") != nullptr);
    MutationDef mutation = StepMutation(
        "has_tag($rule, 'uni:marked')", "remove_step", "g", true, json());

    const BehaviorGraph out = CompileMutations(
        original, {&mutation}, RuleOptions("base:r", {"uni:marked"}));

    CHECK(RunInts(out) == "2");
    CHECK(FindNode(out, "g#guard") == nullptr);
    CHECK(FindNode(out, "g") == nullptr);
    CHECK_FALSE(HasRouteTo(out, "g#guard"));
}

TEST_CASE("mutation compiler: insert lands outside a guarded step") {
    const BehaviorGraph original = CompileRuleSteps(json::parse(R"([
        {"id": "g", "when": "1 == 1",
         "draw_cards": {"target": "@self", "count": 1}},
        {"draw_cards": {"target": "@self", "count": 2}}])"));
    const json seven =
        json::parse(R"([{"draw_cards": {"target": "@self", "count": 7}}])");
    const json eight =
        json::parse(R"([{"draw_cards": {"target": "@self", "count": 8}}])");

    MutationDef before = StepMutation("has_tag($rule, 'uni:marked')",
                                      "insert_before", "g", true, seven);
    const BehaviorGraph before_out = CompileMutations(
        original, {&before}, RuleOptions("base:r", {"uni:marked"}));
    CHECK(RunInts(before_out) == "7,1,2");
    const json* inserted = FindNodeWithCount(before_out, 7);
    REQUIRE(inserted != nullptr);
    // INFO: the inserted step runs before the guard, not inside it.
    CHECK((*inserted)["next"] == "g#guard");

    MutationDef after = StepMutation("has_tag($rule, 'uni:marked')",
                                     "insert_after", "g", true, eight);
    const BehaviorGraph after_out = CompileMutations(
        original, {&after}, RuleOptions("base:r", {"uni:marked"}));
    CHECK(RunInts(after_out) == "1,8,2");
    const json* appended = FindNodeWithCount(after_out, 8);
    REQUIRE(appended != nullptr);
    // INFO: the guard's fall-through runs the inserted step too, so it is not
    //       gated by the target's `when`.
    const json* guard = FindNode(after_out, "g#guard");
    REQUIRE(guard != nullptr);
    CHECK((*guard)["else"] == (*appended)["id"]);
}

TEST_CASE("mutation compiler: remove_step skips a flow step's branches") {
    const BehaviorGraph original = CompileRuleSteps(json::parse(R"([
        {"id": "cond", "if": {"when": "1 == 1", "then": [
            {"draw_cards": {"target": "@self", "count": 1}}]}},
        {"draw_cards": {"target": "@self", "count": 2}}])"));
    MutationDef mutation = StepMutation(
        "has_tag($rule, 'uni:marked')", "remove_step", "cond", true, json());

    const BehaviorGraph out = CompileMutations(
        original, {&mutation}, RuleOptions("base:r", {"uni:marked"}));

    CHECK(RunInts(out) == "2");
    CHECK(FindNode(out, "cond") == nullptr);
    CHECK(FindNode(out, "s1") == nullptr);  // the then-branch step is pruned too.
}

TEST_CASE("mutation compiler: $replaced carries the replaced step's arguments") {
    const BehaviorGraph original = CompileRuleSteps(json::parse(R"([
        {"id": "one", "draw_cards": {"target": "@self", "count": 2}}])"));
    MutationDef mutation = StepMutation(
        "has_tag($rule, 'uni:marked')", "replace_step", "one", true,
        json::parse(R"([{"add_status": {"target": "@self", "status": "uni:debt",
                                       "magnitude": "$replaced.count"}}])"));

    const BehaviorGraph out = CompileMutations(
        original, {&mutation}, RuleOptions("base:r", {"uni:marked"}));

    CHECK(RunInts(out) == "2");
    const json* applied = FindNode(out, "one");
    REQUIRE(applied != nullptr);
    CHECK((*applied)["args"]["magnitude"] == 2);
}

TEST_CASE("mutation compiler: a v1 wrap runs its before and after lists") {
    const BehaviorGraph original = CompileRuleSteps(json::parse(R"([
        {"id": "one", "draw_cards": {"target": "@self", "count": 1}},
        {"id": "two", "draw_cards": {"target": "@self", "count": 2}}])"));
    MutationDef mutation = StepMutation("has_tag($rule, 'uni:marked')", "wrap",
                                        "one", true, json::array());
    mutation.before =
        json::parse(R"([{"draw_cards": {"target": "@self", "count": 7}}])");
    mutation.after =
        json::parse(R"([{"draw_cards": {"target": "@self", "count": 8}}])");

    const BehaviorGraph out = CompileMutations(
        original, {&mutation}, RuleOptions("base:r", {"uni:marked"}));
    CHECK(RunInts(out) == "7,1,8,2");
}

TEST_CASE("mutation compiler: two v1 mutations editing one step warn") {
    const BehaviorGraph original = CompileRuleSteps(json::parse(R"([
        {"id": "one", "draw_cards": {"target": "@self", "count": 1}},
        {"id": "two", "draw_cards": {"target": "@self", "count": 2}}])"));
    MutationDef first = StepMutation(
        "has_tag($rule, 'uni:marked')", "insert_before", "one", true,
        json::parse(R"([{"draw_cards": {"target": "@self", "count": 7}}])"));
    MutationDef second = StepMutation(
        "has_tag($rule, 'uni:marked')", "insert_after", "one", true,
        json::parse(R"([{"draw_cards": {"target": "@self", "count": 8}}])"));

    {
        CaptureLog capture;
        (void)CompileMutations(original, {&first, &second},
                               RuleOptions("base:r", {"uni:marked"}));
        CHECK(capture.Text().find("mutation.conflict") != std::string::npos);
    }
    // INFO: spec 5.11 exempts a pair when one mutation sets the `after`
    //       ordering field.
    second.raw["after"] = true;
    {
        CaptureLog capture;
        (void)CompileMutations(original, {&first, &second},
                               RuleOptions("base:r", {"uni:marked"}));
        CHECK(capture.Text().find("mutation.conflict") == std::string::npos);
    }
}

TEST_CASE("mutation compiler: a wrap remaps compiled step nodes and keys") {
    match::expr::Schema schema = modload::RuleSchema("play");
    schema.match_properties["uni:mark"] = match::expr::Type::kBool;
    const BehaviorGraph original = CompileRuleSteps(json::parse(R"([
        {"id": "one", "draw_cards": {"target": "@self", "count": 1}}])"),
        schema);

    MutationDef mutation = StepMutation("has_tag($rule, 'uni:marked')", "wrap",
                                        "one", true, json::array());
    mutation.before = json::parse(R"([
        {"id": "mark", "set": "@match.uni:mark = true"},
        {"id": "half", "let": {"name": "half", "value": "1"}},
        {"id": "roll", "randomize": {"branches": [{"weight": 1,
                                                   "steps": []}]}},
        {"id": "gate", "when": "1 == 1", "advance_turn": {}}])");
    const BehaviorGraph out = CompileMutations(
        original, {&mutation}, RuleOptions("base:r", {"uni:marked"}, schema));

    // INFO: a `set`, `let` and `randomize` node are routable steps; before this
    //       task they were dropped as malformed while splicing.
    CHECK(FindNode(out, "m0_mark") != nullptr);
    CHECK(FindNode(out, "m0_half") != nullptr);
    CHECK(FindNode(out, "m0_roll") != nullptr);
    CHECK(FindNode(out, "m0_gate#guard") != nullptr);
    CHECK(FindNode(out, "m0_gate") != nullptr);

    CHECK(out.assignments.count("m0_mark#set") == 1);
    CHECK(out.expressions.count("m0_half#let") == 1);
    CHECK(out.conditions.count("m0_gate#when") == 1);

    const json* mark = FindNode(out, "m0_mark");
    REQUIRE(mark != nullptr);
    CHECK((*mark)["set_key"] == "m0_mark#set");
    const json* half = FindNode(out, "m0_half");
    REQUIRE(half != nullptr);
    CHECK((*half)["let"]["expr_key"] == "m0_half#let");
    const json* guard = FindNode(out, "m0_gate#guard");
    REQUIRE(guard != nullptr);
    CHECK((*guard)["cases"][0]["when_key"] == "m0_gate#when");
    CHECK((*guard)["cases"][0]["next"] == "m0_gate");
    const json* roll = FindNode(out, "m0_roll");
    REQUIRE(roll != nullptr);
    CHECK((*roll)["randomize"][0]["next"] == "m0_gate#guard");
}

TEST_CASE("mutation compiler: insert_before by verb keeps the generated tail") {
    const BehaviorGraph original = CompileRuleSteps(json::parse(R"([
        {"draw_cards": {"target": "@self", "count": 1}},
        {"draw_cards": {"target": "@self", "count": 2}}])"));
    MutationDef mutation = StepMutation(
        "has_tag($rule, 'uni:marked')", "insert_before", "draw_cards", false,
        json::parse(
            R"([{"draw_cards": {"target": "@self", "count": 7}}])"));

    const BehaviorGraph out = CompileMutations(
        original, {&mutation}, RuleOptions("base:r", {"uni:marked"}));

    // INFO: both compiled lists start at `s0`, so the injected list's external
    //       continuation collided with its own first node and became a
    //       self-loop. The original tail must still run, exactly once.
    const Walk walk = WalkInts(out);
    CHECK(walk.tags == "7,1,2");
    CHECK_FALSE(walk.aborted);
    CHECK(walk.aborted_node.empty());
}

TEST_CASE("mutation compiler: an injected id colliding with an authored one "
          "is renamed") {
    const BehaviorGraph original = CompileRuleSteps(json::parse(R"([
        {"id": "m0_a", "draw_cards": {"target": "@self", "count": 1}},
        {"draw_cards": {"target": "@self", "count": 2}}])"));
    MutationDef mutation = StepMutation(
        "has_tag($rule, 'uni:marked')", "insert_before", "m0_a", true,
        json::parse(
            R"([{"id": "a", "draw_cards": {"target": "@self", "count": 7}}])"));

    const BehaviorGraph out = CompileMutations(
        original, {&mutation}, RuleOptions("base:r", {"uni:marked"}));

    // INFO: the injected step would become `m0_a`, which the rule already uses;
    //       the suffix keeps both nodes and the authored one keeps its id.
    CHECK(FindNode(out, "m0_a") != nullptr);
    CHECK(FindNodeWithCount(out, 1) != nullptr);
    CHECK(FindNode(out, "m0_a_2") != nullptr);
    CHECK(FindNodeWithCount(out, 7) != nullptr);

    const Walk walk = WalkInts(out);
    CHECK(walk.tags == "7,1,2");
    CHECK_FALSE(walk.aborted);
}

TEST_CASE("mutation compiler: insert_after a two-step list keeps the tail") {
    const BehaviorGraph original = CompileRuleSteps(json::parse(R"([
        {"id": "one", "draw_cards": {"target": "@self", "count": 1}},
        {"draw_cards": {"target": "@self", "count": 2}}])"));
    MutationDef mutation = StepMutation(
        "has_tag($rule, 'uni:marked')", "insert_after", "one", true,
        json::parse(R"([
            {"draw_cards": {"target": "@self", "count": 7}},
            {"draw_cards": {"target": "@self", "count": 8}}])"));

    const BehaviorGraph out = CompileMutations(
        original, {&mutation}, RuleOptions("base:r", {"uni:marked"}));

    // INFO: the continuation of the authored step is generated (`s1`), which
    //       is also the injected list's second id; the last injected step must
    //       continue to the original tail, not to itself.
    const Walk walk = WalkInts(out);
    CHECK(walk.tags == "1,7,8,2");
    CHECK_FALSE(walk.aborted);
}

TEST_CASE("mutation compiler: a multi-step replace keeps the tail and the id") {
    const BehaviorGraph original = CompileRuleSteps(json::parse(R"([
        {"id": "one", "draw_cards": {"target": "@self", "count": 1}},
        {"draw_cards": {"target": "@self", "count": 2}}])"));
    MutationDef mutation = StepMutation(
        "has_tag($rule, 'uni:marked')", "replace_step", "one", true,
        json::parse(R"([
            {"draw_cards": {"target": "@self", "count": 7}},
            {"draw_cards": {"target": "@self", "count": 8}}])"));

    const BehaviorGraph out = CompileMutations(
        original, {&mutation}, RuleOptions("base:r", {"uni:marked"}));

    const Walk walk = WalkInts(out);
    CHECK(walk.tags == "7,8,2");
    CHECK_FALSE(walk.aborted);
    // INFO: the replaced step keeps its public id so `after`-ordered mutations
    //       can still address it.
    CHECK(FindNode(out, "one") != nullptr);
    REQUIRE(out.step_chain.size() == 3);
    CHECK(out.step_chain.front() == "one");
}

TEST_CASE("mutation compiler: a multi-step wrap chains both lists") {
    const BehaviorGraph original = CompileRuleSteps(json::parse(R"([
        {"id": "one", "draw_cards": {"target": "@self", "count": 1}},
        {"draw_cards": {"target": "@self", "count": 2}}])"));
    MutationDef mutation = StepMutation("has_tag($rule, 'uni:marked')", "wrap",
                                        "one", true, json::array());
    mutation.before = json::parse(R"([
        {"draw_cards": {"target": "@self", "count": 7}},
        {"draw_cards": {"target": "@self", "count": 8}}])");
    mutation.after = json::parse(R"([
        {"draw_cards": {"target": "@self", "count": 9}},
        {"draw_cards": {"target": "@self", "count": 10}}])");

    const BehaviorGraph out = CompileMutations(
        original, {&mutation}, RuleOptions("base:r", {"uni:marked"}));

    const Walk walk = WalkInts(out);
    CHECK(walk.tags == "7,8,1,9,10,2");
    CHECK_FALSE(walk.aborted);
}

TEST_CASE("mutation compiler: malformed node entries never throw") {
    BehaviorGraph original;
    original.nodes = json::array({
        json(nullptr),
        json{{"id", "x"},
             {"op", "draw_cards"},
             {"args", {{"n", 1}}},
             {"next", "y"}},
        json{{"id", "y"}, {"op", "draw_cards"}, {"args", {{"n", 2}}}},
    });
    original.raw = json{{"nodes", original.nodes}};
    MutationDef mutation = StepMutation(
        "has_tag($rule, 'uni:marked')", "remove_step", "x", true, json());

    BehaviorGraph out;
    CHECK_NOTHROW(out = CompileMutations(
                      original, {&mutation},
                      RuleOptions("base:r", {"uni:marked"})));
    CHECK(RunInts(out) == "2");
}

TEST_CASE("mutation compiler: non-string ids and verbs never throw") {
    BehaviorGraph original;
    original.nodes = json::array({
        json{{"id", 7}, {"op", "draw_cards"}, {"args", {{"n", 1}}}},
        json{{"id", "y"}, {"op", "draw_cards"}, {"args", {{"n", 2}}}},
    });
    original.raw = json{{"nodes", original.nodes}};
    MutationDef mutation = StepMutation(
        "has_tag($rule, 'uni:marked')", "remove_step", "draw_cards", false,
        json());

    BehaviorGraph out;
    CHECK_NOTHROW(out = CompileMutations(
                      original, {&mutation},
                      RuleOptions("base:r", {"uni:marked"})));
    CHECK(RunInts(out) == "2");
}

TEST_CASE("mutation compiler: verb matching stays at the top level") {
    const BehaviorGraph original = CompileRuleSteps(json::parse(R"([
        {"id": "gate", "if": {"when": "1 == 1", "then": [
            {"draw_cards": {"target": "@self", "count": 1}}]}},
        {"draw_cards": {"target": "@self", "count": 2}}])"));
    MutationDef mutation = StepMutation(
        "has_tag($rule, 'uni:marked')", "remove_step", "draw_cards", false,
        json());

    std::string log;
    BehaviorGraph out;
    {
        CaptureLog capture;
        out = CompileMutations(original, {&mutation},
                               RuleOptions("base:r", {"uni:marked"}));
        log = capture.Text();
    }

    // INFO: the nested then-branch step is not a top-level step, so the
    //       top-level count-2 step is the one removed.
    CHECK(RunInts(out) == "1");
    CHECK(log.find("matches more than one step") == std::string::npos);
}

TEST_CASE("mutation compiler: an invalid wrap list applies nothing") {
    const BehaviorGraph original = CompileRuleSteps(json::parse(R"([
        {"id": "one", "draw_cards": {"target": "@self", "count": 1}},
        {"draw_cards": {"target": "@self", "count": 2}}])"));
    MutationDef mutation = StepMutation("has_tag($rule, 'uni:marked')", "wrap",
                                        "one", true, json::array());
    mutation.before = json::parse(
        R"([{"draw_cards": {"target": "@self", "count": 7}}])");
    mutation.after = json::parse(R"([{"not_a_verb": {}}])");

    std::string log;
    BehaviorGraph out;
    {
        CaptureLog capture;
        out = CompileMutations(original, {&mutation},
                               RuleOptions("base:r", {"uni:marked"}));
        log = capture.Text();
    }

    // INFO: `after` is invalid, so neither list may splice into the graph.
    CHECK(RunInts(out) == "1,2");
    CHECK(FindNodeWithCount(out, 7) == nullptr);
    CHECK(log.find("inert") != std::string::npos);
}

TEST_CASE("mutation compiler: $replaced carries window arguments") {
    const BehaviorGraph original = CompileRuleSteps(json::parse(R"([
        {"id": "win", "open_window": {
            "responders": "@next", "duration_ms": 1500,
            "hold_turn": true, "reopen": true}},
        {"draw_cards": {"target": "@self", "count": 2}}])"));
    MutationDef mutation = StepMutation(
        "has_tag($rule, 'uni:marked')", "replace_step", "win", true,
        json::parse(R"([{"open_window": {
            "responders": "$replaced.responders",
            "duration_ms": "$replaced.duration_ms",
            "hold_turn": "$replaced.hold_turn",
            "reopen": "$replaced.reopen"}}])"));

    std::string log;
    BehaviorGraph out;
    {
        CaptureLog capture;
        out = CompileMutations(original, {&mutation},
                               RuleOptions("base:r", {"uni:marked"}));
        log = capture.Text();
    }

    CHECK(log.find("inert") == std::string::npos);
    const json* window = FindNode(out, "win");
    REQUIRE(window != nullptr);
    CHECK((*window)["window"]["duration_ms"] == 1500);
    CHECK((*window)["window"]["hold_turn"] == true);
    CHECK((*window)["window"]["reopen"] == true);
    CHECK((*window)["window"]["responders"]
          == json{{"$expression", "@next"}});
}

TEST_CASE("mutation compiler: $replaced carries set, let and if arguments") {
    match::expr::Schema schema = modload::RuleSchema("play");
    schema.match_properties["uni:mark"] = match::expr::Type::kBool;

    // INFO: `set` stores its assignment source on the compiled node.
    const BehaviorGraph set_original = CompileRuleSteps(
        json::parse(R"([
            {"id": "seed", "set": "@match.uni:mark = true"},
            {"draw_cards": {"target": "@self", "count": 1}}])"),
        schema);
    MutationDef set_mutation = StepMutation(
        "has_tag($rule, 'uni:marked')", "replace_step", "seed", true,
        json::parse(R"([{"set": "$replaced.set"}])"));
    std::string set_log;
    BehaviorGraph set_out;
    {
        CaptureLog capture;
        set_out = CompileMutations(
            set_original, {&set_mutation},
            RuleOptions("base:r", {"uni:marked"}, schema));
        set_log = capture.Text();
    }
    CHECK(set_log.find("inert") == std::string::npos);
    CHECK(set_out.assignments.count("seed#set") == 1);

    // INFO: `let` keeps its authored value source beside the parsed payload.
    const BehaviorGraph let_original = CompileRuleSteps(json::parse(R"([
        {"id": "half", "let": {"name": "half", "value": "1"}},
        {"draw_cards": {"target": "@self", "count": 2}}])"));
    MutationDef let_mutation = StepMutation(
        "has_tag($rule, 'uni:marked')", "replace_step", "half", true,
        json::parse(R"([{"let": {"name": "copy", "value": "$replaced.value"}}])"));
    std::string let_log;
    BehaviorGraph let_out;
    {
        CaptureLog capture;
        let_out = CompileMutations(
            let_original, {&let_mutation},
            RuleOptions("base:r", {"uni:marked"}));
        let_log = capture.Text();
    }
    CHECK(let_log.find("inert") == std::string::npos);
    CHECK(let_out.expressions.count("half#let") == 1);

    // INFO: `if` keeps the authored condition so a replacement can copy it.
    const BehaviorGraph if_original = CompileRuleSteps(json::parse(R"([
        {"id": "gate", "if": {"when": "1 == 1", "then": [
            {"draw_cards": {"target": "@self", "count": 1}}]}},
        {"draw_cards": {"target": "@self", "count": 2}}])"));
    MutationDef if_mutation = StepMutation(
        "has_tag($rule, 'uni:marked')", "replace_step", "gate", true,
        json::parse(
            R"([{"if": {"when": "$replaced.when", "then": [], "else": []}}])"));
    std::string if_log;
    BehaviorGraph if_out;
    {
        CaptureLog capture;
        if_out = CompileMutations(if_original, {&if_mutation},
                                  RuleOptions("base:r", {"uni:marked"}));
        if_log = capture.Text();
    }
    CHECK(if_log.find("inert") == std::string::npos);
    CHECK(if_out.conditions.count("gate#when") == 1);
}

TEST_CASE("mutation compiler: an unrepresentable $replaced value rejects") {
    const BehaviorGraph original = CompileRuleSteps(json::parse(R"([
        {"id": "roll", "randomize": {"branches": [{"weight": 1,
                                                   "steps": []}]}}])"));
    MutationDef mutation = StepMutation(
        "has_tag($rule, 'uni:marked')", "replace_step", "roll", true,
        json::parse(R"([{"draw_cards": {"target": "@self",
                                        "count": "$replaced.branches + 1"}}])"));

    std::string log;
    BehaviorGraph out;
    {
        CaptureLog capture;
        out = CompileMutations(original, {&mutation},
                               RuleOptions("base:r", {"uni:marked"}));
        log = capture.Text();
    }

    // INFO: a branch list cannot be rendered into an expression, so the
    //       mutation is rejected instead of substituting an empty value.
    CHECK(log.find("$replaced.branches") != std::string::npos);
    CHECK(log.find("cannot be inlined") != std::string::npos);
    const json* roll = FindNode(out, "roll");
    REQUIRE(roll != nullptr);
    CHECK(roll->contains("randomize"));
}

TEST_CASE("mutation compiler: a chain-less flow step rejects insert_after") {
    BehaviorGraph original = CompileRuleSteps(json::parse(R"([
        {"id": "gate", "if": {"when": "1 == 1", "then": [
            {"draw_cards": {"target": "@self", "count": 1}}]}},
        {"draw_cards": {"target": "@self", "count": 2}}])"));
    original.step_chain.clear();
    MutationDef mutation = StepMutation(
        "has_tag($rule, 'uni:marked')", "insert_after", "gate", true,
        json::parse(
            R"([{"draw_cards": {"target": "@self", "count": 7}}])"));

    std::string log;
    BehaviorGraph out;
    {
        CaptureLog capture;
        out = CompileMutations(original, {&mutation},
                               RuleOptions("base:r", {"uni:marked"}));
        log = capture.Text();
    }

    // INFO: without a chain an `if` step's route is its else branch, so an
    //       insert would run only on the false path. Reject instead.
    CHECK(log.find("step chain") != std::string::npos);
    CHECK(FindNodeWithCount(out, 7) == nullptr);
    CHECK(RunInts(out) == "1,2");
}

TEST_CASE("mutation compiler: a chain-less window rejects insert_after") {
    const BehaviorGraph compiled = CompileRuleSteps(json::parse(R"([
        {"id": "win", "open_window": {"responders": "@next"}},
        {"draw_cards": {"target": "@self", "count": 2}}])"));
    BehaviorGraph original = compiled;
    original.step_chain.clear();
    MutationDef mutation = StepMutation(
        "has_tag($rule, 'uni:marked')", "insert_after", "win", true,
        json::parse(
            R"([{"draw_cards": {"target": "@self", "count": 7}}])"));

    std::string log;
    BehaviorGraph out;
    {
        CaptureLog capture;
        out = CompileMutations(original, {&mutation},
                               RuleOptions("base:r", {"uni:marked"}));
        log = capture.Text();
    }

    CHECK(log.find("step chain") != std::string::npos);
    CHECK(FindNodeWithCount(out, 7) == nullptr);
}

TEST_CASE("mutation compiler: replace_step keeps the id for a later mutation") {
    const BehaviorGraph original = CompileRuleSteps(json::parse(R"([
        {"id": "one", "draw_cards": {"target": "@self", "count": 1}},
        {"draw_cards": {"target": "@self", "count": 2}}])"));
    MutationDef replace = StepMutation(
        "has_tag($rule, 'uni:marked')", "replace_step", "one", true,
        json::parse(
            R"([{"draw_cards": {"target": "@self", "count": 9}}])"));
    MutationDef after = StepMutation(
        "has_tag($rule, 'uni:marked')", "insert_after", "one", true,
        json::parse(
            R"([{"draw_cards": {"target": "@self", "count": 8}}])"));
    after.raw["after"] = true;

    std::string log;
    BehaviorGraph out;
    {
        CaptureLog capture;
        out = CompileMutations(original, {&replace, &after},
                               RuleOptions("base:r", {"uni:marked"}));
        log = capture.Text();
    }

    CHECK(log.find("matches no step") == std::string::npos);
    CHECK(RunInts(out) == "9,8,2");
}

TEST_CASE("mutation compiler: a guarded replace keeps the guard id") {
    const BehaviorGraph original = CompileRuleSteps(json::parse(R"([
        {"id": "g", "when": "1 == 1",
         "draw_cards": {"target": "@self", "count": 1}},
        {"draw_cards": {"target": "@self", "count": 2}}])"));
    MutationDef replace = StepMutation(
        "has_tag($rule, 'uni:marked')", "replace_step", "g", true,
        json::parse(R"([{"when": "1 == 1",
                         "draw_cards": {"target": "@self", "count": 9}}])"));
    MutationDef after = StepMutation(
        "has_tag($rule, 'uni:marked')", "insert_after", "g", true,
        json::parse(
            R"([{"draw_cards": {"target": "@self", "count": 8}}])"));
    after.raw["after"] = true;

    const BehaviorGraph out = CompileMutations(
        original, {&replace, &after}, RuleOptions("base:r", {"uni:marked"}));

    // INFO: the replacement's guard keeps the `g#guard` shape, so the later
    //       mutation still lands outside it.
    REQUIRE(FindNode(out, "g#guard") != nullptr);
    CHECK(FindNode(out, "m0_s0#guard") == nullptr);
    CHECK(RunInts(out) == "9,8,2");
}

TEST_CASE("mutation compiler: a guarded non-first replace keeps the tail") {
    const BehaviorGraph original = CompileRuleSteps(json::parse(R"([
        {"id": "a", "draw_cards": {"target": "@self", "count": 1}},
        {"id": "g", "when": "1 == 1",
         "draw_cards": {"target": "@self", "count": 2}},
        {"draw_cards": {"target": "@self", "count": 3}}])"));
    REQUIRE(FindNode(original, "g#guard") != nullptr);
    MutationDef mutation = StepMutation(
        "has_tag($rule, 'uni:marked')", "replace_step", "g", true,
        json::parse(R"([{"when": "1 == 1",
                         "draw_cards": {"target": "@self", "count": 9}}])"));

    const BehaviorGraph out = CompileMutations(
        original, {&mutation}, RuleOptions("base:r", {"uni:marked"}));

    // INFO: the replacement starts at `<id>#guard`, so the splice must redirect
    //       the incoming route to the *renamed* guard; the stale injected guard
    //       id left the replacement and the tail unreachable.
    const Walk walk = WalkInts(out);
    CHECK(walk.tags == "1,9,3");
    CHECK_FALSE(walk.aborted);
    const json* previous = FindNode(out, "a");
    REQUIRE(previous != nullptr);
    CHECK((*previous)["next"] == "g#guard");
    REQUIRE(FindNode(out, "g#guard") != nullptr);
    CHECK(FindNode(out, "m0_s0#guard") == nullptr);
    CHECK_FALSE(HasRouteTo(out, "m0_s0#guard"));
}

TEST_CASE("mutation compiler: $replaced keeps an inline expression unquoted") {
    const BehaviorGraph original = CompileRuleSteps(json::parse(R"([
        {"id": "one",
         "draw_cards": {"target": "@self", "count": "@match.deck_size"}}])"));
    MutationDef inline_mutation = StepMutation(
        "has_tag($rule, 'uni:marked')", "replace_step", "one", true,
        json::parse(R"([{"draw_cards": {"target": "@self",
                                        "count": "$replaced.count + 1"}}])"));
    std::string log;
    BehaviorGraph out;
    {
        CaptureLog capture;
        out = CompileMutations(original, {&inline_mutation},
                               RuleOptions("base:r", {"uni:marked"}));
        log = capture.Text();
    }
    // INFO: the old count is an expression, so the mention must splice its
    //       source; quoting it produced `'@match.deck_size' + 1`, which does
    //       not type check and silently inerts the mutation.
    CHECK(log.find("inert") == std::string::npos);
    const json* applied = FindNode(out, "one");
    REQUIRE(applied != nullptr);
    CHECK((*applied)["args"]["n"] == json{{"$expression",
                                           "(@match.deck_size) + 1"}});

    // INFO: the exact form still unwraps to the old expression.
    MutationDef exact_mutation = StepMutation(
        "has_tag($rule, 'uni:marked')", "replace_step", "one", true,
        json::parse(R"([{"add_status": {"target": "@self",
                                        "status": "uni:debt",
                                        "magnitude": "$replaced.count"}}])"));
    const BehaviorGraph exact = CompileMutations(
        original, {&exact_mutation}, RuleOptions("base:r", {"uni:marked"}));
    const json* replaced = FindNode(exact, "one");
    REQUIRE(replaced != nullptr);
    CHECK((*replaced)["args"]["magnitude"]
          == json{{"$expression", "@match.deck_size"}});
}

TEST_CASE("mutation compiler: $replaced inlines source-valued flow arguments") {
    // INFO: `let.value` is stored as its authored source.
    const BehaviorGraph let_original = CompileRuleSteps(json::parse(R"([
        {"id": "half", "let": {"name": "half", "value": "@match.deck_size"}},
        {"draw_cards": {"target": "@self", "count": 2}}])"));
    MutationDef let_mutation = StepMutation(
        "has_tag($rule, 'uni:marked')", "replace_step", "half", true,
        json::parse(
            R"([{"let": {"name": "copy", "value": "$replaced.value + 1"}}])"));
    std::string let_log;
    BehaviorGraph let_out;
    {
        CaptureLog capture;
        let_out = CompileMutations(let_original, {&let_mutation},
                                   RuleOptions("base:r", {"uni:marked"}));
        let_log = capture.Text();
    }
    CHECK(let_log.find("inert") == std::string::npos);
    CHECK(let_out.expressions.count("half#let") == 1);

    // INFO: an `if` condition keeps its authored source on `when_source`.
    const BehaviorGraph if_original = CompileRuleSteps(json::parse(R"([
        {"id": "gate", "if": {"when": "@match.deck_size > 5", "then": [
            {"draw_cards": {"target": "@self", "count": 1}}]}},
        {"draw_cards": {"target": "@self", "count": 2}}])"));
    MutationDef if_mutation = StepMutation(
        "has_tag($rule, 'uni:marked')", "replace_step", "gate", true,
        json::parse(R"([{"if": {"when": "$replaced.when && @match.turn >= 0",
                               "then": [], "else": []}}])"));
    std::string if_log;
    BehaviorGraph if_out;
    {
        CaptureLog capture;
        if_out = CompileMutations(if_original, {&if_mutation},
                                  RuleOptions("base:r", {"uni:marked"}));
        if_log = capture.Text();
    }
    CHECK(if_log.find("inert") == std::string::npos);
    CHECK(if_out.conditions.count("gate#when") == 1);

    // INFO: a window option may be an expression source too.
    const BehaviorGraph window_original = CompileRuleSteps(json::parse(R"([
        {"id": "win", "open_window": {
            "responders": "@next", "duration_ms": "@match.deck_size"}},
        {"draw_cards": {"target": "@self", "count": 2}}])"));
    MutationDef window_mutation = StepMutation(
        "has_tag($rule, 'uni:marked')", "replace_step", "win", true,
        json::parse(R"([{"open_window": {
            "responders": "$replaced.responders",
            "duration_ms": "$replaced.duration_ms + 1"}}])"));
    std::string window_log;
    BehaviorGraph window_out;
    {
        CaptureLog capture;
        window_out = CompileMutations(window_original, {&window_mutation},
                                      RuleOptions("base:r", {"uni:marked"}));
        window_log = capture.Text();
    }
    CHECK(window_log.find("inert") == std::string::npos);
    const json* window = FindNode(window_out, "win");
    REQUIRE(window != nullptr);
    CHECK((*window)["window"]["duration_ms"]
          == json{{"$expression", "(@match.deck_size) + 1"}});
    CHECK((*window)["window"]["responders"] == json{{"$expression", "@next"}});
}

TEST_CASE("mutation compiler: chain-less by-verb skips an if else branch") {
    const BehaviorGraph compiled = CompileRuleSteps(json::parse(R"([
        {"id": "gate", "if": {"when": "1 == 1",
            "then": [{"draw_cards": {"target": "@self", "count": 1}}],
            "else": [{"draw_cards": {"target": "@self", "count": 6}}]}},
        {"draw_cards": {"target": "@self", "count": 2}},
        {"draw_cards": {"target": "@self", "count": 3}}])"));
    BehaviorGraph original = compiled;
    original.step_chain.clear();
    MutationDef mutation = StepMutation(
        "has_tag($rule, 'uni:marked')", "remove_step", "draw_cards", false,
        json());

    std::string log;
    BehaviorGraph out;
    {
        CaptureLog capture;
        out = CompileMutations(original, {&mutation},
                               RuleOptions("base:r", {"uni:marked"}));
        log = capture.Text();
    }

    // INFO: the else branch is a nested step even without a chain; the first
    //       top-level draw_cards is the count-2 step.
    CHECK(FindNodeWithCount(out, 6) != nullptr);
    CHECK(FindNodeWithCount(out, 2) == nullptr);
    CHECK(RunInts(out) == "1,3");
    CHECK(log.find("only a nested branch step") == std::string::npos);
}

TEST_CASE("mutation compiler: chain-less by-verb skips a window nobody branch") {
    const BehaviorGraph compiled = CompileRuleSteps(json::parse(R"([
        {"id": "win", "open_window": {"responders": "@next",
            "if_nobody_responds": [
                {"draw_cards": {"target": "@self", "count": 6}}]}},
        {"draw_cards": {"target": "@self", "count": 2}},
        {"draw_cards": {"target": "@self", "count": 3}}])"));
    BehaviorGraph original = compiled;
    original.step_chain.clear();
    MutationDef mutation = StepMutation(
        "has_tag($rule, 'uni:marked')", "remove_step", "draw_cards", false,
        json());

    std::string log;
    BehaviorGraph out;
    {
        CaptureLog capture;
        out = CompileMutations(original, {&mutation},
                               RuleOptions("base:r", {"uni:marked"}));
        log = capture.Text();
    }

    // INFO: a window's nobody branch (`default`) is a nested step. The
    //       top-level step after the window is the one the selector picks.
    CHECK(FindNodeWithCount(out, 6) != nullptr);
    CHECK(FindNodeWithCount(out, 2) == nullptr);
    CHECK(FindNode(out, "win") != nullptr);
    CHECK(log.find("only a nested branch step") == std::string::npos);
}

TEST_CASE("mutation compiler: chain-less by-verb sees the step after an empty then") {
    const BehaviorGraph compiled = CompileRuleSteps(json::parse(R"([
        {"id": "gate", "if": {"when": "1 == 1", "then": [],
            "else": [{"draw_cards": {"target": "@self", "count": 6}}]}},
        {"draw_cards": {"target": "@self", "count": 2}},
        {"draw_cards": {"target": "@self", "count": 3}}])"));
    BehaviorGraph original = compiled;
    original.step_chain.clear();
    MutationDef mutation = StepMutation(
        "has_tag($rule, 'uni:marked')", "remove_step", "draw_cards", false,
        json());

    std::string log;
    BehaviorGraph out;
    {
        CaptureLog capture;
        out = CompileMutations(original, {&mutation},
                               RuleOptions("base:r", {"uni:marked"}));
        log = capture.Text();
    }

    // INFO: an empty `then` stores the continuation as its branch route, so
    //       the following top-level step must not be treated as nested.
    CHECK(log.find("matches no step") == std::string::npos);
    CHECK(FindNodeWithCount(out, 2) == nullptr);
    CHECK(FindNodeWithCount(out, 6) != nullptr);
    CHECK(RunInts(out) == "3");
}

TEST_CASE("mutation compiler: a single-route empty branch refuses by verb") {
    const BehaviorGraph compiled = CompileRuleSteps(json::parse(R"([
        {"id": "roll", "randomize": {"branches": [
            {"weight": 1, "steps": []}]}},
        {"draw_cards": {"target": "@self", "count": 2}}])"));
    BehaviorGraph original = compiled;
    original.step_chain.clear();
    MutationDef mutation = StepMutation(
        "has_tag($rule, 'uni:marked')", "remove_step", "draw_cards", false,
        json());

    std::string log;
    BehaviorGraph out;
    {
        CaptureLog capture;
        out = CompileMutations(original, {&mutation},
                               RuleOptions("base:r", {"uni:marked"}));
        log = capture.Text();
    }

    // INFO: without a chain, one route is either a real single branch or an
    //       empty branch falling through to the next top-level step. Refuse
    //       by verb with a specific diagnostic instead of hiding or patching
    //       that step.
    CHECK(log.find("single-route flow") != std::string::npos);
    CHECK(log.find("only a nested branch step") == std::string::npos);
    CHECK(FindNodeWithCount(out, 2) != nullptr);
    CHECK(out.nodes == original.nodes);
}

TEST_CASE("mutation compiler: a single-route empty branch refuses a later match") {
    const BehaviorGraph compiled = CompileRuleSteps(json::parse(R"([
        {"id": "roll", "randomize": {"branches": [
            {"weight": 1, "steps": []}]}},
        {"draw_cards": {"target": "@self", "count": 2}},
        {"draw_cards": {"target": "@self", "count": 3}}])"));
    BehaviorGraph original = compiled;
    original.step_chain.clear();
    MutationDef mutation = StepMutation(
        "has_tag($rule, 'uni:marked')", "remove_step", "draw_cards", false,
        json());

    std::string log;
    BehaviorGraph out;
    {
        CaptureLog capture;
        out = CompileMutations(original, {&mutation},
                               RuleOptions("base:r", {"uni:marked"}));
        log = capture.Text();
    }

    // INFO: the hidden next top-level step and the later step share the verb,
    //       so a candidate exists; patching it would silently skip the step the
    //       flow may hide. The ambiguity refuses the selector and neither draw
    //       is removed.
    CHECK(log.find("single-route flow") != std::string::npos);
    CHECK(log.find("matches more than one step") == std::string::npos);
    CHECK(FindNodeWithCount(out, 2) != nullptr);
    CHECK(FindNodeWithCount(out, 3) != nullptr);
    CHECK(out.nodes == original.nodes);
}

TEST_CASE("mutation compiler: a chain-less flow remove refuses") {
    const BehaviorGraph compiled = CompileRuleSteps(json::parse(R"([
        {"id": "gate", "if": {"when": "1 == 1",
            "then": [{"draw_cards": {"target": "@self", "count": 5}}],
            "else": [{"draw_cards": {"target": "@self", "count": 6}}]}},
        {"draw_cards": {"target": "@self", "count": 2}}])"));
    BehaviorGraph original = compiled;
    original.step_chain.clear();
    MutationDef mutation = StepMutation(
        "has_tag($rule, 'uni:marked')", "remove_step", "gate", true, json());

    std::string log;
    BehaviorGraph out;
    {
        CaptureLog capture;
        out = CompileMutations(original, {&mutation},
                               RuleOptions("base:r", {"uni:marked"}));
        log = capture.Text();
    }

    // INFO: redirecting a flow head to one of its own branch entries would run
    //       that branch and drop the other, so the removal is refused whole.
    CHECK(log.find("step chain") != std::string::npos);
    CHECK(FindNode(out, "gate") != nullptr);
    CHECK(FindNodeWithCount(out, 5) != nullptr);
    CHECK(FindNodeWithCount(out, 6) != nullptr);
    CHECK(RunInts(out) == "5,2");
}

TEST_CASE("mutation compiler: an if with an inline when is a flow head") {
    BehaviorGraph original;
    original.nodes = json::array({
        json{{"id", "gate"},
             {"cases", json::array({json{{"when", {{"yes", json::object()}}},
                                         {"next", "one"}}})},
             {"else", "one"}},
        json{{"id", "one"}, {"op", "draw_cards"}, {"args", {{"n", 1}}}},
    });
    original.raw = json{{"nodes", original.nodes}};
    MutationDef mutation = StepMutation(
        "has_tag($rule, 'uni:marked')", "insert_before", "if", false,
        json::parse(
            R"([{"draw_cards": {"target": "@self", "count": 7}}])"));

    ConditionRegistry conditions;
    conditions.Register(
        "yes", [](EntityStore&, const json&, OpContext&) { return true; });

    std::string log;
    BehaviorGraph out;
    {
        CaptureLog capture;
        out = CompileMutations(original, {&mutation},
                               RuleOptions("base:r", {"uni:marked"}));
        log = capture.Text();
    }

    // INFO: an authored flow head is selectable by its declared verb; an
    //       inline `when` alone does not hide it.
    CHECK(log.find("matches no step") == std::string::npos);
    CHECK(log.find("only a nested branch step") == std::string::npos);
    CHECK(WalkInts(out, &conditions).tags == "7,1");
}

TEST_CASE("mutation compiler: an if with an empty fork is a flow head") {
    BehaviorGraph original;
    original.nodes = json::array({
        json{{"id", "gate"},
             {"cases", json::array({json{{"when", {{"yes", json::object()}}},
                                         {"next", "empty"}}})},
             {"else", "empty"}},
        json{{"id", "empty"}, {"branches", json::array()}},
    });
    original.raw = json{{"nodes", original.nodes}};
    MutationDef mutation = StepMutation(
        "has_tag($rule, 'uni:marked')", "insert_before", "if", false,
        json::parse(
            R"([{"draw_cards": {"target": "@self", "count": 7}}])"));

    ConditionRegistry conditions;
    conditions.Register(
        "yes", [](EntityStore&, const json&, OpContext&) { return true; });

    std::string log;
    BehaviorGraph out;
    {
        CaptureLog capture;
        out = CompileMutations(original, {&mutation},
                               RuleOptions("base:r", {"uni:marked"}));
        log = capture.Text();
    }

    // INFO: a flow whose branch happens to be an empty fork is an authored
    //       `if`, so it stays selectable by its declared verb.
    CHECK(log.find("matches no step") == std::string::npos);
    CHECK(FindNodeWithCount(out, 7) != nullptr);
    CHECK(WalkInts(out, &conditions).tags == "7");
}
