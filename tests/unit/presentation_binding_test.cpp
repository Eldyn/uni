#include <doctest/doctest.h>

#include <match/content_wiring.hpp>
#include <match/engine/match_assembler.hpp>
#include <match/modload/binding_definition_keys.hpp>
#include <match/modload/mod_loader.hpp>
#include <match/modload/semantic_validator.hpp>
#include <match/view/defs_builder.hpp>
#include <match/view/event_audience.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <vector>

#include <unistd.h>

/**
 * @file presentation_binding_test.cpp
 * @brief The presentation binding file kind: loader, namespace rule, schema
 *        and key table, validator checks (events, matcher, audiences,
 *        relation, beats, sounds, log line), vocabulary guards against the
 *        client sources, and the `defs` manifest with its golden file.
 *
 * Set `UNI_UPDATE_GOLDEN=1` to rewrite the golden file. A normal run never
 * rewrites it.
 */

namespace fs = std::filesystem;
namespace keys = match::modload::binding_keys;

using match::modload::LoadError;
using match::modload::LoadResult;
using match::modload::LoadWarning;
using match::modload::ScanModsDirectory;
using nlohmann::json;

namespace {

fs::path ProjectRoot() {
    fs::path path(__FILE__);
    while (!path.empty()) {
        std::error_code error;
        if (fs::is_directory(path / "contract" / "schemas", error)) {
            return path;
        }
        const fs::path parent = path.parent_path();
        if (parent == path) break;
        path = parent;
    }
    return {};
}

std::string SchemaDir() {
    return (ProjectRoot() / "contract" / "schemas").string();
}

struct TempModsRoot {
    fs::path root;
    TempModsRoot() {
        static int counter = 0;
        root = fs::temp_directory_path()
             / ("uni_binding_" + std::to_string(::getpid()) + "_"
                + std::to_string(counter++));
        fs::remove_all(root);
        fs::create_directories(root);
    }
    ~TempModsRoot() { fs::remove_all(root); }

    void Write(const std::string& relative,
               const std::string& contents) const {
        const fs::path file = root / relative;
        fs::create_directories(file.parent_path());
        std::ofstream out(file);
        out << contents;
    }
};

std::string ManifestFor(const std::string& id) {
    return R"({"format_version":"1.0.0","mod":{"identifier":")" + id + R"(","name":"t","version":"1"}})";
}

bool HasCheck(const std::vector<LoadError>& errors, const std::string& check) {
    return std::any_of(errors.begin(), errors.end(),
                       [&](const LoadError& e) { return e.check == check; });
}

bool HasWarning(const std::vector<LoadWarning>& warnings,
                const std::string& check) {
    return std::any_of(
        warnings.begin(), warnings.end(),
        [&](const LoadWarning& w) { return w.check == check; });
}

std::string ReadText(const fs::path& path) {
    std::ifstream in(path);
    REQUIRE_MESSAGE(in.good(), "cannot read " << path);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

const char* kAppleEvent = R"({
  "format_version": "1.0.0",
  "event": {
    "uni:description": { "uni:identifier": "my_mod:apple_eaten" },
    "uni:payload": {
      "uni:fields": {
        "target": { "uni:type": "seat", "uni:audience": "all" },
        "color": { "uni:type": "color", "uni:audience": "actor" },
        "count": { "uni:type": "integer", "uni:audience": "all" },
        "secret": { "uni:type": "string" }
      }
    }
  }
})";

const char* kSoundBundle = R"({
  "id": "sfx", "license": "CC0-1.0", "author": "a",
  "slots": { "sound": [ { "tier": "low", "value": "munch" } ] }
})";

std::string PresentBlock(const std::string& extra = "") {
    return R"({
      "beats": [ [ { "op": "shake", "target": "screen" } ] ],
      "sounds": [ { "sound": "sfx.ui.tick" } ],
      "log": { "variants": [ "log_a", "log_b" ],
                   "params": { "count": { "field": "count" },
                                   "who": { "actor": true } } },
      "glossary": "my_mod:apple")" + extra + R"(
    })";
}

std::string BindingFile(const std::string& identifier,
                        const std::string& event,
                        const std::string& cases) {
    return R"({
  "format_version": "1.0.0",
  "binding": {
    "description": { "identifier": ")" + identifier + R"(" },
    "event": ")" + event + R"(",
    "cases": )" + cases + R"(
  }
})";
}

std::string OneCase(const std::string& tests = "[]",
                    const std::string& present = "") {
    return "[ { \"tests\": " + tests + ", \"present\": "
           + (present.empty() ? PresentBlock() : present) + " } ]";
}

LoadResult LoadMod(const std::string& binding_file,
                   const std::string& mod_id = "my_mod") {
    TempModsRoot root;
    root.Write(mod_id + "/mod.json", ManifestFor(mod_id));
    root.Write(mod_id + "/events/apple_eaten.json", kAppleEvent);
    root.Write(mod_id + "/assets/sfx/index.json", kSoundBundle);
    root.Write(mod_id + "/kinds/fruit.json",
               R"({"format_version":"1.0.0","kind":{"identifier":")" + mod_id +
                   R"(:fruit","title_format":"F","face":{"kind":"blank"},)"
                   R"("tags":[")" + mod_id + R"(:fruit"]}})");
    root.Write(mod_id + "/presentations/shown.json", binding_file);
    return ScanModsDirectory(root.root.string());
}

LoadResult LoadApple(const std::string& tests = "[]",
                     const std::string& present = "") {
    return LoadMod(BindingFile("my_mod:shown", "my_mod:apple_eaten",
                               OneCase(tests, present)));
}

std::vector<LoadError> Validate(const LoadResult& loaded) {
    match::modload::SemanticValidator validator(SchemaDir());
    return validator.ValidateMod(loaded.mods.at(0));
}

std::vector<LoadWarning> Warnings(const LoadResult& loaded) {
    match::modload::SemanticValidator validator(SchemaDir());
    return validator.WarningsOf(loaded.mods.at(0));
}

std::string Describe(const std::vector<LoadError>& errors) {
    std::string text;
    for (const LoadError& e : errors) text += e.check + ": " + e.message + "\n";
    return text;
}

}  // namespace

// --- loader ----------------------------------------------------------------

TEST_CASE("binding: a version 1 file loads with its cases") {
    const LoadResult loaded = LoadApple(
        R"([ { "test": "relation", "role": "actor",
               "relation": "self" } ])");
    REQUIRE(loaded.ok());
    REQUIRE(loaded.mods.size() == 1);
    REQUIRE(loaded.mods[0].bindings.size() == 1);
    const match::modload::BindingDef& binding = loaded.mods[0].bindings[0];
    CHECK(binding.binding_id == "my_mod:shown");
    CHECK(binding.id == "shown");
    CHECK(binding.namespace_id == "my_mod");
    CHECK(binding.event == "my_mod:apple_eaten");
    REQUIRE(binding.cases.size() == 1);
    const auto& binding_case = binding.cases[0];
    REQUIRE(binding_case.tests.size() == 1);
    CHECK(binding_case.tests[0].test == "relation");
    CHECK(binding_case.tests[0].role == "actor");
    CHECK(binding_case.tests[0].relation == "self");
    CHECK(binding_case.beats.size() == 1);
    REQUIRE(binding_case.sounds.size() == 1);
    CHECK(binding_case.sounds[0].sound == "sfx.ui.tick");
    REQUIRE(binding_case.log.has_value());
    CHECK(binding_case.log->variants == std::vector<std::string>{"log_a", "log_b"});
    CHECK(binding_case.log->params.at("count").field == "count");
    CHECK(binding_case.log->params.at("who").actor);
    CHECK(binding_case.glossary == "my_mod:apple");
}

TEST_CASE("binding: raw is the v1 file object, not the legacy envelope") {
    const LoadResult loaded = LoadApple();
    REQUIRE(loaded.ok());
    const json& raw = loaded.mods[0].bindings[0].raw;
    REQUIRE(raw.is_object());
    CHECK(raw.contains(std::string(keys::kFormatVersion)));
    CHECK(raw.contains(std::string(keys::kBinding)));
    CHECK_FALSE(raw.contains("uni:format_version"));
    CHECK_FALSE(raw.contains("uni:binding"));
    CHECK(raw.at(std::string(keys::kFormatVersion)) == "1.0.0");
    const json& body = raw.at(std::string(keys::kBinding));
    CHECK(body.contains(std::string(keys::kDescription)));
    CHECK(body.contains(std::string(keys::kEvent)));
    CHECK(body.contains(std::string(keys::kCases)));
}

TEST_CASE("binding: the old presentation kind loads next to a binding") {
    TempModsRoot root;
    root.Write("my_mod/mod.json", ManifestFor("my_mod"));
    root.Write("my_mod/events/apple_eaten.json", kAppleEvent);
    root.Write("my_mod/presentations/lsd.json",
               R"({"format_version":"1.0.0","presentation":)"
               R"({"id":"lsd","target":"hand","modifiers":[)"
               R"({"kind":"face.override"}]}})");
    root.Write("my_mod/presentations/shown.json",
               BindingFile("my_mod:shown", "my_mod:apple_eaten", OneCase()));
    const LoadResult loaded = ScanModsDirectory(root.root.string());
    REQUIRE(loaded.ok());
    CHECK(loaded.mods[0].presentations.size() == 1);
    CHECK(loaded.mods[0].bindings.size() == 1);
}

TEST_CASE("binding: a mod with no presentation loads and validates") {
    TempModsRoot root;
    root.Write("my_mod/mod.json", ManifestFor("my_mod"));
    root.Write("my_mod/events/apple_eaten.json", kAppleEvent);
    const LoadResult loaded = ScanModsDirectory(root.root.string());
    REQUIRE(loaded.ok());
    CHECK(loaded.mods[0].bindings.empty());
    CHECK(loaded.mods[0].presentations.empty());
    CHECK(Validate(loaded).empty());
}

TEST_CASE("binding namespace rule: a mod defines binding ids in its own "
          "namespace only") {
    const LoadResult foreign = LoadMod(
        BindingFile("other_mod:shown", "my_mod:apple_eaten", OneCase()));
    CHECK_FALSE(foreign.ok());
    CHECK(HasCheck(foreign.errors, "binding.id.namespace"));
    const LoadResult uni_id = LoadMod(
        BindingFile("uni:shown", "my_mod:apple_eaten", OneCase()));
    CHECK(HasCheck(uni_id.errors, "binding.id.namespace"));
}

TEST_CASE("binding namespace rule: the uni mod may define a uni binding") {
    TempModsRoot root;
    root.Write("uni/mod.json", ManifestFor("uni"));
    root.Write("uni/presentations/skip.json",
               BindingFile("uni:skip_shown", "turn_skipped", OneCase()));
    const LoadResult loaded = ScanModsDirectory(root.root.string());
    REQUIRE(loaded.ok());
    CHECK(loaded.mods[0].bindings[0].binding_id == "uni:skip_shown");
}

TEST_CASE("binding file: two files with one id are a loader error") {
    TempModsRoot root;
    root.Write("my_mod/mod.json", ManifestFor("my_mod"));
    root.Write("my_mod/presentations/a.json",
               BindingFile("my_mod:same", "turn_skipped", OneCase()));
    root.Write("my_mod/presentations/b.json",
               BindingFile("my_mod:same", "turn_skipped", OneCase()));
    const LoadResult loaded = ScanModsDirectory(root.root.string());
    CHECK(HasCheck(loaded.errors, "binding.id.duplicate"));
}

TEST_CASE("binding file: a bad shape is a loader error") {
    const auto load = [](const std::string& text) {
        return LoadMod(text).errors;
    };
    CHECK(HasCheck(load(R"({"format_version":"1.0.0",)"
                        R"("binding":[]})"),
                   "envelope.type"));
    CHECK(HasCheck(load(R"({"format_version":"9.0.0",)"
                        R"("binding":{}})"),
                   "envelope.format_version"));
    CHECK(HasCheck(load(R"({"format_version":"1.0.0",)"
                        R"("binding":{"description":{}}})"),
                   "binding.identifier"));
    CHECK(HasCheck(load(R"({"format_version":"1.0.0","binding":{)"
                        R"("description":{"identifier":"my_mod:s"}}})"),
                   "binding.event"));
    CHECK(HasCheck(load(R"({"format_version":"1.0.0","binding":{)"
                        R"("description":{"identifier":"my_mod:s"},)"
                        R"("event":"turn_skipped"}})"),
                   "binding.cases"));
    CHECK(HasCheck(load(R"({"format_version":"1.0.0","binding":{)"
                        R"("description":{"identifier":"my_mod:s"},)"
                        R"("event":"turn_skipped",)"
                        R"("cases":[{"present":[]}]}})"),
                   "binding.present"));
}

TEST_CASE("binding file: more cases than the limit is a loader error") {
    std::string cases = "[";
    for (std::size_t index = 0; index <= keys::kMaxCases; ++index) {
        cases += (index == 0 ? "" : ",") + std::string(R"({"present":{)")
                 + R"("glossary":"my_mod:apple"}})";
    }
    cases += "]";
    const LoadResult loaded =
        LoadMod(BindingFile("my_mod:shown", "turn_skipped", cases));
    CHECK(HasCheck(loaded.errors, "binding.cases"));
}

// --- schema and key table --------------------------------------------------

TEST_CASE("binding: the schema and the key table agree") {
    std::ifstream in(fs::path(SchemaDir()) / "bindings.schema.json");
    REQUIRE(in.is_open());
    const json schema = json::parse(in);
    const json& top = schema.at("properties");
    CHECK(top.contains(std::string(keys::kFormatVersion)));
    CHECK(schema.at("required")
          == json::array({keys::kFormatVersion, keys::kBinding}));
    CHECK_FALSE(top.contains("uni:binding"));
    const json& binding =
        top.at(std::string(keys::kBinding)).at("properties");
    for (const std::string_view key :
         {keys::kDescription, keys::kEvent, keys::kCases, keys::kSelect}) {
        CHECK_MESSAGE(binding.contains(std::string(key)), key);
    }
    CHECK(binding.at(std::string(keys::kSelect)).at("enum")
          == json::array({keys::kSelectAll, keys::kSelectFirst}));
    const json& definitions = schema.at("$defs");
    const json& case_properties = definitions.at("case").at("properties");
    CHECK(case_properties.contains(std::string(keys::kTests)));
    CHECK(case_properties.contains(std::string(keys::kPresent)));
    const json& present = definitions.at("present").at("properties");
    for (const std::string_view key :
         {keys::kBeats, keys::kSounds, keys::kLog, keys::kGlossary}) {
        CHECK_MESSAGE(present.contains(std::string(key)), key);
    }
    const json& sound =
        present.at(std::string(keys::kSounds)).at("items").at("properties");
    for (const std::string_view key :
         {keys::kSound, keys::kVolume, keys::kPitch}) {
        CHECK_MESSAGE(sound.contains(std::string(key)), key);
    }
    const json& log =
        present.at(std::string(keys::kLog)).at("properties");
    CHECK(log.contains(std::string(keys::kVariants)));
    CHECK(log.contains(std::string(keys::kParams)));
    const json& param =
        log.at(std::string(keys::kParams)).at("additionalProperties")
            .at("properties");
    for (const std::string_view key :
         {keys::kParamField, keys::kParamValue, keys::kParamActor,
          keys::kParamStreak, keys::kParamKey, keys::kParamKeyField,
          keys::kParamDefault, keys::kParamCardPart,
          keys::kParamCause}) {
        CHECK_MESSAGE(param.contains(std::string(key)), key);
    }
    const json& test = definitions.at("test").at("properties");
    for (const std::string_view key :
         {keys::kTest, keys::kParamField, keys::kParamValue, keys::kParamActor,
          keys::kParamStreak, keys::kParamKey, keys::kParamKeyField,
          keys::kValues, keys::kTag, keys::kRole, keys::kRelation,
          keys::kNegate, keys::kAncestor, keys::kDepth}) {
        CHECK_MESSAGE(test.contains(std::string(key)), key);
    }
    CHECK(test.at(std::string(keys::kAncestor)).at("type") == "boolean");
    CHECK(test.at(std::string(keys::kDepth)).at("type") == "integer");
    CHECK(test.at(std::string(keys::kDepth)).at("minimum") == 1);
    CHECK(test.at(std::string(keys::kDepth)).at("maximum")
          == json(keys::kMaxCauseDepth));
    CHECK(test.at("test").at("enum")
          == json(std::vector<std::string_view>(keys::kBindingTests.begin(),
                                                keys::kBindingTests.end())));
    CHECK(keys::kBindingTests.size() == 10);
    CHECK(keys::kBindingTests.back() == keys::kCausedBy);
    CHECK(test.contains(std::string(keys::kRole)));
    CHECK(test.at(std::string(keys::kRole)).at("enum")
          == json::array({keys::kActorRole, keys::kTargetRole}));
    CHECK(test.at("relation").at("enum")
          == json::array({keys::kSelf, keys::kOther}));
}

TEST_CASE("binding validation: the file schema rejects an unknown key") {
    const LoadResult loaded = LoadApple(
        "[]", PresentBlock(R"(, "surprise": 1)"));
    REQUIRE(loaded.ok());
    CHECK(HasCheck(Validate(loaded), "schema.invalid"));
}

// --- validation: events ----------------------------------------------------

TEST_CASE("binding validation: a valid binding passes without warnings") {
    const LoadResult loaded = LoadApple(
        R"([ { "test": "equals", "field": "count", "value": 3 },
             { "test": "relation", "role": "target",
               "relation": "other" } ])");
    REQUIRE(loaded.ok());
    const auto errors = Validate(loaded);
    CAPTURE(Describe(errors));
    CHECK(errors.empty());
    CHECK(Warnings(loaded).empty());
}

TEST_CASE("binding validation: the event must be a known event") {
    LoadResult loaded = LoadApple();
    REQUIRE(loaded.ok());
    auto& binding = loaded.mods[0].bindings[0];
    binding.event = "my_mod:no_such_event";
    CHECK(HasCheck(Validate(loaded), "binding.event.unknown"));
    binding.event = "no_such_core_event";
    CHECK(HasCheck(Validate(loaded), "binding.event.unknown"));
    binding.event = "mod_event";
    CHECK(HasCheck(Validate(loaded), "binding.event.unknown"));
}

TEST_CASE("binding validation: a binding may name a core event") {
    LoadResult loaded = LoadApple();
    REQUIRE(loaded.ok());
    auto& binding = loaded.mods[0].bindings[0];
    binding.event = "turn_skipped";
    binding.cases[0].log->params.clear();
    CAPTURE(Describe(Validate(loaded)));
    CHECK(Validate(loaded).empty());
    binding.event = "near_win_entered";
    CHECK(Validate(loaded).empty());
}

TEST_CASE("binding validation: a mod cannot bind to the event of another "
          "mod") {
    LoadResult loaded = LoadApple();
    REQUIRE(loaded.ok());
    auto& binding = loaded.mods[0].bindings[0];
    binding.event = "other_mod:apple_eaten";
    CHECK(HasCheck(Validate(loaded), "binding.event.foreign"));
    binding.event = "my_mod:apple_eaten";
    CHECK_FALSE(HasCheck(Validate(loaded), "binding.event.foreign"));
    binding.event = "uni:apple_eaten";
    CHECK_FALSE(HasCheck(Validate(loaded), "binding.event.foreign"));
}

// --- validation: matcher and audiences -------------------------------------

TEST_CASE("binding validation: a test field must be a payload field") {
    LoadResult loaded = LoadApple(
        R"([ { "test": "exists", "field": "count" } ])");
    REQUIRE(loaded.ok());
    loaded.mods[0].bindings[0].cases[0].tests[0].field = "nobody";
    CHECK(HasCheck(Validate(loaded), "binding.field.unknown"));
}

TEST_CASE("binding validation: a field with the audience none is not "
          "readable") {
    LoadResult loaded = LoadApple(
        R"([ { "test": "exists", "field": "count" } ])");
    REQUIRE(loaded.ok());
    loaded.mods[0].bindings[0].cases[0].tests[0].field = "secret";
    const auto errors = Validate(loaded);
    CHECK(HasCheck(errors, "binding.field.audience"));
}

TEST_CASE("binding validation: a field with a partial audience is a "
          "warning") {
    LoadResult loaded = LoadApple(
        R"([ { "test": "exists", "field": "color" } ])");
    REQUIRE(loaded.ok());
    CHECK(Validate(loaded).empty());
    const auto warnings = Warnings(loaded);
    CHECK(HasWarning(warnings, "binding.field.audience.partial"));
    CHECK_FALSE(HasWarning(warnings, "binding.field.audience"));
}

TEST_CASE("binding validation: a core field with the audience owner warns") {
    LoadResult loaded = LoadApple(
        R"([ { "test": "exists", "field": "count" } ])");
    REQUIRE(loaded.ok());
    auto& binding = loaded.mods[0].bindings[0];
    binding.event = "cards_drawn";
    binding.cases[0].log->params.clear();
    binding.cases[0].tests[0].field = "cards";
    CHECK(Validate(loaded).empty());
    CHECK(HasWarning(Warnings(loaded), "binding.field.audience.partial"));
}

TEST_CASE("binding validation: a log parameter obeys the field rules") {
    LoadResult loaded = LoadApple();
    REQUIRE(loaded.ok());
    auto& params = loaded.mods[0].bindings[0].cases[0].log->params;
    params["count"].field = "nobody";
    CHECK(HasCheck(Validate(loaded), "binding.field.unknown"));
    params["count"].field = "secret";
    CHECK(HasCheck(Validate(loaded), "binding.field.audience"));
    params["count"].field = "color";
    CHECK(Validate(loaded).empty());
    CHECK(HasWarning(Warnings(loaded), "binding.field.audience.partial"));
}

TEST_CASE("binding validation: a log parameter has exactly one source") {
    LoadResult loaded = LoadApple();
    REQUIRE(loaded.ok());
    auto& params = loaded.mods[0].bindings[0].cases[0].log->params;
    params["count"].actor = true;
    CHECK(HasCheck(Validate(loaded), "binding.log.param"));
    params["count"] = match::modload::BindingParamDef{};
    CHECK(HasCheck(Validate(loaded), "binding.log.param"));
    params["count"].default_value = "none";
    CHECK(HasCheck(Validate(loaded), "binding.log.param"));
}

TEST_CASE("binding validation: a step target may read a payload field") {
    LoadResult loaded = LoadApple();
    REQUIRE(loaded.ok());
    auto& beat = loaded.mods[0].bindings[0].cases[0].beats[0];
    beat[0]["target"] = "$payload.target";
    CHECK(Validate(loaded).empty());
    beat[0]["target"] = "$payload.nobody";
    CHECK(HasCheck(Validate(loaded), "binding.field.unknown"));
    beat[0]["target"] = "$payload.secret";
    CHECK(HasCheck(Validate(loaded), "binding.field.audience"));
}

TEST_CASE("binding validation: unknown test words are errors") {
    LoadResult loaded = LoadApple(
        R"([ { "test": "exists", "field": "count" } ])");
    REQUIRE(loaded.ok());
    loaded.mods[0].bindings[0].cases[0].tests[0].test = "greater_than";
    CHECK(HasCheck(Validate(loaded), "binding.test.unknown"));
}

TEST_CASE("binding validation: a test needs its parameters") {
    LoadResult loaded = LoadApple(
        R"([ { "test": "exists", "field": "count" } ])");
    REQUIRE(loaded.ok());
    auto& test = loaded.mods[0].bindings[0].cases[0].tests[0];
    test.field.clear();
    CHECK(HasCheck(Validate(loaded), "binding.test.shape"));
}

TEST_CASE("binding validation: has_tag reads a tag that a card carries") {
    LoadResult loaded = LoadApple();
    REQUIRE(loaded.ok());
    auto& binding = loaded.mods[0].bindings[0];
    binding.event = "card_played";
    binding.cases[0].log->params.clear();
    match::modload::StreakTestDef test;
    test.test = "has_tag";
    test.tag = "my_mod:fruit";
    binding.cases[0].tests = {test};
    CAPTURE(Describe(Validate(loaded)));
    CHECK(Validate(loaded).empty());
    binding.cases[0].tests[0].tag = "my_mod:no_such_tag";
    CHECK(HasCheck(Validate(loaded), "binding.tag.unknown"));
    binding.cases[0].tests[0].tag = "badtag";
    CHECK(HasCheck(Validate(loaded), "binding.tag.syntax"));
    binding.cases[0].tests[0].tag = "my_mod:fruit";
    binding.event = "my_mod:apple_eaten";
    CHECK(HasCheck(Validate(loaded), "binding.field.unknown"));
}

TEST_CASE("binding validation: uni:own_log is a reserved tag bindings may test") {
    TempModsRoot root;
    root.Write("uni/mod.json", ManifestFor("uni"));
    root.Write("uni/assets/sfx/index.json", kSoundBundle);
    root.Write("uni/presentations/shown.json",
               BindingFile("uni:shown", "card_played", OneCase()));
    LoadResult loaded = ScanModsDirectory(root.root.string());
    REQUIRE(loaded.ok());
    auto& binding = loaded.mods[0].bindings[0];
    binding.cases[0].log->params.clear();
    match::modload::StreakTestDef test;
    test.test = "has_tag";
    test.tag = "uni:own_log";
    binding.cases[0].tests = {test};
    CAPTURE(Describe(Validate(loaded)));
    CHECK(Validate(loaded).empty());
}

// --- validation: relation --------------------------------------------------

TEST_CASE("binding validation: relation is allowed in a binding") {
    for (const char* role : {"actor", "target"}) {
        for (const char* relation : {"self", "other"}) {
            LoadResult loaded = LoadApple(
                std::string(R"([ { "test": "relation", "role": ")")
                + role + R"(", "relation": ")" + relation + R"(" } ])");
            REQUIRE(loaded.ok());
            CAPTURE(role);
            CAPTURE(relation);
            CHECK(Validate(loaded).empty());
        }
    }
}

TEST_CASE("binding validation: a relation needs a known role and value") {
    LoadResult loaded = LoadApple(
        R"([ { "test": "relation", "role": "actor",
               "relation": "self" } ])");
    REQUIRE(loaded.ok());
    auto& test = loaded.mods[0].bindings[0].cases[0].tests[0];
    test.relation = "friend";
    CHECK(HasCheck(Validate(loaded), "binding.relation.value"));
    test.relation = "self";
    test.role = "owner";
    CHECK(HasCheck(Validate(loaded), "binding.relation.role"));
    test.role.clear();
    CHECK(HasCheck(Validate(loaded), "binding.relation.role"));
}

TEST_CASE("binding validation: the target role needs a target payload "
          "field") {
    LoadResult loaded = LoadApple(
        R"([ { "test": "relation", "role": "target",
               "relation": "self" } ])");
    REQUIRE(loaded.ok());
    auto& binding = loaded.mods[0].bindings[0];
    binding.event = "card_played";
    binding.cases[0].log->params.clear();
    CHECK(HasCheck(Validate(loaded), "binding.relation.target"));
    binding.event = "turn_skipped";
    CHECK(Validate(loaded).empty());
}

TEST_CASE("binding validation: a streak cannot use relation") {
    TempModsRoot root;
    root.Write("my_mod/mod.json", ManifestFor("my_mod"));
    root.Write("my_mod/streaks/s.json", R"({
  "format_version": "1.0.0",
  "streak": {
    "uni:description": { "uni:identifier": "my_mod:s" },
    "uni:type": "total",
    "uni:matcher": { "uni:event": "turn_skipped", "uni:tests": [
      { "uni:test": "relation", "uni:relation": "self" } ] } } })");
    const LoadResult loaded = ScanModsDirectory(root.root.string());
    REQUIRE(loaded.ok());
    CHECK(HasCheck(Validate(loaded), "streak.test.relation"));
}

// --- validation: outputs ---------------------------------------------------

TEST_CASE("binding validation: a beat op must be in the vocabulary") {
    LoadResult loaded = LoadApple();
    REQUIRE(loaded.ok());
    auto& beat = loaded.mods[0].bindings[0].cases[0].beats[0];
    beat[0]["op"] = "teleport";
    CHECK(HasCheck(Validate(loaded), "binding.beat.op"));
    for (const std::string_view op : keys::kBeatOps) {
        beat[0]["op"] = std::string(op);
        CHECK_MESSAGE(Validate(loaded).empty(), op);
    }
}

TEST_CASE("binding validation: a beat step needs an op and a target") {
    LoadResult loaded = LoadApple();
    REQUIRE(loaded.ok());
    auto& beat = loaded.mods[0].bindings[0].cases[0].beats[0];
    beat[0].erase("target");
    CHECK(HasCheck(Validate(loaded), "binding.beat.shape"));
    beat = json::array();
    CHECK(HasCheck(Validate(loaded), "binding.beat.shape"));
}

TEST_CASE("binding validation: a sound id must exist") {
    LoadResult loaded = LoadApple();
    REQUIRE(loaded.ok());
    auto& sounds = loaded.mods[0].bindings[0].cases[0].sounds;
    sounds[0].sound = "sfx.no.such.sound";
    CHECK(HasCheck(Validate(loaded), "binding.sound.unknown"));
    sounds[0].sound = "munch";
    CAPTURE(Describe(Validate(loaded)));
    CHECK(Validate(loaded).empty());
    for (const std::string_view sound : keys::kCoreSoundIds) {
        sounds[0].sound = std::string(sound);
        CHECK_MESSAGE(Validate(loaded).empty(), sound);
    }
}

TEST_CASE("binding validation: a sound value of another mod is unknown") {
    LoadResult loaded = LoadApple();
    REQUIRE(loaded.ok());
    loaded.mods[0].bindings[0].cases[0].sounds[0].sound = "other_munch";
    CHECK(HasCheck(Validate(loaded), "binding.sound.unknown"));
}

TEST_CASE("binding validation: a cue id resolves and a foreign cue is named") {
    LoadResult loaded = LoadApple();
    REQUIRE(loaded.ok());
    match::modload::SoundCueDef cue;
    cue.id = "apple";
    loaded.mods[0].assets[0].sounds.push_back(cue);
    auto& sound = loaded.mods[0].bindings[0].cases[0].sounds[0].sound;

    sound = "apple";
    CHECK(Validate(loaded).empty());

    sound = "other_mod:apple";
    CHECK(HasCheck(Validate(loaded), "binding.sound.foreign"));
}

TEST_CASE("binding validation: log variant keys are checked") {
    LoadResult loaded = LoadApple();
    REQUIRE(loaded.ok());
    auto& log = *loaded.mods[0].bindings[0].cases[0].log;
    log.variants = {"has space"};
    CHECK(HasCheck(Validate(loaded), "binding.log.key"));
    log.variants = {};
    CHECK(HasCheck(Validate(loaded), "binding.log.key"));
    log.variants = {"log_a", "log_a"};
    CHECK(HasCheck(Validate(loaded), "binding.log.key"));
}

TEST_CASE("binding validation: a case must present something") {
    LoadResult loaded = LoadApple();
    REQUIRE(loaded.ok());
    auto& binding_case = loaded.mods[0].bindings[0].cases[0];
    binding_case.beats.clear();
    binding_case.sounds.clear();
    binding_case.log.reset();
    binding_case.glossary.clear();
    CHECK(HasCheck(Validate(loaded), "binding.empty"));
}

TEST_CASE("binding validation: the stage comes after derived and before "
          "texts") {
    TempModsRoot root;
    root.Write("my_mod/mod.json", ManifestFor("my_mod"));
    root.Write("my_mod/presentations/shown.json",
               BindingFile("my_mod:shown", "no_such_event", OneCase()));
    root.Write("my_mod/presentations/lsd.json",
               R"({"format_version":"1.0.0","presentation":)"
               R"({"id":"lsd","target":"hand","modifiers":[)"
               R"({"kind":"no.such.kind"}]}})");
    const LoadResult loaded = ScanModsDirectory(root.root.string());
    REQUIRE(loaded.ok());
    const auto errors = Validate(loaded);
    CHECK(HasCheck(errors, "binding.event.unknown"));
    CHECK(HasCheck(errors, "presentation.kind.unknown"));
}

TEST_CASE("binding validation: a presentation error never hides an earlier "
          "stage") {
    TempModsRoot root;
    root.Write("my_mod/mod.json", ManifestFor("my_mod"));
    root.Write("my_mod/streaks/s.json", R"({
  "format_version": "1.0.0",
  "streak": {
    "uni:description": { "uni:identifier": "my_mod:s" },
    "uni:type": "total",
    "uni:matcher": { "uni:event": "no_such_event" } } })");
    root.Write("my_mod/presentations/shown.json",
               BindingFile("my_mod:shown", "no_such_event", OneCase()));
    const LoadResult loaded = ScanModsDirectory(root.root.string());
    REQUIRE(loaded.ok());
    const auto errors = Validate(loaded);
    CHECK(HasCheck(errors, "streak.event.unknown"));
    CHECK_FALSE(HasCheck(errors, "binding.event.unknown"));
}

TEST_CASE("binding validation: a derived error comes before a binding "
          "error") {
    TempModsRoot root;
    root.Write("uni/mod.json", ManifestFor("uni"));
    root.Write("uni/derived/d.json", R"({
  "format_version": "1.0.0",
  "derived_event": {
    "uni:description": { "uni:identifier": "uni:near_win_entered" },
    "uni:emits": "no_such_event",
    "uni:open_on": [ { "uni:event": "card_played",
                       "uni:seat_field": "player" } ] } })");
    root.Write("uni/presentations/shown.json",
               BindingFile("uni:shown", "no_such_event", OneCase()));
    const LoadResult loaded = ScanModsDirectory(root.root.string());
    REQUIRE(loaded.ok());
    const auto errors = Validate(loaded);
    CHECK(HasCheck(errors, "derived.emits.unknown"));
    CHECK_FALSE(HasCheck(errors, "binding.event.unknown"));
}

TEST_CASE("binding validation: a warning is reported and keeps the mod") {
    TempModsRoot root;
    root.Write("my_mod/mod.json", ManifestFor("my_mod"));
    root.Write("my_mod/events/apple_eaten.json", kAppleEvent);
    root.Write("my_mod/presentations/shown.json",
               BindingFile("my_mod:shown", "my_mod:apple_eaten",
                           OneCase(R"([ { "test": "exists",
                                          "field": "color" } ])")));
    LoadResult loaded = ScanModsDirectory(root.root.string());
    REQUIRE(loaded.ok());
    match::modload::SemanticValidator validator(SchemaDir());
    match::modload::ValidateLoadedMods(loaded, validator);
    CHECK(loaded.mods.size() == 1);
    CHECK(HasWarning(loaded.warnings, "binding.field.audience.partial"));
    REQUIRE(loaded.reports.size() == 1);
    CHECK(loaded.reports[0].ok);
    CHECK(HasWarning(loaded.reports[0].warnings,
                     "binding.field.audience.partial"));
}

TEST_CASE("binding validation: an error removes the mod") {
    TempModsRoot root;
    root.Write("my_mod/mod.json", ManifestFor("my_mod"));
    root.Write("my_mod/presentations/shown.json",
               BindingFile("my_mod:shown", "no_such_event", OneCase()));
    LoadResult loaded = ScanModsDirectory(root.root.string());
    REQUIRE(loaded.ok());
    match::modload::SemanticValidator validator(SchemaDir());
    match::modload::ValidateLoadedMods(loaded, validator);
    CHECK(loaded.mods.empty());
    CHECK(HasCheck(loaded.errors, "binding.event.unknown"));
}

// --- vocabulary guards -----------------------------------------------------

TEST_CASE("binding vocabulary: the beat ops match the client registry") {
    const std::string source = ReadText(
        ProjectRoot() / "frontend" / "src" / "lib" / "components" / "game"
        / "animation" / "cardRegistry.svelte.ts");
    const std::size_t start = source.find("#registry: Record<string");
    REQUIRE(start != std::string::npos);
    const std::size_t end = source.find("};", start);
    const std::string table = source.substr(start, end - start);
    std::vector<std::string> client_ops;
    std::size_t cursor = table.find('{');
    while ((cursor = table.find('\n', cursor)) != std::string::npos) {
        const std::size_t colon = table.find(':', cursor);
        if (colon == std::string::npos) break;
        std::string name = table.substr(cursor + 1, colon - cursor - 1);
        name.erase(std::remove_if(name.begin(), name.end(), ::isspace),
                   name.end());
        if (!name.empty()) client_ops.push_back(name);
        cursor = colon;
    }
    std::vector<std::string> server_ops(keys::kBeatOps.begin(),
                                        keys::kBeatOps.end());
    std::sort(client_ops.begin(), client_ops.end());
    std::sort(server_ops.begin(), server_ops.end());
    CHECK(client_ops == server_ops);
}

TEST_CASE("binding vocabulary: the core sound ids match the client "
          "catalog") {
    const std::string source = ReadText(
        ProjectRoot() / "frontend" / "src" / "lib" / "data"
        / "audioCatalogs.ts");
    const std::size_t start = source.find("SFX_CATALOG");
    REQUIRE(start != std::string::npos);
    std::vector<std::string> client_ids;
    std::size_t cursor = start;
    const std::string needle = "\n\t\"sfx.";
    while ((cursor = source.find(needle, cursor)) != std::string::npos) {
        const std::size_t quote = cursor + 2;
        const std::size_t close = source.find('"', quote + 1);
        client_ids.push_back(source.substr(quote + 1, close - quote - 1));
        cursor = close;
    }
    std::vector<std::string> server_ids(keys::kCoreSoundIds.begin(),
                                        keys::kCoreSoundIds.end());
    std::sort(client_ids.begin(), client_ids.end());
    std::sort(server_ids.begin(), server_ids.end());
    CHECK(client_ids == server_ids);
}

// --- registry and defs manifest --------------------------------------------

namespace {

struct FixtureDefs {
    LoadResult loaded;
    match::engine::MatchRegistries registries;
};

FixtureDefs LoadFixtureDefs(const fs::path& mods_root) {
    FixtureDefs fixture;
    fixture.loaded = ScanModsDirectory(mods_root.string());
    REQUIRE(fixture.loaded.ok());
    std::vector<match::modload::EventDef> events;
    std::vector<match::modload::BindingDef> bindings;
    std::vector<match::modload::PresentationDef> presentations;
    auto content = std::make_shared<match::engine::AssemblyContent>();
    for (const auto& mod : fixture.loaded.mods) {
        content->mods.push_back({mod.manifest.id, mod.manifest.version});
        content->kinds_by_mod.emplace_back();
        events.insert(events.end(), mod.events.begin(), mod.events.end());
        bindings.insert(bindings.end(), mod.bindings.begin(),
                        mod.bindings.end());
        presentations.insert(presentations.end(), mod.presentations.begin(),
                             mod.presentations.end());
    }
    match::wiring::LoadEvents(events, content->events);
    match::wiring::LoadBindings(bindings, content->bindings);
    match::wiring::LoadPresentations(presentations, content->presentations);
    fixture.registries.content = std::move(content);
    return fixture;
}

fs::path FixtureMods() {
    return ProjectRoot() / "tests" / "fixtures" / "golden_presentation_binding"
           / "mods";
}

}  // namespace

TEST_CASE("binding wiring: the registry is keyed by the full id") {
    FixtureDefs fixture = LoadFixtureDefs(FixtureMods());
    REQUIRE(fixture.registries.content->bindings.size() == 1);
    CHECK(fixture.registries.content->bindings.count("fixture_mod:apple_shown") == 1);
}

TEST_CASE("defs: the presentations manifest lists a binding with its id and "
          "hash") {
    FixtureDefs fixture = LoadFixtureDefs(FixtureMods());
    const json defs = match::view::DefsBuilder::Build(fixture.registries,
                                                      fixture.loaded.mods);
    const json& presentations = defs["presentations"];
    REQUIRE(presentations.size() == 2);
    const json* binding = nullptr;
    for (const json& entry : presentations) {
        if (entry.contains(std::string(keys::kBinding))) binding = &entry;
    }
    REQUIRE(binding != nullptr);
    CHECK((*binding)["id"] == "fixture_mod:apple_shown");
    CHECK((*binding)["def_hash"].get<std::string>().size() == 16);
    CHECK((*binding)[std::string(keys::kBinding)][std::string(keys::kEvent)]
          == "fixture_mod:apple_eaten");
}

TEST_CASE("defs: a binding carries no audience and no hidden field value") {
    FixtureDefs fixture = LoadFixtureDefs(FixtureMods());
    const json defs = match::view::DefsBuilder::Build(fixture.registries,
                                                      fixture.loaded.mods);
    const std::string text = defs["presentations"].dump();
    CHECK(text.find("audience") == std::string::npos);
}

TEST_CASE("defs: a changed binding changes the entry hash and the digest") {
    FixtureDefs before = LoadFixtureDefs(FixtureMods());
    const json first = match::view::DefsBuilder::Build(before.registries,
                                                       before.loaded.mods);
    auto mutated =
        std::make_shared<match::engine::AssemblyContent>(
            *before.registries.content);
    mutated->bindings["fixture_mod:apple_shown"]
        .raw[std::string(keys::kBinding)][std::string(keys::kEvent)] =
        "turn_skipped";
    before.registries.content = std::move(mutated);
    const json second = match::view::DefsBuilder::Build(before.registries,
                                                        before.loaded.mods);
    const auto binding_hash = [](const json& defs) {
        for (const json& entry : defs["presentations"]) {
            if (entry.contains(std::string(keys::kBinding))) {
                return entry["def_hash"].get<std::string>();
            }
        }
        return std::string();
    };
    CHECK(binding_hash(first) != binding_hash(second));
    CHECK(first["defs_digest"] != second["defs_digest"]);
    CHECK(first["presentations"] != second["presentations"]);
}

TEST_CASE("defs: the presentations manifest matches the golden file") {
    FixtureDefs fixture = LoadFixtureDefs(FixtureMods());
    const json defs = match::view::DefsBuilder::Build(fixture.registries,
                                                      fixture.loaded.mods);
    const json actual = {{"mods", defs["mods"]},
                         {"presentations", defs["presentations"]},
                         {"events", defs["events"]},
                         {"defs_digest", defs["defs_digest"]}};
    const fs::path golden = ProjectRoot() / "tests" / "fixtures"
                            / "golden_presentation_binding"
                            / "defs_presentations.json";
    if (std::getenv("UNI_UPDATE_GOLDEN") != nullptr) {
        fs::create_directories(golden.parent_path());
        std::ofstream(golden) << actual.dump(2) << "\n";
    }
    std::ifstream input(golden);
    REQUIRE_MESSAGE(input.good(), "missing golden file " << golden);
    CHECK(json::parse(input) == actual);
}

TEST_CASE("defs: the mod SFX fixture matches the golden file") {
    const fs::path mods_root = ProjectRoot() / "tests" / "fixtures"
                               / "golden_mod_sfx" / "mods";
    FixtureDefs fixture = LoadFixtureDefs(mods_root);
    const json defs = match::view::DefsBuilder::Build(fixture.registries,
                                                      fixture.loaded.mods);
    const json actual = {{"mods", defs["mods"]},
                         {"presentations", defs["presentations"]},
                         {"defs_digest", defs["defs_digest"]}};
    const fs::path golden = ProjectRoot() / "tests" / "fixtures"
                            / "golden_mod_sfx" / "defs_sfx.json";
    if (std::getenv("UNI_UPDATE_GOLDEN") != nullptr) {
        fs::create_directories(golden.parent_path());
        std::ofstream(golden) << actual.dump(2) << "\n";
    }
    std::ifstream input(golden);
    REQUIRE_MESSAGE(input.good(), "missing golden file " << golden);
    CHECK(json::parse(input) == actual);

    REQUIRE(defs["mods"].size() == 1);
    const json& sounds = defs["mods"][0]["sounds"];
    REQUIRE(sounds.size() == 1);
    CHECK(sounds[0]["id"] == "sfx_fixture:apple");
    CHECK(sounds[0]["channel"] == "ui");
    CHECK(sounds[0]["gain"] == 0.8);
    REQUIRE(sounds[0]["takes"].size() == 2);
}

// --- the test mod ----------------------------------------------------------

namespace {

LoadResult LoadRealMods() {
    return ScanModsDirectory((ProjectRoot() / "mods").string());
}

const match::modload::LoadedMod& TestMod(const LoadResult& loaded) {
    for (const auto& mod : loaded.mods) {
        if (mod.manifest.id == "test") return mod;
    }
    FAIL("the test mod is not loaded");
    return loaded.mods.front();
}

}  // namespace

TEST_CASE("test mod: it binds a presentation to its own apple event") {
    const LoadResult loaded = LoadRealMods();
    const auto& mod = TestMod(loaded);
    const auto found = std::find_if(
        mod.bindings.begin(), mod.bindings.end(), [](const auto& binding) {
            return binding.binding_id == "test:apple_eaten_shown";
        });
    REQUIRE(found != mod.bindings.end());
    const auto& binding = *found;
    CHECK(binding.event == "test:apple_eaten");
    REQUIRE(binding.cases.size() == 2);
    CHECK(binding.cases[0].tests[0].relation == "self");
    CHECK(binding.cases[1].tests[0].relation == "other");
    CHECK_FALSE(binding.cases[0].beats.empty());
    CHECK_FALSE(binding.cases[0].sounds.empty());
    CHECK(binding.cases[0].log.has_value());
    CHECK(binding.cases[1].log.has_value());
    CHECK(binding.cases[0].log->variants != binding.cases[1].log->variants);
}

TEST_CASE("test mod: the binding validates without an error or a warning") {
    const LoadResult loaded = LoadRealMods();
    match::modload::SemanticValidator validator(SchemaDir());
    const auto errors = validator.ValidateMod(TestMod(loaded));
    CAPTURE(Describe(errors));
    CHECK(errors.empty());
    const auto warnings = validator.WarningsOf(TestMod(loaded));
    for (const auto& warning : warnings) {
        MESSAGE(warning.check << ": " << warning.message);
    }
    CHECK(warnings.empty());
}

TEST_CASE("standard mods: each binding validates cleanly") {
    const LoadResult loaded = LoadRealMods();
    match::modload::SemanticValidator validator(SchemaDir());
    const std::vector<const char*> kStandardModsWithBindings = {
        "draw_stacking", "jump_in", "seven_zero", "progressive"};
    for (const char* mod_id : kStandardModsWithBindings) {
        const match::modload::LoadedMod* found = nullptr;
        for (const auto& mod : loaded.mods) {
            if (mod.manifest.id == mod_id) found = &mod;
        }
        REQUIRE_MESSAGE(found != nullptr, "the mod is not loaded: " << mod_id);
        CAPTURE(mod_id);
        CHECK_FALSE(found->bindings.empty());
        const match::modload::ModSchemaLookup lookup =
            match::modload::LookupModSchemas(loaded.mods);
        const auto errors = validator.ValidateMod(*found, &lookup);
        CAPTURE(Describe(errors));
        CHECK(errors.empty());
        CHECK(validator.WarningsOf(*found, &lookup).empty());
    }
}

TEST_CASE("test mod: the bindings manifest matches the golden file") {
    const LoadResult loaded = LoadRealMods();
    const auto& mod = TestMod(loaded);
    match::engine::MatchRegistries registries;
    auto content = std::make_shared<match::engine::AssemblyContent>();
    content->mods.push_back({mod.manifest.id, mod.manifest.version});
    content->kinds_by_mod.emplace_back();
    match::wiring::LoadEvents(mod.events, content->events);
    match::wiring::LoadBindings(mod.bindings, content->bindings);
    registries.content = std::move(content);
    const json defs = match::view::DefsBuilder::Build(registries, {mod});
    json bindings = json::array();
    for (const json& entry : defs["presentations"]) {
        if (entry.contains(std::string(keys::kBinding))) {
            bindings.push_back(entry);
        }
    }
    const json actual = {{"presentations", bindings},
                         {"events", defs["events"]}};
    const fs::path golden = ProjectRoot() / "tests" / "fixtures"
                            / "golden_presentation_binding"
                            / "defs_test_mod_bindings.json";
    if (std::getenv("UNI_UPDATE_GOLDEN") != nullptr) {
        fs::create_directories(golden.parent_path());
        std::ofstream(golden) << actual.dump(2) << "\n";
    }
    std::ifstream input(golden);
    REQUIRE_MESSAGE(input.good(), "missing golden file " << golden);
    CHECK(json::parse(input) == actual);
}

TEST_CASE("binding loader: streak source, select and numeric words parse") {
    LoadResult loaded = LoadApple(
        R"([ { "test": "gte", "streak": "uni:draw_run",
               "key_field": "target", "value": 4 } ])");
    REQUIRE(loaded.ok());
    const auto& test = loaded.mods[0].bindings[0].cases[0].tests[0];
    CHECK(test.test == "gte");
    CHECK(test.streak == "uni:draw_run");
    CHECK(test.key_field == "target");
    CHECK(test.key.empty());
    CHECK(loaded.mods[0].bindings[0].select == "all");
}

TEST_CASE("binding loader: an actor test parses") {
    LoadResult loaded = LoadApple(
        R"([ { "test": "exists", "actor": true },
             { "test": "exists", "field": "count" } ])");
    REQUIRE(loaded.ok());
    const auto& tests = loaded.mods[0].bindings[0].cases[0].tests;
    CHECK(tests[0].actor);
    CHECK(tests[0].field.empty());
    CHECK_FALSE(tests[1].actor);
}

TEST_CASE("binding loader: a caused_by test parses") {
    LoadResult loaded = LoadApple(
        R"([ { "test": "caused_by", "value": "card_played",
               "tag": "wild" } ])");
    REQUIRE(loaded.ok());
    const auto& test = loaded.mods[0].bindings[0].cases[0].tests[0];
    CHECK(test.test == "caused_by");
    CHECK(test.value == "card_played");
    CHECK(test.tag == "wild");
    CHECK(test.field.empty());
}

TEST_CASE("binding loader: select, param streak and test key parse") {
    const std::string present = R"({
      "log": { "variants": [ "log_a" ],
                   "params": {
                     "run": { "streak": "uni:skip_run",
                              "key": "a" },
                     "by_seat": { "streak": "uni:skip_run",
                                  "key_field": "target" } } } })";
    const std::string file = BindingFile(
        "my_mod:shown", "my_mod:apple_eaten",
        "[ { \"tests\": [ { \"test\": \"gte\","
        " \"streak\": \"uni:skip_run\", \"key\": \"a\","
        " \"value\": 2 } ], \"present\": " + present + " } ]");
    const std::string with_select =
        file.substr(0, file.find("\"cases\""))
        + "\"select\": \"first\", "
        + file.substr(file.find("\"cases\""));
    LoadResult loaded = LoadMod(with_select);
    REQUIRE(loaded.ok());
    const auto& binding = loaded.mods[0].bindings[0];
    CHECK(binding.select == "first");
    const auto& binding_case = binding.cases[0];
    CHECK(binding_case.tests[0].key == "a");
    const auto& params = binding_case.log->params;
    CHECK(params.at("run").streak == "uni:skip_run");
    CHECK(params.at("run").key == "a");
    CHECK(params.at("by_seat").streak == "uni:skip_run");
    CHECK(params.at("by_seat").key_field == "target");
}

TEST_CASE("binding loader: a param default parses") {
    const std::string present = R"({
      "log": { "variants": [ "log_a" ],
                   "params": {
                     "run": { "streak": "uni:skip_run",
                              "default": 0 },
                     "who": { "field": "target",
                              "default": "nobody" },
                     "bad": { "field": "target",
                              "default": [ 1 ] },
                     "plain": { "field": "target" } } } })";
    LoadResult loaded = LoadMod(BindingFile(
        "my_mod:shown", "my_mod:apple_eaten",
        "[ { \"present\": " + present + " } ]"));
    REQUIRE(loaded.ok());
    const auto& params = loaded.mods[0].bindings[0].cases[0].log->params;
    CHECK(params.at("run").default_value == json(0));
    CHECK(params.at("who").default_value == json("nobody"));
    CHECK_FALSE(params.at("bad").default_value.has_value());
    CHECK_FALSE(params.at("plain").default_value.has_value());
}

TEST_CASE("binding validation: a param default is a string or a number") {
    LoadResult loaded = LoadApple();
    REQUIRE(loaded.ok());
    auto& params = loaded.mods[0].bindings[0].cases[0].log->params;
    params["count"].default_value = "none";
    CHECK(Validate(loaded).empty());
    params["count"].default_value = 0;
    CHECK(Validate(loaded).empty());
    params["count"].default_value = json::object();
    CHECK(HasCheck(Validate(loaded), "binding.log.param"));
}

TEST_CASE("binding loader: a param card part parses") {
    const std::string present = R"({
      "log": { "variants": [ "log_a" ],
                   "params": {
                     "kind": { "field": "card",
                               "card_part": "kind" },
                     "plain": { "field": "card" } } } })";
    LoadResult loaded = LoadMod(BindingFile(
        "my_mod:shown", "my_mod:apple_eaten",
        "[ { \"present\": " + present + " } ]"));
    REQUIRE(loaded.ok());
    const auto& params = loaded.mods[0].bindings[0].cases[0].log->params;
    CHECK(params.at("kind").card_part == "kind");
    CHECK(params.at("plain").card_part.empty());
}

TEST_CASE("binding validation: a card part reads a card from a field") {
    LoadResult loaded = LoadApple();
    REQUIRE(loaded.ok());
    auto& params = loaded.mods[0].bindings[0].cases[0].log->params;
    params["count"].card_part = "kind";
    CHECK(Validate(loaded).empty());
    params["count"].card_part = "color";
    CHECK(Validate(loaded).empty());
    params["count"].card_part = "shape";
    CHECK(HasCheck(Validate(loaded), "binding.log.param"));
}

TEST_CASE("binding validation: a card part needs a field source") {
    LoadResult loaded = LoadApple();
    REQUIRE(loaded.ok());
    auto& param = loaded.mods[0].bindings[0].cases[0].log->params["count"];
    param.card_part = "kind";
    param.field.clear();
    param.value = "x";
    CHECK(HasCheck(Validate(loaded), "binding.log.param"));
}

TEST_CASE("binding validation: a card part needs no actor or streak") {
    LoadResult loaded = LoadApple();
    REQUIRE(loaded.ok());
    auto& param = loaded.mods[0].bindings[0].cases[0].log->params["count"];
    param.card_part = "kind";
    param.field.clear();
    param.actor = true;
    CHECK(HasCheck(Validate(loaded), "binding.log.param"));
    param.actor = false;
    param.streak = "uni:skip_run";
    CHECK(HasCheck(Validate(loaded), "binding.log.param"));
}

TEST_CASE("binding validation: the schema rejects a non-string card part") {
    LoadResult loaded = LoadApple(
        "[]", R"({ "log": { "variants": [ "log_a" ],
                     "params": { "c": { "field": "count",
                                            "card_part": 3 } } } })");
    REQUIRE(loaded.ok());
    CHECK(HasCheck(Validate(loaded), "schema.invalid"));
}

TEST_CASE("binding loader: a param cause flag parses") {
    const std::string present = R"({
      "log": { "variants": [ "log_a" ],
                   "params": {
                     "card": { "field": "card", "cause": true,
                               "card_part": "kind" },
                     "plain": { "field": "card" } } } })";
    LoadResult loaded = LoadMod(BindingFile(
        "my_mod:shown", "my_mod:apple_eaten",
        "[ { \"present\": " + present + " } ]"));
    REQUIRE(loaded.ok());
    const auto& params = loaded.mods[0].bindings[0].cases[0].log->params;
    CHECK(params.at("card").cause);
    CHECK_FALSE(params.at("plain").cause);
}

namespace {

LoadResult LoadCauseCase() {
    LoadResult loaded = LoadApple(
        R"([ { "test": "caused_by", "value": "card_played" } ])");
    if (loaded.ok()) {
        auto& param =
            loaded.mods[0].bindings[0].cases[0].log->params["count"];
        param.field = "card";
        param.cause = true;
    }
    return loaded;
}

}  // namespace

TEST_CASE("binding validation: a cause param reads a field of the cause") {
    LoadResult loaded = LoadCauseCase();
    REQUIRE(loaded.ok());
    CHECK_MESSAGE(Validate(loaded).empty(), Describe(Validate(loaded)));
    CHECK(Warnings(loaded).empty());
    loaded.mods[0].bindings[0].cases[0].log->params["count"].card_part =
        "kind";
    CHECK(Validate(loaded).empty());
}

TEST_CASE("binding validation: a cause param needs a field source") {
    LoadResult loaded = LoadCauseCase();
    REQUIRE(loaded.ok());
    auto& param = loaded.mods[0].bindings[0].cases[0].log->params["count"];
    param.field.clear();
    param.value = "x";
    CHECK(HasCheck(Validate(loaded), "binding.log.param"));
    param.value.reset();
    param.actor = true;
    CHECK(HasCheck(Validate(loaded), "binding.log.param"));
    const std::string message = Describe(Validate(loaded));
    CHECK(message.find("cause needs a field source") != std::string::npos);
}

TEST_CASE("binding validation: a cause param needs a caused_by test") {
    LoadResult loaded = LoadCauseCase();
    REQUIRE(loaded.ok());
    loaded.mods[0].bindings[0].cases[0].tests.clear();
    CHECK(HasCheck(Validate(loaded), "binding.log.param"));
}

TEST_CASE("binding validation: a negated caused_by test is no cause") {
    LoadResult loaded = LoadCauseCase();
    REQUIRE(loaded.ok());
    loaded.mods[0].bindings[0].cases[0].tests[0].negate = true;
    const auto errors = Validate(loaded);
    CHECK(HasCheck(errors, "binding.log.param"));
    CHECK(Describe(errors).find("that is not negated") != std::string::npos);
}

TEST_CASE("binding validation: a negated caused_by test is skipped") {
    LoadResult loaded = LoadCauseCase();
    REQUIRE(loaded.ok());
    auto& tests = loaded.mods[0].bindings[0].cases[0].tests;
    match::modload::StreakTestDef negated = tests[0];
    negated.value = "my_mod:apple_eaten";
    negated.negate = true;
    tests.insert(tests.begin(), negated);
    CHECK_MESSAGE(Validate(loaded).empty(), Describe(Validate(loaded)));
}

TEST_CASE("binding validation: the cause field is not read from the event") {
    LoadResult loaded = LoadCauseCase();
    REQUIRE(loaded.ok());
    const auto& param =
        loaded.mods[0].bindings[0].cases[0].log->params.at("count");
    REQUIRE(param.field == "card");
    const auto& fields = loaded.mods[0].events.at(0).fields;
    for (const auto& field : fields) CHECK(field.name != "card");
    CHECK(Validate(loaded).empty());
}

TEST_CASE("binding validation: a bad caused_by value gives only its error") {
    LoadResult loaded = LoadCauseCase();
    REQUIRE(loaded.ok());
    auto& test = loaded.mods[0].bindings[0].cases[0].tests[0];
    for (const json bad : {json(""), json(5)}) {
        test.value = bad;
        const auto errors = Validate(loaded);
        CHECK(HasCheck(errors, "binding.test.shape"));
        CHECK_FALSE(HasCheck(errors, "binding.log.param"));
        CHECK_FALSE(HasCheck(errors, "binding.field.unknown"));
    }
}

TEST_CASE("binding validation: a foreign cause event is refused") {
    LoadResult loaded = LoadCauseCase();
    REQUIRE(loaded.ok());
    loaded.mods[0].bindings[0].cases[0].tests[0].value = "other_mod:thing";
    const auto errors = Validate(loaded);
    CHECK(HasCheck(errors, "binding.cause.foreign"));
    /* INFO: the id stays deferred, so the `uni:cause` field check does not
     *       report a field of an event it cannot see. */
    CHECK_FALSE(HasCheck(errors, "binding.field.unknown"));
}

TEST_CASE("binding validation: the first caused_by test names the field") {
    LoadResult loaded = LoadCauseCase();
    REQUIRE(loaded.ok());
    auto& tests = loaded.mods[0].bindings[0].cases[0].tests;
    match::modload::StreakTestDef second = tests[0];
    second.value = "my_mod:apple_eaten";
    tests.push_back(second);
    CHECK_MESSAGE(Validate(loaded).empty(), Describe(Validate(loaded)));
    std::swap(tests[0], tests[1]);
    CHECK(HasCheck(Validate(loaded), "binding.field.unknown"));
}

TEST_CASE("binding validation: a cause field audience warns or rejects") {
    LoadResult loaded = LoadCauseCase();
    REQUIRE(loaded.ok());
    loaded.mods[0].bindings[0].cases[0].tests[0].value = "my_mod:apple_eaten";
    auto& param = loaded.mods[0].bindings[0].cases[0].log->params["count"];
    param.field = "color";
    CHECK(Validate(loaded).empty());
    CHECK_FALSE(Warnings(loaded).empty());
    param.field = "secret";
    CHECK(HasCheck(Validate(loaded), "binding.field.audience"));
}

TEST_CASE("binding loader: a non-boolean param cause stays false") {
    const std::string present = R"({
      "log": {
        "variants": [ "log_a" ],
        "params": {
          "card": { "field": "card", "cause": "yes" } } } })";
    LoadResult loaded = LoadMod(BindingFile(
        "my_mod:shown", "my_mod:apple_eaten",
        "[ { \"present\": " + present + " } ]"));
    REQUIRE(loaded.ok());
    CHECK_FALSE(loaded.mods[0].bindings[0].cases[0].log->params.at("card")
                    .cause);
}

TEST_CASE("binding validation: the schema rejects a non-boolean cause") {
    LoadResult loaded = LoadApple(
        "[]", R"({ "log": { "variants": [ "log_a" ],
                     "params": { "c": { "field": "count",
                                            "cause": 3 } } } })");
    REQUIRE(loaded.ok());
    CHECK(HasCheck(Validate(loaded), "schema.invalid"));
}

TEST_CASE("binding validation: a cause field must exist on the cause") {
    LoadResult loaded = LoadCauseCase();
    REQUIRE(loaded.ok());
    loaded.mods[0].bindings[0].cases[0].log->params["count"].field = "nope";
    CHECK(HasCheck(Validate(loaded), "binding.field.unknown"));
}

TEST_CASE("binding validation: numeric words need a number value") {
    LoadResult loaded = LoadApple(
        R"([ { "test": "gt", "field": "count", "value": 2 } ])");
    REQUIRE(loaded.ok());
    CHECK(Validate(loaded).empty());
    loaded.mods[0].bindings[0].cases[0].tests[0].value = "two";
    CHECK(HasCheck(Validate(loaded), "binding.test.shape"));
}

TEST_CASE("binding validation: a test reads a field or a streak, not both") {
    LoadResult loaded = LoadApple(
        R"([ { "test": "gte", "streak": "uni:skip_run",
               "value": 2 } ])");
    REQUIRE(loaded.ok());
    CHECK(Validate(loaded).empty());
    auto& test = loaded.mods[0].bindings[0].cases[0].tests[0];
    test.field = "count";
    CHECK(HasCheck(Validate(loaded), "binding.test.shape"));
    test.field.clear();
    test.key = "a";
    test.key_field = "target";
    CHECK(HasCheck(Validate(loaded), "binding.test.shape"));
}

TEST_CASE("binding validation: an actor test has no other source") {
    LoadResult loaded = LoadApple(
        R"([ { "test": "exists", "actor": true } ])");
    REQUIRE(loaded.ok());
    CHECK(Validate(loaded).empty());
    auto& test = loaded.mods[0].bindings[0].cases[0].tests[0];
    test.field = "count";
    CHECK(HasCheck(Validate(loaded), "binding.test.shape"));
    test.field.clear();
    test.streak = "uni:skip_run";
    CHECK(HasCheck(Validate(loaded), "binding.test.shape"));
    test.streak.clear();
    CHECK(Validate(loaded).empty());
}

TEST_CASE("binding validation: only exists, equals and in read the actor") {
    LoadResult loaded = LoadApple(
        R"([ { "test": "equals", "actor": true,
               "value": "ann" } ])");
    REQUIRE(loaded.ok());
    CHECK(Validate(loaded).empty());
    auto& test = loaded.mods[0].bindings[0].cases[0].tests[0];
    test.test = "in";
    test.values = nlohmann::json::array({"ann"});
    CHECK(Validate(loaded).empty());
    test.test = "gte";
    test.value = 1;
    CHECK(HasCheck(Validate(loaded), "binding.test.shape"));
    test.test = "has_tag";
    test.tag = "my_mod:fruit";
    CHECK(HasCheck(Validate(loaded), "binding.test.shape"));
}

TEST_CASE("binding validation: caused_by needs a known event id value") {
    LoadResult loaded = LoadApple(
        R"([ { "test": "caused_by", "value": "card_played",
               "tag": "wild" } ])");
    REQUIRE(loaded.ok());
    CHECK(Validate(loaded).empty());
    auto& test = loaded.mods[0].bindings[0].cases[0].tests[0];
    test.tag.clear();
    CHECK(Validate(loaded).empty());
    test.value = "no_such_event";
    CHECK(HasCheck(Validate(loaded), "binding.test.shape"));
    test.value = 3;
    CHECK(HasCheck(Validate(loaded), "binding.test.shape"));
    test.value = "";
    CHECK(HasCheck(Validate(loaded), "binding.test.shape"));
    test.value = nlohmann::json();
    CHECK(HasCheck(Validate(loaded), "binding.test.shape"));
}

TEST_CASE("binding validation: caused_by refuses an unloaded mod event") {
    LoadResult loaded = LoadApple(
        R"([ { "test": "caused_by",
               "value": "my_mod:apple_eaten" } ])");
    REQUIRE(loaded.ok());
    CHECK(Validate(loaded).empty());
    auto& test = loaded.mods[0].bindings[0].cases[0].tests[0];
    /* INFO: a base mod event stays deferred like the event check allows. */
    test.value = "uni:card_played";
    CHECK(Validate(loaded).empty());
    test.value = "other_mod:thing";
    CHECK(HasCheck(Validate(loaded), "binding.cause.foreign"));
    CHECK_FALSE(HasCheck(Validate(loaded), "binding.test.shape"));
}

TEST_CASE("binding validation: a stray tag warns and is ignored") {
    LoadResult loaded = LoadApple(
        R"([ { "test": "equals", "field": "count",
               "value": 1, "tag": "my_mod:fruit" } ])");
    REQUIRE(loaded.ok());
    CHECK_FALSE(HasCheck(Validate(loaded), "binding.test.shape"));
    const auto warnings = Warnings(loaded);
    CHECK(warnings.size() == 1);
    CHECK(HasWarning(warnings, "binding.test.shape"));

    auto& test = loaded.mods[0].bindings[0].cases[0].tests[0];
    test.field.clear();
    CHECK(HasCheck(Validate(loaded), "binding.test.shape"));
    CHECK(HasWarning(Warnings(loaded), "binding.test.shape"));
}

TEST_CASE("binding validation: has_tag and caused_by may carry a tag") {
    LoadResult has_tag = LoadApple(
        R"([ { "test": "has_tag", "tag": "my_mod:fruit" } ])");
    REQUIRE(has_tag.ok());
    CHECK_FALSE(HasCheck(Validate(has_tag), "binding.test.shape"));
    CHECK_FALSE(HasWarning(Warnings(has_tag), "binding.test.shape"));

    LoadResult caused_by = LoadApple(
        R"([ { "test": "caused_by", "value": "card_played",
               "tag": "my_mod:fruit" } ])");
    REQUIRE(caused_by.ok());
    CHECK(Validate(caused_by).empty());
    CHECK_FALSE(HasWarning(Warnings(caused_by), "binding.test.shape"));
}

TEST_CASE("binding validation: caused_by has no other source") {
    LoadResult loaded = LoadApple(
        R"([ { "test": "caused_by", "value": "card_played" } ])");
    REQUIRE(loaded.ok());
    auto& test = loaded.mods[0].bindings[0].cases[0].tests[0];
    test.field = "count";
    CHECK(HasCheck(Validate(loaded), "binding.test.shape"));
    test.field.clear();
    test.streak = "uni:skip_run";
    CHECK(HasCheck(Validate(loaded), "binding.test.shape"));
    test.streak.clear();
    test.key = "ann";
    CHECK(HasCheck(Validate(loaded), "binding.test.shape"));
    test.key.clear();
    test.state = "x";
    CHECK(HasCheck(Validate(loaded), "binding.test.shape"));
    test.state.clear();
    test.actor = true;
    CHECK(HasCheck(Validate(loaded), "binding.test.shape"));
    test.actor = false;
    CHECK(Validate(loaded).empty());
}

TEST_CASE("binding validation: an ancestor caused_by test walks the chain") {
    LoadResult loaded = LoadApple(
        R"([ { "test": "caused_by", "value": "card_played",
               "ancestor": true, "depth": 3 } ])");
    REQUIRE(loaded.ok());
    CHECK_MESSAGE(Validate(loaded).empty(), Describe(Validate(loaded)));
    CHECK(Warnings(loaded).empty());
    auto& test = loaded.mods[0].bindings[0].cases[0].tests[0];
    test.tag = "my_mod:fruit";
    CHECK_MESSAGE(Validate(loaded).empty(), Describe(Validate(loaded)));
}

/* INFO: the schema pins the type and the range of the two markers, and the
 *       validator repeats them for a file that reaches it, so a bad depth is
 *       rejected by either layer. */
TEST_CASE("binding validation: the ancestor depth must be an integer 1..8") {
    for (const char* depth : {"0", "9", "\"3\"", "1.5", "-2"}) {
        const std::string tests =
            R"([ { "test": "caused_by", "value": "card_played",)"
            R"( "ancestor": true, "depth": )" + std::string(depth)
            + " } ]";
        LoadResult loaded = LoadApple(tests);
        REQUIRE(loaded.ok());
        CAPTURE(depth);
        CHECK_FALSE(Validate(loaded).empty());
    }
    LoadResult loaded = LoadApple(
        R"([ { "test": "caused_by", "value": "card_played",
               "depth": 1 },
             { "test": "caused_by", "value": "card_played",
               "ancestor": true, "depth": 8 } ])");
    REQUIRE(loaded.ok());
    CHECK_MESSAGE(Validate(loaded).empty(), Describe(Validate(loaded)));
}

TEST_CASE("binding validation: the ancestor marker must be a boolean") {
    for (const char* ancestor : {"\"yes\"", "1", "null"}) {
        const std::string tests =
            R"([ { "test": "caused_by", "value": "card_played",)"
            R"( "ancestor": )" + std::string(ancestor) + " } ]";
        LoadResult loaded = LoadApple(tests);
        REQUIRE(loaded.ok());
        CAPTURE(ancestor);
        CHECK_FALSE(Validate(loaded).empty());
    }
}

TEST_CASE("binding validation: the ancestor markers belong to caused_by") {
    LoadResult loaded = LoadApple(
        R"([ { "test": "equals", "field": "count", "value": 1,
               "ancestor": true, "depth": 2 } ])");
    REQUIRE(loaded.ok());
    CHECK(Validate(loaded).empty());
    CHECK(HasWarning(Warnings(loaded), "binding.test.shape"));
}

TEST_CASE("binding validation: an ancestor caused_by test feeds a cause param") {
    LoadResult loaded = LoadApple(
        R"([ { "test": "caused_by", "value": "card_played",
               "ancestor": true, "depth": 2 } ])");
    REQUIRE(loaded.ok());
    auto& param = loaded.mods[0].bindings[0].cases[0].log->params["count"];
    param.field = "card";
    param.cause = true;
    CHECK_MESSAGE(Validate(loaded).empty(), Describe(Validate(loaded)));
    CHECK(Warnings(loaded).empty());
}

TEST_CASE("binding validation: a field test still needs its field") {
    LoadResult loaded = LoadApple(
        R"([ { "test": "exists", "field": "count" } ])");
    REQUIRE(loaded.ok());
    CHECK(Validate(loaded).empty());
    loaded.mods[0].bindings[0].cases[0].tests[0].field.clear();
    CHECK(HasCheck(Validate(loaded), "binding.test.shape"));
}

TEST_CASE("binding validation: select is all or first") {
    LoadResult loaded = LoadApple(
        R"([ { "test": "exists", "field": "count" } ])");
    REQUIRE(loaded.ok());
    loaded.mods[0].bindings[0].select = "first";
    CHECK(Validate(loaded).empty());
    loaded.mods[0].bindings[0].select = "some";
    CHECK(HasCheck(Validate(loaded), "binding.select"));
}

TEST_CASE("binding validation: a streak param has one source") {
    LoadResult loaded = LoadApple();
    REQUIRE(loaded.ok());
    auto& params = loaded.mods[0].bindings[0].cases[0].log->params;
    params["count"] = match::modload::BindingParamDef{};
    params["count"].streak = "uni:skip_run";
    CHECK(Validate(loaded).empty());
    params["count"].field = "count";
    CHECK(HasCheck(Validate(loaded), "binding.log.param"));
}

TEST_CASE("binding validation: a field test cannot take a streak key") {
    LoadResult loaded = LoadApple(
        R"([ { "test": "exists", "field": "count" } ])");
    REQUIRE(loaded.ok());
    CHECK(Validate(loaded).empty());
    loaded.mods[0].bindings[0].cases[0].tests[0].key = "a";
    CHECK(HasCheck(Validate(loaded), "binding.test.shape"));
}

TEST_CASE("binding validation: a field param cannot take a key") {
    LoadResult loaded = LoadApple();
    REQUIRE(loaded.ok());
    auto& params = loaded.mods[0].bindings[0].cases[0].log->params;
    CHECK(Validate(loaded).empty());
    params["count"].key = "a";
    CHECK(HasCheck(Validate(loaded), "binding.log.param"));
}

TEST_CASE("binding validation: a streak param takes key or key_field") {
    LoadResult loaded = LoadApple();
    REQUIRE(loaded.ok());
    auto& params = loaded.mods[0].bindings[0].cases[0].log->params;
    params["count"] = match::modload::BindingParamDef{};
    params["count"].streak = "uni:skip_run";
    params["count"].key = "a";
    CHECK(Validate(loaded).empty());
    params["count"].key_field = "target";
    CHECK(HasCheck(Validate(loaded), "binding.log.param"));
}

TEST_CASE("binding validation: a streak id must be well formed") {
    LoadResult loaded = LoadApple(
        R"([ { "test": "gte", "streak": "uni:skip_run",
               "value": 1 } ])");
    REQUIRE(loaded.ok());
    CHECK(Validate(loaded).empty());
    loaded.mods[0].bindings[0].cases[0].tests[0].streak = "bad id!";
    CHECK(HasCheck(Validate(loaded), "binding.test.shape"));
}

TEST_CASE("binding validation: a has_tag test cannot read a streak") {
    LoadResult loaded = LoadApple();
    REQUIRE(loaded.ok());
    auto& binding = loaded.mods[0].bindings[0];
    binding.event = "card_played";
    binding.cases[0].log->params.clear();
    match::modload::StreakTestDef test;
    test.test = "has_tag";
    test.tag = "my_mod:fruit";
    binding.cases[0].tests = {test};
    CHECK(Validate(loaded).empty());
    binding.cases[0].tests[0].streak = "uni:skip_run";
    CHECK(HasCheck(Validate(loaded), "binding.test.shape"));
}

TEST_CASE("binding validation: a relation test cannot read a streak") {
    LoadResult loaded = LoadApple(
        R"([ { "test": "relation", "role": "actor",
               "relation": "self" } ])");
    REQUIRE(loaded.ok());
    auto& tests = loaded.mods[0].bindings[0].cases[0].tests;
    CHECK(Validate(loaded).empty());
    tests[0].streak = "uni:skip_run";
    CHECK(HasCheck(Validate(loaded), "binding.test.shape"));
}

TEST_CASE("binding validation: a streak test key_field must be a field") {
    LoadResult loaded = LoadApple(
        R"([ { "test": "gte", "streak": "uni:skip_run",
               "value": 2, "key_field": "target" } ])");
    REQUIRE(loaded.ok());
    CHECK(Validate(loaded).empty());
    loaded.mods[0].bindings[0].cases[0].tests[0].key_field = "nobody";
    CHECK(HasCheck(Validate(loaded), "binding.field.unknown"));
}

TEST_CASE("binding validation: a streak param key_field must be a field") {
    LoadResult loaded = LoadApple();
    REQUIRE(loaded.ok());
    auto& params = loaded.mods[0].bindings[0].cases[0].log->params;
    params["count"] = match::modload::BindingParamDef{};
    params["count"].streak = "uni:skip_run";
    params["count"].key_field = "target";
    CHECK(Validate(loaded).empty());
    params["count"].key_field = "nobody";
    CHECK(HasCheck(Validate(loaded), "binding.field.unknown"));
}

TEST_CASE("binding validation: a streak in test needs values") {
    LoadResult loaded = LoadApple(
        R"([ { "test": "in", "streak": "uni:skip_run",
               "values": [ 1, 2 ] } ])");
    REQUIRE(loaded.ok());
    auto& test = loaded.mods[0].bindings[0].cases[0].tests[0];
    REQUIRE(!test.values.empty());
    CHECK(Validate(loaded).empty());
    test.values.clear();
    CHECK(HasCheck(Validate(loaded), "binding.test.shape"));
}

TEST_CASE("binding validation: a streak param id must be well formed") {
    LoadResult loaded = LoadApple();
    REQUIRE(loaded.ok());
    auto& params = loaded.mods[0].bindings[0].cases[0].log->params;
    params["count"] = match::modload::BindingParamDef{};
    params["count"].streak = "uni:skip_run";
    CHECK(Validate(loaded).empty());
    params["count"].streak = "bad id!";
    CHECK(HasCheck(Validate(loaded), "binding.log.param"));
}

/* INFO: a streak a mod of its own namespace declares, so a binding may read
 *       it: the same files as `LoadMod`, plus one run streak. */
void WriteStreakMod(TempModsRoot& root) {
    root.Write("my_mod/mod.json", ManifestFor("my_mod"));
    root.Write("my_mod/events/apple_eaten.json", kAppleEvent);
    root.Write("my_mod/assets/sfx/index.json", kSoundBundle);
    root.Write("my_mod/kinds/fruit.json",
               R"({"format_version":"1.0.0","kind":{"identifier":"my_mod:fruit",)"
               R"("title_format":"F","face":{"kind":"blank"},)"
               R"("tags":["my_mod:fruit"]}})");
    root.Write("my_mod/streaks/run.json", R"({
  "format_version": "1.0.0",
  "streak": {
    "uni:description": { "uni:identifier": "my_mod:run" },
    "uni:type": "run",
    "uni:matcher": { "uni:event": "turn_skipped" } } })");
}

TEST_CASE("binding validation: a streak test reads a streak that exists") {
    TempModsRoot root;
    WriteStreakMod(root);
    root.Write("my_mod/presentations/shown.json",
               BindingFile("my_mod:shown", "my_mod:apple_eaten",
                           OneCase(R"([ { "test": "gte",
                                          "streak": "my_mod:run",
                                          "value": 2 } ])")));
    LoadResult loaded = ScanModsDirectory(root.root.string());
    REQUIRE(loaded.ok());
    CAPTURE(Describe(Validate(loaded)));
    CHECK(Validate(loaded).empty());
    auto& test = loaded.mods[0].bindings[0].cases[0].tests[0];
    test.streak = "my_mod:no_such_run";
    CHECK(HasCheck(Validate(loaded), "binding.streak.unknown"));
    /* INFO: a streak of a mod that is not in the set stays deferred: one mod
     *       validated alone cannot know the streaks of another. */
    test.streak = "other_mod:run";
    CHECK(Validate(loaded).empty());
}

TEST_CASE("binding validation: a streak param reads a streak that exists") {
    TempModsRoot root;
    WriteStreakMod(root);
    root.Write("my_mod/presentations/shown.json",
               BindingFile("my_mod:shown", "my_mod:apple_eaten",
                           OneCase("[]", R"({
      "log": { "variants": [ "log_a" ],
                   "params": { "run": { "streak": "my_mod:run" } } } })")));
    LoadResult loaded = ScanModsDirectory(root.root.string());
    REQUIRE(loaded.ok());
    CAPTURE(Describe(Validate(loaded)));
    CHECK(Validate(loaded).empty());
    auto& params = loaded.mods[0].bindings[0].cases[0].log->params;
    params.at("run").streak = "my_mod:no_such_run";
    CHECK(HasCheck(Validate(loaded), "binding.streak.unknown"));
    params.at("run").streak = "other_mod:run";
    CHECK(Validate(loaded).empty());
}

TEST_CASE("binding fixtures: the parity fixtures pass the file schema") {
    const fs::path fixture_dir =
        ProjectRoot() / "tests" / "fixtures" / "play_log_parity";
    std::size_t expected = 0;
    for (const auto& entry : fs::directory_iterator(fixture_dir)) {
        if (entry.path().extension() == ".json") ++expected;
    }
    std::size_t checked = 0;
    for (const auto& entry : fs::directory_iterator(fixture_dir)) {
        if (entry.path().extension() != ".json") continue;
        std::ifstream in(entry.path());
        const std::string body((std::istreambuf_iterator<char>(in)),
                               std::istreambuf_iterator<char>());
        TempModsRoot root;
        root.Write("parity/mod.json", ManifestFor("parity"));
        root.Write("parity/presentations/" + entry.path().filename().string(),
                   body);
        const LoadResult loaded = ScanModsDirectory(root.root.string());
        INFO(entry.path().filename().string() << ": "
                                              << Describe(loaded.errors));
        REQUIRE(loaded.ok());
        match::modload::SemanticValidator validator(SchemaDir());
        const std::vector<LoadError> findings =
            validator.ValidateMod(loaded.mods.at(0));
        for (const LoadError& finding : findings) {
            INFO(entry.path().filename().string() << ": " << finding.check);
            // INFO: no schema check may pass unnoticed; a skipped or stale
            //       schema would surface as one of the other `schema.*`
            //       names.
            CHECK(finding.check.rfind("schema.", 0) != 0);
            CHECK(finding.check.rfind("binding.", 0) != 0);
        }
        ++checked;
    }
    CHECK(checked > 0);
    CHECK(checked == expected);
}

// --- the uni sfx bindings --------------------------------------------------

namespace {

const match::modload::LoadedMod* FindLoadedMod(const LoadResult& loaded,
                                               const std::string& mod_id) {
    for (const auto& mod : loaded.mods) {
        if (mod.manifest.id == mod_id) return &mod;
    }
    return nullptr;
}

const match::modload::BindingDef* FindBinding(
    const match::modload::LoadedMod& mod, const std::string& binding_id) {
    for (const auto& binding : mod.bindings) {
        if (binding.binding_id == binding_id) return &binding;
    }
    return nullptr;
}

std::set<std::string> ReferencedSounds(const match::modload::LoadedMod& mod) {
    std::set<std::string> ids;
    for (const auto& binding : mod.bindings) {
        for (const auto& binding_case : binding.cases) {
            for (const auto& sound : binding_case.sounds) {
                ids.insert(sound.sound);
            }
        }
    }
    return ids;
}

std::set<std::string> CueIds(const match::modload::LoadedMod& mod) {
    std::set<std::string> ids;
    for (const auto& bundle : mod.assets) {
        for (const auto& cue : bundle.sounds) ids.insert(cue.id);
    }
    return ids;
}

/* INFO: a sound reference is a bare local cue id. The client qualifies it
 *       with the binding namespace (`qualifySound`), so the wire id is
 *       `uni:play` while the file says `play`; a `:` in the file is rejected
 *       by the validator as a foreign namespace. */
const std::vector<std::string> kUniCueIds = {
    "defeat", "draw", "play", "reverse", "skip", "wild", "win"};

struct CueBinding {
    const char* binding_id;
    const char* event;
    std::size_t cases;
    std::vector<bool> log_cases;
    /* INFO: nullptr when the binding carries no sound; the play cue lives in
     *       its own `uni:play_sound` binding so the log case never depends on
     *       the tag tests that pick the line. */
    const char* cue;
};

}  // namespace

TEST_CASE("uni sfx: the semantic validator accepts every cue reference") {
    const LoadResult loaded = LoadRealMods();
    REQUIRE(loaded.ok());
    const auto* uni = FindLoadedMod(loaded, "uni");
    REQUIRE(uni != nullptr);

    match::modload::SemanticValidator validator(SchemaDir());
    const auto errors = validator.ValidateMod(*uni);
    CAPTURE(Describe(errors));
    CHECK(errors.empty());

    const std::set<std::string> referenced = ReferencedSounds(*uni);
    for (const std::string& cue : kUniCueIds) {
        CAPTURE(cue);
        CHECK(referenced.count(cue) >= 1);
    }
}

TEST_CASE("uni sfx: no cue of the pack is an orphan") {
    const LoadResult loaded = LoadRealMods();
    REQUIRE(loaded.ok());
    const auto* uni = FindLoadedMod(loaded, "uni");
    REQUIRE(uni != nullptr);

    const std::set<std::string> cues = CueIds(*uni);
    CHECK(cues.size() == kUniCueIds.size());
    const std::set<std::string> referenced = ReferencedSounds(*uni);
    for (const std::string& cue : cues) {
        CHECK_MESSAGE(referenced.count(cue) >= 1,
                      "cue '" << cue << "' is an orphan");
    }

    match::modload::SemanticValidator validator(SchemaDir());
    for (const auto& warning : validator.WarningsOf(*uni)) {
        MESSAGE(warning.check << ": " << warning.message);
        CHECK(warning.check != "asset.sound.orphan");
    }
}

TEST_CASE("uni sfx: each moment names its cue once per case") {
    const LoadResult loaded = LoadRealMods();
    REQUIRE(loaded.ok());
    const auto* uni = FindLoadedMod(loaded, "uni");
    REQUIRE(uni != nullptr);

    const CueBinding expected[] = {
        {"uni:play_log", "card_played", 1, {true}, nullptr},
        {"uni:play_sound", "card_played", 1, {false}, "play"},
        {"uni:draw_log", "cards_drawn", 6, {true, true, true, true, true, true},
         "draw"},
        {"uni:skip_log", "turn_skipped", 4, {true, true, true, true}, "skip"},
        {"uni:reverse_log", "direction_changed", 4,
         {true, true, true, true}, "reverse"},
        {"uni:wild_log", "active_type_changed", 6,
         {true, true, true, true, true, true}, "wild"},
    };
    for (const CueBinding& row : expected) {
        CAPTURE(row.binding_id);
        const auto* binding = FindBinding(*uni, row.binding_id);
        REQUIRE(binding != nullptr);
        CHECK(binding->event == row.event);
        REQUIRE(binding->cases.size() == row.cases);
        REQUIRE(row.log_cases.size() == row.cases);
        for (std::size_t index = 0; index < binding->cases.size(); ++index) {
            CAPTURE(index);
            const auto& binding_case = binding->cases[index];
            if (row.cue == nullptr) {
                CHECK(binding_case.sounds.empty());
            } else {
                REQUIRE(binding_case.sounds.size() == 1);
                CHECK(binding_case.sounds[0].sound == row.cue);
            }
            CHECK(binding_case.log.has_value() == row.log_cases[index]);
        }
    }
}

TEST_CASE("uni sfx: wild logs never double the wild cue") {
    const LoadResult loaded = LoadRealMods();
    REQUIRE(loaded.ok());
    const auto* uni = FindLoadedMod(loaded, "uni");
    REQUIRE(uni != nullptr);

    for (const char* binding_id : {"uni:play_wild_log", "uni:auto_play_wild_log"}) {
        CAPTURE(binding_id);
        const auto* binding = FindBinding(*uni, binding_id);
        REQUIRE(binding != nullptr);
        CHECK(binding->event == "active_type_changed");
        for (const auto& binding_case : binding->cases) {
            CHECK(binding_case.sounds.empty());
        }
    }
}

TEST_CASE("uni sfx: match end plays win for self and defeat for other") {
    const LoadResult loaded = LoadRealMods();
    REQUIRE(loaded.ok());
    const auto* uni = FindLoadedMod(loaded, "uni");
    REQUIRE(uni != nullptr);

    const auto* binding = FindBinding(*uni, "uni:win_log");
    REQUIRE(binding != nullptr);
    CHECK(binding->event == "match_ended");
    CHECK(binding->select == "first");
    REQUIRE(binding->cases.size() == 2);

    for (const auto& binding_case : binding->cases) {
        REQUIRE(binding_case.tests.size() == 3);
        CHECK(binding_case.tests[0].test == "exists");
        CHECK(binding_case.tests[0].field == "target");
        CHECK(binding_case.tests[1].test == "equals");
        CHECK(binding_case.tests[1].field == "target");
        CHECK(binding_case.tests[1].negate);
        CHECK(binding_case.tests[2].test == "relation");
        CHECK(binding_case.tests[2].role == "target");
        REQUIRE(binding_case.log.has_value());
        CHECK(binding_case.log->variants
              == std::vector<std::string>{"uni:log.win_1", "uni:log.win_2"});
        CHECK(binding_case.log->params.at("name").field == "target");
        REQUIRE(binding_case.sounds.size() == 1);
    }

    CHECK(binding->cases[0].tests[2].relation == "self");
    CHECK(binding->cases[0].sounds[0].sound == "win");
    CHECK(binding->cases[1].tests[2].relation == "other");
    CHECK(binding->cases[1].sounds[0].sound == "defeat");
}
