#include <doctest/doctest.h>

#include <match/ecs/components.hpp>
#include <match/engine/match_assembler.hpp>
#include <match/engine/match_instance.hpp>
#include <match/engine/mutation_compiler.hpp>
#include <match/expr/parser.hpp>
#include <match/modload/legacy_rule_adapter.hpp>
#include <match/modload/mod_loader.hpp>
#include <match/modload/semantic_validator.hpp>
#include <match/ops/op_helpers.hpp>

#include <nlohmann/json.hpp>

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

std::string SchemaDir() {
    fs::path path(__FILE__);
    while (!path.empty()) {
        std::error_code error;
        const fs::path candidate = path / "contract" / "schemas";
        if (fs::is_directory(candidate, error)) return candidate.string();
        const fs::path parent = path.parent_path();
        if (parent == path) break;
        path = parent;
    }
    return {};
}

std::string Manifest() {
    return R"({"id":"phase3a","name":"p","version":"1","api":"1"})";
}

/** @brief A numbered text card with no behavior, so only rules emit signals. */
modload::CardDef PlainCard(const std::string& ns, const std::string& local) {
    modload::CardDef card;
    card.id = local;
    card.namespace_id = ns;
    card.kind_id = ns + ":" + local;
    card.title = local;
    card.face.kind = modload::FaceKind::kText;
    card.face.color = std::string("red");
    card.face.label = std::string("1");
    card.tags = {"numbered"};
    return card;
}

/** @brief A one-node graph that emits the named signal. */
modload::BehaviorGraph SignalGraph(const std::string& id,
                                   const std::string& name) {
    modload::BehaviorGraph graph;
    graph.nodes =
        json::array({json{{"id", id}, {"op", "emit_signal"},
                          {"args", {{"name", name}}}}});
    graph.raw = json{{"nodes", graph.nodes}};
    return graph;
}

std::optional<match::expr::Condition> ParseWhen(const std::string& source) {
    match::expr::ConditionParseResult parsed =
        match::expr::ParseCondition(json(source), "test", "/when");
    REQUIRE(parsed.diagnostics.empty());
    return parsed.condition;
}

match::engine::MatchAssemblyOptions Players(int count) {
    match::engine::MatchAssemblyOptions options;
    options.starting_cards = 2;
    options.seed = 7;
    for (int i = 0; i < count; ++i) {
        match::engine::MatchPlayerSpec spec;
        spec.username = "player" + std::to_string(i);
        options.players.push_back(spec);
    }
    return options;
}

modload::DeckDef FixtureDeck(const std::vector<std::string>& mods,
                             const std::string& kind_id) {
    modload::DeckDef deck;
    deck.id = "fixture";
    deck.namespace_id = "fixture";
    deck.deck_id = "fixture:deck";
    deck.name = "Fixture";
    deck.mods = mods;
    deck.cards = {{kind_id, 8}};
    return deck;
}

void ForceHand(match::engine::MatchInstance& engine, ecs::Entity player,
               const std::vector<ecs::Entity>& cards) {
    ecs::Hand* hand = engine.Store().Get<ecs::Hand>(player);
    REQUIRE(hand != nullptr);
    const std::vector<ecs::Entity> existing = hand->cards;
    for (ecs::Entity card : existing) {
        match::ops::MoveCardToZone(engine.Store(), card,
                                   ecs::ZoneRef{ecs::ZoneKind::kDrawPile,
                                                ecs::Entity{}});
    }
    for (ecs::Entity card : cards) {
        match::ops::MoveCardToZone(engine.Store(), card,
                                   ecs::ZoneRef{ecs::ZoneKind::kHand, player});
    }
}

std::optional<ecs::Entity> FindKindCard(match::engine::MatchInstance& engine,
                                        const std::string& kind_id) {
    for (ecs::Entity card : engine.Registries().cards) {
        const ecs::CardIdentity* identity =
            engine.Store().Get<ecs::CardIdentity>(card);
        if (identity != nullptr && identity->kind_id == kind_id) return card;
    }
    return std::nullopt;
}

/** @brief Play the first card of `kind_id` and return the emitted signals. */
std::vector<std::string> PlaySignals(match::engine::MatchInstance& engine,
                                     const std::string& username,
                                     const std::string& kind_id) {
    const std::optional<ecs::Entity> player = engine.FindPlayer(username);
    REQUIRE(player.has_value());
    const std::optional<ecs::Entity> card = FindKindCard(engine, kind_id);
    REQUIRE(card.has_value());
    ForceHand(engine, *player, {*card});
    REQUIRE(engine.PlayCard(username, *card));

    std::vector<std::string> signals;
    for (const json& event : engine.Events()) {
        if (!event.is_object()) continue;
        if (event.value("type", std::string()) != "signal") continue;
        const auto payload = event.find("payload");
        if (payload == event.end() || !payload->is_object()) continue;
        signals.push_back(payload->value("name", std::string()));
    }
    return signals;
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

TEST_CASE("mutation compiler: parsed tables survive a no-op compile") {
    modload::BehaviorGraph original;
    original.nodes = json::array({{{"id", "s0"}, {"op", "advance_turn"}}});
    auto parsed = match::expr::ParseExpression("1 + 1");
    original.expressions["s0#arg.n"] =
        std::shared_ptr<const match::expr::Node>(std::move(parsed.root));
    const modload::BehaviorGraph out =
        match::engine::CompileMutations(original, {});
    CHECK(out.expressions.size() == 1);
    CHECK(out.expressions.contains("s0#arg.n"));
    CHECK(out.conditions.empty());
    CHECK(out.assignments.empty());
}

TEST_CASE("mutation compiler: a wrap renames injected parsed tables") {
    modload::BehaviorGraph original;
    original.nodes = json::array({{{"id", "s0"}, {"op", "advance_turn"}}});
    auto original_expression = match::expr::ParseExpression("1 + 1");
    original.expressions["s0#arg.n"] = std::shared_ptr<const match::expr::Node>(
        std::move(original_expression.root));
    original.conditions["s0#when"] = match::expr::Condition{};

    modload::MutationDef mutation;
    mutation.mutation_id = "m:wrap";
    mutation.target = "k";
    mutation.mode = "wrap";
    mutation.position = "before";
    mutation.replacement.nodes =
        json::array({{{"id", "n1"}, {"op", "advance_turn"}}});
    auto injected_expression = match::expr::ParseExpression("2 + 2");
    mutation.replacement.expressions["n1#arg.n"] =
        std::shared_ptr<const match::expr::Node>(
            std::move(injected_expression.root));

    const modload::BehaviorGraph out =
        match::engine::CompileMutations(original, {&mutation});
    CHECK(out.expressions.contains("s0#arg.n"));
    CHECK(out.expressions.contains("m0_n1#arg.n"));
    CHECK(out.conditions.contains("s0#when"));
}

TEST_CASE("rule when: the dispatch guard gates the rule graph") {
    modload::LoadedMod base;
    base.folder = "base";
    base.manifest.id = "base";
    base.manifest.name = "base";
    base.manifest.version = "1.0.0";
    base.manifest.api = "1";
    base.cards.push_back(PlainCard("base", "wild"));

    modload::RuleDef rule;
    rule.id = "guarded";
    rule.namespace_id = "base";
    rule.rule_id = "base:guarded";
    rule.title = "guarded";

    modload::BehaviorEntry matches;
    matches.hook = "after:play";
    matches.when = ParseWhen("$played.kind == 'base:wild'");
    matches.graph = SignalGraph("r1", "matched");
    rule.hooks.push_back(std::move(matches));

    modload::BehaviorEntry misses;
    misses.hook = "after:play";
    misses.when = ParseWhen("$played.kind == 'base:other'");
    misses.graph = SignalGraph("r2", "missed");
    rule.hooks.push_back(std::move(misses));

    base.rules.push_back(std::move(rule));

    match::engine::AssemblyResult assembled = match::engine::MatchAssembler::Assemble(
        {base}, FixtureDeck({"base"}, "base:wild"), Players(2));
    REQUIRE_MESSAGE(assembled.ok(), "assembly failed");
    match::engine::MatchInstance engine(std::move(assembled.assembly));

    const std::vector<std::string> signals =
        PlaySignals(engine, "player0", "base:wild");
    REQUIRE(signals.size() == 1);
    CHECK(signals[0] == "matched");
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
}
