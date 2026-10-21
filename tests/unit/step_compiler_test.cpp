#include <doctest/doctest.h>

#include <match/modload/rule_schema.hpp>
#include <match/modload/step_compiler.hpp>

#include <nlohmann/json.hpp>

using nlohmann::json;
namespace modload = match::modload;

TEST_CASE("step compiler: a flat step becomes one op node") {
    const modload::StepCompileResult result = modload::CompileSteps(
        json::parse(R"([{"draw_cards": {"target": "@next", "count": 2}}])"),
        modload::RuleSchema("play"), "rules/x.json", "/steps");
    REQUIRE(result.diagnostics.empty());
    REQUIRE(result.graph.nodes.size() == 1);
    CHECK(result.graph.nodes[0]["id"] == "s0");
    CHECK(result.graph.nodes[0]["op"] == "draw_cards");
    CHECK(result.graph.nodes[0]["args"]["target"]
          == json{{"$expression", "@next"}});
    CHECK(result.graph.nodes[0]["args"]["n"] == 2);
    CHECK(result.graph.expressions.contains("s0#arg.target"));
    CHECK_FALSE(result.graph.nodes[0].contains("next"));
}

TEST_CASE("step compiler: two steps chain in order") {
    const modload::StepCompileResult result = modload::CompileSteps(
        json::parse(R"([
            {"reverse_direction": {}},
            {"advance_turn": {}}
        ])"),
        modload::RuleSchema("play"), "rules/x.json", "/steps");
    REQUIRE(result.diagnostics.empty());
    REQUIRE(result.graph.nodes.size() == 2);
    CHECK(result.graph.nodes[0]["id"] == "s0");
    CHECK(result.graph.nodes[0]["next"] == "s1");
    CHECK(result.graph.nodes[1]["id"] == "s1");
    CHECK_FALSE(result.graph.nodes[1].contains("next"));
}

TEST_CASE("step compiler: canonical names map onto runtime names") {
    const modload::StepCompileResult result = modload::CompileSteps(
        json::parse(R"([{"add_status": {"target": "@next", "status": "uni:draw_debt", "magnitude": 2}}])"),
        modload::RuleSchema("play"), "rules/x.json", "/steps");
    REQUIRE(result.diagnostics.empty());
    CHECK(result.graph.nodes[0]["op"] == "apply_status");
    CHECK(result.graph.nodes[0]["args"]["status_kind"] == "uni:draw_debt");
    CHECK(result.graph.nodes[0]["args"]["magnitude"] == 2);
}

TEST_CASE("step compiler: an int string becomes a checked expression") {
    const modload::StepCompileResult result = modload::CompileSteps(
        json::parse(R"([{"draw_cards": {"target": "@next", "count": "@next.hand_size / 2"}}])"),
        modload::RuleSchema("play"), "rules/x.json", "/steps");
    REQUIRE(result.diagnostics.empty());
    CHECK(result.graph.nodes[0]["args"]["n"] == json{{"$expression", "@next.hand_size / 2"}});
    CHECK(result.graph.expressions.contains("s0#arg.n"));
}

TEST_CASE("step compiler: any argument can use an explicit expression") {
    const modload::StepCompileResult result = modload::CompileSteps(
        json::parse(R"([{"set_member": {"card": "@self", "slot": "color",
            "member": {"expression": "'uni:red'"}}}])"),
        modload::RuleSchema("play"), "rules/x.json", "/steps");
    REQUIRE(result.diagnostics.empty());
    CHECK(result.graph.nodes[0]["args"]["member"]
          == json{{"$expression", "'uni:red'"}});
    CHECK(result.graph.expressions.contains("s0#arg.member"));
}

TEST_CASE("step compiler: a wrong expression type is a diagnostic") {
    const modload::StepCompileResult result = modload::CompileSteps(
        json::parse(R"([{"draw_cards": {"target": "@next", "count": "true"}}])"),
        modload::RuleSchema("play"), "rules/x.json", "/steps");
    REQUIRE_FALSE(result.diagnostics.empty());
    CHECK(result.diagnostics[0].pointer == "/steps/0/draw_cards/count");
}

TEST_CASE("step compiler: end_match fixes the winner kind") {
    const modload::StepCompileResult result = modload::CompileSteps(
        json::parse(R"([{"end_match": {"player": "@next"}}])"),
        modload::RuleSchema("play"), "rules/x.json", "/steps");
    REQUIRE(result.diagnostics.empty());
    CHECK(result.graph.nodes[0]["op"] == "declare_winner");
    CHECK(result.graph.nodes[0]["args"]["kind"] == "normal");
    CHECK(result.graph.nodes[0]["args"]["player"]
          == json{{"$expression", "@next"}});
}

TEST_CASE("step compiler: a rule over the step budget is rejected") {
    json steps = json::array();
    for (int i = 0; i < 65; ++i) steps.push_back(json{{"advance_turn", json::object()}});
    const modload::StepCompileResult result = modload::CompileSteps(
        steps, modload::RuleSchema("play"), "rules/x.json", "/steps");
    REQUIRE_FALSE(result.diagnostics.empty());
    CHECK(result.diagnostics[0].message.find("64") != std::string::npos);
}
