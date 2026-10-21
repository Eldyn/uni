#include <doctest/doctest.h>

#include "rule_test_support.hpp"

#include <match/engine/rule_context.hpp>
#include <match/expr/parser.hpp>
#include <match/modload/mod_loader.hpp>
#include <match/modload/rule_schema.hpp>
#include <match/modload/semantic_validator.hpp>
#include <match/modload/step_compiler.hpp>
#include <match/resolver.hpp>

#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>

#include <unistd.h>

#include <nlohmann/json.hpp>

using nlohmann::json;
namespace modload = match::modload;

TEST_CASE("set step: compiles to an assignment node") {
    const modload::ExprTypeMap card_properties{{"uni:stunned", match::expr::Type::kBool}};
    const modload::StepCompileResult result = modload::CompileSteps(
        json::parse(R"([{"set": "$played.uni:stunned = true"}])"),
        modload::RuleSchema("play", {}, card_properties), "rules/x.json",
        "/steps");
    REQUIRE(result.diagnostics.empty());
    REQUIRE(result.graph.nodes.size() == 1);
    CHECK(result.graph.nodes[0]["set"] == "$played.uni:stunned = true");
    CHECK(result.graph.nodes[0]["set_key"] == "s0#set");
    CHECK(result.graph.assignments.contains("s0#set"));
}

TEST_CASE("set step: writes a card property and emits card_changed") {
    match::engine::testing::RuleWorld world;
    match::cardschema::PropertyDef def;
    def.identifier = "uni:stunned";
    def.scope = "card";
    def.type = "boolean";
    world.content->card_properties["uni:stunned"] = def;
    world.frame.BindFact("played", match::ops::EntityFactJson(world.card, "card"));

    modload::BehaviorGraph graph;
    graph.nodes = nlohmann::json::array({
        {{"id", "s0"}, {"set", "$played.uni:stunned = true"},
         {"set_key", "s0#set"}}});
    auto parsed = match::expr::ParseAssignment("$played.uni:stunned = true");
    REQUIRE(parsed.assignment.has_value());
    graph.assignments["s0#set"] = std::make_shared<
        const match::expr::Assignment>(std::move(*parsed.assignment));

    match::ecs::EventBus bus;
    match::ecs::BudgetLedger budgets;
    match::resolver::ConditionRegistry conditions;
    match::ops::OpRuntime runtime;
    match::resolver::Resolver resolver(world.store, runtime, bus, budgets,
                                       conditions, nlohmann::json::object());
    resolver.SetRegistries(&world.registries);
    const match::resolver::ResolveResult result =
        resolver.Resolve(graph, "m", world.Selectors(), world.frame);
    REQUIRE(result.status == match::resolver::ResolveStatus::kComplete);
    const match::ecs::CardState* state =
        world.store.Get<match::ecs::CardState>(world.card);
    REQUIRE(state != nullptr);
    CHECK(state->properties.at("uni:stunned") == true);
    REQUIRE(result.events.size() == 1);
    CHECK(result.events[0]["type"] == "card_changed");
    CHECK(result.events[0]["payload"]["card"].contains("index"));
    CHECK_FALSE(result.events[0]["payload"]["card"].contains("kind"));
}

TEST_CASE("set step: an active colour write emits active_type_changed") {
    match::engine::testing::RuleWorld world;
    world.frame.BindFact("played", match::ops::EntityFactJson(world.card, "card"));

    modload::BehaviorGraph graph;
    graph.nodes = nlohmann::json::array({
        {{"id", "s0"}, {"set", "@match.uni:active_color = $played.color"},
         {"set_key", "s0#set"}}});
    auto parsed =
        match::expr::ParseAssignment("@match.uni:active_color = $played.color");
    REQUIRE(parsed.assignment.has_value());
    graph.assignments["s0#set"] = std::make_shared<
        const match::expr::Assignment>(std::move(*parsed.assignment));

    match::ecs::EventBus bus;
    match::ecs::BudgetLedger budgets;
    match::resolver::ConditionRegistry conditions;
    match::ops::OpRuntime runtime;
    match::resolver::Resolver resolver(world.store, runtime, bus, budgets,
                                       conditions, nlohmann::json::object());
    resolver.SetRegistries(&world.registries);
    const match::resolver::ResolveResult result =
        resolver.Resolve(graph, "m", world.Selectors(), world.frame);
    REQUIRE(result.status == match::resolver::ResolveStatus::kComplete);
    REQUIRE(result.events.size() == 1);
    CHECK(result.events[0]["type"] == "active_type_changed");
    CHECK(result.events[0]["payload"]["color"] == "uni:red");
    CHECK(result.events[0]["payload"]["previous_color"] == "");
    CHECK(world.store.Get<match::ecs::ActiveTypeReq>(world.match)->type
          == std::optional<std::string>("uni:red"));
}

namespace {

std::string RuleSchemaDir() {
    std::filesystem::path path(__FILE__);
    while (!path.empty()) {
        std::error_code error;
        const std::filesystem::path candidate = path / "contract" / "schemas";
        if (std::filesystem::is_directory(candidate, error)) {
            return candidate.string();
        }
        const std::filesystem::path parent = path.parent_path();
        if (parent == path) break;
        path = parent;
    }
    return {};
}

}  // namespace

TEST_CASE("set step: a canonical rule sets a declared card property") {
    const std::filesystem::path root =
        std::filesystem::temp_directory_path()
        / ("uni_rule_set_" + std::to_string(::getpid()));
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root / "phase3a" / "properties");
    std::filesystem::create_directories(root / "phase3a" / "rules");
    {
        std::ofstream manifest(root / "phase3a" / "mod.json");
        manifest << R"({"id":"phase3a","name":"p","version":"1","api":"1"})";
        std::ofstream property(root / "phase3a" / "properties" / "stunned.json");
        property << R"({"format_version":"1.0.0","property":{
            "identifier":"phase3a:stunned","scope":"card","type":"boolean",
            "default":false}})";
        std::ofstream rule(root / "phase3a" / "rules" / "stun.json");
        rule << R"({"id":"stun","event":"after:play",
            "steps":[{"set":"$played.phase3a:stunned = true"}]})";
    }
    const modload::LoadResult loaded =
        modload::ScanModsDirectory(root.string());
    std::filesystem::remove_all(root);
    REQUIRE(loaded.ok());
    REQUIRE(loaded.mods.size() == 1);
    REQUIRE(loaded.mods[0].rules.size() == 1);
    const modload::RuleDef& rule = loaded.mods[0].rules[0];
    REQUIRE(rule.hooks.size() == 1);
    REQUIRE(rule.hooks[0].graph.nodes.size() == 1);
    CHECK(rule.hooks[0].graph.nodes[0].contains("set"));
    CHECK(modload::SemanticValidator(RuleSchemaDir())
              .ValidateMod(loaded.mods[0])
              .empty());
}

TEST_CASE("set step: an unguarded optional variable is rejected") {
    const modload::StepCompileResult result = modload::CompileSteps(
        json::parse(R"([{"set": "$player.hand_size = 1"}])"),
        modload::RuleSchema("win_check"), "rules/x.json", "/steps");
    REQUIRE_FALSE(result.diagnostics.empty());
}
