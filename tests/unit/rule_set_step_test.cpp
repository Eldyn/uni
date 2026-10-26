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
#include <iostream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include <unistd.h>

#include <nlohmann/json.hpp>

using nlohmann::json;
namespace modload = match::modload;

namespace {

/** @brief A card property declaration with the fields a set step needs. */
match::cardschema::PropertyDef CardProperty(std::string identifier,
                                            std::string type) {
    match::cardschema::PropertyDef def;
    def.identifier = std::move(identifier);
    def.scope = "card";
    def.type = std::move(type);
    return def;
}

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

/**
 * @brief One `set` node per source, chained by `next` in list order.
 *
 * The parsed assignment of each node is registered under its `set_key`, so the
 * graph is exactly what the step compiler produces.
 */
modload::BehaviorGraph SetSteps(const std::vector<std::string>& sources) {
    modload::BehaviorGraph graph;
    for (std::size_t index = 0; index < sources.size(); ++index) {
        const std::string id = "s" + std::to_string(index);
        json node = json{{"id", id}, {"set", sources[index]},
                         {"set_key", id + "#set"}};
        if (index + 1 < sources.size()) {
            node["next"] = "s" + std::to_string(index + 1);
        }
        graph.nodes.push_back(std::move(node));
        match::expr::AssignmentResult parsed =
            match::expr::ParseAssignment(sources[index]);
        REQUIRE(parsed.assignment.has_value());
        graph.assignments[id + "#set"] = std::make_shared<
            const match::expr::Assignment>(std::move(*parsed.assignment));
    }
    return graph;
}

/** @brief A rule world with a resolver and the `set`-graph helpers above. */
struct SetFixture {
    match::engine::testing::RuleWorld world;
    match::ecs::EventBus bus;
    match::ecs::BudgetLedger budgets;
    match::resolver::ConditionRegistry conditions;
    match::ops::OpRuntime runtime;
    match::resolver::Resolver resolver;

    SetFixture()
        : resolver(world.store, runtime, bus, budgets, conditions,
                   nlohmann::json::object()) {
        resolver.SetRegistries(&world.registries);
        // INFO: the active-colour bridge needs the attribute catalogue the
        //       assembler publishes; `uni:red` carries the `ruby` alias so the
        //       identifier/local/alias spellings are all exercised.
        world.content->match_property_attributes["uni:active_color"] =
            "uni:color";
        world.content->attribute_members["uni:color"] = {
            {"uni:red", "ruby", "red"},
            {"uni:blue", "", "blue"},
            {"uni:green", "", "green"},
            {"uni:yellow", "", "yellow"}};
    }

    void Declare(match::cardschema::PropertyDef def) {
        world.content->card_properties[def.identifier] = std::move(def);
    }

    void BindPlayed(match::ecs::Entity card) {
        world.frame.BindFact("played",
                             match::ops::EntityFactJson(card, "card"));
    }

    /** @brief Put `card` in ana's hand, so the event carries a target. */
    void HandCard(match::ecs::Entity card) {
        match::ecs::InZone* zone = world.store.Get<match::ecs::InZone>(card);
        REQUIRE(zone != nullptr);
        zone->zone =
            match::ecs::ZoneRef{match::ecs::ZoneKind::kHand, world.ana};
    }

    match::resolver::ResolveResult Run(const modload::BehaviorGraph& graph) {
        return resolver.Resolve(graph, "m", world.Selectors(), world.frame);
    }
};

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

TEST_CASE("set step: compiles to an assignment node") {
    const modload::ExprTypeMap card_properties{
        {"uni:stunned", match::expr::Type::kBool}};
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
    SetFixture fixture;
    fixture.Declare(CardProperty("uni:stunned", "boolean"));
    fixture.HandCard(fixture.world.card);
    fixture.BindPlayed(fixture.world.card);

    const match::resolver::ResolveResult result =
        fixture.Run(SetSteps({"$played.uni:stunned = true"}));
    REQUIRE(result.status == match::resolver::ResolveStatus::kComplete);
    const match::ecs::CardState* state =
        fixture.world.store.Get<match::ecs::CardState>(fixture.world.card);
    REQUIRE(state != nullptr);
    CHECK(state->properties.at("uni:stunned") == true);

    REQUIRE(result.events.size() == 1);
    const json& event = result.events[0];
    CHECK(event["type"] == "card_changed");
    const json& payload = event["payload"];
    CHECK(payload["card"] == match::ops::EntityWireJson(fixture.world.card));
    CHECK(payload["property"] == "uni:stunned");
    CHECK(payload["value"] == true);
    CHECK(payload["previous"] == false);
    CHECK(payload["visibility"] == "public");
    CHECK(payload["in_hand"] == true);
    CHECK(payload["target"] == match::ops::EntityWireJson(fixture.world.ana));
}

TEST_CASE("set step: an active colour write emits active_type_changed") {
    SetFixture fixture;
    fixture.BindPlayed(fixture.world.card);

    const match::resolver::ResolveResult result = fixture.Run(
        SetSteps({"@match.uni:active_color = $played.color"}));
    REQUIRE(result.status == match::resolver::ResolveStatus::kComplete);
    REQUIRE(result.events.size() == 1);
    CHECK(result.events[0]["type"] == "active_type_changed");
    // INFO: the wire keeps the legacy local token; the rule read translates
    //       it back to the member identifier.
    CHECK(result.events[0]["payload"]["color"] == "red");
    CHECK(result.events[0]["payload"]["previous_color"] == "");
    CHECK(fixture.world.store.Get<match::ecs::ActiveTypeReq>(fixture.world.match)
              ->type
          == std::optional<std::string>("red"));
}

TEST_CASE("rule set step: a member answer stores the legacy token") {
    SetFixture fixture;
    fixture.world.frame.BindFact("pick", json("red"));

    const match::resolver::ResolveResult result =
        fixture.Run(SetSteps({"@match.uni:active_color = $pick"}));
    REQUIRE(result.status == match::resolver::ResolveStatus::kComplete);
    REQUIRE(result.events.size() == 1);
    CHECK(result.events[0]["type"] == "active_type_changed");
    CHECK(result.events[0]["payload"]["color"] == "red");
    CHECK(fixture.world.store.Get<match::ecs::ActiveTypeReq>(fixture.world.match)
              ->type
          == std::optional<std::string>("red"));

    // INFO: the canonical read exposes the member identifier, the domain the
    //       shared legality rule compares against.
    match::engine::RuleContext context(fixture.world.Deps());
    const auto written = context.ReadProperty(
        match::expr::EntityRef{match::expr::Type::kMatch, 0},
        "uni:active_color");
    REQUIRE(written.has_value());
    CHECK(std::get<std::set<std::string>>(*written)
          == std::set<std::string>{"uni:red"});
}

TEST_CASE("rule set step: a member answer accepts identifier, local and alias") {
    for (const std::string& answer : {"uni:red", "red", "ruby"}) {
        CAPTURE(answer);
        SetFixture fixture;
        fixture.world.frame.BindFact("pick", json(answer));

        const match::resolver::ResolveResult result =
            fixture.Run(SetSteps({"@match.uni:active_color = $pick"}));
        REQUIRE(result.status == match::resolver::ResolveStatus::kComplete);
        REQUIRE(result.events.size() == 1);
        CHECK(result.events[0]["payload"]["color"] == "red");
        CHECK(fixture.world.store
                  .Get<match::ecs::ActiveTypeReq>(fixture.world.match)
                  ->type
              == std::optional<std::string>("red"));
    }
}

TEST_CASE("rule set step: an unknown member answer refuses the write") {
    SetFixture fixture;
    fixture.world.frame.BindFact("pick", json("purple"));

    LogCapture log;
    const match::resolver::ResolveResult result =
        fixture.Run(SetSteps({"@match.uni:active_color = $pick"}));
    REQUIRE(result.status == match::resolver::ResolveStatus::kComplete);
    CHECK(result.events.empty());
    // INFO: no default and no write; the step is skipped with a mod warning.
    CHECK(fixture.world.store.Get<match::ecs::ActiveTypeReq>(
              fixture.world.match)
          == nullptr);
    CHECK(log.Text().find("WARN") != std::string::npos);
}

TEST_CASE("set step: re-setting the current value emits nothing") {
    SetFixture fixture;
    fixture.Declare(CardProperty("uni:stunned", "boolean"));
    fixture.BindPlayed(fixture.world.card);

    const match::resolver::ResolveResult result = fixture.Run(SetSteps({
        "$played.uni:stunned = true", "$played.uni:stunned = true"}));
    REQUIRE(result.status == match::resolver::ResolveStatus::kComplete);
    REQUIRE(result.events.size() == 1);
    const match::ecs::CardState* state =
        fixture.world.store.Get<match::ecs::CardState>(fixture.world.card);
    REQUIRE(state != nullptr);
    CHECK(state->properties.at("uni:stunned") == true);
}

TEST_CASE("set step: a skipped empty selector still routes to next") {
    SetFixture fixture;
    fixture.Declare(CardProperty("uni:stunned", "boolean"));
    fixture.Declare(CardProperty("uni:charges", "int"));
    fixture.BindPlayed(fixture.world.card);

    const match::resolver::ResolveResult result = fixture.Run(SetSteps(
        {"@target.uni:stunned = true", "$played.uni:charges = 4"}));
    REQUIRE(result.status == match::resolver::ResolveStatus::kComplete);
    REQUIRE(result.events.size() == 1);
    CHECK(result.events[0]["payload"]["property"] == "uni:charges");
    const match::ecs::CardState* state =
        fixture.world.store.Get<match::ecs::CardState>(fixture.world.card);
    REQUIRE(state != nullptr);
    CHECK(state->properties.at("uni:charges") == 4);
    CHECK_FALSE(state->properties.contains("uni:stunned"));
}

TEST_CASE("set step: an unknown property is skipped and routes to next") {
    SetFixture fixture;
    fixture.Declare(CardProperty("uni:charges", "int"));
    fixture.BindPlayed(fixture.world.card);

    const match::resolver::ResolveResult result = fixture.Run(SetSteps(
        {"$played.uni:missing = 1", "$played.uni:charges = 2"}));
    REQUIRE(result.status == match::resolver::ResolveStatus::kComplete);
    REQUIRE(result.events.size() == 1);
    CHECK(result.events[0]["payload"]["property"] == "uni:charges");
    const match::ecs::CardState* state =
        fixture.world.store.Get<match::ecs::CardState>(fixture.world.card);
    REQUIRE(state != nullptr);
    CHECK(state->properties.at("uni:charges") == 2);
}

TEST_CASE("set step: a write to a dead card is skipped") {
    SetFixture fixture;
    fixture.Declare(CardProperty("uni:stunned", "boolean"));
    fixture.BindPlayed(fixture.world.card);
    fixture.world.store.Destroy(fixture.world.card);

    const match::resolver::ResolveResult result =
        fixture.Run(SetSteps({"$played.uni:stunned = true"}));
    REQUIRE(result.status == match::resolver::ResolveStatus::kComplete);
    CHECK(result.events.empty());
}

TEST_CASE("set step: a partial multi-card write keeps the recorded change") {
    SetFixture fixture;
    fixture.Declare(CardProperty("uni:stunned", "boolean"));
    // ana's hand already holds hand_card; append a second card and kill it, so
    // the write to hand_card commits before the write to the dead card fails.
    match::ecs::Hand* hand =
        fixture.world.store.Get<match::ecs::Hand>(fixture.world.ana);
    REQUIRE(hand != nullptr);
    hand->cards.push_back(fixture.world.card);
    fixture.world.store.Destroy(fixture.world.card);

    const match::resolver::ResolveResult result =
        fixture.Run(SetSteps({"@self.hand.uni:stunned = true"}));
    REQUIRE(result.status == match::resolver::ResolveStatus::kComplete);
    REQUIRE(result.events.size() == 1);
    CHECK(result.events[0]["payload"]["card"]
          == match::ops::EntityWireJson(fixture.world.hand_card));
    CHECK(result.events[0]["payload"]["property"] == "uni:stunned");
    const match::ecs::CardState* state =
        fixture.world.store.Get<match::ecs::CardState>(fixture.world.hand_card);
    REQUIRE(state != nullptr);
    CHECK(state->properties.at("uni:stunned") == true);
}

TEST_CASE("set step: a math error is a mod error") {
    SetFixture fixture;
    fixture.Declare(CardProperty("uni:charges", "int"));
    fixture.BindPlayed(fixture.world.card);

    LogCapture log;
    const match::resolver::ResolveResult result =
        fixture.Run(SetSteps({"$played.uni:charges = 1 / 0"}));
    REQUIRE(result.status == match::resolver::ResolveStatus::kComplete);
    CHECK(result.events.empty());
    CHECK(log.Text().find("ERROR") != std::string::npos);
    CHECK(log.Text().find("division_by_zero") != std::string::npos);
    CHECK(log.Text().find("mod 'm'") != std::string::npos);
    CHECK(log.Text().find("set 's0'") != std::string::npos);
    CHECK(log.Text().find("WARN") == std::string::npos);
}

TEST_CASE("set step: an empty selector skip stays a warning") {
    SetFixture fixture;
    fixture.Declare(CardProperty("uni:stunned", "boolean"));
    fixture.BindPlayed(fixture.world.card);

    LogCapture log;
    const match::resolver::ResolveResult result =
        fixture.Run(SetSteps({"@target.uni:stunned = true"}));
    REQUIRE(result.status == match::resolver::ResolveStatus::kComplete);
    CHECK(result.events.empty());
    CHECK(log.Text().find("WARN") != std::string::npos);
    CHECK(log.Text().find("empty_selector") != std::string::npos);
    CHECK(log.Text().find("ERROR") == std::string::npos);
}

TEST_CASE("set step: a write clamps through the declared range") {
    SetFixture fixture;
    match::cardschema::PropertyDef charges = CardProperty("uni:charges", "int");
    charges.range = match::cardschema::PropertyRange::Integer(0, 5);
    fixture.Declare(charges);
    fixture.BindPlayed(fixture.world.card);

    const match::resolver::ResolveResult result =
        fixture.Run(SetSteps({"$played.uni:charges = 15"}));
    REQUIRE(result.status == match::resolver::ResolveStatus::kComplete);
    REQUIRE(result.events.size() == 1);
    CHECK(result.events[0]["payload"]["value"] == 5);
    CHECK(result.events[0]["payload"]["previous"] == 0);
    const match::ecs::CardState* state =
        fixture.world.store.Get<match::ecs::CardState>(fixture.world.card);
    REQUIRE(state != nullptr);
    CHECK(state->properties.at("uni:charges") == 5);
}

TEST_CASE("set step: the chain follows next in order") {
    SetFixture fixture;
    fixture.Declare(CardProperty("uni:stunned", "boolean"));
    fixture.Declare(CardProperty("uni:charges", "int"));
    fixture.BindPlayed(fixture.world.card);

    const match::resolver::ResolveResult result = fixture.Run(SetSteps({
        "$played.uni:stunned = true", "$played.uni:charges = 2"}));
    REQUIRE(result.status == match::resolver::ResolveStatus::kComplete);
    CHECK(result.terminal_node == "s1");
    REQUIRE(result.events.size() == 2);
    CHECK(result.events[0]["payload"]["property"] == "uni:stunned");
    CHECK(result.events[1]["payload"]["property"] == "uni:charges");
    const match::ecs::CardState* state =
        fixture.world.store.Get<match::ecs::CardState>(fixture.world.card);
    REQUIRE(state != nullptr);
    CHECK(state->properties.at("uni:stunned") == true);
    CHECK(state->properties.at("uni:charges") == 2);
}

TEST_CASE("set step: a node without a parsed assignment is a mod error") {
    SetFixture fixture;
    fixture.Declare(CardProperty("uni:stunned", "boolean"));
    fixture.BindPlayed(fixture.world.card);

    modload::BehaviorGraph graph;
    graph.nodes = json::array({
        {{"id", "s0"}, {"set", "$played.uni:stunned = true"}}});
    LogCapture log;
    const match::resolver::ResolveResult result = fixture.Run(graph);
    CHECK(log.Text().find("no parsed assignment") != std::string::npos);
    REQUIRE(result.status == match::resolver::ResolveStatus::kError);
    CHECK(result.error.find("s0") != std::string::npos);
    CHECK(result.error.find("no parsed assignment") != std::string::npos);
}

TEST_CASE("set step: a canonical rule loads, validates and resolves") {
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
    CHECK(rule.hooks[0].graph.assignments.contains("s0#set"));
    CHECK(modload::SemanticValidator(RuleSchemaDir())
              .ValidateMod(loaded.mods[0])
              .empty());

    SetFixture fixture;
    for (const match::cardschema::PropertyDef& property :
         loaded.mods[0].card_schema.properties) {
        fixture.Declare(property);
    }
    fixture.BindPlayed(fixture.world.card);
    const match::resolver::ResolveResult result =
        fixture.Run(rule.hooks[0].graph);
    REQUIRE(result.status == match::resolver::ResolveStatus::kComplete);
    const match::ecs::CardState* state =
        fixture.world.store.Get<match::ecs::CardState>(fixture.world.card);
    REQUIRE(state != nullptr);
    CHECK(state->properties.at("phase3a:stunned") == true);
    REQUIRE(result.events.size() == 1);
    CHECK(result.events[0]["payload"]["property"] == "phase3a:stunned");
}

TEST_CASE("set step: a hand-written node needs its parsed assignment") {
    const std::filesystem::path root =
        std::filesystem::temp_directory_path()
        / ("uni_rule_set_key_" + std::to_string(::getpid()));
    std::filesystem::remove_all(root);
    for (const std::string& id : {"nokey", "badkey"}) {
        std::filesystem::create_directories(root / id / "rules");
        std::ofstream manifest(root / id / "mod.json");
        manifest << R"({"id":")" << id
                 << R"(","name":"p","version":"1","api":"1"})";
    }
    {
        std::ofstream rule(root / "nokey" / "rules" / "legacy.json");
        rule << R"({"id":"legacy","hooks":[{"on":"draw","nodes":[
            {"id":"s0","set":"$event = 'x'"}]}]})";
        std::ofstream bad(root / "badkey" / "rules" / "legacy.json");
        bad << R"({"id":"legacy","hooks":[{"on":"draw","nodes":[
            {"id":"s0","set":"$event = 'y'","set_key":"s0#set"}]}]})";
    }
    const modload::LoadResult loaded =
        modload::ScanModsDirectory(root.string());
    std::filesystem::remove_all(root);
    REQUIRE(loaded.ok());
    REQUIRE(loaded.mods.size() == 2);

    const auto messages = [](const modload::LoadedMod& mod) {
        std::string joined;
        for (const modload::LoadError& error :
             modload::SemanticValidator(RuleSchemaDir()).ValidateMod(mod)) {
            joined += error.message + "\n";
        }
        return joined;
    };
    const auto find = [&loaded](const std::string& id)
        -> const modload::LoadedMod& {
        for (const modload::LoadedMod& mod : loaded.mods) {
            if (mod.manifest.id == id) return mod;
        }
        FAIL("mod not found: " << id);
        return loaded.mods.front();
    };
    CHECK(messages(find("nokey")).find("requires a string 'set_key'")
          != std::string::npos);
    CHECK(messages(find("badkey")).find("unknown assignment")
          != std::string::npos);
}

TEST_CASE("set step: an unguarded optional variable is rejected") {
    const modload::StepCompileResult result = modload::CompileSteps(
        json::parse(R"([{"set": "$player.hand_size = 1"}])"),
        modload::RuleSchema("win_check"), "rules/x.json", "/steps");
    REQUIRE(result.diagnostics.size() == 1);
    CHECK(result.diagnostics[0].pointer == "/steps/0/set");
    CHECK(result.diagnostics[0].message.find("$player")
          != std::string::npos);
    CHECK(result.diagnostics[0].message.find("may be unbound")
          != std::string::npos);
}
