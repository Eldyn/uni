#include <doctest/doctest.h>
#include <match/cardschema/model.hpp>
#include <match/expr/condition.hpp>
#include <match/modload/mod_loader.hpp>
#include <match/modload/semantic_validator.hpp>

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <unistd.h>

namespace fs = std::filesystem;
namespace cardschema = match::cardschema;
using namespace match::modload;
using nlohmann::json;

namespace {

std::string SchemaDir() {
    fs::path p(__FILE__);
    while (!p.empty()) {
        std::error_code ec;
        fs::path cand = p / "contract" / "schemas";
        if (fs::is_directory(cand, ec)) return cand.string();
        fs::path parent = p.parent_path();
        if (parent == p) break;
        p = parent;
    }
    return {};
}

struct TempMods {
    fs::path root;

    TempMods() {
        static int counter = 0;
        root = fs::temp_directory_path()
             / ("uni_rule_verify_" + std::to_string(::getpid()) + "_"
                + std::to_string(counter++));
        fs::remove_all(root);
        fs::create_directories(root);
    }

    ~TempMods() { fs::remove_all(root); }

    void Write(const std::string& folder, const std::string& name,
               const std::string& contents) const {
        fs::path dir = root / folder;
        fs::create_directories(dir);
        fs::path file = dir / name;
        if (file.has_parent_path()) fs::create_directories(file.parent_path());
        std::ofstream out(file);
        out << contents;
    }
};

std::string ManifestV1(const std::string& id) {
    return json{{"format_version", "1.0.0"},
                {"mod",
                 {{"identifier", id},
                  {"name", id},
                  {"version", "1.0.0"}}}}
        .dump();
}

std::string RuleFile(const std::string& id, const std::string& event,
                     const json& when, const json& steps) {
    json body = {{"identifier", "alpha:" + id}, {"event", event},
                 {"steps", steps}};
    if (!when.is_null()) body["when"] = when;
    return json{{"format_version", "1.0.0"}, {"rule", body}}.dump();
}

bool HasError(const std::vector<LoadError>& errors, const std::string& check,
              const std::string& pointer = {}) {
    for (const LoadError& error : errors) {
        if (error.check != check) continue;
        if (pointer.empty() || error.path.find(pointer) != std::string::npos) {
            return true;
        }
    }
    return false;
}

bool HasWarning(const std::vector<LoadWarning>& warnings,
                const std::string& check, const std::string& pointer = {}) {
    for (const LoadWarning& warning : warnings) {
        if (warning.check != check) continue;
        if (pointer.empty() || warning.path.find(pointer) != std::string::npos) {
            return true;
        }
    }
    return false;
}

json DrawCardsCount(const json& count) {
    return json{{"draw_cards", json{{"target", "@next"}, {"count", count}}}};
}

bool HasMessage(const std::vector<LoadError>& errors, const std::string& check,
                const std::string& needle) {
    for (const LoadError& error : errors) {
        if (error.check == check
            && error.message.find(needle) != std::string::npos) {
            return true;
        }
    }
    return false;
}

LoadedMod ValidMod(const std::string& id = "alpha") {
    LoadedMod mod;
    mod.folder = id;
    mod.path = "/tmp/uni_rule_verify/" + id;
    mod.manifest.id = id;
    mod.manifest.name = id;
    mod.manifest.version = "1.0.0";
    mod.manifest.api = "1";
    mod.manifest.raw = {{"id", id},
                        {"name", id},
                        {"version", "1.0.0"},
                        {"api", "1"}};

    CardDef card;
    card.id = "c1";
    card.namespace_id = id;
    card.kind_id = id + ":c1";
    card.title = "C1";
    card.face.kind = FaceKind::kText;
    card.tags = {"stackable"};
    card.raw = {{"id", "c1"},
                {"title", "C1"},
                {"face", {{"kind", "text"}, {"color", "red"}, {"label", "1"}}},
                {"tags", json::array({"stackable"})}};
    mod.cards.push_back(card);
    return mod;
}

LoadedMod CanonicalMod(const std::string& id = "alpha") {
    LoadedMod mod = ValidMod(id);
    mod.manifest.api.clear();
    mod.manifest.raw = {{"identifier", id}, {"name", id},
                        {"version", "1.0.0"}};
    return mod;
}

match::expr::Condition TestCondition(const json& value) {
    const match::expr::ConditionParseResult parsed =
        match::expr::ParseCondition(value, "test", "/when");
    REQUIRE(parsed.diagnostics.empty());
    REQUIRE(parsed.condition.has_value());
    return *parsed.condition;
}

RuleDef& AddCanonicalRule(LoadedMod& mod,
                          const std::string& id,
                          const std::string& event,
                          const json& when,
                          const json& steps) {
    RuleDef rule;
    rule.id = id;
    rule.namespace_id = mod.manifest.id;
    rule.rule_id = mod.manifest.id + ":" + id;
    rule.raw = {{"identifier", rule.rule_id}, {"event", event},
                {"steps", steps}};
    if (!when.is_null()) {
        rule.raw["when"] = when;
        BehaviorEntry hook;
        hook.hook = event;
        hook.when = TestCondition(when);
        rule.hooks.push_back(std::move(hook));
    }
    mod.rules.push_back(std::move(rule));
    return mod.rules.back();
}

DeckDef MakeDeck(const std::vector<std::string>& mods,
                 const std::vector<std::pair<std::string, int>>& cards) {
    DeckDef deck;
    deck.id = "test";
    deck.namespace_id = "alpha";
    deck.deck_id = "alpha:test";
    deck.name = "test";
    deck.mods = mods;
    deck.cards = cards;
    json raw_cards = json::object();
    for (const auto& [kind, count] : cards) raw_cards[kind] = count;
    deck.raw = {{"id", "test"},
                {"name", "test"},
                {"mods", mods},
                {"cards", raw_cards}};
    return deck;
}

MutationDef CanonicalMutation(const std::string& target,
                              const std::string& verb = "draw_cards") {
    MutationDef mutation;
    mutation.id = "m";
    mutation.namespace_id = "alpha";
    mutation.mutation_id = "alpha:m";
    mutation.canonical = true;
    mutation.target = target;
    mutation.action = "replace_step";
    mutation.step_verb = verb;
    mutation.raw = {{"identifier", "alpha:m"},
                    {"target", target},
                    {"replace_step",
                     {{"verb", verb}, {"with", json::array()}}}};
    return mutation;
}

}  // namespace

// --- catalogue events ------------------------------------------------------

TEST_CASE("rule verify: a canonical event needs a before/after catalogue hook") {
    SUBCASE("loader rejects an unprefixed event") {
        TempMods mods;
        mods.Write("alpha", "mod.json", ManifestV1("alpha"));
        mods.Write("alpha", "rules/r.json",
                   RuleFile("r", "play", json(), json::array()));
        const LoadResult loaded = ScanModsDirectory(mods.root.string());
        CHECK(HasError(loaded.errors, "rule.event", "#/rule/event"));
    }
    SUBCASE("loader rejects an unknown hook") {
        TempMods mods;
        mods.Write("alpha", "mod.json", ManifestV1("alpha"));
        mods.Write("alpha", "rules/r.json",
                   RuleFile("r", "after:not_a_hook", json(), json::array()));
        const LoadResult loaded = ScanModsDirectory(mods.root.string());
        CHECK(HasError(loaded.errors, "rule.event", "#/rule/event"));
    }
    SUBCASE("the verifier rejects a hand-built unknown event") {
        LoadedMod mod = CanonicalMod();
        AddCanonicalRule(mod, "bad", "after:not_a_hook", json(), json::array());
        const auto errors =
            SemanticValidator(SchemaDir()).ValidateMod(mod);
        CHECK(HasError(errors, "rule.event", "#/rule/event"));
    }
    SUBCASE("the verifier catches a hook that disagrees with the event") {
        LoadedMod mod = CanonicalMod();
        RuleDef& rule =
            AddCanonicalRule(mod, "bad", "after:play", json(), json::array());
        BehaviorEntry hook;
        hook.hook = "after:draw";
        rule.hooks.push_back(std::move(hook));
        const auto errors =
            SemanticValidator(SchemaDir()).ValidateMod(mod);
        CHECK(HasError(errors, "rule.event", "#/rule/event"));
    }
}

// --- step verbs, arguments and types ---------------------------------------

TEST_CASE("rule verify: unknown verbs and argument shapes point into the steps") {
    SUBCASE("unknown verb") {
        TempMods mods;
        mods.Write("alpha", "mod.json", ManifestV1("alpha"));
        mods.Write("alpha", "rules/r.json",
                   RuleFile("r", "after:play", json(),
                            json::array({json{{"frobnicate", json::object()}}})));
        const LoadResult loaded = ScanModsDirectory(mods.root.string());
        CHECK(HasError(loaded.errors, "step.invalid",
                       "#/rule/steps/0/frobnicate"));
        CHECK(HasMessage(loaded.errors, "step.invalid", "unknown step verb"));
    }
    SUBCASE("missing required argument") {
        const json step =
            json{{"draw_cards", json{{"target", "@next"}}}};
        TempMods mods;
        mods.Write("alpha", "mod.json", ManifestV1("alpha"));
        mods.Write("alpha", "rules/r.json",
                   RuleFile("r", "after:play", json(), json::array({step})));
        const LoadResult loaded = ScanModsDirectory(mods.root.string());
        CHECK(HasError(loaded.errors, "step.invalid",
                       "#/rule/steps/0/draw_cards/count"));
        CHECK(HasMessage(loaded.errors, "step.invalid",
                         "missing required argument 'count'"));
    }
    SUBCASE("extra argument") {
        const json step =
            json{{"reverse_direction", json{{"bogus", 1}}}};
        TempMods mods;
        mods.Write("alpha", "mod.json", ManifestV1("alpha"));
        mods.Write("alpha", "rules/r.json",
                   RuleFile("r", "after:play", json(), json::array({step})));
        const LoadResult loaded = ScanModsDirectory(mods.root.string());
        CHECK(HasError(loaded.errors, "step.invalid",
                       "#/rule/steps/0/reverse_direction/bogus"));
        CHECK(HasMessage(loaded.errors, "step.invalid", "unknown argument"));
    }
    SUBCASE("typed expression argument") {
        const json step = json{
            {"draw_cards",
             json{{"target", "@next"},
                  {"count", json{{"expression", "@match.direction"}}}}}};
        TempMods mods;
        mods.Write("alpha", "mod.json", ManifestV1("alpha"));
        mods.Write("alpha", "rules/r.json",
                   RuleFile("r", "after:play", json(), json::array({step})));
        const LoadResult loaded = ScanModsDirectory(mods.root.string());
        CHECK(HasError(loaded.errors, "step.invalid",
                       "#/rule/steps/0/draw_cards/count"));
        CHECK(HasMessage(loaded.errors, "step.invalid",
                         "expected int, got string"));
    }
}

// --- `when` schema with the mod's own data --------------------------------

TEST_CASE("rule verify: when reads the mod slots, properties and settings") {
    const json when =
        "count($played.custom) > 0 && $played.alpha:charged && "
        "@settings.alpha:limit > 0";

    auto make_mod = [] {
        LoadedMod mod = CanonicalMod();
        cardschema::PropertyDef charged;
        charged.identifier = "alpha:charged";
        charged.scope = "card";
        charged.type = "bool";
        mod.card_schema.properties.push_back(charged);

        cardschema::KindTemplate kind;
        kind.identifier = "alpha:c1";
        cardschema::SlotBinding slot;
        slot.name = "custom";
        slot.attribute = "alpha:custom";
        kind.slots.push_back(slot);
        mod.card_schema.kinds.push_back(kind);

        SettingDecl setting;
        setting.id = "limit";
        setting.type = "int";
        mod.manifest.settings.push_back(setting);
        mod.manifest.raw["settings"] =
            json::array({json{{"id", "limit"}, {"type", "int"}, {"default", 1}}});
        return mod;
    };

    SUBCASE("declared names pass") {
        LoadedMod mod = make_mod();
        AddCanonicalRule(mod, "r", "after:play", when, json::array());
        const auto errors =
            SemanticValidator(SchemaDir()).ValidateMod(mod);
        CHECK_FALSE(HasError(errors, "rule.when"));
    }
    SUBCASE("an undeclared property is rule.when at the envelope pointer") {
        LoadedMod mod = make_mod();
        AddCanonicalRule(mod, "r", "after:play",
                         "$played.alpha:missing", json::array());
        const auto errors =
            SemanticValidator(SchemaDir()).ValidateMod(mod);
        CHECK(HasError(errors, "rule.when", "#/rule/when"));
        CHECK(HasMessage(errors, "rule.when", "unknown property"));
    }
}

// --- optional event variables and short-circuit guards --------------------

TEST_CASE("rule verify: optional variables follow the guard's short-circuit order") {
    struct Case {
        const char* name;
        json when;
        bool clean;
    };
    const Case cases[] = {
        {"and guarded first", "defined($player) && $player.hand_size > 0", true},
        {"and guarded last", "$player.hand_size > 0 && defined($player)", false},
        {"or guarded right", "!defined($player) || $player.hand_size > 0", true},
        {"all_of guarded first",
         json{{"all_of", json::array({"defined($player)",
                                      "$player.hand_size > 0"})}},
         true},
        {"all_of guarded last",
         json{{"all_of", json::array({"$player.hand_size > 0",
                                      "defined($player)"})}},
         false},
        {"any_of negated first",
         json{{"any_of", json::array({"!defined($player)",
                                      "$player.hand_size > 0"})}},
         true},
        {"none_of defined first",
         json{{"none_of", json::array({"defined($player)",
                                       "$player.hand_size > 0"})}},
         false},
        {"none_of negated first",
         json{{"none_of", json::array({"!defined($player)",
                                       "$player.hand_size > 0"})}},
         true},
    };

    for (const Case& test : cases) {
        CAPTURE(test.name);
        LoadedMod mod = CanonicalMod();
        AddCanonicalRule(mod, "r", "before:win_check", test.when,
                         json::array());
        const auto errors =
            SemanticValidator(SchemaDir()).ValidateMod(mod);
        if (test.clean) {
            CHECK_FALSE(HasError(errors, "rule.when"));
        } else {
            CHECK(HasError(errors, "rule.when", "#/rule/when"));
            CHECK(HasMessage(errors, "rule.when", "may be unbound"));
        }
    }
}

TEST_CASE("rule verify: a step guard inherits and narrows the rule guard") {
    SUBCASE("a rule guard reaches the step argument") {
        TempMods mods;
        mods.Write("alpha", "mod.json", ManifestV1("alpha"));
        mods.Write("alpha", "rules/r.json",
                   RuleFile("r", "before:win_check", "defined($player)",
                            json::array(
                                {DrawCardsCount("$player.hand_size")})));
        const LoadResult loaded = ScanModsDirectory(mods.root.string());
        REQUIRE(loaded.ok());
        CHECK_FALSE(HasError(loaded.errors, "step.invalid"));
        const auto errors =
            SemanticValidator(SchemaDir()).ValidateMod(loaded.mods[0]);
        CHECK_FALSE(HasError(errors, "step.invalid"));
    }
    SUBCASE("a step guard binds its own argument") {
        json step = DrawCardsCount("$player.hand_size");
        step["when"] = "defined($player)";
        TempMods mods;
        mods.Write("alpha", "mod.json", ManifestV1("alpha"));
        mods.Write("alpha", "rules/r.json",
                   RuleFile("r", "before:win_check", json(),
                            json::array({step})));
        const LoadResult loaded = ScanModsDirectory(mods.root.string());
        CHECK(loaded.ok());
    }
    SUBCASE("an unguarded optional variable is step.invalid") {
        TempMods mods;
        mods.Write("alpha", "mod.json", ManifestV1("alpha"));
        mods.Write("alpha", "rules/r.json",
                   RuleFile("r", "before:win_check", json(),
                            json::array(
                                {DrawCardsCount("$player.hand_size")})));
        const LoadResult loaded = ScanModsDirectory(mods.root.string());
        CHECK(HasError(loaded.errors, "step.invalid",
                       "#/rule/steps/0/draw_cards/count"));
        CHECK(HasMessage(loaded.errors, "step.invalid", "may be unbound"));
    }
    SUBCASE("an if guard exports bound_when_true into then") {
        const json step = json{
            {"if",
             json{{"when", "defined($player)"},
                  {"then",
                   json::array({DrawCardsCount("$player.hand_size")})}}}};
        TempMods mods;
        mods.Write("alpha", "mod.json", ManifestV1("alpha"));
        mods.Write("alpha", "rules/r.json",
                   RuleFile("r", "before:win_check", json(),
                            json::array({step})));
        const LoadResult loaded = ScanModsDirectory(mods.root.string());
        CHECK(loaded.ok());
    }
}

// --- graph cross references and terminal routes ---------------------------

TEST_CASE("rule verify: graph cross references name the missing key") {
    SUBCASE("a condition key must resolve") {
        LoadedMod mod = ValidMod();
        RuleDef& rule =
            AddCanonicalRule(mod, "r", "after:draw", json(), json::array());
        (void)rule;
        BehaviorEntry hook;
        hook.hook = "after:draw";
        hook.graph.raw = json{{"nodes",
                               json::array({json{{"id", "n1"},
                                                 {"cases",
                                                  json::array({json{
                                                      {"when_key", "n1#when"},
                                                      {"next", "n2"}}})},
                                                 {"else", "n2"}},
                                            json{{"id", "n2"},
                                                 {"op", "advance_turn"}}})}};
        hook.graph.nodes = hook.graph.raw["nodes"];
        mod.rules.back().hooks.push_back(std::move(hook));
        const auto errors =
            SemanticValidator(SchemaDir()).ValidateMod(mod);
        CHECK(HasError(errors, "ref.graph"));
        CHECK(HasMessage(errors, "ref.graph", "unknown condition"));
    }
    SUBCASE("a let expression key must resolve") {
        LoadedMod mod = ValidMod();
        RuleDef& rule =
            AddCanonicalRule(mod, "r", "after:draw", json(), json::array());
        (void)rule;
        BehaviorEntry hook;
        hook.hook = "after:draw";
        hook.graph.raw = json{
            {"nodes",
             json::array({json{{"id", "n1"},
                               {"let",
                                {{"name", "x"}, {"expr_key", "n1#let"}}},
                               {"next", "n2"}},
                          json{{"id", "n2"}, {"op", "advance_turn"}}})}};
        hook.graph.nodes = hook.graph.raw["nodes"];
        mod.rules.back().hooks.push_back(std::move(hook));
        const auto errors =
            SemanticValidator(SchemaDir()).ValidateMod(mod);
        CHECK(HasError(errors, "ref.graph"));
        CHECK(HasMessage(errors, "ref.graph", "unknown expression"));
    }
    SUBCASE("a let name must be an identifier") {
        LoadedMod mod = ValidMod();
        RuleDef& rule =
            AddCanonicalRule(mod, "r", "after:draw", json(), json::array());
        (void)rule;
        BehaviorEntry hook;
        hook.hook = "after:draw";
        hook.graph.raw = json{
            {"nodes",
             json::array({json{{"id", "n1"},
                               {"let",
                                {{"name", "bad name"}, {"expr_key", "n1#let"}}},
                               {"next", "n2"}},
                          json{{"id", "n2"}, {"op", "advance_turn"}}})}};
        hook.graph.nodes = hook.graph.raw["nodes"];
        hook.graph.expressions["n1#let"] =
            std::shared_ptr<const match::expr::Node>(
                std::move(match::expr::ParseExpression("1").root));
        mod.rules.back().hooks.push_back(std::move(hook));
        const auto errors =
            SemanticValidator(SchemaDir()).ValidateMod(mod);
        CHECK(HasError(errors, "graph.node"));
        CHECK(HasMessage(errors, "graph.node", "not an identifier"));
    }
}

TEST_CASE("rule verify: only a terminal window has empty response routes") {
    SUBCASE("a terminal window may stop") {
        LoadedMod mod = ValidMod();
        RuleDef& rule =
            AddCanonicalRule(mod, "r", "after:draw", json(), json::array());
        (void)rule;
        BehaviorEntry hook;
        hook.hook = "after:draw";
        hook.graph.raw = json{
            {"nodes",
             json::array({json{{"id", "w"},
                               {"window",
                                {{"responders", {{"$expression", "@next"}}}}},
                               {"on_response", {{"response", ""}}}}})}};
        hook.graph.nodes = hook.graph.raw["nodes"];
        mod.rules.back().hooks.push_back(std::move(hook));
        const auto errors =
            SemanticValidator(SchemaDir()).ValidateMod(mod);
        CHECK_FALSE(HasError(errors, "ref.graph"));
        CHECK_FALSE(HasError(errors, "window.default"));
    }
    SUBCASE("a non-window empty route still dangles") {
        LoadedMod mod = ValidMod();
        RuleDef& rule =
            AddCanonicalRule(mod, "r", "after:draw", json(), json::array());
        (void)rule;
        BehaviorEntry hook;
        hook.hook = "after:draw";
        hook.graph.raw = json{
            {"nodes", json::array({json{{"id", "n1"},
                                        {"op", "advance_turn"},
                                        {"next", ""}}})}};
        hook.graph.nodes = hook.graph.raw["nodes"];
        mod.rules.back().hooks.push_back(std::move(hook));
        const auto errors =
            SemanticValidator(SchemaDir()).ValidateMod(mod);
        CHECK(HasError(errors, "ref.graph"));
    }
    SUBCASE("a non-string window default is window.default") {
        LoadedMod mod = ValidMod();
        RuleDef& rule =
            AddCanonicalRule(mod, "r", "after:draw", json(), json::array());
        (void)rule;
        BehaviorEntry hook;
        hook.hook = "after:draw";
        hook.graph.raw = json{
            {"nodes", json::array({json{{"id", "w"},
                                        {"window",
                                         {{"responders",
                                           {{"$expression", "@next"}}}}},
                                        {"default", 7}}})}};
        hook.graph.nodes = hook.graph.raw["nodes"];
        mod.rules.back().hooks.push_back(std::move(hook));
        const auto errors =
            SemanticValidator(SchemaDir()).ValidateMod(mod);
        CHECK(HasError(errors, "window.default"));
    }
}

// --- namespaces and cross-mod edits ---------------------------------------

TEST_CASE("rule verify: a v1 identifier stays in the mod's namespace") {
    SUBCASE("the loader names the identifier pointer") {
        TempMods mods;
        mods.Write("alpha", "mod.json", ManifestV1("alpha"));
        mods.Write("alpha", "rules/r.json",
                   R"({"format_version":"1.0.0","rule":
                       {"identifier":"beta:r","event":"after:play",
                        "steps":[]}})");
        const LoadResult loaded = ScanModsDirectory(mods.root.string());
        CHECK(HasError(loaded.errors, "rule.id.namespace",
                       "#/rule/identifier"));
    }
    SUBCASE("the verifier catches a hand-built foreign rule id") {
        LoadedMod mod = CanonicalMod();
        AddCanonicalRule(mod, "r", "after:play", json(), json::array());
        mod.rules.back().rule_id = "beta:r";
        const auto errors =
            SemanticValidator(SchemaDir()).ValidateMod(mod);
        CHECK(HasError(errors, "id.namespace", "rules.json"));
    }
    SUBCASE("the verifier catches a hand-built foreign mutation id") {
        LoadedMod mod = CanonicalMod();
        MutationDef mutation = CanonicalMutation("has_tag($rule, 'uni:tag')");
        mutation.namespace_id = "beta";
        mutation.mutation_id = "beta:m";
        mod.mutations.push_back(mutation);
        mod.manifest.modifies.push_back(
            ModModification{"rule", mutation.target, "", json::object()});
        const auto errors =
            SemanticValidator(SchemaDir()).ValidateMod(mod);
        CHECK(HasError(errors, "id.namespace", "mutations.json"));
    }
}

TEST_CASE("rule verify: a used tag without a definer warns") {
    SUBCASE("an undefined own-namespace tag warns") {
        LoadedMod mod = CanonicalMod();
        mod.manifest.tag_uses = {"alpha:ghost"};
        mod.manifest.raw["tags"] = json{{"uses", {"alpha:ghost"}}};
        const auto warnings =
            SemanticValidator(SchemaDir()).WarningsOf(mod);
        CHECK(HasWarning(warnings, "tag.undefined",
                         "#/mod/tags/uses/0"));
    }
    SUBCASE("a tag carried by a card resolves") {
        LoadedMod mod = CanonicalMod();
        mod.cards[0].tags.push_back("alpha:ghost");
        mod.manifest.tag_uses = {"alpha:ghost"};
        mod.manifest.raw["tags"] = json{{"uses", {"alpha:ghost"}}};
        const auto warnings =
            SemanticValidator(SchemaDir()).WarningsOf(mod);
        CHECK_FALSE(HasWarning(warnings, "tag.undefined"));
    }
    SUBCASE("a foreign definer is deferred in a single-mod scan") {
        LoadedMod mod = CanonicalMod();
        mod.manifest.tag_uses = {"uni:draw_penalty"};
        mod.manifest.raw["tags"] = json{{"uses", {"uni:draw_penalty"}}};
        const auto warnings =
            SemanticValidator(SchemaDir()).WarningsOf(mod);
        CHECK_FALSE(HasWarning(warnings, "tag.undefined"));
    }
    SUBCASE("a foreign tag with no definer warns in the active set") {
        LoadedMod alpha = CanonicalMod("alpha");
        alpha.manifest.tag_uses = {"uni:ghost"};
        alpha.manifest.raw["tags"] = json{{"uses", {"uni:ghost"}}};
        LoadedMod uni = CanonicalMod("uni");
        const auto warnings =
            SemanticValidator(SchemaDir()).WarningsOfSet({alpha, uni});
        CHECK(HasWarning(warnings, "tag.undefined",
                         "#/mod/tags/uses/0"));
    }
    SUBCASE("a foreign tag defined by another mod passes in the set") {
        LoadedMod alpha = CanonicalMod("alpha");
        alpha.manifest.tag_uses = {"uni:ghost"};
        alpha.manifest.raw["tags"] = json{{"uses", {"uni:ghost"}}};
        LoadedMod uni = CanonicalMod("uni");
        uni.cards[0].tags.push_back("uni:ghost");
        const auto warnings =
            SemanticValidator(SchemaDir()).WarningsOfSet({alpha, uni});
        CHECK_FALSE(HasWarning(warnings, "tag.undefined"));
    }
}

TEST_CASE("rule verify: cross-mod edits must be declared in modifies") {
    SUBCASE("an undeclared mutation is manifest.modifies") {
        LoadedMod mod = CanonicalMod();
        mod.mutations.push_back(
            CanonicalMutation("has_tag($rule, 'uni:draw_penalty')"));
        const auto errors =
            SemanticValidator(SchemaDir()).ValidateMod(mod);
        CHECK(HasError(errors, "manifest.modifies", "#/mod/modifies"));
        CHECK(HasMessage(errors, "manifest.modifies", "without declaring"));
    }
    SUBCASE("a declared mutation passes") {
        LoadedMod mod = CanonicalMod();
        MutationDef mutation =
            CanonicalMutation("has_tag($rule, 'uni:draw_penalty')");
        mod.manifest.modifies.push_back(ModModification{
            "rule", mutation.target, "", json::object()});
        mod.mutations.push_back(mutation);
        const auto errors =
            SemanticValidator(SchemaDir()).ValidateMod(mod);
        CHECK_FALSE(HasError(errors, "manifest.modifies"));
    }
    SUBCASE("an undeclared foreign property write is manifest.modifies") {
        LoadedMod mod = CanonicalMod();
        cardschema::PropertyDef property;
        property.identifier = "uni:mark";
        property.scope = "card";
        property.type = "bool";
        mod.card_schema.properties.push_back(property);
        AddCanonicalRule(
            mod, "r", "after:play", json(),
            json::array({json{{"set", "$played.uni:mark = true"}}}));
        const auto errors =
            SemanticValidator(SchemaDir()).ValidateMod(mod);
        CHECK(HasError(errors, "manifest.modifies", "#/mod/modifies"));
        CHECK(HasMessage(errors, "manifest.modifies", "uni:mark"));
    }
    SUBCASE("a declared foreign property write passes") {
        LoadedMod mod = CanonicalMod();
        cardschema::PropertyDef property;
        property.identifier = "uni:mark";
        property.scope = "card";
        property.type = "bool";
        mod.card_schema.properties.push_back(property);
        mod.manifest.modifies.push_back(
            ModModification{"property", "uni:mark", "", json::object()});
        AddCanonicalRule(
            mod, "r", "after:play", json(),
            json::array({json{{"set", "$played.uni:mark = true"}}}));
        const auto errors =
            SemanticValidator(SchemaDir()).ValidateMod(mod);
        CHECK_FALSE(HasError(errors, "manifest.modifies"));
    }
}

TEST_CASE("rule verify: requires must be satisfiable in the active set") {
    SUBCASE("a present compatible mod satisfies it") {
        LoadedMod alpha = CanonicalMod("alpha");
        alpha.manifest.requirements.push_back(
            ModRequirement{"beta", "1.x", json::object()});
        alpha.manifest.raw["requires"] =
            json::array({json{{"mod", "beta"}, {"version", "1.x"}}});
        LoadedMod beta = CanonicalMod("beta");
        std::vector<LoadedMod> mods = {alpha, beta};
        const auto errors = SemanticValidator(SchemaDir()).ValidateMatchSet(
            mods, MakeDeck({"alpha", "beta"}, {{"alpha:c1", 1}}));
        CHECK_FALSE(HasError(errors, "manifest.requires"));
    }
    SUBCASE("a missing mod is manifest.requires") {
        LoadedMod alpha = CanonicalMod("alpha");
        alpha.manifest.requirements.push_back(
            ModRequirement{"beta", "1.x", json::object()});
        alpha.manifest.raw["requires"] =
            json::array({json{{"mod", "beta"}, {"version", "1.x"}}});
        std::vector<LoadedMod> mods = {alpha};
        const auto errors = SemanticValidator(SchemaDir()).ValidateMatchSet(
            mods, MakeDeck({"alpha"}, {{"alpha:c1", 1}}));
        CHECK(HasError(errors, "manifest.requires", "#/mod/requires/0"));
        CHECK(HasMessage(errors, "manifest.requires", "not active"));
    }
    SUBCASE("an incompatible version is manifest.requires") {
        LoadedMod alpha = CanonicalMod("alpha");
        alpha.manifest.requirements.push_back(
            ModRequirement{"beta", "1.x", json::object()});
        alpha.manifest.raw["requires"] =
            json::array({json{{"mod", "beta"}, {"version", "1.x"}}});
        LoadedMod beta = CanonicalMod("beta");
        beta.manifest.version = "2.0.0";
        std::vector<LoadedMod> mods = {alpha, beta};
        const auto errors = SemanticValidator(SchemaDir()).ValidateMatchSet(
            mods, MakeDeck({"alpha", "beta"}, {{"alpha:c1", 1}}));
        CHECK(HasError(errors, "manifest.requires", "#/mod/requires/0"));
        CHECK(HasMessage(errors, "manifest.requires", "2.0.0"));
    }
}

TEST_CASE("rule verify: two mutations on one step warn") {
    LoadedMod mod = CanonicalMod();
    MutationDef first =
        CanonicalMutation("has_tag($rule, 'uni:draw_penalty')");
    MutationDef second = first;
    second.id = "m2";
    second.mutation_id = "alpha:m2";
    second.raw["identifier"] = "alpha:m2";
    mod.manifest.modifies.push_back(
        ModModification{"rule", first.target, "", json::object()});
    mod.mutations.push_back(first);
    mod.mutations.push_back(second);
    const auto warnings =
        SemanticValidator(SchemaDir()).WarningsOf(mod);
    CHECK(HasWarning(warnings, "mutation.conflict"));
}

// --- budgets ---------------------------------------------------------------

TEST_CASE("rule verify: the 64-step and 256-node budgets are enforced") {
    SUBCASE("65 steps is a step.invalid at the steps pointer") {
        json steps = json::array();
        for (int i = 0; i < 65; ++i) {
            steps.push_back(json{{"advance_turn", json::object()}});
        }
        TempMods mods;
        mods.Write("alpha", "mod.json", ManifestV1("alpha"));
        mods.Write("alpha", "rules/r.json",
                   RuleFile("r", "after:play", json(), steps));
        const LoadResult loaded = ScanModsDirectory(mods.root.string());
        CHECK(HasError(loaded.errors, "step.invalid", "#/rule/steps"));
        CHECK(HasMessage(loaded.errors, "step.invalid", "maximum is 64"));
    }
    SUBCASE("64 steps is accepted") {
        json steps = json::array();
        for (int i = 0; i < 64; ++i) {
            steps.push_back(json{{"advance_turn", json::object()}});
        }
        TempMods mods;
        mods.Write("alpha", "mod.json", ManifestV1("alpha"));
        mods.Write("alpha", "rules/r.json",
                   RuleFile("r", "after:play", json(), steps));
        const LoadResult loaded = ScanModsDirectory(mods.root.string());
        CHECK(loaded.ok());
    }
    SUBCASE("257 expression nodes is a step.invalid") {
        std::string expression = "1";
        for (int i = 0; i < 128; ++i) expression += " + 1";
        TempMods mods;
        mods.Write("alpha", "mod.json", ManifestV1("alpha"));
        mods.Write("alpha", "rules/r.json",
                   RuleFile("r", "after:play", json(),
                            json::array({json{{"draw_cards",
                                               {{"target", "@next"},
                                                {"count",
                                                 expression}}}}})));
        const LoadResult loaded = ScanModsDirectory(mods.root.string());
        CHECK(HasError(loaded.errors, "step.invalid",
                       "#/rule/steps/0/draw_cards/count"));
        CHECK(HasMessage(loaded.errors, "step.invalid", "limit is 256"));
    }
    SUBCASE("the verifier rechecks a hand-built canonical body") {
        LoadedMod mod = CanonicalMod();
        json steps = json::array();
        for (int i = 0; i < 65; ++i) {
            steps.push_back(json{{"advance_turn", json::object()}});
        }
        AddCanonicalRule(mod, "r", "after:play", json(), steps);
        const auto errors =
            SemanticValidator(SchemaDir()).ValidateMod(mod);
        CHECK(HasError(errors, "step.invalid", "#/rule/steps"));
    }
}

// --- end to end ------------------------------------------------------------

TEST_CASE("rule verify: canonical if/let/open_window loads and validates") {
    TempMods mods;
    mods.Write("alpha", "mod.json", ManifestV1("alpha"));
    mods.Write("alpha", "rules/flow.json",
               RuleFile(
                   "flow", "after:play", "defined($played)",
                   json::array(
                       {json{{"let",
                              {{"name", "next_seat"}, {"value", "@next"}}}},
                        json{{"if",
                              {{"when", "defined($next_seat)"},
                               {"then",
                                json::array({json{{"draw_cards",
                                                   {{"target", "$next_seat"},
                                                    {"count", 1}}}}})}}}},
                        json{{"open_window",
                              {{"responders", "@next"},
                               {"if_nobody_responds",
                                json::array({json{
                                    {"skip_turn", json{{"target", "@next"}}}}})}}}}})));
    const LoadResult loaded = ScanModsDirectory(mods.root.string());
    REQUIRE(loaded.ok());
    REQUIRE(loaded.mods.size() == 1);
    REQUIRE(loaded.mods[0].rules.size() == 1);
    const BehaviorGraph& graph = loaded.mods[0].rules[0].hooks[0].graph;
    CHECK(graph.expressions.count("s0#let") == 1);
    CHECK(graph.conditions.count("s1#when") == 1);
    const auto errors =
        SemanticValidator(SchemaDir()).ValidateMod(loaded.mods[0]);
    CHECK(errors.empty());
}
