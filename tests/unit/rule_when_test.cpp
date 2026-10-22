#include <doctest/doctest.h>

#include <match/ecs/components.hpp>
#include <match/engine/match_assembler.hpp>
#include <match/engine/match_instance.hpp>
#include <match/engine/mutation_compiler.hpp>
#include <match/expr/condition.hpp>
#include <match/expr/parser.hpp>
#include <match/modload/legacy_rule_adapter.hpp>
#include <match/modload/mod_loader.hpp>
#include <match/modload/semantic_validator.hpp>

#include <nlohmann/json.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <unistd.h>

namespace fs = std::filesystem;
namespace ecs = match::ecs;
namespace modload = match::modload;
using nlohmann::json;

namespace {

struct TempMods {
    fs::path root;
    TempMods() {
        static int counter = 0;
        root = fs::temp_directory_path()
             / ("uni_rule_when_" + std::to_string(::getpid()) + "_"
                + std::to_string(counter++));
        fs::remove_all(root);
        fs::create_directories(root);
    }
    ~TempMods() { fs::remove_all(root); }
    void Write(const std::string& path, const std::string& text) const {
        const fs::path file = root / path;
        fs::create_directories(file.parent_path());
        std::ofstream out(file);
        out << text;
    }
};

fs::path ProjectRoot() {
    fs::path path(__FILE__);
    while (!path.empty()) {
        std::error_code error;
        if (fs::is_directory(path / "contract" / "schemas", error)) return path;
        const fs::path parent = path.parent_path();
        if (parent == path) break;
        path = parent;
    }
    return {};
}

std::string SchemaDir() {
    const fs::path root = ProjectRoot();
    return (root / "contract" / "schemas").string();
}

std::string Manifest() {
    return R"({"id":"phase3a","name":"p","version":"1","api":"1"})";
}

std::shared_ptr<const match::expr::Node> ParseAst(const std::string& source) {
    match::expr::ParseResult parsed = match::expr::ParseExpression(source);
    REQUIRE_FALSE(parsed.error.has_value());
    REQUIRE(parsed.root != nullptr);
    return std::shared_ptr<const match::expr::Node>(std::move(parsed.root));
}

/** @brief The three group forms as separate canonical rules of one mod. */
void WriteGroupRuleMod(const TempMods& root) {
    root.Write("canon/mod.json",
               R"({"id":"canon","name":"C","version":"1.0.0","api":"1"})");
    root.Write("canon/rules/all.json", R"({
        "id": "group_all", "event": "after:play",
        "when": {"all_of": ["$event == 'after:play'",
                            "$player.hand_size >= 0"]},
        "steps": [{"draw_cards": {"target": "@self", "count": 1}}]})");
    root.Write("canon/rules/any.json", R"({
        "id": "group_any", "event": "after:play",
        "when": {"any_of": ["$event == 'before:play'",
                            "$event == 'after:play'"]},
        "steps": [{"draw_cards": {"target": "@self", "count": 1}}]})");
    root.Write("canon/rules/none.json", R"({
        "id": "group_none", "event": "after:play",
        "when": {"none_of": ["$event == 'after:play'"]},
        "steps": [{"draw_cards": {"target": "@self", "count": 1}}]})");
}

/** @brief Two canonical `after:play` rules whose guards are decided by `$event`. */
void WriteDispatchRuleMod(const TempMods& root) {
    root.Write("canon/mod.json",
               R"({"id":"canon","name":"C","version":"1.0.0","api":"1"})");
    root.Write("canon/rules/match.json", R"({
        "id": "event_match", "event": "after:play",
        "when": {"all_of": ["$event == 'after:play'",
                            "$event == 'after:play'"]},
        "steps": [{"advance_turn": {}}]})");
    root.Write("canon/rules/miss.json", R"({
        "id": "event_miss", "event": "after:play",
        "when": "$event == 'before:play'",
        "steps": [{"advance_turn": {}}]})");
}

const modload::RuleDef* FindRule(const modload::LoadedMod& mod,
                                 const std::string& id) {
    for (const modload::RuleDef& rule : mod.rules) {
        if (rule.id == id) return &rule;
    }
    return nullptr;
}

const modload::LoadError* FindError(const modload::LoadResult& result,
                                    const std::string& check) {
    for (const modload::LoadError& error : result.errors) {
        if (error.check == check) return &error;
    }
    return nullptr;
}

match::engine::MatchAssemblyOptions Players(int count, int cards) {
    match::engine::MatchAssemblyOptions options;
    options.starting_cards = cards;
    options.seed = 7;
    for (int i = 0; i < count; ++i) {
        match::engine::MatchPlayerSpec spec;
        spec.username = "player" + std::to_string(i);
        options.players.push_back(spec);
    }
    return options;
}

/** @brief The shipped `uni` mod, loaded from the repository's mods/ root. */
modload::LoadedMod LoadShippedUni() {
    const modload::LoadResult loaded =
        modload::ScanModsDirectory((ProjectRoot() / "mods").string());
    REQUIRE(loaded.ok());
    for (const modload::LoadedMod& mod : loaded.mods) {
        if (mod.manifest.id == "uni") return mod;
    }
    REQUIRE(false);
    return {};
}

const modload::DeckDef* FindDeck(const modload::LoadedMod& mod,
                                 const std::string& deck_id) {
    for (const modload::DeckDef& deck : mod.decks) {
        if (deck.deck_id == deck_id) return &deck;
    }
    return nullptr;
}

}  // namespace

TEST_CASE("rule adapter: canonical event and when normalize") {
    std::vector<modload::LoadError> errors;
    const json entry = json::parse(R"({
        "id": "draw_two", "event": "after:play",
        "when": "$played.kind == 'uni:draw2'",
        "steps": [{"draw_cards": {"target": "@next", "count": 2}}]})");
    const std::vector<modload::AdaptedRuleEntry> adapted =
        modload::AdaptRuleEntry(entry, "draw_two", "/rules/draw_two.json", errors);
    REQUIRE(errors.empty());
    REQUIRE(adapted.size() == 1);
    CHECK(adapted[0].canonical);
    CHECK(adapted[0].event == "after:play");
    CHECK(adapted[0].when.has_value());
}

TEST_CASE("rule adapter: a bare canonical event is rejected") {
    std::vector<modload::LoadError> errors;
    const json entry = json::parse(R"({"id": "x", "event": "play", "steps": []})");
    CHECK(modload::AdaptRuleEntry(entry, "x", "/rules/x.json", errors).empty());
    REQUIRE(errors.size() == 1);
    CHECK(errors[0].check == "hook.name");
}

TEST_CASE("rule adapter: legacy hooks keep phase and where") {
    std::vector<modload::LoadError> errors;
    const json entry = json::parse(R"({
        "id": "legacy", "hooks": [{"on": "draw", "phase": "after",
        "where": {"draw_cause": {"is": "effect"}},
        "nodes": [{"id": "n1", "op": "advance_turn"}]}]})");
    const std::vector<modload::AdaptedRuleEntry> adapted =
        modload::AdaptRuleEntry(entry, "legacy", "/rules/legacy.json", errors);
    REQUIRE(errors.empty());
    REQUIRE(adapted.size() == 1);
    CHECK_FALSE(adapted[0].canonical);
    CHECK(adapted[0].event == "draw");
    CHECK(adapted[0].phase == "after");
    CHECK(adapted[0].where.has_value());
}

TEST_CASE("rule adapter: a canonical entry rejects stray legacy keys") {
    std::vector<modload::LoadError> errors;
    const json entry = json::parse(R"({
        "id": "mixed", "event": "after:play", "when": "true",
        "where": {"draw_cause": {"is": "effect"}},
        "steps": []})");
    CHECK(modload::AdaptRuleEntry(entry, "mixed", "/rules/mixed.json", errors)
              .empty());
    REQUIRE(errors.size() == 1);
    CHECK(errors[0].check == "rules.shape");
    CHECK(errors[0].message.find("where") != std::string::npos);
}

TEST_CASE("rule loader: a canonical rule loads and validates") {
    TempMods root;
    root.Write("phase3a/mod.json", Manifest());
    root.Write("phase3a/properties/stunned.json", R"({
        "format_version": "1.0.0",
        "property": {"identifier": "phase3a:stunned", "scope": "card",
                     "type": "boolean", "default": false}})");
    root.Write("phase3a/rules/draw_two.json", R"({
        "id": "draw_two", "event": "after:play",
        "when": "$played.kind == 'uni:draw2' && $played.phase3a:stunned == false",
        "steps": [
          {"draw_cards": {"target": "@next", "count": "@next.hand_size / 2"}}]})");
    const modload::LoadResult loaded = modload::ScanModsDirectory(root.root.string());
    REQUIRE(loaded.ok());
    REQUIRE(loaded.mods.size() == 1);
    REQUIRE(loaded.mods[0].rules.size() == 1);
    const modload::RuleDef& rule = loaded.mods[0].rules[0];
    CHECK(rule.rule_id == "phase3a:draw_two");
    CHECK(rule.raw.is_object());
    REQUIRE(rule.hooks.size() == 1);
    CHECK(rule.hooks[0].hook == "after:play");
    CHECK(rule.hooks[0].when.has_value());
    REQUIRE(rule.hooks[0].graph.nodes.size() == 1);
    CHECK(rule.hooks[0].graph.nodes[0]["op"] == "draw_cards");
    CHECK(rule.hooks[0].graph.nodes[0]["args"]["n"]
          == json{{"$expression", "@next.hand_size / 2"}});
    const auto errors =
        modload::SemanticValidator(SchemaDir()).ValidateMod(loaded.mods[0]);
    CHECK(errors.empty());
}

TEST_CASE("rule loader: a when guard binds optional variables for its steps") {
    TempMods root;
    root.Write("phase3a/mod.json", Manifest());
    root.Write("phase3a/rules/guarded.json", R"json({
        "id": "guarded", "event": "before:win_check",
        "when": "defined($player)",
        "steps": [{"draw_cards": {"target": "@self",
                                  "count": "$player.hand_size"}}]})json");
    const modload::LoadResult loaded = modload::ScanModsDirectory(root.root.string());
    REQUIRE(loaded.ok());
    REQUIRE(loaded.mods.size() == 1);
    const modload::RuleDef* rule = FindRule(loaded.mods[0], "guarded");
    REQUIRE(rule != nullptr);
    REQUIRE(rule->hooks.size() == 1);
    const modload::BehaviorGraph& graph = rule->hooks[0].graph;
    REQUIRE(graph.expressions.contains("s0#arg.n"));
    CHECK(match::expr::DebugString(*graph.expressions.at("s0#arg.n"))
          == "(prop $player hand_size)");
    const auto errors =
        modload::SemanticValidator(SchemaDir()).ValidateMod(loaded.mods[0]);
    CHECK(errors.empty());
}

TEST_CASE("rule loader: the three group when forms load and validate") {
    TempMods root;
    WriteGroupRuleMod(root);
    const modload::LoadResult loaded = modload::ScanModsDirectory(root.root.string());
    REQUIRE(loaded.ok());
    REQUIRE(loaded.mods.size() == 1);
    CHECK(loaded.mods[0].rules.size() == 3);

    const modload::RuleDef* all = FindRule(loaded.mods[0], "group_all");
    const modload::RuleDef* any = FindRule(loaded.mods[0], "group_any");
    const modload::RuleDef* none = FindRule(loaded.mods[0], "group_none");
    REQUIRE(all != nullptr);
    REQUIRE(any != nullptr);
    REQUIRE(none != nullptr);
    REQUIRE(all->hooks.size() == 1);
    REQUIRE(any->hooks.size() == 1);
    REQUIRE(none->hooks.size() == 1);
    REQUIRE(all->hooks[0].when.has_value());
    REQUIRE(any->hooks[0].when.has_value());
    REQUIRE(none->hooks[0].when.has_value());
    CHECK(all->hooks[0].when->kind == match::expr::Condition::Kind::kAllOf);
    CHECK(any->hooks[0].when->kind == match::expr::Condition::Kind::kAnyOf);
    CHECK(none->hooks[0].when->kind == match::expr::Condition::Kind::kNoneOf);
    CHECK(all->hooks[0].when->children.size() == 2);
    CHECK(any->hooks[0].when->children.size() == 2);
    CHECK(none->hooks[0].when->children.size() == 1);

    const auto errors =
        modload::SemanticValidator(SchemaDir()).ValidateMod(loaded.mods[0]);
    CHECK(errors.empty());
}

TEST_CASE("rule loader: step and when diagnostics keep their JSON pointer") {
    TempMods root;
    root.Write("phase3a/mod.json", Manifest());
    root.Write("phase3a/rules/bad_step.json", R"({
        "id": "bad_step", "event": "after:play",
        "steps": [{"draw_cards": {"target": "@self", "count": "missing"}}]})");
    root.Write("phase3a/rules/bad_when.json", R"({
        "id": "bad_when", "event": "after:play",
        "when": {"all_of": []}, "steps": []})");
    const modload::LoadResult loaded = modload::ScanModsDirectory(root.root.string());
    CHECK_FALSE(loaded.ok());

    const modload::LoadError* step = FindError(loaded, "step.invalid");
    REQUIRE(step != nullptr);
    CHECK(step->path.find("#/steps/0/draw_cards/count") != std::string::npos);

    const modload::LoadError* when = FindError(loaded, "rule.when");
    REQUIRE(when != nullptr);
    CHECK(when->path.find("#/when/all_of") != std::string::npos);
}

TEST_CASE("rule dispatch: a loaded when gates the rule graph on $event") {
    TempMods root;
    WriteDispatchRuleMod(root);
    const modload::LoadResult local = modload::ScanModsDirectory(root.root.string());
    REQUIRE(local.ok());
    REQUIRE(local.mods.size() == 1);
    CHECK(local.mods[0].rules.size() == 2);

    modload::LoadedMod uni = LoadShippedUni();
    const modload::DeckDef* classic = FindDeck(uni, "uni:classic");
    REQUIRE(classic != nullptr);
    modload::DeckDef deck = *classic;
    deck.mods = {"uni", "canon"};

    std::vector<modload::LoadedMod> mods;
    mods.push_back(std::move(uni));
    mods.push_back(local.mods[0]);

    match::engine::AssemblyResult assembled =
        match::engine::MatchAssembler::Assemble(mods, deck, Players(2, 5));
    REQUIRE_MESSAGE(assembled.ok(), "assembly failed");
    match::engine::MatchInstance engine(std::move(assembled.assembly));
    REQUIRE(engine.GetCurrentPlayerUsername() == "player0");

    ecs::HookPayload payload;
    payload.hook = ecs::HookId{"play", ecs::HookPhase::kAfter};
    (void)engine.Assembly().bus.DispatchAfter(payload.hook, payload);

    // INFO: only `event_match` advances the turn; `event_miss` reads a
    //       different `$event` and must be skipped. Two advances would wrap
    //       back to player0.
    CHECK(engine.GetCurrentPlayerUsername() == "player1");
}

TEST_CASE("rules schema: a when is a string or exactly one named group") {
    modload::SemanticValidator validator(SchemaDir());
    const auto& compiled = validator.Schema("rules.schema.json");
    REQUIRE(compiled.ok);

    const auto rejected = [&](const json& when) {
        const json document = {
            {"rules", json::array({json{{"id", "x"}, {"event", "after:play"},
                                        {"steps", json::array()},
                                        {"when", when}}})}};
        return !compiled.validator.Validate(document).empty();
    };
    CHECK(rejected(json::object()));
    CHECK(rejected(json{{"present", json::array({"true"})}}));
    CHECK_FALSE(rejected(json{{"all_of", json::array({"true"})}}));
    CHECK_FALSE(rejected(json{{"any_of", json::array({"true"})}}));
    CHECK_FALSE(rejected(json{{"none_of", json::array({"true"})}}));
    CHECK_FALSE(rejected("true"));

    const json legacy = {{"rules", json::array({json{
        {"id", "y"}, {"hooks", json::array()}}})}};
    CHECK(compiled.validator.Validate(legacy).empty());
}

TEST_CASE("mutation compiler: parsed tables survive a no-op compile") {
    modload::BehaviorGraph original;
    original.nodes = json::array({{{"id", "s0"}, {"op", "advance_turn"}}});
    original.expressions["s0#arg.n"] = ParseAst("1 + 1");
    const modload::BehaviorGraph out =
        match::engine::CompileMutations(original, {});
    CHECK(out.expressions.size() == 1);
    REQUIRE(out.expressions.contains("s0#arg.n"));
    CHECK(match::expr::DebugString(*out.expressions.at("s0#arg.n")) == "(+ 1 1)");
    CHECK(out.conditions.empty());
    CHECK(out.assignments.empty());
}

TEST_CASE("mutation compiler: a replace adopts the replacement's tables") {
    modload::BehaviorGraph original;
    original.nodes = json::array({{{"id", "s0"}, {"op", "advance_turn"}}});
    original.expressions["s0#arg.n"] = ParseAst("1 + 1");

    modload::MutationDef mutation;
    mutation.mutation_id = "m:replace";
    mutation.target = "k";
    mutation.mode = "replace";
    mutation.replacement.nodes =
        json::array({{{"id", "r0"}, {"op", "advance_turn"}}});
    mutation.replacement.expressions["r0#arg.n"] = ParseAst("3 + 3");

    const modload::BehaviorGraph out =
        match::engine::CompileMutations(original, {&mutation});
    CHECK(out.expressions.size() == 1);
    CHECK_FALSE(out.expressions.contains("s0#arg.n"));
    REQUIRE(out.expressions.contains("r0#arg.n"));
    CHECK(match::expr::DebugString(*out.expressions.at("r0#arg.n")) == "(+ 3 3)");
}

TEST_CASE("mutation compiler: an after-wrap renames injected parsed tables") {
    modload::BehaviorGraph original;
    original.nodes = json::array({{{"id", "s0"}, {"op", "advance_turn"}}});
    original.expressions["s0#arg.n"] = ParseAst("1 + 1");
    original.conditions["s0#when"] = match::expr::Condition{};

    modload::MutationDef mutation;
    mutation.mutation_id = "m:after";
    mutation.target = "k";
    mutation.mode = "wrap";
    mutation.position = "after";
    mutation.replacement.nodes =
        json::array({{{"id", "n1"}, {"op", "advance_turn"}}});
    mutation.replacement.expressions["n1#arg.n"] = ParseAst("2 + 2");

    const modload::BehaviorGraph out =
        match::engine::CompileMutations(original, {&mutation});
    REQUIRE(out.expressions.contains("s0#arg.n"));
    CHECK(match::expr::DebugString(*out.expressions.at("s0#arg.n")) == "(+ 1 1)");
    REQUIRE(out.expressions.contains("m0_n1#arg.n"));
    CHECK(match::expr::DebugString(*out.expressions.at("m0_n1#arg.n"))
          == "(+ 2 2)");
    CHECK(out.conditions.contains("s0#when"));
}

TEST_CASE("mutation compiler: a colliding injected id renames its table keys") {
    modload::BehaviorGraph original;
    original.nodes = json::array({{{"id", "s0"}, {"op", "advance_turn"}},
                                  {{"id", "m0_n1"}, {"op", "advance_turn"}}});
    original.expressions["m0_n1#arg.n"] = ParseAst("9 + 9");

    modload::MutationDef mutation;
    mutation.mutation_id = "m:collide";
    mutation.target = "k";
    mutation.mode = "wrap";
    mutation.position = "before";
    mutation.replacement.nodes =
        json::array({{{"id", "n1"}, {"op", "advance_turn"}}});
    mutation.replacement.expressions["n1#arg.n"] = ParseAst("2 + 2");

    const modload::BehaviorGraph out =
        match::engine::CompileMutations(original, {&mutation});
    REQUIRE(out.expressions.contains("m0_n1#arg.n"));
    CHECK(match::expr::DebugString(*out.expressions.at("m0_n1#arg.n"))
          == "(+ 9 9)");
    REQUIRE(out.expressions.contains("m0_n1_2#arg.n"));
    CHECK(match::expr::DebugString(*out.expressions.at("m0_n1_2#arg.n"))
          == "(+ 2 2)");
}

TEST_CASE("rule loader: an unguarded optional variable is a verifier error") {
    TempMods root;
    root.Write("phase3a/mod.json", Manifest());
    root.Write("phase3a/rules/win.json", R"({
        "id": "win", "event": "before:win_check",
        "when": "$player.hand_size > 0", "steps": []})");
    const modload::LoadResult loaded = modload::ScanModsDirectory(root.root.string());
    REQUIRE(loaded.ok());
    const auto errors = modload::SemanticValidator(SchemaDir())
                            .ValidateMod(loaded.mods[0]);
    REQUIRE_FALSE(errors.empty());
    CHECK(errors[0].check == "rule.when");
    CHECK(errors[0].message.find("guard") != std::string::npos);
    CHECK(errors[0].path.find("#/when") != std::string::npos);
}
