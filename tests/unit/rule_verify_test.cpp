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

std::string ManifestV1WithRequires(const std::string& id,
                                   const std::string& required,
                                   const std::string& selector = {}) {
    json body = {{"identifier", id}, {"name", id}, {"version", "1.0.0"}};
    if (!required.empty()) {
        body["requires"] = json::array(
            {json{{"mod", required}, {"version", "1.x"}}});
    }
    if (!selector.empty()) {
        body["modifies"] = json::array(
            {json{{"kind", "rule"}, {"selector", selector}}});
    }
    return json{{"format_version", "1.0.0"}, {"mod", body}}.dump();
}

std::string MutationFile(const std::string& id, const std::string& target,
                         const std::string& selector_verb) {
    return json{{"format_version", "1.0.0"},
                {"mutation",
                 {{"identifier", id},
                  {"target", target},
                  {"replace_step",
                   {{"verb", selector_verb}, {"with", json::array()}}}}}}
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
    mod.manifest.raw = {{"identifier", id},
                        {"name", id},
                        {"version", "1.0.0"}};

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

MutationDef MutationOn(const std::string& mod, const std::string& id,
                       const std::string& target) {
    MutationDef mutation = CanonicalMutation(target);
    mutation.id = id;
    mutation.namespace_id = mod;
    mutation.mutation_id = mod + ":" + id;
    mutation.raw["identifier"] = mutation.mutation_id;
    return mutation;
}

MutationDef MutationById(const std::string& mod, const std::string& id,
                         const std::string& target, const std::string& step) {
    MutationDef mutation = MutationOn(mod, id, target);
    mutation.step_verb.reset();
    mutation.step_id = step;
    mutation.action = "remove_step";
    mutation.raw = {{"identifier", mutation.mutation_id},
                    {"target", target},
                    {"remove_step", {{"id", step}}}};
    return mutation;
}

/** @brief A canonical mutation with one authored step list under `key`. */
MutationDef StepMutation(const std::string& mod, const std::string& id,
                         const std::string& target, const std::string& action,
                         const std::string& key, const json& steps) {
    MutationDef mutation;
    mutation.id = id;
    mutation.namespace_id = mod;
    mutation.mutation_id = mod + ":" + id;
    mutation.canonical = true;
    mutation.target = target;
    mutation.action = action;
    mutation.step_verb = "draw_cards";
    mutation.path = "/tmp/uni_rule_verify/" + mod + "/mutations/" + id + ".json";
    json body = {{"verb", "draw_cards"}};
    body[key] = steps;
    mutation.action_body = body;
    mutation.raw = {{"identifier", mutation.mutation_id},
                    {"target", target},
                    {action, body}};
    if (action == "wrap") {
        if (key == "before") {
            mutation.before = steps;
        } else {
            mutation.after = steps;
        }
    } else {
        mutation.steps = steps;
    }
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
                       "#/rule/steps/0/draw_cards"));
        CHECK(HasMessage(loaded.errors, "step.invalid",
                         "requires 'count' or 'from_debt'"));
    }
    SUBCASE("draw_cards rejects count beside from_debt") {
        const json step = json{{"draw_cards",
                                json{{"target", "@next"},
                                     {"count", 2},
                                     {"from_debt", true}}}};
        TempMods mods;
        mods.Write("alpha", "mod.json", ManifestV1("alpha"));
        mods.Write("alpha", "rules/r.json",
                   RuleFile("r", "after:play", json(), json::array({step})));
        const LoadResult loaded = ScanModsDirectory(mods.root.string());
        CHECK(HasError(loaded.errors, "step.invalid",
                       "#/rule/steps/0/draw_cards/from_debt"));
        CHECK(HasMessage(loaded.errors, "step.invalid", "not both"));
    }
    SUBCASE("draw_cards rejects from_debt false without count") {
        const json step = json{{"draw_cards",
                                json{{"target", "@next"},
                                     {"from_debt", false}}}};
        TempMods mods;
        mods.Write("alpha", "mod.json", ManifestV1("alpha"));
        mods.Write("alpha", "rules/r.json",
                   RuleFile("r", "after:play", json(), json::array({step})));
        const LoadResult loaded = ScanModsDirectory(mods.root.string());
        CHECK(HasError(loaded.errors, "step.invalid",
                       "#/rule/steps/0/draw_cards/from_debt"));
        CHECK(HasMessage(loaded.errors, "step.invalid", "must be true"));
    }
    SUBCASE("draw_cards accepts from_debt true alone") {
        const json step = json{{"draw_cards",
                                json{{"target", "@next"},
                                     {"from_debt", true}}}};
        TempMods mods;
        mods.Write("alpha", "mod.json", ManifestV1("alpha"));
        mods.Write("alpha", "rules/r.json",
                   RuleFile("r", "after:play", json(), json::array({step})));
        const LoadResult loaded = ScanModsDirectory(mods.root.string());
        CHECK(loaded.ok());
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
    SUBCASE("emit_signal is accepted") {
        const json step = json{
            {"emit_signal",
             json{{"name", "dice_rolled"},
                  {"payload", json{{"source", "dice_roll"}}}}}};
        TempMods mods;
        mods.Write("alpha", "mod.json", ManifestV1("alpha"));
        mods.Write("alpha", "rules/r.json",
                   RuleFile("r", "after:play", json(), json::array({step})));
        const LoadResult loaded = ScanModsDirectory(mods.root.string());
        CHECK_FALSE(HasError(loaded.errors, "step.invalid",
                             "#/rule/steps/0/emit_signal"));
        CHECK_FALSE(HasMessage(loaded.errors, "step.invalid",
                               "unknown step verb"));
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

// --- prompt answers as typed step variables -------------------------------

TEST_CASE("rule verify: a prompt answer binds the step id as a typed variable") {
    const auto write_choice = [](TempMods& mods) {
        mods.Write("alpha", "properties/choice.json",
                   R"({"format_version":"1.0.0","property":)"
                   R"({"identifier":"alpha:choice","scope":"match",)"
                   R"("type":"string"}})");
    };

    SUBCASE("choose_color answers a string for the following steps") {
        TempMods mods;
        mods.Write("alpha", "mod.json", ManifestV1("alpha"));
        write_choice(mods);
        mods.Write("alpha", "rules/r.json",
                   RuleFile("r", "after:play", json(),
                            json::array(
                                {json{{"prompt",
                                       json{{"kind", "choose_color"},
                                            {"target", "@self"}}},
                                      {"id", "pick"}},
                                 json{{"set",
                                       "@match.alpha:choice = $pick"}}})));
        const LoadResult loaded = ScanModsDirectory(mods.root.string());
        CHECK_FALSE(HasError(loaded.errors, "step.invalid"));
        CHECK(loaded.ok());
    }

    SUBCASE("choose_player answers a seat usable as a selector") {
        TempMods mods;
        mods.Write("alpha", "mod.json", ManifestV1("alpha"));
        mods.Write("alpha", "rules/r.json",
                   RuleFile(
                       "r", "after:play", json(),
                       json::array(
                           {json{{"prompt",
                                  json{{"kind", "choose_player"},
                                       {"target", "@self"}}},
                                 {"id", "pick_player"}},
                            json{{"draw_cards",
                                  json{{"target", "$pick_player"},
                                       {"count", 1}}}},
                            json{{"swap_hands",
                                  json{{"a", "$pick_player"},
                                       {"b", "@self"}}}}})));
        const LoadResult loaded = ScanModsDirectory(mods.root.string());
        CHECK_FALSE(HasError(loaded.errors, "step.invalid"));
        CHECK(loaded.ok());
    }

    SUBCASE("a read before the prompt is an unknown variable") {
        TempMods mods;
        mods.Write("alpha", "mod.json", ManifestV1("alpha"));
        write_choice(mods);
        mods.Write("alpha", "rules/r.json",
                   RuleFile("r", "after:play", json(),
                            json::array(
                                {json{{"set",
                                       "@match.alpha:choice = $pick"}},
                                 json{{"prompt",
                                       json{{"kind", "choose_color"},
                                            {"target", "@self"}}},
                                      {"id", "pick"}}})));
        const LoadResult loaded = ScanModsDirectory(mods.root.string());
        CHECK(HasError(loaded.errors, "step.invalid",
                       "#/rule/steps/0/set"));
        CHECK(HasMessage(loaded.errors, "step.invalid",
                         "unknown variable $pick"));
    }

    SUBCASE("a choose_yes_no answer is not a selector") {
        TempMods mods;
        mods.Write("alpha", "mod.json", ManifestV1("alpha"));
        mods.Write("alpha", "rules/r.json",
                   RuleFile("r", "after:play", json(),
                            json::array(
                                {json{{"prompt",
                                       json{{"kind", "choose_yes_no"},
                                            {"target", "@self"}}},
                                      {"id", "pick"}},
                                 json{{"draw_cards",
                                       json{{"target", "$pick"},
                                            {"count", 1}}}}})));
        const LoadResult loaded = ScanModsDirectory(mods.root.string());
        CHECK(HasError(loaded.errors, "step.invalid",
                       "#/rule/steps/1/draw_cards/target"));
        CHECK(HasMessage(loaded.errors, "step.invalid",
                         "must select a seat or a card"));
    }

    SUBCASE("a branch-local prompt does not leak into its sibling") {
        TempMods mods;
        mods.Write("alpha", "mod.json", ManifestV1("alpha"));
        write_choice(mods);
        const json branch = json{
            {"if",
             json{{"when", "@match.turn >= 0"},
                  {"then",
                   json::array({json{{"prompt",
                                      json{{"kind", "choose_color"},
                                           {"target", "@self"}}},
                                     {"id", "pick"}}})},
                  {"else",
                   json::array({json{{"set",
                                      "@match.alpha:choice = $pick"}}})}}}};
        mods.Write("alpha", "rules/r.json",
                   RuleFile("r", "after:play", json(),
                            json::array({branch})));
        const LoadResult loaded = ScanModsDirectory(mods.root.string());
        CHECK(HasError(loaded.errors, "step.invalid",
                       "#/rule/steps/0/if/else/0/set"));
        CHECK(HasMessage(loaded.errors, "step.invalid",
                         "unknown variable $pick"));
    }
}

// --- prompt ids are new and immutable bindings -----------------------------

TEST_CASE("rule verify: a prompt id is a new, immutable binding") {
    const auto write_choice = [](TempMods& mods) {
        mods.Write("alpha", "properties/choice.json",
                   R"({"format_version":"1.0.0","property":)"
                   R"({"identifier":"alpha:choice","scope":"match",)"
                   R"("type":"string"}})");
    };

    SUBCASE("a prompt id colliding with the drawn card is a load error") {
        TempMods mods;
        mods.Write("alpha", "mod.json", ManifestV1("alpha"));
        write_choice(mods);
        mods.Write("alpha", "rules/r.json",
                   RuleFile("r", "after:draw", json(),
                            json::array(
                                {json{{"prompt",
                                       json{{"kind", "choose_color"},
                                            {"target", "@self"}}},
                                      {"id", "card"}},
                                 json{{"set",
                                       "@match.alpha:choice = $card"}}})));
        const LoadResult loaded = ScanModsDirectory(mods.root.string());
        CHECK(HasError(loaded.errors, "step.invalid", "#/rule/steps/0/id"));
        CHECK(HasMessage(loaded.errors, "step.invalid",
                         "prompt id 'card' is already bound"));
    }

    SUBCASE("a prompt id cannot retype an optional event variable") {
        TempMods mods;
        mods.Write("alpha", "mod.json", ManifestV1("alpha"));
        write_choice(mods);
        mods.Write("alpha", "rules/r.json",
                   RuleFile("r", "after:draw", json(),
                            json::array(
                                {json{{"prompt",
                                       json{{"kind", "choose_color"},
                                            {"target", "@self"}}},
                                      {"id", "player"}},
                                 json{{"set",
                                       "@match.alpha:choice = $player"}}})));
        const LoadResult loaded = ScanModsDirectory(mods.root.string());
        CHECK(HasError(loaded.errors, "step.invalid", "#/rule/steps/0/id"));
        CHECK(HasMessage(loaded.errors, "step.invalid",
                         "prompt id 'player' is already bound"));
    }

    SUBCASE("a prompt id cannot collide with an earlier step") {
        TempMods mods;
        mods.Write("alpha", "mod.json", ManifestV1("alpha"));
        write_choice(mods);
        mods.Write("alpha", "rules/r.json",
                   RuleFile("r", "after:play", json(),
                            json::array(
                                {json{{"let",
                                       json{{"name", "pick"},
                                            {"value", "'red'"}}}},
                                 json{{"prompt",
                                       json{{"kind", "choose_color"},
                                            {"target", "@self"}}},
                                      {"id", "pick"}}})));
        const LoadResult loaded = ScanModsDirectory(mods.root.string());
        CHECK(HasError(loaded.errors, "step.invalid", "#/rule/steps/1/id"));
        CHECK(HasMessage(loaded.errors, "step.invalid",
                         "prompt id 'pick' is already bound"));
    }

    SUBCASE("a later let cannot rebind the answer") {
        TempMods mods;
        mods.Write("alpha", "mod.json", ManifestV1("alpha"));
        write_choice(mods);
        mods.Write("alpha", "rules/r.json",
                   RuleFile("r", "after:play", json(),
                            json::array(
                                {json{{"prompt",
                                       json{{"kind", "choose_color"},
                                            {"target", "@self"}}},
                                      {"id", "pick"}},
                                 json{{"let",
                                       json{{"name", "pick"},
                                            {"value", "'blue'"}}}},
                                 json{{"set",
                                       "@match.alpha:choice = $pick"}}})));
        const LoadResult loaded = ScanModsDirectory(mods.root.string());
        CHECK(HasError(loaded.errors, "step.invalid",
                       "#/rule/steps/1/let/name"));
        CHECK(HasMessage(loaded.errors, "step.invalid",
                         "cannot rebind the prompt answer '$pick'"));
    }
}

// --- a guarded prompt binds only on the guard-true path --------------------

TEST_CASE("rule verify: a guarded prompt answer is optional") {
    const auto write_choice = [](TempMods& mods) {
        mods.Write("alpha", "properties/choice.json",
                   R"({"format_version":"1.0.0","property":)"
                   R"({"identifier":"alpha:choice","scope":"match",)"
                   R"("type":"string"}})");
    };
    const json prompt = json{
        {"prompt", json{{"kind", "choose_color"}, {"target", "@self"}}},
        {"id", "pick"},
        {"when", "@match.turn > 5"}};

    SUBCASE("an unguarded read after the guarded prompt is a load error") {
        TempMods mods;
        mods.Write("alpha", "mod.json", ManifestV1("alpha"));
        write_choice(mods);
        mods.Write("alpha", "rules/r.json",
                   RuleFile("r", "after:play", json(),
                            json::array(
                                {prompt,
                                 json{{"set",
                                       "@match.alpha:choice = $pick"}}})));
        const LoadResult loaded = ScanModsDirectory(mods.root.string());
        CHECK(HasError(loaded.errors, "step.invalid", "#/rule/steps/1/set"));
        CHECK(HasMessage(loaded.errors, "step.invalid",
                         "variable $pick may be unbound; guard it with "
                         "defined($pick)"));
    }

    SUBCASE("a defined() guard lets the following step read it") {
        TempMods mods;
        mods.Write("alpha", "mod.json", ManifestV1("alpha"));
        write_choice(mods);
        mods.Write("alpha", "rules/r.json",
                   RuleFile("r", "after:play", json(),
                            json::array(
                                {prompt,
                                 json{{"set",
                                       "@match.alpha:choice = $pick"},
                                      {"when", "defined($pick)"}}})));
        const LoadResult loaded = ScanModsDirectory(mods.root.string());
        CHECK_FALSE(HasError(loaded.errors, "step.invalid"));
        CHECK(loaded.ok());
    }
}

// --- only a bridged member property takes a string answer -----------------

TEST_CASE("rule verify: a string cannot be written to an unbridged member property") {
    TempMods mods;
    mods.Write("alpha", "mod.json", ManifestV1("alpha"));
    mods.Write("alpha", "attributes/color.json",
               R"({"format_version":"1.0.0","attribute":)"
               R"({"identifier":"alpha:color","visibility":"public"}})");
    mods.Write("alpha", "attributes/color/red.json",
               R"({"format_version":"1.0.0","attribute_member":)"
               R"({"attribute":"alpha:color","identifier":"alpha:red",)"
               R"("order":0}})");
    mods.Write("alpha", "properties/choice.json",
               R"({"format_version":"1.0.0","property":)"
               R"({"identifier":"alpha:choice","scope":"match",)"
               R"("type":"member","attribute":"alpha:color"}})");
    mods.Write("alpha", "rules/r.json",
               RuleFile("r", "after:play", json(),
                        json::array(
                            {json{{"prompt",
                                   json{{"kind", "choose_color"},
                                        {"target", "@self"}}},
                                  {"id", "pick"}},
                             json{{"set",
                                   "@match.alpha:choice = $pick"}}})));
    const LoadResult loaded = ScanModsDirectory(mods.root.string());
    CHECK(HasError(loaded.errors, "step.invalid", "#/rule/steps/1/set"));
    CHECK(HasMessage(loaded.errors, "step.invalid",
                     "expected member_set, got string"));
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

// --- playable (Phase-4 bridge) --------------------------------------------

TEST_CASE("rule verify: playable takes the drawn card") {
    LoadedMod mod = CanonicalMod();
    AddCanonicalRule(mod, "p", "after:draw", "playable($card)",
                     json::array({json{{"emit_signal", json{{"name", "drawable"}}}}}));
    const auto errors = SemanticValidator(SchemaDir()).ValidateMod(mod);
    CHECK_FALSE(HasError(errors, "rule.when"));
    CHECK_FALSE(HasError(errors, "step.invalid"));
}

TEST_CASE("rule verify: a non-card playable argument is a load error") {
    LoadedMod mod = CanonicalMod();
    AddCanonicalRule(mod, "p", "after:draw", "playable(@self)", json::array());
    const auto errors = SemanticValidator(SchemaDir()).ValidateMod(mod);
    CHECK(HasError(errors, "rule.when", "#/rule/when"));
    CHECK(HasMessage(errors, "rule.when", "playable needs a card"));
}

// --- roll_table and outcome_is --------------------------------------------

TEST_CASE("rule verify: roll_table and outcome_is load together") {
    LoadedMod mod = CanonicalMod();
    TableDef loot;
    loot.id = "loot";
    loot.namespace_id = "alpha";
    loot.table_id = "alpha:loot";
    mod.tables.push_back(loot);

    AddCanonicalRule(
        mod, "r", "after:play", "outcome_is('six')",
        json::array({json{{"roll_table", json{{"table", "loot"}}}},
                     json{{"emit_signal", json{{"name", "rolled"}}}}}));
    const auto errors = SemanticValidator(SchemaDir()).ValidateMod(mod);
    for (const char* check : {"rule.when", "step.invalid", "ref.table", "op.type"}) {
        CHECK_FALSE(HasError(errors, check));
    }
}

// --- optional event variables and short-circuit guards --------------------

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
    SUBCASE("a bare tag is a local declaration") {
        LoadedMod mod = CanonicalMod();
        mod.cards[0].tags.push_back("wild");
        mod.manifest.tag_uses = {"wild"};
        mod.manifest.raw["tags"] = json{{"uses", {"wild"}}};
        const auto errors = SemanticValidator(SchemaDir()).ValidateMod(mod);
        CHECK_FALSE(HasError(errors, "manifest.tags"));
        const auto warnings =
            SemanticValidator(SchemaDir()).WarningsOf(mod);
        CHECK_FALSE(HasWarning(warnings, "tag.undefined"));
    }
    SUBCASE("a bare tag with no definer warns in the active set") {
        LoadedMod alpha = CanonicalMod("alpha");
        alpha.manifest.tag_uses = {"ghost"};
        alpha.manifest.raw["tags"] = json{{"uses", {"ghost"}}};
        LoadedMod uni = CanonicalMod("uni");
        const auto warnings =
            SemanticValidator(SchemaDir()).WarningsOfSet({alpha, uni});
        CHECK(HasWarning(warnings, "tag.undefined",
                         "#/mod/tags/uses/0"));
    }
    SUBCASE("a malformed tag is still a manifest error") {
        LoadedMod mod = CanonicalMod();
        mod.manifest.tag_uses = {"not a tag"};
        mod.manifest.raw["tags"] = json{{"uses", {"not a tag"}}};
        const auto errors = SemanticValidator(SchemaDir()).ValidateMod(mod);
        CHECK(HasError(errors, "manifest.tags", "#/mod/tags/uses/0"));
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
        CHECK(HasError(errors, "manifest.modifies", mod.path));
        CHECK(HasMessage(errors, "manifest.modifies", "at step 's0'"));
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
    SUBCASE("a two-mod cycle is manifest.requires.cycle") {
        LoadedMod alpha = CanonicalMod("alpha");
        alpha.manifest.requirements.push_back(
            ModRequirement{"beta", "1.x", json::object()});
        alpha.manifest.raw["requires"] =
            json::array({json{{"mod", "beta"}, {"version", "1.x"}}});
        LoadedMod beta = CanonicalMod("beta");
        beta.manifest.requirements.push_back(
            ModRequirement{"alpha", "1.x", json::object()});
        beta.manifest.raw["requires"] =
            json::array({json{{"mod", "alpha"}, {"version", "1.x"}}});
        std::vector<LoadedMod> mods = {alpha, beta};
        const auto errors = SemanticValidator(SchemaDir()).ValidateMatchSet(
            mods, MakeDeck({"alpha", "beta"}, {{"alpha:c1", 1}}));
        std::size_t cycles = 0;
        for (const LoadError& error : errors) {
            if (error.check == "manifest.requires.cycle") ++cycles;
        }
        CHECK(cycles == 1);
        CHECK(HasMessage(errors, "manifest.requires.cycle",
                         "alpha -> beta -> alpha"));
    }
    SUBCASE("a self-cycle is manifest.requires.cycle") {
        LoadedMod alpha = CanonicalMod("alpha");
        alpha.manifest.requirements.push_back(
            ModRequirement{"alpha", "1.x", json::object()});
        alpha.manifest.raw["requires"] =
            json::array({json{{"mod", "alpha"}, {"version", "1.x"}}});
        std::vector<LoadedMod> mods = {alpha};
        const auto errors = SemanticValidator(SchemaDir()).ValidateMatchSet(
            mods, MakeDeck({"alpha"}, {{"alpha:c1", 1}}));
        CHECK(HasError(errors, "manifest.requires.cycle", "#/mod/requires/0"));
        CHECK(HasMessage(errors, "manifest.requires.cycle", "alpha -> alpha"));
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

TEST_CASE("rule verify: a v1 mutation target cannot be a card id") {
    LoadedMod mod = CanonicalMod();
    MutationDef mutation = CanonicalMutation("alpha:c1");
    mod.manifest.modifies.push_back(
        ModModification{"rule", mutation.target, "", json::object()});
    mod.mutations.push_back(mutation);
    const auto errors =
        SemanticValidator(SchemaDir()).ValidateMod(mod);
    CHECK(HasError(errors, "mutation.target", "#/mutation/target"));
    CHECK(HasMessage(errors, "mutation.target", "card id"));
}

TEST_CASE("rule verify: mutation step lists compile against the target rule schema") {
    const std::string target = "has_tag($rule, 'uni:draw_penalty')";

    const auto beta_with_rule = [](const std::string& event,
                                   const json& steps,
                                   const std::vector<std::string>& tags =
                                       {"uni:draw_penalty"}) {
        LoadedMod beta = CanonicalMod("beta");
        AddCanonicalRule(beta, "draw", event, json(), steps);
        beta.rules.back().tags = tags;
        return beta;
    };
    const auto alpha_with_mutation = [&target](const MutationDef& mutation,
                                               bool declare_rule = true) {
        LoadedMod alpha = CanonicalMod("alpha");
        if (declare_rule) {
            alpha.manifest.modifies.push_back(
                ModModification{"rule", target, "", json::object()});
        }
        alpha.mutations.push_back(mutation);
        return alpha;
    };
    const auto validate = [](const LoadedMod& alpha, const LoadedMod& beta) {
        return SemanticValidator(SchemaDir()).ValidateSet({alpha, beta}).errors;
    };
    const json draw_one =
        json{{"draw_cards", json{{"target", "@next"}, {"count", 1}}}};
    const json draw_direction =
        json{{"draw_cards",
              json{{"target", "@next"},
                   {"count", json{{"expression", "@match.direction"}}}}}};
    const json draw_player =
        json{{"draw_cards",
              json{{"target", "@next"}, {"count", "$player.hand_size"}}}};
    const json draw_guarded =
        json{{"draw_cards", json{{"target", "@next"}, {"count", 1}}},
             {"when", "defined($played)"}};
    const json set_beta_mark =
        json{{"set", "$played.beta:mark = true"}};

    SUBCASE("the loader end-to-end path names the authored file and step") {
        TempMods mods;
        mods.Write("beta", "mod.json", ManifestV1("beta"));
        mods.Write(
            "beta", "rules/draw.json",
            json{{"format_version", "1.0.0"},
                 {"rule",
                  {{"identifier", "beta:draw"},
                   {"event", "after:play"},
                   {"tags", json::array({"uni:draw_penalty"})},
                   {"steps", json::array({draw_one})}}}}
                .dump());
        mods.Write(
            "alpha", "mod.json",
            json{{"format_version", "1.0.0"},
                 {"mod",
                  {{"identifier", "alpha"},
                   {"name", "alpha"},
                   {"version", "1.0.0"},
                   {"modifies", json::array({json{{"kind", "rule"},
                                                  {"selector", target}}})}}}}
                .dump());
        mods.Write(
            "alpha", "mutations/m.json",
            json{{"format_version", "1.0.0"},
                 {"mutation",
                  {{"identifier", "alpha:m"},
                   {"target", target},
                   {"replace_step",
                    {{"verb", "draw_cards"},
                     {"with", json::array({json{{"frobnicate", json::object()}}})}}}}}}
                .dump());
        LoadResult loaded = ScanModsDirectory(mods.root.string());
        REQUIRE(loaded.ok());
        REQUIRE(loaded.mods.size() == 2);
        const auto errors =
            SemanticValidator(SchemaDir()).ValidateSet(loaded.mods).errors;
        CHECK(HasError(errors, "mutation.steps",
                       "#/mutation/replace_step/with/0/frobnicate"));
        CHECK(HasMessage(errors, "mutation.steps", "unknown step verb"));
        const std::string expected =
            (mods.root / "alpha" / "mutations" / "m.json").string();
        bool named_file = false;
        for (const LoadError& error : errors) {
            if (error.check == "mutation.steps"
                && error.path.rfind(expected + "#", 0) == 0) {
                named_file = true;
            }
        }
        CHECK(named_file);
    }

    SUBCASE("an unknown verb in a with list is a mutation.steps error") {
        const auto errors = validate(
            alpha_with_mutation(StepMutation(
                "alpha", "m", target, "replace_step", "with",
                json::array({json{{"frobnicate", json::object()}}}))),
            beta_with_rule("after:play", json::array({draw_one})));
        CHECK(HasError(errors, "mutation.steps",
                       "#/mutation/replace_step/with/0/frobnicate"));
        CHECK(HasMessage(errors, "mutation.steps", "unknown step verb"));
    }

    SUBCASE("a wrongly typed argument points at its own pointer") {
        const auto errors = validate(
            alpha_with_mutation(StepMutation(
                "alpha", "m", target, "replace_step", "with",
                json::array({draw_direction}))),
            beta_with_rule("after:play", json::array({draw_one})));
        CHECK(HasError(errors, "mutation.steps",
                       "#/mutation/replace_step/with/0/draw_cards/count"));
        CHECK(HasMessage(errors, "mutation.steps", "expected int"));
    }

    SUBCASE("an optional variable outside a guard is rejected") {
        const auto errors = validate(
            alpha_with_mutation(StepMutation(
                "alpha", "m", target, "replace_step", "with",
                json::array({draw_player}))),
            beta_with_rule("before:win_check", json::array()));
        CHECK(HasError(errors, "mutation.steps",
                       "#/mutation/replace_step/with/0/draw_cards/count"));
        CHECK(HasMessage(errors, "mutation.steps", "may be unbound"));
    }

    SUBCASE("the 64-step budget applies to a mutation list") {
        json steps = json::array();
        for (int i = 0; i < 65; ++i) {
            steps.push_back(json{{"advance_turn", json::object()}});
        }
        const auto errors = validate(
            alpha_with_mutation(StepMutation("alpha", "m", target,
                                             "replace_step", "with", steps)),
            beta_with_rule("after:play", json::array()));
        CHECK(HasError(errors, "mutation.steps",
                       "#/mutation/replace_step/with"));
        CHECK(HasMessage(errors, "mutation.steps", "maximum is 64"));
    }

    SUBCASE("the target selects the rule whose schema is used") {
        /* INFO: only the tagged rule binds `$played`; the untagged rule uses
         *       `before:win_check`, where the variable does not exist. A
         *       mutation that matches only the tagged rule must not compile
         *       against the untagged one. */
        LoadedMod beta = CanonicalMod("beta");
        AddCanonicalRule(beta, "tagged", "after:play", json(), json::array());
        beta.rules.back().tags = {"uni:draw_penalty"};
        AddCanonicalRule(beta, "untagged", "before:win_check", json(),
                         json::array());
        const auto errors = validate(
            alpha_with_mutation(StepMutation(
                "alpha", "m", target, "replace_step", "with",
                json::array({draw_guarded}))),
            beta);
        CHECK_FALSE(HasError(errors, "mutation.steps"));
    }

    SUBCASE("a property write inside a step needs modifies") {
        LoadedMod beta =
            beta_with_rule("after:play", json::array({draw_one}));
        cardschema::PropertyDef mark;
        mark.identifier = "beta:mark";
        mark.scope = "card";
        mark.type = "bool";
        beta.card_schema.properties.push_back(mark);

        const MutationDef mutation =
            StepMutation("alpha", "m", target, "replace_step", "with",
                         json::array({set_beta_mark}));
        const auto undeclared = validate(alpha_with_mutation(mutation), beta);
        CHECK(HasError(undeclared, "manifest.modifies", mutation.path));
        CHECK(HasMessage(undeclared, "manifest.modifies", "beta:mark"));

        LoadedMod declared = alpha_with_mutation(mutation);
        declared.manifest.modifies.push_back(
            ModModification{"property", "beta:mark", "", json::object()});
        const auto errors = validate(declared, beta);
        CHECK_FALSE(HasError(errors, "manifest.modifies"));
        CHECK_FALSE(HasError(errors, "mutation.steps"));
    }

    SUBCASE("writable_by bounds a write inside a mutation step") {
        LoadedMod beta =
            beta_with_rule("after:play", json::array({draw_one}));
        cardschema::PropertyDef mark;
        mark.identifier = "beta:mark";
        mark.scope = "card";
        mark.type = "bool";
        mark.writable_by = {"beta"};
        beta.card_schema.properties.push_back(mark);

        LoadedMod alpha = alpha_with_mutation(
            StepMutation("alpha", "m", target, "replace_step", "with",
                         json::array({set_beta_mark})));
        alpha.manifest.modifies.push_back(
            ModModification{"property", "beta:mark", "", json::object()});
        const auto errors = validate(alpha, beta);
        CHECK(HasError(errors, "property.writable_by", "/mutations/m.json"));
        CHECK_FALSE(HasError(errors, "manifest.modifies"));
    }
}

TEST_CASE("rule verify: every canonical mutation action compiles its lists") {
    const std::string target = "has_tag($rule, 'uni:draw_penalty')";
    const json good = json::array({json{{"advance_turn", json::object()}}});
    const json bad = json::array({json{{"frobnicate", json::object()}}});

    LoadedMod beta = CanonicalMod("beta");
    AddCanonicalRule(beta, "draw", "after:play", json(), json::array());
    beta.rules.back().tags = {"uni:draw_penalty"};

    const auto validate = [&](const MutationDef& mutation) {
        LoadedMod alpha = CanonicalMod("alpha");
        alpha.manifest.modifies.push_back(
            ModModification{"rule", target, "", json::object()});
        alpha.mutations.push_back(mutation);
        return SemanticValidator(SchemaDir()).ValidateSet({alpha, beta}).errors;
    };

    SUBCASE("insert_before and insert_after compile their steps list") {
        auto errors = validate(StepMutation("alpha", "m", target,
                                            "insert_before", "steps", bad));
        CHECK(HasError(errors, "mutation.steps",
                       "#/mutation/insert_before/steps/0/frobnicate"));

        errors = validate(
            StepMutation("alpha", "m", target, "insert_after", "steps", good));
        CHECK_FALSE(HasError(errors, "mutation.steps"));
    }

    SUBCASE("wrap compiles before and after independently") {
        MutationDef mutation =
            StepMutation("alpha", "m", target, "wrap", "before", good);
        mutation.after = bad;
        mutation.action_body["after"] = bad;
        auto errors = validate(mutation);
        CHECK(HasError(errors, "mutation.steps",
                       "#/mutation/wrap/after/0/frobnicate"));
        CHECK_FALSE(HasError(errors, "mutation.steps",
                             "#/mutation/wrap/before"));

        mutation = StepMutation("alpha", "m", target, "wrap", "before", good);
        mutation.after = good;
        mutation.action_body["after"] = good;
        errors = validate(mutation);
        CHECK_FALSE(HasError(errors, "mutation.steps"));
    }

    SUBCASE("remove_step compiles no list") {
        MutationDef mutation = MutationById("alpha", "m", target, "draw_one");
        mutation.action_body = json{{"id", "draw_one"}};
        mutation.raw["remove_step"] = mutation.action_body;
        CHECK_FALSE(HasError(validate(mutation), "mutation.steps"));
    }

    SUBCASE("an unknown action is a mutation.action error") {
        MutationDef mutation =
            StepMutation("alpha", "m", target, "frobnicate", "with", good);
        CHECK(HasError(validate(mutation), "mutation.action", "#/mutation"));
    }
}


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

// --- writable_by and the definition edits -----------------------------------

TEST_CASE("rule verify: a property's writable_by bounds every writer") {
    const auto add_property = [](LoadedMod& mod,
                                 const std::string& identifier,
                                 const std::vector<std::string>& writers) {
        cardschema::PropertyDef property;
        property.identifier = identifier;
        property.scope = "card";
        property.type = "bool";
        property.writable_by = writers;
        mod.card_schema.properties.push_back(property);
        AddCanonicalRule(
            mod, "r", "after:play", json(),
            json::array({json{{"set", "$played." + identifier + " = true"}}}));
    };

    SUBCASE("the owner only denies a foreign writer") {
        LoadedMod mod = CanonicalMod("beta");
        add_property(mod, "axe:mark", {"axe"});
        mod.manifest.modifies.push_back(
            ModModification{"property", "axe:mark", "", json::object()});
        const auto errors =
            SemanticValidator(SchemaDir()).ValidateMod(mod);
        CHECK(HasError(errors, "property.writable_by"));
        CHECK(HasMessage(errors, "property.writable_by", "at step 's0'"));
    }
    SUBCASE("a writer named in writable_by may write") {
        LoadedMod mod = CanonicalMod("beta");
        add_property(mod, "axe:mark", {"beta"});
        mod.manifest.modifies.push_back(
            ModModification{"property", "axe:mark", "", json::object()});
        const auto errors =
            SemanticValidator(SchemaDir()).ValidateMod(mod);
        CHECK_FALSE(HasError(errors, "property.writable_by"));
    }
    SUBCASE("an empty writable_by means the owner only") {
        LoadedMod mod = CanonicalMod("beta");
        add_property(mod, "axe:mark", {});
        mod.manifest.modifies.push_back(
            ModModification{"property", "axe:mark", "", json::object()});
        const auto errors =
            SemanticValidator(SchemaDir()).ValidateMod(mod);
        CHECK(HasError(errors, "property.writable_by"));
    }
    SUBCASE("a non-empty list that omits the owner denies the owner") {
        LoadedMod mod = CanonicalMod("alpha");
        add_property(mod, "alpha:mark", {"beta"});
        const auto errors =
            SemanticValidator(SchemaDir()).ValidateMod(mod);
        CHECK(HasError(errors, "property.writable_by"));
    }
    SUBCASE("the owner may write when the list names it") {
        LoadedMod mod = CanonicalMod("alpha");
        add_property(mod, "alpha:mark", {"alpha", "beta"});
        const auto errors =
            SemanticValidator(SchemaDir()).ValidateMod(mod);
        CHECK_FALSE(HasError(errors, "property.writable_by"));
    }
}

TEST_CASE("rule verify: definitions are edits, ordinary rule verbs are not") {
    SUBCASE("a foreign member definition needs an attribute declaration") {
        LoadedMod mod = CanonicalMod("beta");
        cardschema::MemberDef member;
        member.identifier = "beta:gold";
        member.attribute = "axe:color";
        member.file =
            "/tmp/uni_rule_verify/beta/attributes/color/gold.json";
        member.attribute_pointer = "/attribute_member/attribute";
        mod.card_schema.members.push_back(member);
        auto errors = SemanticValidator(SchemaDir()).ValidateMod(mod);
        CHECK(HasError(errors, "manifest.modifies", member.file));
        CHECK(HasMessage(errors, "manifest.modifies", "axe:color"));
        bool pointer = false;
        for (const LoadError& error : errors) {
            if (error.check == "manifest.modifies"
                && error.path
                       == member.file + "#/attribute_member/attribute") {
                pointer = true;
            }
        }
        CHECK(pointer);

        mod.manifest.modifies.push_back(
            ModModification{"attribute", "axe:color", "", json::object()});
        errors = SemanticValidator(SchemaDir()).ValidateMod(mod);
        CHECK_FALSE(HasError(errors, "manifest.modifies"));
    }
    SUBCASE("a member definition on the mod's own attribute passes") {
        LoadedMod mod = CanonicalMod("beta");
        cardschema::MemberDef member;
        member.identifier = "beta:gold";
        member.attribute = "beta:color";
        member.file = "/tmp/uni_rule_verify/beta/attributes/color/gold.json";
        member.attribute_pointer = "/attribute_member/attribute";
        mod.card_schema.members.push_back(member);
        const auto errors =
            SemanticValidator(SchemaDir()).ValidateMod(mod);
        CHECK_FALSE(HasError(errors, "manifest.modifies"));
    }
    SUBCASE("selecting or choosing a foreign member needs no declaration") {
        LoadedMod mod = CanonicalMod("beta");
        AddCanonicalRule(
            mod, "r", "after:play", "defined($played)",
            json::array(
                {json{{"choose",
                       {{"card", "$played"}, {"attribute", "axe:color"}}}},
                 json{{"set_member",
                       {{"card", "$played"},
                        {"slot", "color"},
                        {"member", "axe:red"}}}}}));
        const auto errors =
            SemanticValidator(SchemaDir()).ValidateMod(mod);
        CHECK_FALSE(HasError(errors, "manifest.modifies"));
    }
    SUBCASE("applying a foreign status needs no declaration") {
        LoadedMod mod = CanonicalMod("beta");
        AddCanonicalRule(
            mod, "r", "after:play", json(),
            json::array(
                {json{{"add_status",
                       {{"target", "@next"}, {"status", "axe:debt"}}}},
                 json{{"transfer_status",
                       {{"from", "@self"},
                        {"to", "@next"},
                        {"status", "axe:debt"}}}},
                 json{{"gather_status",
                       {{"status", "axe:debt"},
                        {"into", "@next"},
                        {"add", 2},
                        {"except", "@attacker"}}}},
                 json{{"remove_status",
                       {{"target", "@next"}, {"status", "axe:debt"}}}}}));
        const auto errors =
            SemanticValidator(SchemaDir()).ValidateMod(mod);
        CHECK_FALSE(HasError(errors, "manifest.modifies"));
        CHECK_FALSE(HasError(errors, "step.unknown_verb"));
    }
    SUBCASE("extending a foreign kind needs a kind declaration") {
        LoadedMod mod = CanonicalMod("beta");
        cardschema::KindTemplate kind;
        kind.identifier = "beta:fancy";
        kind.extends = "axe:base";
        kind.file = "/tmp/uni_rule_verify/beta/kinds/fancy.json";
        kind.extends_pointer = "/kind/extends";
        mod.card_schema.kinds.push_back(kind);
        auto errors = SemanticValidator(SchemaDir()).ValidateMod(mod);
        CHECK(HasError(errors, "manifest.modifies", kind.file));
        CHECK(HasMessage(errors, "manifest.modifies", "axe:base"));
        bool pointer = false;
        for (const LoadError& error : errors) {
            if (error.check == "manifest.modifies"
                && error.path == kind.file + "#/kind/extends") {
                pointer = true;
            }
        }
        CHECK(pointer);

        mod.manifest.modifies.push_back(
            ModModification{"kind", "axe:base", "", json::object()});
        errors = SemanticValidator(SchemaDir()).ValidateMod(mod);
        CHECK_FALSE(HasError(errors, "manifest.modifies"));
    }
    SUBCASE("extending the mod's own kind passes") {
        LoadedMod mod = CanonicalMod("beta");
        cardschema::KindTemplate kind;
        kind.identifier = "beta:fancy";
        kind.extends = "beta:base";
        kind.file = "/tmp/uni_rule_verify/beta/kinds/fancy.json";
        kind.extends_pointer = "/kind/extends";
        mod.card_schema.kinds.push_back(kind);
        const auto errors =
            SemanticValidator(SchemaDir()).ValidateMod(mod);
        CHECK_FALSE(HasError(errors, "manifest.modifies"));
    }
    SUBCASE("a foreign status definition needs a status declaration") {
        LoadedMod mod = CanonicalMod("beta");
        StatusDef status;
        status.id = "debt";
        status.namespace_id = "beta";
        status.status_id = "axe:debt";
        status.path = "/tmp/uni_rule_verify/beta/statuses/debt.json";
        mod.statuses.push_back(status);
        auto set = SemanticValidator(SchemaDir()).ValidateSet({mod});
        CHECK(HasError(set.errors, "manifest.modifies", status.path));

        mod.manifest.modifies.push_back(
            ModModification{"status", "axe:debt", "", json::object()});
        set = SemanticValidator(SchemaDir()).ValidateSet({mod});
        CHECK_FALSE(HasError(set.errors, "manifest.modifies"));
    }
}


// --- modifies matching ------------------------------------------------------

TEST_CASE("rule verify: modifies selectors compare canonically, not as text") {
    SUBCASE("a property substring does not authorize a shorter key") {
        LoadedMod mod = CanonicalMod();
        cardschema::PropertyDef property;
        property.identifier = "uni:mark";
        property.scope = "card";
        property.type = "bool";
        mod.card_schema.properties.push_back(property);
        mod.manifest.modifies.push_back(
            ModModification{"property", "uni:mark_extra", "", json::object()});
        AddCanonicalRule(
            mod, "r", "after:play", json(),
            json::array({json{{"set", "$played.uni:mark = true"}}}));
        const auto errors =
            SemanticValidator(SchemaDir()).ValidateMod(mod);
        CHECK(HasError(errors, "manifest.modifies", mod.path));
        CHECK(HasMessage(errors, "manifest.modifies", "uni:mark"));
    }
    SUBCASE("whitespace differences in one rule expression authorize it") {
        LoadedMod mod = CanonicalMod();
        MutationDef mutation =
            CanonicalMutation("has_tag($rule,'uni:draw_penalty')");
        mod.manifest.modifies.push_back(ModModification{
            "rule", "has_tag( $rule , 'uni:draw_penalty' )", "", json::object()});
        mod.mutations.push_back(mutation);
        const auto errors =
            SemanticValidator(SchemaDir()).ValidateMod(mod);
        CHECK_FALSE(HasError(errors, "manifest.modifies"));
    }
    SUBCASE("whitespace inside a quoted literal is significant") {
        LoadedMod mod = CanonicalMod();
        MutationDef mutation =
            CanonicalMutation("has_tag($rule, 'uni:draw penalty')");
        mod.manifest.modifies.push_back(ModModification{
            "rule", "has_tag($rule,'uni:drawpenalty')", "", json::object()});
        mod.mutations.push_back(mutation);
        const auto errors =
            SemanticValidator(SchemaDir()).ValidateMod(mod);
        CHECK(HasError(errors, "manifest.modifies"));
    }
}

// --- rule source paths ------------------------------------------------------

TEST_CASE("rule verify: diagnostics name the rule's real source file") {
    SUBCASE("a deferred when error points at the rule file") {
        TempMods mods;
        mods.Write("alpha", "mod.json", ManifestV1("alpha"));
        mods.Write("alpha", "rules/r.json",
                   RuleFile("r", "after:play", "$played.ghost > 0",
                            json::array()));
        const LoadResult loaded = ScanModsDirectory(mods.root.string());
        REQUIRE(loaded.ok());
        REQUIRE(loaded.mods.size() == 1);
        const auto errors =
            SemanticValidator(SchemaDir()).ValidateMod(loaded.mods[0]);
        const std::string expected =
            (mods.root / "alpha" / "rules" / "r.json").string();
        bool found = false;
        for (const LoadError& error : errors) {
            if (error.check == "rule.when"
                && error.path.rfind(expected + "#", 0) == 0) {
                found = true;
            }
        }
        CHECK(found);
    }
    SUBCASE("a step error points at the rule file") {
        TempMods mods;
        mods.Write("alpha", "mod.json", ManifestV1("alpha"));
        mods.Write("alpha", "rules/r.json",
                   RuleFile("r", "after:play", json(),
                            json::array({json{{"advance_turn", json::object()}}})));
        LoadResult loaded = ScanModsDirectory(mods.root.string());
        REQUIRE(loaded.ok());
        REQUIRE(loaded.mods.size() == 1);
        REQUIRE(loaded.mods[0].rules.size() == 1);
        loaded.mods[0].rules[0].raw["steps"] =
            json::array({json{{"frobnicate", json::object()}}});
        const auto errors =
            SemanticValidator(SchemaDir()).ValidateMod(loaded.mods[0]);
        const std::string expected =
            (mods.root / "alpha" / "rules" / "r.json").string();
        bool found = false;
        for (const LoadError& error : errors) {
            if (error.check == "step.invalid"
                && error.path.rfind(expected + "#", 0) == 0) {
                found = true;
            }
        }
        CHECK(found);
    }
    SUBCASE("a cross-mod write names the rule file and the compiled node") {
        LoadedMod mod = CanonicalMod("beta");
        cardschema::PropertyDef property;
        property.identifier = "axe:mark";
        property.scope = "card";
        property.type = "bool";
        mod.card_schema.properties.push_back(property);
        RuleDef& rule = AddCanonicalRule(
            mod, "r", "after:play", json(),
            json::array({json{{"set", "$played.axe:mark = true"}}}));
        rule.path = "/tmp/uni_rule_verify/beta/rules/authored.json";
        const auto errors =
            SemanticValidator(SchemaDir()).ValidateMod(mod);
        bool found = false;
        for (const LoadError& error : errors) {
            if (error.check != "manifest.modifies") continue;
            if (error.path == rule.path
                && error.message.find("at step 's0'") != std::string::npos) {
                found = true;
            }
        }
        CHECK(found);
        CHECK_FALSE(HasError(errors, "manifest.modifies", "/rules.json"));
    }
}

// --- conflict warnings ------------------------------------------------------

TEST_CASE("rule verify: conflicts match id against verb and equivalent targets") {
    const std::string target = "has_tag($rule, 'uni:draw_penalty')";
    SUBCASE("an id selector matches the same step addressed by verb") {
        LoadedMod game = CanonicalMod("game");
        AddCanonicalRule(
            game, "debt", "after:play", json(),
            json::array({json{{"id", "debt"},
                              {"draw_cards",
                               {{"target", "@next"}, {"count", 1}}}}}));
        LoadedMod alpha = CanonicalMod("alpha");
        alpha.mutations.push_back(
            MutationById("alpha", "m1", target, "debt"));
        LoadedMod beta = CanonicalMod("beta");
        beta.mutations.push_back(MutationOn("beta", "m2", target));
        const auto warnings = SemanticValidator(SchemaDir()).WarningsOfSet(
            {game, alpha, beta});
        CHECK(HasWarning(warnings, "mutation.conflict"));
    }
    SUBCASE("equivalent targets with different spacing conflict") {
        LoadedMod alpha = CanonicalMod("alpha");
        alpha.mutations.push_back(
            MutationOn("alpha", "m1", "has_tag($rule,'uni:draw_penalty')"));
        LoadedMod beta = CanonicalMod("beta");
        beta.mutations.push_back(
            MutationOn("beta", "m2", "has_tag( $rule , 'uni:draw_penalty' )"));
        const auto warnings = SemanticValidator(SchemaDir()).WarningsOfSet(
            {alpha, beta});
        CHECK(HasWarning(warnings, "mutation.conflict"));
    }
    SUBCASE("an after ordering exempts the pair") {
        LoadedMod alpha = CanonicalMod("alpha");
        alpha.mutations.push_back(MutationOn("alpha", "m1", target));
        LoadedMod beta = CanonicalMod("beta");
        MutationDef ordered = MutationOn("beta", "m2", target);
        ordered.raw["after"] = "alpha:m1";
        beta.mutations.push_back(ordered);
        const auto warnings = SemanticValidator(SchemaDir()).WarningsOfSet(
            {alpha, beta});
        CHECK_FALSE(HasWarning(warnings, "mutation.conflict"));
    }
    SUBCASE("a string-bodied set step matches its id against verb set") {
        LoadedMod game = CanonicalMod("game");
        AddCanonicalRule(
            game, "debt", "after:play", json(),
            json::array({json{{"id", "debt"},
                              {"set", "$played.game:mark = true"}}}));
        LoadedMod alpha = CanonicalMod("alpha");
        alpha.mutations.push_back(
            MutationById("alpha", "m1", target, "debt"));
        LoadedMod beta = CanonicalMod("beta");
        MutationDef by_verb = MutationOn("beta", "m2", target);
        by_verb.step_verb = "set";
        beta.mutations.push_back(by_verb);
        const auto warnings = SemanticValidator(SchemaDir()).WarningsOfSet(
            {game, alpha, beta});
        CHECK(HasWarning(warnings, "mutation.conflict"));
    }
}

// --- load-path wiring -------------------------------------------------------

TEST_CASE("rule verify: ValidateLoadedMods runs the set-level checks") {
    SUBCASE("a missing requires rejects the requiring mod") {
        TempMods mods;
        mods.Write("alpha", "mod.json",
                   ManifestV1WithRequires("alpha", "ghost"));
        LoadResult loaded = ScanModsDirectory(mods.root.string());
        REQUIRE(loaded.ok());
        REQUIRE(loaded.mods.size() == 1);
        ValidateLoadedMods(loaded, SemanticValidator(SchemaDir()));
        CHECK(loaded.mods.empty());
        CHECK(HasError(loaded.errors, "manifest.requires", "#/mod/requires/0"));
        REQUIRE(loaded.reports.size() == 1);
        CHECK_FALSE(loaded.reports[0].ok);
        CHECK(HasError(loaded.reports[0].errors, "manifest.requires"));
    }
    SUBCASE("a cross-mod mutation conflict is attached to the load result") {
        const std::string target = "has_tag($rule, 'uni:draw_penalty')";
        TempMods mods;
        mods.Write("alpha", "mod.json",
                   ManifestV1WithRequires("alpha", "", target));
        mods.Write("alpha", "mutations/m.json",
                   MutationFile("alpha:m1", target, "draw_cards"));
        mods.Write("beta", "mod.json",
                   ManifestV1WithRequires("beta", "", target));
        mods.Write("beta", "mutations/m.json",
                   MutationFile("beta:m2", target, "draw_cards"));
        LoadResult loaded = ScanModsDirectory(mods.root.string());
        REQUIRE(loaded.ok());
        REQUIRE(loaded.mods.size() == 2);
        ValidateLoadedMods(loaded, SemanticValidator(SchemaDir()));
        CHECK(HasWarning(loaded.warnings, "mutation.conflict"));
    }
}

// --- set error merging ------------------------------------------------------

TEST_CASE("rule verify: ValidateSet keeps the errors of every non-empty stage") {
    LoadedMod alpha = CanonicalMod("alpha");

    LoadedMod beta = CanonicalMod("beta");
    CardDef duplicate;
    duplicate.id = "c2";
    duplicate.namespace_id = "beta";
    duplicate.kind_id = "beta:c1";
    beta.cards.push_back(duplicate);

    LoadedMod gamma = CanonicalMod("gamma");
    gamma.manifest.requirements.push_back(ModRequirement{"ghost", "1.x"});

    LoadedMod delta = CanonicalMod("delta");
    EventDef event;
    event.id = "evt";
    event.namespace_id = "delta";
    event.event_id = "axe:evt";
    delta.events.push_back(event);

    const auto set =
        SemanticValidator(SchemaDir()).ValidateSet({alpha, beta, gamma, delta});
    CHECK(HasError(set.errors, "id.duplicate"));
    CHECK(HasError(set.errors, "manifest.requires"));
    CHECK(HasError(set.errors, "event.id.namespace"));
}
