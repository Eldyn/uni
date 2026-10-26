#include <doctest/doctest.h>

#include <match/expr/ast.hpp>
#include <match/expr/checker.hpp>
#include <match/expr/diagnostic.hpp>
#include <match/expr/types.hpp>
#include <match/modload/rule_schema.hpp>
#include <match/modload/step_compiler.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdint>
#include <string>
#include <variant>

using nlohmann::json;
namespace modload = match::modload;
namespace expr = match::expr;

namespace {

modload::StepCompileResult Compile(const std::string& source) {
    return modload::CompileSteps(json::parse(source), modload::RuleSchema("play"),
                                 "rules/x.json", "/steps");
}

bool HasDiagnostic(const modload::StepCompileResult& result,
                   const std::string& pointer) {
    return std::any_of(result.diagnostics.begin(), result.diagnostics.end(),
                       [&pointer](const expr::Diagnostic& diagnostic) {
                           return diagnostic.pointer == pointer;
                       });
}

}  // namespace

TEST_CASE("step compiler: a flat step becomes one op node") {
    const modload::StepCompileResult result =
        Compile(R"([{"draw_cards": {"target": "@next", "count": 2}}])");
    REQUIRE(result.diagnostics.empty());
    REQUIRE(result.graph.nodes.size() == 1);
    CHECK(result.graph.nodes[0]["id"] == "s0");
    CHECK(result.graph.nodes[0]["op"] == "draw_cards");
    CHECK(result.graph.nodes[0]["args"]["target"]
          == json{{"$expression", "@next"}});
    CHECK(result.graph.nodes[0]["args"]["n"] == 2);
    CHECK_FALSE(result.graph.nodes[0]["args"].contains("count"));
    CHECK_FALSE(result.graph.nodes[0].contains("next"));

    const expr::Node& target = *result.graph.expressions.at("s0#arg.target");
    CHECK(target.kind == expr::NodeKind::kSelector);
    CHECK(target.text == "next");
}

TEST_CASE("step compiler: two steps chain in order") {
    const modload::StepCompileResult result = Compile(R"([
        {"reverse_direction": {}},
        {"advance_turn": {}}
    ])");
    REQUIRE(result.diagnostics.empty());
    REQUIRE(result.graph.nodes.size() == 2);
    CHECK(result.graph.nodes[0]["id"] == "s0");
    CHECK(result.graph.nodes[0]["next"] == "s1");
    CHECK(result.graph.nodes[1]["id"] == "s1");
    CHECK_FALSE(result.graph.nodes[1].contains("next"));
}

TEST_CASE("step compiler: canonical names map onto runtime names") {
    const modload::StepCompileResult result = Compile(
        R"([{"add_status": {"target": "@next", "status": "uni:draw_debt", "magnitude": 2}}])");
    REQUIRE(result.diagnostics.empty());
    CHECK(result.graph.nodes[0]["op"] == "apply_status");
    CHECK(result.graph.nodes[0]["args"]["status_kind"] == "uni:draw_debt");
    CHECK(result.graph.nodes[0]["args"]["magnitude"] == 2);
    CHECK_FALSE(result.graph.nodes[0]["args"].contains("status"));
}

TEST_CASE("step compiler: an int string becomes a checked expression") {
    const modload::StepCompileResult result = Compile(
        R"([{"draw_cards": {"target": "@next", "count": "@next.hand_size / 2"}}])");
    REQUIRE(result.diagnostics.empty());
    CHECK(result.graph.nodes[0]["args"]["n"]
          == json{{"$expression", "@next.hand_size / 2"}});

    const expr::Node& root = *result.graph.expressions.at("s0#arg.n");
    REQUIRE(root.kind == expr::NodeKind::kBinary);
    CHECK(root.text == "/");
    REQUIRE(root.children.size() == 2);
    CHECK(root.children[0]->kind == expr::NodeKind::kProperty);
    CHECK(root.children[0]->text == "hand_size");
    REQUIRE(root.children[0]->children.size() == 1);
    CHECK(root.children[0]->children[0]->kind == expr::NodeKind::kSelector);
    CHECK(root.children[0]->children[0]->text == "next");
    REQUIRE(root.children[1]->kind == expr::NodeKind::kLiteral);
    CHECK(std::get<int64_t>(root.children[1]->literal) == 2);
}

TEST_CASE("step compiler: any argument can use an explicit expression") {
    const modload::StepCompileResult result = Compile(R"([{"set_member": {
        "card": "@self", "slot": "color",
        "member": {"expression": "'uni:red'"}}}])");
    REQUIRE(result.diagnostics.empty());
    CHECK(result.graph.nodes[0]["args"]["member"]
          == json{{"$expression", "'uni:red'"}});
    REQUIRE(result.graph.expressions.contains("s0#arg.member"));
    const expr::Node& member = *result.graph.expressions.at("s0#arg.member");
    CHECK(member.kind == expr::NodeKind::kLiteral);
    CHECK(std::get<std::string>(member.literal) == "uni:red");
}

TEST_CASE("step compiler: a wrong expression type is a diagnostic") {
    const modload::StepCompileResult result = Compile(
        R"([{"draw_cards": {"target": "@next", "count": "true"}}])");
    REQUIRE_FALSE(result.diagnostics.empty());
    CHECK(result.diagnostics[0].pointer == "/steps/0/draw_cards/count");
    CHECK_FALSE(result.graph.expressions.contains("s0#arg.n"));
}

TEST_CASE("step compiler: an enum expression must yield an allowed token") {
    const modload::StepCompileResult numeric = Compile(
        R"([{"pass_hands": {"direction": {"expression": "42"}}}])");
    REQUIRE_FALSE(numeric.diagnostics.empty());
    CHECK(numeric.diagnostics[0].pointer == "/steps/0/pass_hands/direction");

    const modload::StepCompileResult unknown = Compile(
        R"([{"pass_hands": {"direction": {"expression": "'sideways'"}}}])");
    REQUIRE_FALSE(unknown.diagnostics.empty());
    CHECK(unknown.diagnostics[0].pointer == "/steps/0/pass_hands/direction");
    CHECK(unknown.diagnostics[0].message.find("allowed token")
          != std::string::npos);

    const modload::StepCompileResult allowed = Compile(
        R"([{"pass_hands": {"direction": {"expression": "'forward'"}}}])");
    REQUIRE(allowed.diagnostics.empty());
    CHECK(allowed.graph.nodes[0]["args"]["direction"]
          == json{{"$expression", "'forward'"}});
}

TEST_CASE("step compiler: a structural argument rejects an expression") {
    const modload::StepCompileResult result = Compile(
        R"([{"emit_event": {"event": "uni:x", "payload": {"expression": "1"}}}])");
    REQUIRE_FALSE(result.diagnostics.empty());
    CHECK(result.diagnostics[0].pointer == "/steps/0/emit_event/payload");
    CHECK(result.diagnostics[0].message.find("cannot take an expression")
          != std::string::npos);
}

TEST_CASE("step compiler: roll_table maps to the runtime op") {
    const modload::StepCompileResult result =
        Compile(R"([{"roll_table": {"table": "loot"}}])");
    REQUIRE(result.diagnostics.empty());
    REQUIRE(result.graph.nodes.size() == 1);
    CHECK(result.graph.nodes[0]["op"] == "roll_table");
    CHECK(result.graph.nodes[0]["args"]["table"] == "loot");
    CHECK_FALSE(result.graph.nodes[0]["args"].contains("into"));
}

TEST_CASE("step compiler: open_window copies a kind label") {
    const modload::StepCompileResult labelled = Compile(
        R"([{"open_window": {"responders": "@next", "kind": "reverse_deflection"}}])");
    REQUIRE(labelled.diagnostics.empty());
    CHECK(labelled.graph.nodes[0]["window"]["kind"] == "reverse_deflection");

    const modload::StepCompileResult bad = Compile(
        R"([{"open_window": {"responders": "@next", "kind": "Jump_In"}}])");
    REQUIRE(bad.diagnostics.size() == 1);
    CHECK(bad.diagnostics[0].pointer == "/steps/0/open_window/kind");
    CHECK_FALSE(bad.diagnostics[0].message.empty());
}

TEST_CASE("step compiler: emit_signal compiles a name and payload") {
    const modload::StepCompileResult result = Compile(
        R"([{"emit_signal": {"name": "dice_rolled", "payload": {"source": "dice_roll"}}}])");
    REQUIRE(result.diagnostics.empty());
    CHECK(result.graph.nodes[0]["op"] == "emit_signal");
    CHECK(result.graph.nodes[0]["args"]["name"] == "dice_rolled");
    CHECK(result.graph.nodes[0]["args"]["payload"]
          == json{{"source", "dice_roll"}});

    const modload::StepCompileResult bare =
        Compile(R"([{"emit_signal": {"name": "jump_in:no_jump"}}])");
    REQUIRE(bare.diagnostics.empty());
    CHECK_FALSE(bare.graph.nodes[0]["args"].contains("payload"));
}

TEST_CASE("step compiler: emit_signal rejects a missing or empty name") {
    const modload::StepCompileResult missing =
        Compile(R"([{"emit_signal": {"payload": {}}}])");
    REQUIRE(missing.diagnostics.size() == 1);
    CHECK(missing.diagnostics[0].pointer == "/steps/0/emit_signal/name");
    CHECK(missing.diagnostics[0].message.find("missing required argument")
          != std::string::npos);

    const modload::StepCompileResult empty =
        Compile(R"([{"emit_signal": {"name": ""}}])");
    REQUIRE(empty.diagnostics.size() == 1);
    CHECK(empty.diagnostics[0].pointer == "/steps/0/emit_signal/name");
    CHECK(empty.diagnostics[0].message
          == "step 'emit_signal' requires a non-empty 'name'");
}

TEST_CASE("step compiler: emit_signal payload must be an object") {
    const modload::StepCompileResult not_object = Compile(
        R"([{"emit_signal": {"name": "ping", "payload": "text"}}])");
    REQUIRE(not_object.diagnostics.size() == 1);
    CHECK(not_object.diagnostics[0].pointer
          == "/steps/0/emit_signal/payload");
    CHECK(not_object.diagnostics[0].message.find("wrong JSON type")
          != std::string::npos);

    const modload::StepCompileResult legacy = Compile(
        R"([{"emit_signal": {"name": "ping", "event": "uni:ping"}}])");
    REQUIRE(legacy.diagnostics.size() == 1);
    CHECK(legacy.diagnostics[0].pointer == "/steps/0/emit_signal/event");
    CHECK(legacy.diagnostics[0].message.find("unknown argument")
          != std::string::npos);
}

TEST_CASE("step compiler: end_match fixes the winner kind") {
    const modload::StepCompileResult result =
        Compile(R"([{"end_match": {"player": "@next"}}])");
    REQUIRE(result.diagnostics.empty());
    CHECK(result.graph.nodes[0]["op"] == "declare_winner");
    CHECK(result.graph.nodes[0]["args"]["kind"] == "normal");
    CHECK(result.graph.nodes[0]["args"]["player"]
          == json{{"$expression", "@next"}});
}

TEST_CASE("step compiler: the step budget is 64") {
    SUBCASE("exactly the budget compiles") {
        json steps = json::array();
        for (int i = 0; i < 64; ++i) {
            steps.push_back(json{{"advance_turn", json::object()}});
        }
        const modload::StepCompileResult result = modload::CompileSteps(
            steps, modload::RuleSchema("play"), "rules/x.json", "/steps");
        REQUIRE(result.diagnostics.empty());
        REQUIRE(result.graph.nodes.size() == 64);
        CHECK(result.graph.nodes[63]["id"] == "s63");
        CHECK_FALSE(result.graph.nodes[63].contains("next"));
    }

    SUBCASE("one step over the budget is rejected") {
        json steps = json::array();
        for (int i = 0; i < 65; ++i) {
            steps.push_back(json{{"advance_turn", json::object()}});
        }
        const modload::StepCompileResult result = modload::CompileSteps(
            steps, modload::RuleSchema("play"), "rules/x.json", "/steps");
        REQUIRE_FALSE(result.diagnostics.empty());
        CHECK(result.diagnostics[0].pointer == "/steps");
        CHECK(result.diagnostics[0].message.find("65") != std::string::npos);
        CHECK(result.diagnostics[0].message.find("64") != std::string::npos);
        CHECK(result.graph.nodes.empty());
    }
}

TEST_CASE("step compiler: nested steps count against the budget") {
    json then_steps = json::array();
    for (int i = 0; i < 64; ++i) {
        then_steps.push_back(json{{"advance_turn", json::object()}});
    }
    json steps = json::array();
    steps.push_back(json{{"if", json{{"then", then_steps}}}});
    const modload::StepCompileResult result = modload::CompileSteps(
        steps, modload::RuleSchema("play"), "rules/x.json", "/steps");
    REQUIRE_FALSE(result.diagnostics.empty());
    CHECK(result.diagnostics[0].pointer == "/steps");
    CHECK(result.diagnostics[0].message.find("65") != std::string::npos);
}

TEST_CASE("step compiler: nested steps report their real pointer") {
    const modload::StepCompileResult result = Compile(R"([{"if": {
        "then": [true],
        "else": [{"randomize": {"branches": [{"steps": [false]}]}}]}}])");
    CHECK(HasDiagnostic(result, "/steps/0/if/then/0"));
    CHECK(HasDiagnostic(result, "/steps/0/if/else/0/randomize/branches/0/steps/0"));
    CHECK(HasDiagnostic(result, "/steps/0/if"));
    CHECK_FALSE(HasDiagnostic(result, "/steps/1/if"));
}

TEST_CASE("step compiler: a branch list must be an array") {
    const modload::StepCompileResult result =
        Compile(R"([{"randomize": {"branches": 5}}])");
    CHECK(HasDiagnostic(result, "/steps/0/randomize/branches"));

    const modload::StepCompileResult missing_steps =
        Compile(R"([{"randomize": {"branches": [{"when": "true"}]}}])");
    CHECK(HasDiagnostic(missing_steps, "/steps/0/randomize/branches/0"));
}

TEST_CASE("step compiler: an unknown verb is a diagnostic") {
    const modload::StepCompileResult result = Compile(R"([{"bogus": {}}])");
    REQUIRE_FALSE(result.diagnostics.empty());
    CHECK(result.diagnostics[0].pointer == "/steps/0/bogus");
    CHECK(result.diagnostics[0].message.find("unknown step verb") != std::string::npos);
}

TEST_CASE("step compiler: a missing required argument is a diagnostic") {
    const modload::StepCompileResult result =
        Compile(R"([{"draw_cards": {"target": "@next"}}])");
    REQUIRE_FALSE(result.diagnostics.empty());
    CHECK(result.diagnostics[0].pointer == "/steps/0/draw_cards/count");
    CHECK(result.diagnostics[0].message.find("missing required argument")
          != std::string::npos);
}

TEST_CASE("step compiler: an unknown argument is a diagnostic") {
    const modload::StepCompileResult result =
        Compile(R"([{"advance_turn": {"x": 1}}])");
    REQUIRE_FALSE(result.diagnostics.empty());
    CHECK(result.diagnostics[0].pointer == "/steps/0/advance_turn/x");
    CHECK(result.diagnostics[0].message.find("unknown argument") != std::string::npos);
}

TEST_CASE("step compiler: an initial guard binds optional variables") {
    expr::Schema schema = modload::RuleSchema("play");
    schema.variables["bonus"] = expr::VariableInfo{expr::Type::kInt, true};
    const json steps = json::parse(
        R"([{"draw_cards": {"target": "@next", "count": "$bonus + 1"}}])");

    const modload::StepCompileResult unguarded = modload::CompileSteps(
        steps, schema, "rules/x.json", "/steps");
    REQUIRE_FALSE(unguarded.diagnostics.empty());
    CHECK(unguarded.diagnostics[0].pointer == "/steps/0/draw_cards/count");

    expr::GuardState initial;
    initial.bound.insert("bonus");
    const modload::StepCompileResult guarded = modload::CompileSteps(
        steps, schema, "rules/x.json", "/steps", initial);
    REQUIRE(guarded.diagnostics.empty());
    CHECK(guarded.graph.nodes[0]["args"]["n"]
          == json{{"$expression", "$bonus + 1"}});
    CHECK(guarded.graph.expressions.contains("s0#arg.n"));
}
