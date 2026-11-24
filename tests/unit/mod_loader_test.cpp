#include <doctest/doctest.h>
#include <match/cardschema/loader.hpp>
#include <match/modload/mod_loader.hpp>
#include <match/modload/sound_definition_keys.hpp>

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <vector>

#include <unistd.h>

#include "audio_fixtures.hpp"
#include "model_fixtures.hpp"

namespace fs = std::filesystem;
using namespace match::modload;

namespace {

/** INFO: scratch directory under the system temp root, removed by the dtor. */
struct TempModsRoot {
    fs::path root;

    TempModsRoot() {
        static int counter = 0;
        root = fs::temp_directory_path()
             / ("uni_modloader_test_" + std::to_string(::getpid()) + "_"
                + std::to_string(counter++));
        fs::remove_all(root);
        fs::create_directories(root);
    }

    ~TempModsRoot() { fs::remove_all(root); }

    fs::path Write(const std::string& folder,
                   const std::string& name,
                   const std::string& contents) const {
        fs::path dir = root / folder;
        fs::create_directories(dir);
        fs::path file = dir / name;
        if (file.has_parent_path()) fs::create_directories(file.parent_path());
        std::ofstream out(file);
        out << contents;
        out.close();
        return file;
    }

    fs::path WriteBytes(const std::string& folder,
                        const std::string& name,
                        const std::string& contents) const {
        fs::path dir = root / folder;
        fs::create_directories(dir);
        fs::path file = dir / name;
        if (file.has_parent_path()) fs::create_directories(file.parent_path());
        std::ofstream out(file, std::ios::binary);
        out.write(contents.data(), static_cast<std::streamsize>(contents.size()));
        return file;
    }

    /** INFO: Entry sets are directories, one definition per file. Split a
     *       JSON array fixture into `<subdir>/<name>.json` so tests can keep
     *       array-shaped fixtures; `name` is the array index for legacy entry
     *       sets, and the identifier's local name for kinds (whose loader
     *       requires an identifier that matches the file stem). */
    void WriteEntrySet(const std::string& folder,
                       const std::string& subdir,
                       const std::string& array_json) const {
        nlohmann::json arr = nlohmann::json::parse(array_json);
        int index = 0;
        for (const auto& item : arr) {
            std::string name = std::to_string(index++);
            if (item.contains("kind") && item["kind"].is_object() &&
                item["kind"].contains("identifier")) {
                const std::string identifier =
                    item["kind"]["identifier"].get<std::string>();
                const std::size_t colon = identifier.find(':');
                if (colon != std::string::npos) name = identifier.substr(colon + 1);
            }
            Write(folder, subdir + "/" + name + ".json", item.dump());
        }
    }
};

const char* kValidManifest = R"({
  "format_version": "1.0.0",
  "mod": {
    "identifier": "uni",
    "name": "UNI",
    "version": "1.0.0",
    "description": "The standard UNI card set.",
    "author": "eldyn"
  }
})";

const char* kMinimalManifest = R"({"format_version":"1.0.0","mod":{"identifier":"minimal","name":"Minimal","version":"0.0.1"}})";

const char* kValidCards = R"([
  {
    "format_version": "1.0.0",
    "kind": {
      "identifier": "uni:plus4",
      "title_format": "+4",
      "face": { "kind": "text", "color": "white", "label": "+4", "art_version": 2 },
      "tags": ["draw_penalty", "stackable"],
      "window": {
        "when_played": {
          "responders": "@others",
          "respond_with": { "any_tag": ["stackable"] },
          "duration": "env",
          "on_response": "append_to_stack",
          "default": "resolve_stack"
        }
      }
    }
  },
  {
    "format_version": "1.0.0",
    "kind": {
      "identifier": "uni:red_0",
      "title_format": "Red 0",
      "face": { "kind": "text", "color": "red", "label": "0" },
      "tags": []
    }
  }
])";

const char* kValidRules = R"([
  {
    "format_version": "1.0.0",
    "rule": {
      "identifier": "uni:draw_stacking",
      "title": "Draw Stacking",
      "description": "+2/+4 stack.",
      "event": "before:play",
      "steps": [ { "advance_turn": {} } ]
    }
  }
])";

const char* kValidStatuses = R"([
  {
    "format_version": "1.0.0",
    "status": {
      "identifier": "uni:shielded",
      "title": "Shielded",
      "stack": "replace",
      "visibility": "public"
    }
  }
])";

const char* kValidMutations = R"json([
  {
    "format_version": "1.0.0",
    "mutation": {
      "identifier": "uni:nerf_plus4",
      "target": "has_tag($rule, 'uni:stackable')",
      "replace_step": {
        "verb": "advance_turn",
        "with": [ { "advance_turn": {} } ]
      }
    }
  }
])json";

const char* kValidDeck = R"({
  "format_version": "1.0.0",
  "deck": {
    "identifier": "uni:classic",
    "name": "Classic",
    "mods": ["uni"],
    "cards": [ { "kind": "uni:plus4", "copies": 4 },
               { "kind": "uni:red_0", "copies": 2 } ]
  }
})";

bool HasCheck(const std::vector<LoadError>& errors, const std::string& check) {
    for (const auto& e : errors) {
        if (e.check == check) return true;
    }
    return false;
}

}  // namespace

TEST_CASE("modloader: valid mod folder loads all artifacts") {
    TempModsRoot tmp;
    tmp.Write("uni", "mod.json", kValidManifest);
    tmp.WriteEntrySet("uni", "kinds", kValidCards);
    tmp.WriteEntrySet("uni", "rules", kValidRules);
    tmp.WriteEntrySet("uni", "statuses", kValidStatuses);
    tmp.WriteEntrySet("uni", "mutations", kValidMutations);
    tmp.Write("uni", "decks/classic.json", kValidDeck);

    LoadResult result = ScanModsDirectory(tmp.root.string());
    REQUIRE(result.errors.empty());
    REQUIRE(result.mods.size() == 1);

    const LoadedMod& mod = result.mods[0];
    CHECK(mod.manifest.id == "uni");
    CHECK(mod.manifest.name == "UNI");

    REQUIRE(mod.cards.size() == 2);
    CHECK(mod.cards[0].id == "plus4");
    CHECK(mod.cards[0].kind_id == "uni:plus4");
    CHECK(mod.cards[0].face.kind == FaceKind::kText);
    CHECK(mod.cards[0].face.color == "white");
    CHECK(mod.cards[0].face.art_version == 2);
    REQUIRE(mod.cards[0].tags.size() == 2);
    CHECK(mod.cards[0].tags[1] == "stackable");
    CHECK(mod.cards[0].behaviors.empty());
    REQUIRE(mod.cards[0].window.has_value());
    CHECK(mod.cards[0].window->responders == "@others");
    CHECK(mod.cards[0].window->default_route == "resolve_stack");

    REQUIRE(mod.rules.size() == 1);
    CHECK(mod.rules[0].rule_id == "uni:draw_stacking");
    REQUIRE(mod.rules[0].hooks.size() == 1);
    CHECK(mod.rules[0].hooks[0].hook == "before:play");

    REQUIRE(mod.statuses.size() == 1);
    CHECK(mod.statuses[0].status_id == "uni:shielded");
    CHECK(mod.statuses[0].stack_policy == "replace");

    REQUIRE(mod.mutations.size() == 1);
    CHECK(mod.mutations[0].canonical);
    CHECK(mod.mutations[0].action == "replace_step");
    CHECK(mod.mutations[0].target == "has_tag($rule, 'uni:stackable')");

    REQUIRE(mod.decks.size() == 1);
    CHECK(mod.decks[0].deck_id == "uni:classic");
    REQUIRE(mod.decks[0].cards.size() == 2);
    CHECK(mod.decks[0].settings.empty());
}

TEST_CASE("modloader: missing manifest yields structured error") {
    TempModsRoot tmp;
    tmp.Write("orphan", "cards/c1.json",
              R"({ "id": "c1", "face": { "kind": "blank" } })");

    LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK_FALSE(result.ok());
    REQUIRE(result.errors.size() == 1);
    CHECK(result.errors[0].check == "file.read");
    CHECK(result.errors[0].artifact == "mod");
    CHECK(result.errors[0].path.find("mod.json") != std::string::npos);
    CHECK_FALSE(result.errors[0].message.empty());
    CHECK(result.mods.empty());
}

TEST_CASE("modloader: malformed JSON yields parse error") {
    TempModsRoot tmp;
    tmp.Write("uni", "mod.json", "{ this is not json ");

    LoadResult result = ScanModsDirectory(tmp.root.string());
    REQUIRE(result.errors.size() == 1);
    CHECK(result.errors[0].check == "json.parse");
    CHECK(result.errors[0].artifact == "mod");
}

TEST_CASE("modloader: bad id syntax is rejected") {
    TempModsRoot tmp;
    tmp.Write("bad", "mod.json", R"({"format_version":"1.0.0","mod":{"identifier":"Bad-ID","name":"x","version":"1.0.0"}})");

    LoadResult result = ScanModsDirectory(tmp.root.string());
    REQUIRE(result.errors.size() == 1);
    CHECK(result.errors[0].check == "manifest.id");
    CHECK(result.errors[0].message.find("Bad-ID") != std::string::npos);
}

TEST_CASE("modloader: id longer than 32 chars is rejected") {
    TempModsRoot tmp;
    tmp.Write("bad", "mod.json", R"({"format_version":"1.0.0","mod":{"identifier":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","name":"x","version":"1.0.0"}})");

    LoadResult result = ScanModsDirectory(tmp.root.string());
    REQUIRE(result.errors.size() == 1);
    CHECK(result.errors[0].check == "manifest.id");
}

TEST_CASE("modloader: duplicate mod ids across folders are rejected") {
    TempModsRoot tmp;
    tmp.Write("one", "mod.json", kMinimalManifest);
    tmp.Write("two", "mod.json", kMinimalManifest);

    LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK_FALSE(result.ok());
    CHECK(HasCheck(result.errors, "mod.id.duplicate"));
    /* INFO: per-mod isolation: the first folder loads, the duplicate
     *       is reported and dropped rather than failing the whole scan. */
    CHECK(result.mods.size() == 1);
    REQUIRE(result.reports.size() == 2);
}

TEST_CASE("modloader: absent entry-set directories are fine") {
    TempModsRoot tmp;
    tmp.Write("minimal", "mod.json", kMinimalManifest);

    LoadResult result = ScanModsDirectory(tmp.root.string());
    REQUIRE(result.ok());
    REQUIRE(result.mods.size() == 1);
    CHECK(result.mods[0].cards.empty());
    CHECK(result.mods[0].rules.empty());
    CHECK(result.mods[0].statuses.empty());
    CHECK(result.mods[0].mutations.empty());
    CHECK(result.mods[0].decks.empty());
    CHECK(result.mods[0].assets.empty());
}

TEST_CASE("modloader: every scanned folder is a known entry") {
    TempModsRoot tmp;
    tmp.Write("full", "mod.json", kMinimalManifest);
    /* INFO: a folder the loader reads must not report itself as
     *       "unknown top-level entry ... is ignored"; that message is about a
     *       folder nothing reads. Keep this list in step with ParseModFolder. */
    for (const char* folder :
         {"kinds", "attributes", "properties", "rules", "statuses", "mutations",
          "decks", "assets", "tables", "entities", "presentations", "events",
          "texts", "glossary", "streaks", "derived"}) {
        fs::create_directories(tmp.root / "full" / folder);
    }

    const LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK(result.ok());
    for (const LoadWarning& warning : result.warnings) {
        CHECK(warning.check != "mod.unknown_entry");
    }
}

TEST_CASE("modloader: an unknown top-level entry still warns") {
    TempModsRoot tmp;
    tmp.Write("extra", "mod.json", kMinimalManifest);
    fs::create_directories(tmp.root / "extra" / "nonsense");

    const LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK(result.ok());
    std::size_t unknown = 0;
    for (const LoadWarning& warning : result.warnings) {
        if (warning.check != "mod.unknown_entry") continue;
        ++unknown;
        CHECK(warning.message.find("'nonsense'") != std::string::npos);
    }
    CHECK(unknown == 1);
}

TEST_CASE("modloader: malformed entry file is a structured error") {
    TempModsRoot tmp;
    tmp.Write("bad", "mod.json", kMinimalManifest);
    tmp.Write("bad", "kinds/broken.json", "{ not json ");

    LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK_FALSE(result.ok());
    CHECK(HasCheck(result.errors, "card_schema"));
    CHECK(result.mods.empty());
}

TEST_CASE("modloader: a cards folder is rejected") {
    TempModsRoot tmp;
    tmp.Write("old", "mod.json", kMinimalManifest);
    /* INFO: schema v1 replaces the old `cards/` folder outright; the folder is
     *       reported as the removed form, not silently loaded. */
    tmp.Write("old", "cards/0.json",
              R"([ { "id": "c1", "face": { "kind": "blank" } } ])");

    LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK_FALSE(result.ok());
    CHECK(HasCheck(result.errors, "card_schema"));
    CHECK(result.mods.empty());
}

TEST_CASE("modloader: oversized mod.json is rejected before parsing") {
    TempModsRoot tmp;
    fs::path dir = tmp.root / "huge";
    fs::create_directories(dir);
    /* INFO: sparse file just over the loader's 16 MiB ceiling; seek then write
     *       one byte so the logical size is 16 MiB + 1. */
    std::ofstream out(dir / "mod.json", std::ios::binary);
    out.seekp(16 * 1024 * 1024);
    out << 'x';
    out.close();

    LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK_FALSE(result.ok());
    CHECK(HasCheck(result.errors, "file.too_large"));
    CHECK(result.mods.empty());
}

TEST_CASE("modloader: deeply nested JSON is rejected") {
    TempModsRoot tmp;
    std::string nested(200, '[');
    nested += std::string(200, ']');
    tmp.Write("deep", "mod.json", nested);

    LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK_FALSE(result.ok());
    CHECK(HasCheck(result.errors, "json.depth"));
    CHECK(result.mods.empty());
}

TEST_CASE("modloader: a kind identifier must match its file name") {
    TempModsRoot tmp;
    tmp.Write("dup", "mod.json", R"({"format_version":"1.0.0","mod":{"identifier":"dup","name":"Dup","version":"1.0.0"}})");
    /* INFO: the file stem keys a kind, so a mismatched identifier is a schema
     *       error rather than a second definition of the same name. */
    tmp.Write("dup", "kinds/0.json", R"({
      "format_version": "1.0.0",
      "kind": { "identifier": "dup:same", "face": { "kind": "blank" } }
    })");

    LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK(HasCheck(result.errors, "card_schema"));
    CHECK(result.mods.empty());
}

TEST_CASE("modloader: unknown face kind is rejected") {
    TempModsRoot tmp;
    tmp.Write("faces", "mod.json", R"({"format_version":"1.0.0","mod":{"identifier":"faces","name":"Faces","version":"1.0.0"}})");
    tmp.WriteEntrySet("faces", "kinds", R"([
      { "format_version": "1.0.0",
        "kind": { "identifier": "faces:weird",
                  "face": { "kind": "hologram" } } }
    ])");

    LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK(HasCheck(result.errors, "card.face"));
}

TEST_CASE("modloader: card auto_trigger loads with must_apply") {
    TempModsRoot tmp;
    tmp.Write("totem", "mod.json", R"({"format_version":"1.0.0","mod":{"identifier":"totem","name":"Totem","version":"1.0.0"}})");
    tmp.WriteEntrySet("totem", "kinds", R"([
      { "format_version": "1.0.0",
        "kind": { "identifier": "totem:totem", "face": { "kind": "blank" },
        "auto_trigger": {
          "condition": { "always": null },
          "graph": { "nodes": [
            { "id": "n1", "op": "declare_winner",
              "args": { "player": "@self", "kind": "special" } }
          ] },
          "must_apply": true
        } } }
    ])");

    LoadResult result = ScanModsDirectory(tmp.root.string());
    REQUIRE(result.ok());
    REQUIRE(result.mods.size() == 1);
    REQUIRE(result.mods[0].cards.size() == 1);
    const CardDef& card = result.mods[0].cards[0];
    REQUIRE(card.auto_trigger.has_value());
    CHECK(card.auto_trigger->must_apply);
    CHECK(card.auto_trigger->condition.contains("always"));
    REQUIRE(card.auto_trigger->graph.contains("nodes"));
    CHECK(card.auto_trigger->graph["nodes"].size() == 1);
}

TEST_CASE("modloader: auto_trigger must_apply defaults to false") {
    TempModsRoot tmp;
    tmp.Write("opt", "mod.json", R"({"format_version":"1.0.0","mod":{"identifier":"opt","name":"Opt","version":"1.0.0"}})");
    tmp.WriteEntrySet("opt", "kinds", R"([
      { "format_version": "1.0.0",
        "kind": { "identifier": "opt:c1", "face": { "kind": "blank" },
        "auto_trigger": {
          "condition": { "always": null },
          "graph": { "nodes": [
            { "id": "n1", "op": "advance_turn", "args": {} }
          ] }
        } } }
    ])");

    LoadResult result = ScanModsDirectory(tmp.root.string());
    REQUIRE(result.ok());
    REQUIRE(result.mods[0].cards[0].auto_trigger.has_value());
    CHECK_FALSE(result.mods[0].cards[0].auto_trigger->must_apply);
}

TEST_CASE("modloader: non-object auto_trigger condition is rejected") {
    TempModsRoot tmp;
    tmp.Write("bad", "mod.json", R"({"format_version":"1.0.0","mod":{"identifier":"bad","name":"Bad","version":"1.0.0"}})");
    tmp.WriteEntrySet("bad", "kinds", R"([
      { "format_version": "1.0.0",
        "kind": { "identifier": "bad:c1", "face": { "kind": "blank" },
        "auto_trigger": { "condition": 7, "graph": { "nodes": [] } } } }
    ])");

    LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK_FALSE(result.ok());
    CHECK(HasCheck(result.errors, "card.auto_trigger"));
    CHECK(result.mods.empty());
}

TEST_CASE("modloader: auto_trigger graph without nodes is rejected") {
    TempModsRoot tmp;
    tmp.Write("bad", "mod.json", R"({"format_version":"1.0.0","mod":{"identifier":"bad","name":"Bad","version":"1.0.0"}})");
    tmp.WriteEntrySet("bad", "kinds", R"([
      { "format_version": "1.0.0",
        "kind": { "identifier": "bad:c1", "face": { "kind": "blank" },
        "auto_trigger": { "condition": { "always": null },
                          "graph": { "foo": 1 } } } }
    ])");

    LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK_FALSE(result.ok());
    CHECK(HasCheck(result.errors, "card.auto_trigger"));
    CHECK(result.mods.empty());
}

TEST_CASE("modloader: non-bool auto_trigger must_apply is rejected") {
    TempModsRoot tmp;
    tmp.Write("bad", "mod.json", R"({"format_version":"1.0.0","mod":{"identifier":"bad","name":"Bad","version":"1.0.0"}})");
    tmp.WriteEntrySet("bad", "kinds", R"([
      { "format_version": "1.0.0",
        "kind": { "identifier": "bad:c1", "face": { "kind": "blank" },
        "auto_trigger": { "condition": { "always": null },
                          "graph": { "nodes": [] },
                          "must_apply": "yes" } } }
    ])");

    LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK_FALSE(result.ok());
    CHECK(HasCheck(result.errors, "card.auto_trigger"));
    CHECK(result.mods.empty());
}

TEST_CASE("modloader: rules and statuses load from their entry sets") {
    TempModsRoot tmp;
    tmp.Write("arr", "mod.json", kMinimalManifest);
    tmp.WriteEntrySet("arr", "rules", R"([
      { "format_version": "1.0.0",
        "rule": { "identifier": "minimal:r1", "event": "after:play",
                  "steps": [] } },
      { "format_version": "1.0.0",
        "rule": { "identifier": "minimal:r2", "event": "after:play",
                  "steps": [ { "advance_turn": {} } ] } }
    ])");
    tmp.WriteEntrySet("arr", "statuses", R"([
      { "format_version": "1.0.0",
        "status": { "identifier": "minimal:s1", "stack": "replace" } }
    ])");
    LoadResult arr = ScanModsDirectory(tmp.root.string());
    REQUIRE(arr.ok());
    REQUIRE(arr.mods[0].rules.size() == 2);
    CHECK(arr.mods[0].rules[1].hooks[0].hook == "after:play");
    REQUIRE(arr.mods[0].statuses.size() == 1);
    CHECK(arr.mods[0].statuses[0].stack_policy == "replace");
}

namespace {

bool HasCheckPath(const std::vector<LoadError>& errors, const std::string& check,
                  const std::string& pointer) {
    for (const auto& error : errors) {
        if (error.check == check
            && error.path.find(pointer) != std::string::npos) {
            return true;
        }
    }
    return false;
}

bool HasMessage(const std::vector<LoadError>& errors, const std::string& check,
                const std::string& needle) {
    for (const auto& error : errors) {
        if (error.check == check
            && error.message.find(needle) != std::string::npos) {
            return true;
        }
    }
    return false;
}

}  // namespace

TEST_CASE("modloader: v1 rule envelope maps identifier, tags and steps") {
    TempModsRoot tmp;
    tmp.Write("env", "mod.json", kMinimalManifest);
    tmp.Write("env", "rules/stack.json", R"json({
      "format_version": "1.0.0",
      "rule": {
        "identifier": "minimal:stack",
        "tags": ["uni:draw_penalty"],
        "event": "after:play",
        "when": "has_tag($played, 'uni:draw_penalty')",
        "steps": [
          { "draw_cards": { "target": "@next",
                            "count": { "expression": "1 + 1" } } },
          { "id": "guarded", "when": { "all_of": ["@match.turn > 0"] },
            "draw_cards": { "target": "@next", "count": 1 } }
        ]
      }
    })json");

    LoadResult result = ScanModsDirectory(tmp.root.string());
    REQUIRE(result.ok());
    REQUIRE(result.mods.size() == 1);
    const LoadedMod& mod = result.mods[0];
    REQUIRE(mod.rules.size() == 1);
    const RuleDef& rule = mod.rules[0];
    CHECK(rule.id == "stack");
    CHECK(rule.rule_id == "minimal:stack");
    REQUIRE(rule.tags.size() == 1);
    CHECK(rule.tags[0] == "uni:draw_penalty");
    REQUIRE(rule.hooks.size() == 1);
    const BehaviorGraph& graph = rule.hooks[0].graph;
    REQUIRE(graph.nodes.size() == 3);
    CHECK(graph.nodes[0]["id"] == "s0");
    CHECK(graph.nodes[0]["op"] == "draw_cards");
    CHECK(graph.nodes[0]["args"]["n"]
          == nlohmann::json{{"$expression", "1 + 1"}});
    CHECK(graph.expressions.count("s0#arg.n") == 1);

    CHECK(graph.nodes[1]["id"] == "guarded#guard");
    CHECK(graph.nodes[1]["cases"][0]["when_key"] == "guarded#when");
    CHECK(graph.nodes[1]["cases"][0]["next"] == "guarded");
    CHECK(graph.nodes[2]["id"] == "guarded");
    CHECK(graph.nodes[2]["op"] == "draw_cards");
    CHECK(graph.conditions.count("guarded#when") == 1);
}

TEST_CASE("modloader: a v1 prompt-to-set rule loads and validates") {
    const char* kColorAttribute = R"json({
      "format_version": "1.0.0",
      "attribute": {"identifier": "uni:color", "visibility": "public"}
    })json";
    const char* kRedMember = R"json({
      "format_version": "1.0.0",
      "attribute_member": {
        "attribute": "uni:color", "identifier": "uni:red",
        "display_name": "uni:color.red", "order": 0
      }
    })json";
    const char* kActiveColor = R"json({
      "format_version": "1.0.0",
      "property": {
        "identifier": "uni:active_color", "scope": "match",
        "type": "member", "attribute": "uni:color"
      }
    })json";

    const auto rule = [](const std::string& prompt_kind) {
        return nlohmann::json{
            {"format_version", "1.0.0"},
            {"rule",
             {{"identifier", "uni:wild_choose_color"},
              {"event", "after:play"},
              {"steps",
               nlohmann::json::array(
                   {nlohmann::json{
                        {"prompt",
                         {{"kind", prompt_kind}, {"target", "@self"}}},
                        {"id", "pick"}},
                    nlohmann::json{
                        {"set", "@match.uni:active_color = $pick"}}})}}}}
            .dump();
    };

    SUBCASE("a known prompt kind loads, compiles and verifies") {
        TempModsRoot tmp;
        tmp.Write("uni", "mod.json", kValidManifest);
        tmp.Write("uni", "attributes/color.json", kColorAttribute);
        tmp.Write("uni", "attributes/color/red.json", kRedMember);
        tmp.Write("uni", "properties/active_color.json", kActiveColor);
        tmp.Write("uni", "rules/wild.json", rule("choose_color"));

        LoadResult result = ScanModsDirectory(tmp.root.string());
        REQUIRE(result.ok());
        REQUIRE(result.mods.size() == 1);
        REQUIRE(result.mods[0].rules.size() == 1);
        REQUIRE(result.mods[0].rules[0].hooks.size() == 1);
        const BehaviorGraph& graph =
            result.mods[0].rules[0].hooks[0].graph;
        bool saw_prompt = false;
        bool saw_set = false;
        for (const nlohmann::json& node : graph.nodes) {
            if (node.value("id", std::string()) == "pick") {
                saw_prompt = node.value("op", std::string()) == "prompt";
            }
            if (node.value("id", std::string()) == "s1") {
                saw_set = node.contains("set_key");
            }
        }
        CHECK(saw_prompt);
        CHECK(saw_set);
    }

    SUBCASE("an unknown prompt kind leaves its step id unknown") {
        TempModsRoot tmp;
        tmp.Write("uni", "mod.json", kValidManifest);
        tmp.Write("uni", "attributes/color.json", kColorAttribute);
        tmp.Write("uni", "attributes/color/red.json", kRedMember);
        tmp.Write("uni", "properties/active_color.json", kActiveColor);
        tmp.Write("uni", "rules/wild.json", rule("choose_card"));

        LoadResult result = ScanModsDirectory(tmp.root.string());
        CHECK_FALSE(result.ok());
        CHECK(HasCheckPath(result.errors, "step.invalid",
                           "#/rule/steps/1/set"));
        CHECK(HasMessage(result.errors, "step.invalid",
                         "unknown variable $pick"));
    }
}

TEST_CASE("modloader: a v1 rule envelope requires the canonical body") {
    TempModsRoot tmp;
    tmp.Write("body", "mod.json", kMinimalManifest);

    const auto scan = [&tmp](const std::string& body) {
        tmp.Write("body", "rules/r.json", body);
        LoadResult result = ScanModsDirectory(tmp.root.string());
        fs::remove(tmp.root / "body" / "rules" / "r.json");
        return result;
    };

    SUBCASE("missing event and steps") {
        const LoadResult result = scan(R"json({
          "format_version": "1.0.0",
          "rule": {"identifier": "minimal:r"}})json");
        CHECK(HasCheckPath(result.errors, "rule.event", "#/rule/event"));
        CHECK_FALSE(result.ok());
    }
    SUBCASE("missing event") {
        const LoadResult result = scan(R"json({
          "format_version": "1.0.0",
          "rule": {"identifier": "minimal:r", "steps": []}})json");
        CHECK(HasCheckPath(result.errors, "rule.event", "#/rule/event"));
        CHECK_FALSE(result.ok());
    }
    SUBCASE("legacy hooks body") {
        const LoadResult result = scan(R"json({
          "format_version": "1.0.0",
          "rule": {"identifier": "minimal:r",
                   "hooks": [{"on": "after:play", "nodes": []}]}})json");
        CHECK(HasCheckPath(result.errors, "rule.shape", "#/rule/hooks"));
        CHECK_FALSE(result.ok());
    }
    SUBCASE("legacy event alias") {
        const LoadResult result = scan(R"json({
          "format_version": "1.0.0",
          "rule": {"identifier": "minimal:r", "event": "on_play",
                   "steps": []}})json");
        CHECK(HasCheckPath(result.errors, "rule.event", "#/rule/event"));
        CHECK_FALSE(result.ok());
    }
    SUBCASE("bare hook name") {
        const LoadResult result = scan(R"json({
          "format_version": "1.0.0",
          "rule": {"identifier": "minimal:r", "event": "play",
                   "steps": []}})json");
        CHECK(HasCheckPath(result.errors, "rule.event", "#/rule/event"));
        CHECK_FALSE(result.ok());
    }
    SUBCASE("legacy key beside a valid canonical body") {
        for (const char* key : {"id", "hooks", "where", "nodes", "graph"}) {
            CAPTURE(key);
            const std::string body =
                std::string(R"json({"format_version": "1.0.0", "rule": {
                    "identifier": "minimal:r", "event": "after:play",
                    "steps": [], )json")
                + "\"" + key + "\": {}}}";
            const LoadResult result = scan(body);
            CHECK(HasCheckPath(result.errors, "rule.shape",
                               std::string("#/rule/") + key));
            CHECK_FALSE(result.ok());
        }
    }
}

TEST_CASE("modloader: v1 envelope errors are named and pointed") {
    TempModsRoot tmp;
    tmp.Write("bad", "mod.json", kMinimalManifest);

    const auto scan = [&tmp](const std::string& file, const std::string& body) {
        tmp.Write("bad", "rules/" + file, body);
        LoadResult result = ScanModsDirectory(tmp.root.string());
        fs::remove(tmp.root / "bad" / "rules" / file);
        return result;
    };

    SUBCASE("missing format_version") {
        const LoadResult result =
            scan("missing.json", R"json({"rule": {"identifier": "bad:r",
                "event": "after:play", "steps": []}})json");
        CHECK(HasCheckPath(result.errors, "envelope.format_version",
                           "#/format_version"));
    }
    SUBCASE("unsupported format_version") {
        const LoadResult result =
            scan("version.json", R"json({"format_version": "2.0.0",
                "rule": {"identifier": "bad:r", "event": "after:play",
                         "steps": []}})json");
        CHECK(HasCheckPath(result.errors, "envelope.format_version",
                           "#/format_version"));
    }
    SUBCASE("missing root key") {
        const LoadResult result =
            scan("noroot.json", R"json({"format_version": "1.0.0"})json");
        CHECK(HasCheckPath(result.errors, "envelope.root.missing", "#/"));
    }
    SUBCASE("multiple root keys") {
        const LoadResult result = scan(
            "multi.json",
            R"json({"format_version": "1.0.0", "rule": {}, "status": {}})json");
        CHECK(HasCheckPath(result.errors, "envelope.root.multiple", "#/"));
    }
    SUBCASE("unknown root key") {
        const LoadResult result = scan(
            "unknown.json",
            R"json({"format_version": "1.0.0", "spell": {}})json");
        CHECK(HasCheckPath(result.errors, "envelope.root.unknown", "#/spell"));
    }
    SUBCASE("wrong root key for the folder") {
        const LoadResult result = scan(
            "wrong.json",
            R"json({"format_version": "1.0.0", "status": {"identifier":
                "bad:s", "stack": "accumulate"}})json");
        CHECK(HasCheckPath(result.errors, "envelope.type", "#/status"));
    }
}

TEST_CASE("modloader: a presentation is a v1 artifact") {
    // INFO: presentations were the last folder that read the pre-v1 shape at
    //       the top level. The shared envelope reader must own them too, or
    //       `presentation` stays a published root key no file can use.
    const char* kManifest =
        R"json({"format_version": "1.0.0",
                "mod": {"identifier": "shared", "name": "Shared",
                        "version": "1.0.0"}})json";

    SUBCASE("the enveloped form loads") {
        TempModsRoot tmp;
        tmp.Write("shared", "mod.json", kManifest);
        tmp.Write("shared", "presentations/p.json", R"json({
          "format_version": "1.0.0",
          "presentation": {"id": "p", "target": "hand",
                           "modifiers": [{"kind": "face.override"}]}
        })json");

        const LoadResult loaded = ScanModsDirectory(tmp.root.string());
        REQUIRE(loaded.ok());
        REQUIRE(loaded.mods.size() == 1);
        REQUIRE(loaded.mods[0].presentations.size() == 1);
        CHECK(loaded.mods[0].presentations[0].presentation_id == "shared:p");
        CHECK(loaded.mods[0].presentations[0].target == "hand");
    }

    SUBCASE("the raw pre-v1 shape is rejected") {
        TempModsRoot tmp;
        tmp.Write("shared", "mod.json", kManifest);
        tmp.Write("shared", "presentations/raw.json", R"json({
          "id": "raw", "target": "hand", "modifiers": []
        })json");

        const LoadResult loaded = ScanModsDirectory(tmp.root.string());
        CHECK_FALSE(loaded.ok());
        CHECK(HasCheckPath(loaded.errors, "envelope.format_version",
                           "#/format_version"));
    }

    SUBCASE("another root key is a folder mismatch") {
        TempModsRoot tmp;
        tmp.Write("shared", "mod.json", kManifest);
        tmp.Write("shared", "presentations/wrong.json", R"json({
          "format_version": "1.0.0",
          "status": {"identifier": "shared:s", "stack": "accumulate"}
        })json");

        const LoadResult loaded = ScanModsDirectory(tmp.root.string());
        CHECK_FALSE(loaded.ok());
        CHECK(HasCheckPath(loaded.errors, "envelope.type", "#/status"));
    }
}

TEST_CASE("modloader: every artifact folder uses the shared envelope reader") {
    // INFO: spec §5.1 allows exactly one root key. These five parsers used to
    //       find their own root and ignore the rest, so a file that declared
    //       two roots loaded. Each must now report `envelope.root.multiple`.
    const char* kManifest =
        R"json({"format_version": "1.0.0",
                "mod": {"identifier": "shared", "name": "Shared",
                        "version": "1.0.0"}})json";

    struct Artifact {
        const char* folder;
        const char* file;
        const char* body;
    };
    const Artifact artifacts[] = {
        {"events", "events/e.json",
         R"json({"format_version":"1.0.0","event":{"uni:description":
                  {"uni:identifier":"shared:e"}},"streak":{}})json"},
        {"presentations", "presentations/b.json",
         R"json({"format_version":"1.0.0","binding":{"description":
                  {"identifier":"shared:b"}},"event":{}})json"},
        {"streaks", "streaks/s.json",
         R"json({"format_version":"1.0.0","streak":{},"event":{}})json"},
        {"derived", "derived/d.json",
         R"json({"format_version":"1.0.0","derived_event":{},"streak":{}})json"},
        {"glossary", "glossary/g.json",
         R"json({"format_version":"1.0.0","glossary_entry":{},"event":{}})json"},
    };

    for (const Artifact& artifact : artifacts) {
        CAPTURE(artifact.folder);
        TempModsRoot tmp;
        tmp.Write("shared", "mod.json", kManifest);
        tmp.Write("shared", artifact.file, artifact.body);
        const LoadResult loaded = ScanModsDirectory(tmp.root.string());
        CHECK(HasCheckPath(loaded.errors, "envelope.root.multiple", "#/"));
    }
}

TEST_CASE("modloader: card and mod loaders share the envelope reader") {
    const char* kValidKind = R"json({
      "format_version": "1.2",
      "kind": {"identifier": "shared:k", "face": {"kind": "blank"}}
    })json";

    const char* kSharedManifest =
        R"json({"format_version": "1.0.0",
                "mod": {"identifier": "shared", "name": "Shared",
                        "version": "1.0.0"}})json";

    SUBCASE("the same major-1 version loads in both loaders") {
        TempModsRoot tmp;
        tmp.Write("shared", "mod.json", kSharedManifest);
        tmp.Write("shared", "rules/r.json", R"json({
          "format_version": "1.2",
          "rule": {"identifier": "shared:r", "event": "after:play",
                   "steps": []}
        })json");
        tmp.Write("shared", "kinds/k.json", kValidKind);

        const LoadResult loaded = ScanModsDirectory(tmp.root.string());
        std::string load_errors;
        for (const LoadError& error : loaded.errors) {
            load_errors += error.message + "|";
        }
        INFO(load_errors);
        CHECK(loaded.ok());
        const match::cardschema::LoadOutcome schema =
            match::cardschema::LoadModSchema(tmp.root / "shared", "shared");
        std::string schema_errors;
        for (const auto& diagnostic : schema.diagnostics) {
            schema_errors += diagnostic.message + "|";
        }
        INFO(schema_errors);
        CHECK(schema.ok());
        CHECK(schema.schema.kinds.size() == 1);
    }

    SUBCASE("a missing format_version has one code, pointer and message") {
        TempModsRoot tmp;
        tmp.Write("shared", "mod.json", kSharedManifest);
        tmp.Write("shared", "rules/r.json",
                  R"json({"rule": {"identifier": "shared:r",
                       "event": "after:play", "steps": []}})json");
        tmp.Write("shared", "kinds/k.json",
                  R"json({"kind": {"identifier": "shared:k",
                       "face": {"kind": "blank"}}})json");

        const LoadResult loaded = ScanModsDirectory(tmp.root.string());
        CHECK(HasCheckPath(loaded.errors, "envelope.format_version",
                           "#/format_version"));
        const match::cardschema::LoadOutcome schema =
            match::cardschema::LoadModSchema(tmp.root / "shared", "shared");
        REQUIRE_FALSE(schema.diagnostics.empty());
        CHECK(schema.diagnostics[0].code == "envelope.format_version");
        CHECK(schema.diagnostics[0].pointer == "/format_version");

        bool same_message = false;
        for (const LoadError& error : loaded.errors) {
            if (error.check == "envelope.format_version"
                && error.message == schema.diagnostics[0].message) {
                same_message = true;
            }
        }
        CHECK(same_message);
    }

    SUBCASE("multiple roots have one code and pointer") {
        const char* body = R"json({"format_version": "1.0.0",
            "kind": {"identifier": "shared:k", "face": {"kind": "blank"}},
            "deck": {"identifier": "shared:d"}})json";
        TempModsRoot tmp;
        tmp.Write("shared", "mod.json", kSharedManifest);
        tmp.Write("shared", "kinds/k.json", body);
        tmp.Write("shared", "rules/r.json", body);

        const LoadResult loaded = ScanModsDirectory(tmp.root.string());
        CHECK(HasCheckPath(loaded.errors, "envelope.root.multiple", "#/"));
        const match::cardschema::LoadOutcome schema =
            match::cardschema::LoadModSchema(tmp.root / "shared", "shared");
        REQUIRE_FALSE(schema.diagnostics.empty());
        CHECK(schema.diagnostics[0].code == "envelope.root.multiple");
        CHECK(schema.diagnostics[0].pointer == "/");
    }
}

TEST_CASE("modloader: v1 step ids are unique and reject reserved shapes") {
    TempModsRoot tmp;
    tmp.Write("ids", "mod.json", kMinimalManifest);

    const auto scan = [&tmp](const std::string& body) {
        tmp.Write("ids", "rules/steps.json", body);
        LoadResult result = ScanModsDirectory(tmp.root.string());
        fs::remove(tmp.root / "ids" / "rules" / "steps.json");
        return result;
    };

    SUBCASE("a public id loads") {
        const LoadResult result = scan(R"json({
          "format_version": "1.0.0",
          "rule": {"identifier": "minimal:r", "event": "after:play",
                   "steps": [{"id": "draw_one",
                              "draw_cards": {"target": "@next", "count": 1}}]}})json");
        CHECK(result.ok());
    }
    SUBCASE("duplicate ids") {
        const LoadResult result = scan(R"json({
          "format_version": "1.0.0",
          "rule": {"identifier": "minimal:r", "event": "after:play",
                   "steps": [{"id": "draw_one",
                              "draw_cards": {"target": "@next", "count": 1}},
                             {"id": "draw_one",
                              "draw_cards": {"target": "@next", "count": 2}}]}})json");
        CHECK(HasCheck(result.errors, "step.invalid"));
        CHECK(HasMessage(result.errors, "step.invalid", "unique"));
        CHECK(HasCheckPath(result.errors, "step.invalid",
                           "#/rule/steps/1/id"));
    }
    for (const char* id : {"s", "s0", "s12", "draw#when", "draw#let",
                           "draw#arg.count"}) {
        CAPTURE(id);
        const std::string body =
            std::string(R"json({"format_version": "1.0.0", "rule": {
                "identifier": "minimal:r", "event": "after:play", "steps": [
                  {"id": ")json")
            + id
            + R"json(", "draw_cards": {"target": "@next", "count": 1}}]}})json";
        const LoadResult result = scan(body);
        CHECK(HasCheck(result.errors, "step.invalid"));
        CHECK(HasMessage(result.errors, "step.invalid", "reserved"));
    }
}

TEST_CASE("modloader: v1 status maps stack, lifecycle and visibility") {
    TempModsRoot tmp;
    tmp.Write("status", "mod.json", kMinimalManifest);
    tmp.Write("status", "statuses/draw_debt.json", R"json({
      "format_version": "1.0.0",
      "status": {
        "identifier": "minimal:draw_debt",
        "scope": "seat",
        "stack": "accumulate",
        "duration": "until_removed",
        "display": {"icon": "ui/debt", "label": "minimal.status.draw_debt",
                    "badge": "magnitude"},
        "visibility": "public"
      }
    })json");
    tmp.Write("status", "statuses/secret.json", R"json({
      "format_version": "1.0.0",
      "status": {
        "identifier": "minimal:secret",
        "stack": "replace",
        "visibility": "hidden"
      }
    })json");

    LoadResult result = ScanModsDirectory(tmp.root.string());
    REQUIRE(result.ok());
    REQUIRE(result.mods[0].statuses.size() == 2);
    const StatusDef& debt = result.mods[0].statuses[0];
    CHECK(debt.id == "draw_debt");
    CHECK(debt.status_id == "minimal:draw_debt");
    CHECK(debt.stack_policy == "accumulate");
    CHECK(debt.scope == "seat");
    CHECK(debt.duration == "until_removed");
    CHECK(debt.display["badge"] == "magnitude");
    CHECK(debt.visibility == "public");
    CHECK_FALSE(debt.hidden);
    CHECK(result.mods[0].statuses[1].hidden);
}

TEST_CASE("modloader: v1 status stack is the spec §5.7 closed set") {
    TempModsRoot tmp;
    tmp.Write("stacks", "mod.json", kMinimalManifest);

    const auto scan = [&tmp](const std::string& body) {
        tmp.Write("stacks", "statuses/s.json", body);
        LoadResult result = ScanModsDirectory(tmp.root.string());
        fs::remove(tmp.root / "stacks" / "statuses" / "s.json");
        return result;
    };

    for (const char* stack : {"accumulate", "replace", "refresh", "ignore"}) {
        CAPTURE(stack);
        const std::string body =
            std::string(R"json({"format_version": "1.0.0", "status": {
                "identifier": "minimal:s", "stack": ")json")
            + stack + R"json("}})json";
        const LoadResult result = scan(body);
        CHECK(result.ok());
        REQUIRE(result.mods.size() == 1);
        REQUIRE(result.mods[0].statuses.size() == 1);
        CHECK(result.mods[0].statuses[0].stack_policy == stack);
    }
    for (const char* stack : {"independent", "cap:3", "replace_all", ""}) {
        CAPTURE(stack);
        const std::string body =
            std::string(R"json({"format_version": "1.0.0", "status": {
                "identifier": "minimal:s", "stack": ")json")
            + stack + R"json("}})json";
        const LoadResult result = scan(body);
        CHECK_FALSE(result.ok());
        CHECK(HasCheckPath(result.errors, "status.stack", "#/status/stack"));
    }
}

TEST_CASE("modloader: v1 status scope and duration map or reject") {
    TempModsRoot tmp;
    tmp.Write("lifecycle", "mod.json", kMinimalManifest);

    const auto scan = [&tmp](const std::string& body) {
        tmp.Write("lifecycle", "statuses/s.json", body);
        LoadResult result = ScanModsDirectory(tmp.root.string());
        fs::remove(tmp.root / "lifecycle" / "statuses" / "s.json");
        return result;
    };
    const auto status = [](const std::string& fields) {
        return std::string(R"json({"format_version": "1.0.0", "status": {
            "identifier": "minimal:s", "stack": "replace")json")
             + fields + "}}";
    };

    SUBCASE("seat and until_removed load") {
        const LoadResult result =
            scan(status(R"json(, "scope": "seat", "duration": "until_removed")json"));
        REQUIRE(result.ok());
        REQUIRE(result.mods[0].statuses.size() == 1);
        CHECK(result.mods[0].statuses[0].scope == "seat");
        CHECK(result.mods[0].statuses[0].duration == "until_removed");
    }
    SUBCASE("an omitted scope and duration take the engine defaults") {
        const LoadResult result = scan(status(""));
        REQUIRE(result.ok());
        REQUIRE(result.mods[0].statuses.size() == 1);
        CHECK(result.mods[0].statuses[0].scope == "seat");
        CHECK(result.mods[0].statuses[0].duration == "until_removed");
    }
    SUBCASE("match scope has no engine representation") {
        const LoadResult result = scan(status(R"json(, "scope": "match")json"));
        CHECK_FALSE(result.ok());
        CHECK(HasCheckPath(result.errors, "status.scope", "#/status/scope"));
        CHECK(HasMessage(result.errors, "status.scope", "only 'seat'"));
    }
    SUBCASE("an unknown scope is a named error") {
        const LoadResult result = scan(status(R"json(, "scope": "table")json"));
        CHECK_FALSE(result.ok());
        CHECK(HasCheckPath(result.errors, "status.scope", "#/status/scope"));
    }
    SUBCASE("a non-string scope is a named error") {
        const LoadResult result = scan(status(R"json(, "scope": 1)json"));
        CHECK_FALSE(result.ok());
        CHECK(HasCheckPath(result.errors, "status.scope", "#/status/scope"));
    }
    SUBCASE("a duration the engine cannot honour is rejected") {
        const LoadResult result = scan(status(R"json(, "duration": "turns")json"));
        CHECK_FALSE(result.ok());
        CHECK(
            HasCheckPath(result.errors, "status.duration", "#/status/duration"));
        CHECK(HasMessage(result.errors, "status.duration", "until_removed"));
    }
    SUBCASE("a non-string duration is a named error") {
        const LoadResult result = scan(status(R"json(, "duration": 2)json"));
        CHECK_FALSE(result.ok());
        CHECK(
            HasCheckPath(result.errors, "status.duration", "#/status/duration"));
    }
}

TEST_CASE("modloader: v1 status visibility is the four-value enum") {
    TempModsRoot tmp;
    tmp.Write("vis", "mod.json", kMinimalManifest);

    const auto scan = [&tmp](const std::string& visibility) {
        tmp.Write("vis", "statuses/s.json",
                  std::string(R"json({"format_version": "1.0.0", "status": {
                      "identifier": "minimal:s", "stack": "replace",
                      "visibility": )json")
                      + visibility + "}}");
        LoadResult result = ScanModsDirectory(tmp.root.string());
        fs::remove(tmp.root / "vis" / "statuses" / "s.json");
        return result;
    };

    const std::pair<const char*, const char*> visibilities[] = {
        {"\"public\"", "public"},
        {"\"owner\"", "owner"},
        {"\"strict_owner\"", "strict_owner"},
        {"\"hidden\"", "hidden"}};
    for (const auto& [literal, expected] : visibilities) {
        CAPTURE(literal);
        const LoadResult result = scan(literal);
        CHECK(result.ok());
        REQUIRE(result.mods[0].statuses.size() == 1);
        CHECK(result.mods[0].statuses[0].visibility == expected);
    }
    SUBCASE("a typo is a named load error") {
        const LoadResult result = scan("\"pubic\"");
        CHECK_FALSE(result.ok());
        CHECK(HasCheckPath(result.errors, "status.visibility",
                           "#/status/visibility"));
        CHECK(HasMessage(result.errors, "status.visibility", "strict_owner"));
    }
    SUBCASE("a non-string visibility is a named error") {
        const LoadResult result = scan("true");
        CHECK_FALSE(result.ok());
        CHECK(HasCheckPath(result.errors, "status.visibility",
                           "#/status/visibility"));
    }
}

TEST_CASE("modloader: v1 mutation maps the step action and keeps $replaced") {
    TempModsRoot tmp;
    tmp.Write("mut", "mod.json", kMinimalManifest);
    tmp.Write("mut", "mutations/replace.json", R"json({
      "format_version": "1.0.0",
      "mutation": {
        "identifier": "minimal:debt_not_draw",
        "target": "has_tag($rule, 'uni:draw_penalty')",
        "replace_step": {
          "verb": "draw_cards",
          "with": [
            { "add_status": { "target": "@next", "status": "minimal:draw_debt",
                              "magnitude": "$replaced.count" } } ]
        }
      }
    })json");
    tmp.Write("mut", "mutations/insert.json", R"json({
      "format_version": "1.0.0",
      "mutation": {
        "identifier": "minimal:before_draw",
        "target": "has_tag($rule, 'uni:draw_penalty')",
        "insert_before": {
          "id": "draw_one",
          "steps": [ { "skip_turn": "@next" } ]
        }
      }
    })json");

    LoadResult result = ScanModsDirectory(tmp.root.string());
    REQUIRE(result.ok());
    REQUIRE(result.mods[0].mutations.size() == 2);
    const MutationDef& insert = result.mods[0].mutations[0];
    CHECK(insert.action == "insert_before");
    CHECK(insert.step_id == "draw_one");
    REQUIRE(insert.steps.size() == 1);
    const MutationDef& replace = result.mods[0].mutations[1];
    CHECK(replace.canonical);
    CHECK(replace.id == "debt_not_draw");
    CHECK(replace.mutation_id == "minimal:debt_not_draw");
    CHECK(replace.action == "replace_step");
    CHECK(replace.step_verb == "draw_cards");
    REQUIRE(replace.steps.size() == 1);
    CHECK(replace.steps[0]["add_status"]["magnitude"] == "$replaced.count");
}

TEST_CASE("modloader: v1 wrap mutation maps before and after") {
    TempModsRoot tmp;
    tmp.Write("wrap", "mod.json", kMinimalManifest);
    tmp.Write("wrap", "mutations/wrap.json", R"json({
      "format_version": "1.0.0",
      "mutation": {
        "identifier": "minimal:around",
        "target": "has_tag($rule, 'uni:draw_penalty')",
        "wrap": {
          "verb": "draw_cards",
          "before": [ { "skip_turn": "@next" } ],
          "after": [ { "advance_turn": {} } ]
        }
      }
    })json");

    LoadResult result = ScanModsDirectory(tmp.root.string());
    REQUIRE(result.ok());
    REQUIRE(result.mods[0].mutations.size() == 1);
    const MutationDef& wrap = result.mods[0].mutations[0];
    CHECK(wrap.action == "wrap");
    CHECK(wrap.step_verb == "draw_cards");
    CHECK(wrap.before.size() == 1);
    CHECK(wrap.after.size() == 1);
}

TEST_CASE("modloader: v1 mutation action bodies reject unused keys") {
    TempModsRoot tmp;
    tmp.Write("extra", "mod.json", kMinimalManifest);

    const auto scan = [&tmp](const std::string& file,
                             const std::string& body) {
        tmp.Write("extra", "mutations/" + file, body);
        LoadResult result = ScanModsDirectory(tmp.root.string());
        fs::remove(tmp.root / "extra" / "mutations" / file);
        return result;
    };

    SUBCASE("remove_step takes no step list") {
        const LoadResult result = scan("remove.json", R"json({
          "format_version": "1.0.0",
          "mutation": {"identifier": "minimal:remove", "target": "$rule",
                       "remove_step": {"verb": "draw_cards", "steps": []}}})json");
        CHECK_FALSE(result.ok());
        CHECK(HasCheckPath(result.errors, "mutation.action",
                           "#/mutation/remove_step"));
    }
    SUBCASE("remove_step takes no wrap list") {
        const LoadResult result = scan("remove_before.json", R"json({
          "format_version": "1.0.0",
          "mutation": {"identifier": "minimal:remove", "target": "$rule",
                       "remove_step": {"verb": "draw_cards", "before": []}}})json");
        CHECK_FALSE(result.ok());
        CHECK(HasCheckPath(result.errors, "mutation.action",
                           "#/mutation/remove_step"));
    }
    SUBCASE("wrap takes no step list") {
        const LoadResult result = scan("wrap_steps.json", R"json({
          "format_version": "1.0.0",
          "mutation": {"identifier": "minimal:wrap", "target": "$rule",
                       "wrap": {"verb": "draw_cards", "before": [],
                                "steps": []}}})json");
        CHECK_FALSE(result.ok());
        CHECK(HasCheckPath(result.errors, "mutation.action",
                           "#/mutation/wrap/steps"));
    }
}

TEST_CASE("modloader: a mixed v1 manifest body still rejects api and dev_only") {
    TempModsRoot tmp;
    tmp.Write("mixedapi", "mod.json", R"json({
      "format_version": "1.0.0",
      "mod": {"id": "mixedapi", "identifier": "mixedapi", "name": "Mixed",
              "version": "1.0.0", "api": "1"}
    })json");
    tmp.Write("mixeddev", "mod.json", R"json({
      "format_version": "1.0.0",
      "mod": {"id": "mixeddev", "identifier": "mixeddev", "name": "Mixed",
              "version": "1.0.0", "dev_only": true}
    })json");

    LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK_FALSE(result.ok());
    CHECK(HasCheckPath(result.errors, "manifest.api", "#/mod/api"));
    CHECK(HasCheckPath(result.errors, "manifest.dev_only", "#/mod/dev_only"));
}

TEST_CASE("modloader: v1 mutation needs one action and one selector") {
    TempModsRoot tmp;
    tmp.Write("badmut", "mod.json", kMinimalManifest);
    tmp.Write("badmut", "mutations/no_action.json", R"json({
      "format_version": "1.0.0",
      "mutation": {"identifier": "minimal:none", "target": "$rule"}
    })json");
    tmp.Write("badmut", "mutations/two_actions.json", R"json({
      "format_version": "1.0.0",
      "mutation": {"identifier": "minimal:two", "target": "$rule",
                   "remove_step": {"verb": "draw_cards"},
                   "insert_after": {"verb": "draw_cards", "steps": []}}
    })json");
    tmp.Write("badmut", "mutations/two_selectors.json", R"json({
      "format_version": "1.0.0",
      "mutation": {"identifier": "minimal:sel", "target": "$rule",
                   "remove_step": {"verb": "draw_cards", "id": "draw_one"}}
    })json");

    LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK_FALSE(result.ok());
    CHECK(HasCheck(result.errors, "mutation.action"));
    CHECK(HasCheck(result.errors, "mutation.selector"));
}

TEST_CASE("modloader: v1 manifest maps requires, tags.uses and modifies") {
    TempModsRoot tmp;
    tmp.Write("v1", "mod.json", R"json({
      "format_version": "1.0.0",
      "mod": {
        "identifier": "v1",
        "name": "V1",
        "version": "1.0.0",
        "requires": [{"mod": "uni", "version": "1.x"}],
        "tags": {"uses": ["uni:draw_penalty"]},
        "modifies": [{"kind": "rule",
                      "selector": "has_tag($rule, 'uni:draw_penalty')",
                      "reason": "v1.modifies.rules"}],
        "development_only": true
      }
    })json");

    LoadResult result = ScanModsDirectory(tmp.root.string());
    REQUIRE(result.ok());
    const ModManifest& manifest = result.mods[0].manifest;
    CHECK(manifest.id == "v1");
    REQUIRE(manifest.requirements.size() == 1);
    CHECK(manifest.requirements[0].mod == "uni");
    CHECK(manifest.requirements[0].version == "1.x");
    REQUIRE(manifest.tag_uses.size() == 1);
    CHECK(manifest.tag_uses[0] == "uni:draw_penalty");
    REQUIRE(manifest.modifies.size() == 1);
    CHECK(manifest.modifies[0].kind == "rule");
    CHECK(manifest.modifies[0].selector
          == "has_tag($rule, 'uni:draw_penalty')");
    CHECK(manifest.development_only);
    CHECK(manifest.dev_only);
}

TEST_CASE("modloader: a v1 manifest rejects api") {
    TempModsRoot tmp;
    tmp.Write("api", "mod.json", R"json({
      "format_version": "1.0.0",
      "mod": {"identifier": "api", "name": "Api", "version": "1.0.0",
              "api": "1"}
    })json");

    LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK_FALSE(result.ok());
    CHECK(HasCheckPath(result.errors, "manifest.api", "#/mod/api"));
}

TEST_CASE("modloader: a v1 manifest rejects dev_only") {
    TempModsRoot tmp;
    tmp.Write("devonly", "mod.json", R"json({
      "format_version": "1.0.0",
      "mod": {"identifier": "devonly", "name": "Dev", "version": "1.0.0",
              "dev_only": true}
    })json");

    LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK_FALSE(result.ok());
    CHECK(HasCheckPath(result.errors, "manifest.dev_only", "#/mod/dev_only"));
}

TEST_CASE("modloader: window accepts takes the expression form") {
    TempModsRoot tmp;
    tmp.Write("win", "mod.json", kMinimalManifest);
    tmp.Write("win", "kinds/win.json", R"json({
      "format_version": "1.0.0",
      "kind": {
        "identifier": "minimal:win",
        "face": {"kind": "blank"},
        "window": {
          "when_played": {
            "responders": "@others",
            "accepts": "has_tag($response, 'minimal:stackable')",
            "duration": "env",
            "on_response": "respond",
            "default": "resolve"
          }
        }
      }
    })json");

    LoadResult result = ScanModsDirectory(tmp.root.string());
    REQUIRE(result.ok());
    REQUIRE(result.mods[0].cards.size() == 1);
    REQUIRE(result.mods[0].cards[0].window.has_value());
    CHECK(result.mods[0].cards[0].window->accepts.has_value());
    CHECK(*result.mods[0].cards[0].window->accepts
          == "has_tag($response, 'minimal:stackable')");
}

TEST_CASE("modloader: open_window accepts an expression and keeps respond_with") {
    TempModsRoot tmp;
    tmp.Write("open", "mod.json", kMinimalManifest);
    tmp.Write("open", "rules/open.json", R"json({
      "format_version": "1.0.0",
      "rule": {
        "identifier": "minimal:open",
        "event": "after:play",
        "steps": [{
          "open_window": {
            "responders": "@next",
            "accepts": {"expression": "has_tag($response, 'uni:stackable')"},
            "duration_ms": {"expression": "100 + 1"},
            "respond_with": {"any_tag": ["stackable"]}
          }
        }]
      }
    })json");

    LoadResult result = ScanModsDirectory(tmp.root.string());
    REQUIRE(result.ok());
    REQUIRE(result.mods[0].rules.size() == 1);
    const BehaviorGraph& graph = result.mods[0].rules[0].hooks[0].graph;
    REQUIRE(graph.nodes.size() == 1);
    const nlohmann::json& window = graph.nodes[0]["window"];
    CHECK(window["accepts"]
          == nlohmann::json{{"$expression",
                             "has_tag($response, 'uni:stackable')"}});
    CHECK(window.contains("respond_with"));
    CHECK(graph.expressions.count("s0#arg.accepts") == 1);
    CHECK(graph.expressions.count("s0#arg.duration_ms") == 1);
}

TEST_CASE("modloader: pre-existing errors do not poison ParseModFolder") {
    TempModsRoot tmp;
    tmp.Write("good", "mod.json", R"({"format_version":"1.0.0","mod":{"identifier":"good","name":"Good","version":"1.0.0"}})");
    tmp.WriteEntrySet("good", "kinds", R"([
      { "format_version": "1.0.0",
        "kind": { "identifier": "good:c1", "face": { "kind": "blank" } } }
    ])");

    /* INFO: ParseModFolder is public; its contract is "true when the folder
     *       loaded without errors" for the folder alone, regardless of any
     *       errors the caller already collected. */
    std::vector<LoadError> errors;
    errors.push_back(LoadError{"earlier", "mod", "elsewhere", "prior failure"});

    LoadedMod mod;
    bool loaded = ParseModFolder((tmp.root / "good").string(), "good",
                                 mod, errors);
    CHECK(loaded);
    CHECK(mod.manifest.id == "good");
    REQUIRE(mod.card_schema.kinds.size() == 1);
    /* INFO: the caller's prior error must be preserved, not cleared. */
    CHECK(errors.size() == 1);
    CHECK(errors[0].check == "earlier");
}

TEST_CASE("modloader: a valid folder after a failing folder still loads") {
    TempModsRoot tmp;
    /* INFO: "bad" sorts before "good"; its manifest errors must not leak into
     *       the shared error vector and poison the valid folder's parse. */
    tmp.Write("bad", "mod.json", R"({
      "format_version": "1.0.0",
      "mod": { "name": "x", "version": "1.0.0" }
    })");
    tmp.Write("good", "mod.json", R"({"format_version":"1.0.0","mod":{"identifier":"good","name":"Good","version":"1.0.0"}})");

    LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK_FALSE(result.ok());
    CHECK(HasCheck(result.errors, "manifest.required"));
    /* INFO: per-mod isolation: the valid folder still loads; the bad
     *       one is reported and dropped. */
    REQUIRE(result.mods.size() == 1);
    CHECK(result.mods[0].manifest.id == "good");
}

TEST_CASE("modloader: mods are returned sorted by manifest id") {
    TempModsRoot tmp;
    tmp.Write("zulu", "mod.json", R"({"format_version":"1.0.0","mod":{"identifier":"zulu","name":"Z","version":"1.0.0"}})");
    tmp.Write("alpha", "mod.json", R"({"format_version":"1.0.0","mod":{"identifier":"alpha","name":"A","version":"1.0.0"}})");
    tmp.Write("mike", "mod.json", R"({"format_version":"1.0.0","mod":{"identifier":"mike","name":"M","version":"1.0.0"}})");

    LoadResult result = ScanModsDirectory(tmp.root.string());
    REQUIRE(result.ok());
    REQUIRE(result.mods.size() == 3);
    CHECK(result.mods[0].manifest.id == "alpha");
    CHECK(result.mods[1].manifest.id == "mike");
    CHECK(result.mods[2].manifest.id == "zulu");
}

TEST_CASE("modloader: id helpers enforce the syntax") {
    CHECK(IsValidLocalId("uni"));
    CHECK(IsValidLocalId("a"));
    CHECK(IsValidLocalId("a_1"));
    CHECK_FALSE(IsValidLocalId(""));
    CHECK_FALSE(IsValidLocalId("Upper"));
    CHECK_FALSE(IsValidLocalId("has-dash"));
    CHECK_FALSE(IsValidLocalId(std::string(33, 'a')));

    CHECK(IsValidKindId("uni:plus4"));
    CHECK_FALSE(IsValidKindId("plus4"));
    CHECK_FALSE(IsValidKindId("a:b:c"));
    CHECK_FALSE(IsValidKindId(":plus4"));
}

TEST_CASE("modloader: unreadable mods root is a structured error") {
    LoadResult result =
        ScanModsDirectory("/definitely/not/a/real/directory/uni_test");
    CHECK_FALSE(result.ok());
    REQUIRE(result.errors.size() == 1);
    CHECK(result.errors[0].check == "root.scan");
}

// --: asset validation and the verification log ---------------

namespace {

const char* kAssetManifest = R"({"format_version":"1.0.0","mod":{"identifier":"artmod","name":"Art","version":"1.0.0"}})";

const char* kImageCard = R"({
  "format_version": "1.0.0",
  "kind": {
    "identifier": "artmod:bomb",
    "face": { "kind": "image", "art": "bomb", "art_mode": "inset", "art_version": 1 }
  }
})";

const char* kTextCard = R"({
  "format_version": "1.0.0",
  "kind": {
    "identifier": "artmod:plain",
    "face": { "kind": "text", "color": "red", "label": "0" }
  }
})";

const char* kGoodBundle = R"({
  "id": "bomb",
  "card": "bomb",
  "slots": { "art": [ { "tier": "high", "file": "art.png" } ] }
})";

bool HasWarning(const std::vector<LoadWarning>& warnings,
                const std::string& check) {
    for (const auto& w : warnings) {
        if (w.check == check) return true;
    }
    return false;
}

/** INFO: a mod with an image card plus a bundle whose index is `bundle`. */
void WriteArtMod(TempModsRoot& tmp, const char* bundle) {
    tmp.Write("artmod", "mod.json", kAssetManifest);
    tmp.Write("artmod", "kinds/bomb.json", kImageCard);
    tmp.Write("artmod", "assets/bomb/index.json", bundle);
}

}  // namespace

TEST_CASE("modloader: a valid bundle loads and reports its asset totals") {
    TempModsRoot tmp;
    WriteArtMod(tmp, kGoodBundle);
    tmp.Write("artmod", "assets/bomb/art.png", "PNG");

    LoadResult result = ScanModsDirectory(tmp.root.string());
    REQUIRE(result.ok());
    REQUIRE(result.mods.size() == 1);
    REQUIRE(result.mods[0].assets.size() == 1);
    REQUIRE(result.mods[0].assets[0].slots.size() == 1);
    REQUIRE(result.mods[0].assets[0].slots[0].variants.size() == 1);
    CHECK(result.mods[0].assets[0].slots[0].variants[0].file == "art.png");

    REQUIRE(result.reports.size() == 1);
    CHECK(result.reports[0].ok);
    CHECK(result.reports[0].asset_count == 1);
    CHECK(result.reports[0].asset_bytes == 3);
}

TEST_CASE("modloader: a card referencing an unknown bundle is rejected") {
    TempModsRoot tmp;
    tmp.Write("artmod", "mod.json", kAssetManifest);
    tmp.Write("artmod", "kinds/bomb.json",
              R"({ "format_version": "1.0.0", "kind": { "identifier": "artmod:bomb",
                   "face": { "kind": "image", "art": "ghost" } } })");

    LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK(HasCheck(result.errors, "asset.card_ref"));
    CHECK(result.mods.empty());
}

TEST_CASE("modloader: a bundle binding an unknown card is rejected") {
    TempModsRoot tmp;
    WriteArtMod(tmp,
                R"({ "id": "bomb", "card": "nope",
                     "slots": { "art": [ { "tier": "high", "file": "art.png" } ] } })");
    tmp.Write("artmod", "assets/bomb/art.png", "PNG");

    LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK(HasCheck(result.errors, "asset.card_binding"));
    CHECK(result.mods.empty());
}

TEST_CASE("modloader: a duplicate slot+tier is rejected") {
    TempModsRoot tmp;
    WriteArtMod(tmp,
                R"({ "id": "bomb",
                     "slots": { "art": [
                       { "tier": "high", "file": "art.png" },
                       { "tier": "high", "file": "art2.png" } ] } })");
    tmp.Write("artmod", "assets/bomb/art.png", "PNG");
    tmp.Write("artmod", "assets/bomb/art2.png", "PNG");

    LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK(HasCheck(result.errors, "asset.duplicate_tier"));
    CHECK(result.mods.empty());
}

TEST_CASE("modloader: a variant declaring both file and value is rejected") {
    TempModsRoot tmp;
    WriteArtMod(tmp,
                R"({ "id": "bomb",
                     "slots": { "art": [
                       { "tier": "high", "file": "art.png", "value": "x" } ] } })");
    tmp.Write("artmod", "assets/bomb/art.png", "PNG");

    LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK(HasCheck(result.errors, "asset.variant"));
    CHECK(result.mods.empty());
}

TEST_CASE("modloader: a missing variant file is rejected") {
    TempModsRoot tmp;
    WriteArtMod(tmp, kGoodBundle);

    LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK(HasCheck(result.errors, "asset.missing"));
    CHECK(result.mods.empty());
}

TEST_CASE("modloader: a variant escaping the bundle folder is rejected") {
    TempModsRoot tmp;
    WriteArtMod(tmp,
                R"({ "id": "bomb",
                     "slots": { "art": [ { "tier": "high", "file": "../escape.png" } ] } })");
    tmp.Write("artmod", "assets/escape.png", "PNG");

    LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK(HasCheck(result.errors, "asset.path"));
    CHECK(result.mods.empty());
}

TEST_CASE("modloader: a variant with a disallowed extension is rejected") {
    TempModsRoot tmp;
    WriteArtMod(tmp,
                R"({ "id": "bomb",
                     "slots": { "art": [ { "tier": "high", "file": "art.bmp" } ] } })");
    tmp.Write("artmod", "assets/bomb/art.bmp", "BMP");

    LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK(HasCheck(result.errors, "asset.extension"));
    CHECK(result.mods.empty());
}

TEST_CASE("modloader: a valid glb model is accepted") {
    TempModsRoot tmp;
    tmp.Write("modelmod", "mod.json",
              R"({"format_version":"1.0.0","mod":{"identifier":"modelmod",)"
              R"("name":"M","version":"1.0.0"}})");
    tmp.Write("modelmod", "entities/dice.json",
              R"({"id":"dice","components":{"visual.model":{"model":"dice"}}})");
    tmp.Write("modelmod", "assets/dice/index.json",
              R"({"id":"dice","slots":{"model":[)"
              R"({"tier":"high","file":"dice.glb"}]}})");
    tmp.WriteBytes("modelmod", "assets/dice/dice.glb", uni_test::MinimalGlb());

    LoadResult result = ScanModsDirectory(tmp.root.string());
    REQUIRE(result.ok());
    REQUIRE(result.mods.size() == 1);
    REQUIRE(result.mods[0].assets[0].slots.size() == 1);
    CHECK(result.mods[0].assets[0].slots[0].name == "model");
}

TEST_CASE("modloader: an entity-referenced model bundle is not unreferenced") {
    TempModsRoot tmp;
    tmp.Write("modelmod", "mod.json",
              R"({"format_version":"1.0.0","mod":{"identifier":"modelmod",)"
              R"("name":"M","version":"1.0.0"}})");
    tmp.Write("modelmod", "entities/dice.json",
              R"({"id":"dice","components":{"visual.model":{"model":"dice"}}})");
    tmp.Write("modelmod", "assets/dice/index.json",
              R"({"id":"dice","slots":{"model":[)"
              R"({"tier":"high","file":"dice.glb"}]}})");
    tmp.WriteBytes("modelmod", "assets/dice/dice.glb", uni_test::MinimalGlb());

    LoadResult result = ScanModsDirectory(tmp.root.string());
    REQUIRE(result.ok());
    CHECK_FALSE(HasWarning(result.warnings, "asset.unreferenced"));
}

TEST_CASE("modloader: a glb with a bad envelope is rejected") {
    TempModsRoot tmp;
    tmp.Write("modelmod", "mod.json",
              R"({"format_version":"1.0.0","mod":{"identifier":"modelmod",)"
              R"("name":"M","version":"1.0.0"}})");
    tmp.Write("modelmod", "assets/dice/index.json",
              R"({"id":"dice","slots":{"model":[)"
              R"({"tier":"high","file":"dice.glb"}]}})");
    tmp.Write("modelmod", "assets/dice/dice.glb", "not a glb");

    LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK(HasCheck(result.errors, "asset.model.format"));
    CHECK(result.mods.empty());
}

TEST_CASE("modloader: a gltf with an external resource is rejected") {
    TempModsRoot tmp;
    tmp.Write("modelmod", "mod.json",
              R"({"format_version":"1.0.0","mod":{"identifier":"modelmod",)"
              R"("name":"M","version":"1.0.0"}})");
    tmp.Write("modelmod", "assets/dice/index.json",
              R"({"id":"dice","slots":{"model":[)"
              R"({"tier":"high","file":"dice.gltf"}]}})");
    tmp.Write("modelmod", "assets/dice/dice.gltf",
              uni_test::ExternalGltf());

    LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK(HasCheck(result.errors, "asset.model.external"));
    CHECK(result.mods.empty());
}

TEST_CASE("modloader: a valid shader asset is accepted") {
    TempModsRoot tmp;
    tmp.Write("artmod", "mod.json", kAssetManifest);
    tmp.Write("artmod", "assets/glow/index.json",
              R"({ "id": "glow",
                   "slots": { "shader": [ { "tier": "high", "file": "glow.frag" } ] } })");
    tmp.Write("artmod", "assets/glow/glow.frag",
              "vec4 modFragment(vec2 uv, vec4 face) {\n"
              "    return face;\n"
              "}\n");

    LoadResult result = ScanModsDirectory(tmp.root.string());
    REQUIRE(result.ok());
    REQUIRE(result.mods.size() == 1);
    REQUIRE(result.mods[0].assets.size() == 1);
    REQUIRE(result.mods[0].assets[0].slots.size() == 1);
    CHECK(result.mods[0].assets[0].slots[0].name == "shader");
}

TEST_CASE("modloader: a shader without the contract signature is rejected") {
    TempModsRoot tmp;
    tmp.Write("artmod", "mod.json", kAssetManifest);
    tmp.Write("artmod", "assets/glow/index.json",
              R"({ "id": "glow",
                   "slots": { "shader": [ { "tier": "high", "file": "glow.frag" } ] } })");
    tmp.Write("artmod", "assets/glow/glow.frag",
              "vec4 notTheContract(vec2 uv, vec4 face) { return face; }");

    LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK(HasCheck(result.errors, "asset.shader.syntax"));
    CHECK(result.mods.empty());
}

TEST_CASE("modloader: a vertex shader extension is rejected") {
    TempModsRoot tmp;
    tmp.Write("artmod", "mod.json", kAssetManifest);
    tmp.Write("artmod", "assets/glow/index.json",
              R"({ "id": "glow",
                   "slots": { "shader": [ { "tier": "high", "file": "glow.vert" } ] } })");
    tmp.Write("artmod", "assets/glow/glow.vert", "void main() {}");

    LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK(HasCheck(result.errors, "asset.extension"));
    CHECK(result.mods.empty());
}

TEST_CASE("modloader: a shader over 64 KiB is rejected") {
    TempModsRoot tmp;
    tmp.Write("artmod", "mod.json", kAssetManifest);
    tmp.Write("artmod", "assets/glow/index.json",
              R"({ "id": "glow",
                   "slots": { "shader": [ { "tier": "high", "file": "glow.frag" } ] } })");
    tmp.Write("artmod", "assets/glow/glow.frag",
              std::string(64 * 1024 + 1, 'a'));

    LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK(HasCheck(result.errors, "asset.shader.size"));
    CHECK(result.mods.empty());
}

TEST_CASE("modloader: an asset file over 1 MiB is rejected") {
    TempModsRoot tmp;
    WriteArtMod(tmp, kGoodBundle);
    tmp.Write("artmod", "assets/bomb/art.png",
              std::string(1024 * 1024 + 1, 'x'));

    LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK(HasCheck(result.errors, "asset.too_large"));
    CHECK(result.mods.empty());
}

TEST_CASE("modloader: exceeding the 2 MiB mod asset budget is rejected") {
    TempModsRoot tmp;
    WriteArtMod(tmp,
                R"({ "id": "bomb",
                     "slots": {
                       "art":  [ { "tier": "high", "file": "a.png" } ],
                       "extra": [ { "tier": "high", "file": "b.png" } ],
                       "more": [ { "tier": "high", "file": "c.png" } ] } })");
    const std::string chunk(800 * 1024, 'x');
    tmp.Write("artmod", "assets/bomb/a.png", chunk);
    tmp.Write("artmod", "assets/bomb/b.png", chunk);
    tmp.Write("artmod", "assets/bomb/c.png", chunk);

    LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK(HasCheck(result.errors, "asset.budget"));
    CHECK(result.mods.empty());
}

TEST_CASE("modloader: warnings never block a mod") {
    TempModsRoot tmp;
    tmp.Write("artmod", "mod.json", kAssetManifest);
    tmp.Write("artmod", "kinds/plain.json", kTextCard);
    /* INFO: bundle is unreferenced and carries an orphan file. */
    tmp.Write("artmod", "assets/extra/index.json",
              R"({ "id": "extra",
                   "slots": { "art": [ { "tier": "high", "file": "art.png" } ] } })");
    tmp.Write("artmod", "assets/extra/art.png", "PNG");
    tmp.Write("artmod", "assets/extra/orphan.png", "PNG");
    tmp.Write("artmod", "README.md", "hello");

    LoadResult result = ScanModsDirectory(tmp.root.string());
    REQUIRE(result.ok());
    REQUIRE(result.mods.size() == 1);
    CHECK(HasWarning(result.warnings, "asset.unreferenced"));
    CHECK(HasWarning(result.warnings, "asset.orphan_file"));
    CHECK(HasWarning(result.warnings, "mod.unknown_entry"));
    CHECK(result.reports[0].ok);
    CHECK_FALSE(result.reports[0].warnings.empty());
}

TEST_CASE("modloader: an image card with no reachable variant warns") {
    TempModsRoot tmp;
    tmp.Write("artmod", "mod.json", kAssetManifest);
    tmp.Write("artmod", "kinds/bomb.json", kImageCard);
    /* INFO: the bundle exists but has neither an art nor an emoji slot. */
    tmp.Write("artmod", "assets/bomb/index.json",
              R"({ "id": "bomb", "card": "bomb",
                   "slots": { "shader": [ { "tier": "high", "value": "x" } ] } })");

    LoadResult result = ScanModsDirectory(tmp.root.string());
    REQUIRE(result.ok());
    CHECK(HasWarning(result.warnings, "asset.unreachable"));
}

namespace {

void WriteAudioFile(const TempModsRoot& tmp,
                    const std::string& folder,
                    const std::string& name,
                    const test_audio::Bytes& bytes) {
    const fs::path path = tmp.root / folder / name;
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()),
              static_cast<std::streamsize>(bytes.size()));
}

const char* kSfxManifest = R"({"format_version":"1.0.0","mod":{"identifier":"sfxmod","name":"SFX","version":"1.0.0"}})";

std::string SfxBundle(const std::string& cue_body,
                      const std::string& cue_id = "apple",
                      const std::string& bundle_id = "sfx") {
    return R"({ "id": ")" + bundle_id + R"(", "license": "CC0-1.0",
                 "author": "eldyn", "slots": {},
                 "uni:sounds": { "format_version": "1.0.0",
                   "cues": { ")" + cue_id + R"(": )" + cue_body + " } } }";
}

void WriteSfxMod(TempModsRoot& tmp, const std::string& bundle) {
    tmp.Write("sfxmod", "mod.json", kSfxManifest);
    tmp.Write("sfxmod", "assets/sfx/index.json", bundle);
}

}  // namespace

TEST_CASE("modloader: a cue with two codecs loads and reports its takes") {
    TempModsRoot tmp;
    WriteSfxMod(tmp,
                SfxBundle(R"({ "takes": [ { "src": "apple.m4a" },
                                          { "src": "apple.ogg" } ],
                               "gain": 0.8, "channel": "ui", "priority": 7 })"));
    WriteAudioFile(tmp, "sfxmod/assets/sfx", "apple.m4a",
                   test_audio::AacFile());
    WriteAudioFile(tmp, "sfxmod/assets/sfx", "apple.ogg",
                   test_audio::OpusFile());

    LoadResult result = ScanModsDirectory(tmp.root.string());
    REQUIRE(result.ok());
    REQUIRE(result.mods.size() == 1);
    REQUIRE(result.mods[0].assets.size() == 1);
    REQUIRE(result.mods[0].assets[0].sounds.size() == 1);
    const SoundCueDef& cue = result.mods[0].assets[0].sounds[0];
    CHECK(cue.id == "apple");
    CHECK(cue.takes.size() == 2);
    CHECK(cue.gain == doctest::Approx(0.8));
    CHECK(cue.channel == SoundChannel::kUi);
    CHECK(cue.priority == 7);
    CHECK(cue.takes[0].codec == "aac");
    CHECK(cue.takes[1].codec == "opus");
    CHECK(result.reports[0].asset_count == 2);
    CHECK_FALSE(HasWarning(result.warnings, "asset.sound.cover"));
    CHECK_FALSE(HasWarning(result.warnings, "asset.unreferenced"));
}

TEST_CASE("modloader: a cue with one codec warns cover") {
    TempModsRoot tmp;
    WriteSfxMod(tmp, SfxBundle(R"({ "takes": [ { "src": "apple.m4a" } ] })"));
    WriteAudioFile(tmp, "sfxmod/assets/sfx", "apple.m4a",
                   test_audio::AacFile());

    LoadResult result = ScanModsDirectory(tmp.root.string());
    REQUIRE(result.ok());
    CHECK(HasWarning(result.warnings, "asset.sound.cover"));
}

TEST_CASE("modloader: a missing cue file is rejected") {
    TempModsRoot tmp;
    WriteSfxMod(tmp, SfxBundle(R"({ "takes": [ { "src": "ghost.m4a" } ] })"));

    LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK(HasCheck(result.errors, "asset.sound.missing"));
    CHECK(result.mods.empty());
}

TEST_CASE("modloader: an image renamed to m4a is rejected by the probe") {
    TempModsRoot tmp;
    WriteSfxMod(tmp, SfxBundle(R"({ "takes": [ { "src": "fake.m4a" } ] })"));
    tmp.Write("sfxmod", "assets/sfx/fake.m4a", "PNG");

    LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK(HasCheck(result.errors, "asset.sound.magic"));
    CHECK(result.mods.empty());
}

TEST_CASE("modloader: an unknown cue key is rejected") {
    TempModsRoot tmp;
    WriteSfxMod(tmp,
                SfxBundle(R"({ "takes": [ { "src": "apple.m4a" } ],
                               "url": "https://example.test/a.m4a" })"));
    WriteAudioFile(tmp, "sfxmod/assets/sfx", "apple.m4a",
                   test_audio::AacFile());

    LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK(HasCheck(result.errors, "asset.sound.shape"));
    CHECK(result.mods.empty());
}

TEST_CASE("modloader: cue gain and pitch ranges are enforced") {
    TempModsRoot tmp;
    WriteSfxMod(tmp,
                SfxBundle(R"({ "takes": [ { "src": "apple.m4a" } ],
                               "pitch_range": [0.2, 1.0] })"));
    WriteAudioFile(tmp, "sfxmod/assets/sfx", "apple.m4a",
                   test_audio::AacFile());

    LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK(HasCheck(result.errors, "asset.sound.shape"));
    CHECK(result.mods.empty());
}

TEST_CASE("modloader: three takes of one codec are rejected") {
    TempModsRoot tmp;
    WriteSfxMod(tmp,
                SfxBundle(R"({ "takes": [ { "src": "a.m4a" },
                                          { "src": "b.m4a" },
                                          { "src": "c.m4a" } ] })"));
    for (const char* name : {"a.m4a", "b.m4a", "c.m4a"}) {
        WriteAudioFile(tmp, "sfxmod/assets/sfx", name, test_audio::AacFile());
    }

    LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK(HasCheck(result.errors, "asset.sound.take"));
    CHECK(result.mods.empty());
}

TEST_CASE("modloader: the same cue in two bundles is rejected") {
    TempModsRoot tmp;
    tmp.Write("sfxmod", "mod.json", kSfxManifest);
    tmp.Write("sfxmod", "assets/one/index.json", SfxBundle(
        R"({ "takes": [ { "src": "a.m4a" } ] })", "apple", "one"));
    tmp.Write("sfxmod", "assets/two/index.json", SfxBundle(
        R"({ "takes": [ { "src": "b.m4a" } ] })", "apple", "two"));
    WriteAudioFile(tmp, "sfxmod/assets/one", "a.m4a", test_audio::AacFile());
    WriteAudioFile(tmp, "sfxmod/assets/two", "b.m4a", test_audio::AacFile());

    LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK(HasCheck(result.errors, "asset.sound.duplicate"));
    CHECK(result.mods.empty());
}

TEST_CASE("modloader: a sound slot with a value is a silent cue") {
    TempModsRoot tmp;
    tmp.Write("sfxmod", "mod.json", kSfxManifest);
    tmp.Write("sfxmod", "assets/sfx/index.json",
              R"({ "id": "sfx", "slots": { "sound": [
                   { "tier": "low", "value": "roll" } ] } })");

    LoadResult result = ScanModsDirectory(tmp.root.string());
    REQUIRE(result.ok());
    REQUIRE(result.mods[0].assets[0].sounds.size() == 1);
    CHECK(result.mods[0].assets[0].sounds[0].id == "roll");
    CHECK(result.mods[0].assets[0].sounds[0].takes.empty());
    CHECK(HasWarning(result.warnings, "asset.sound.silent"));
}

TEST_CASE("modloader: a sound slot file without a value is rejected") {
    TempModsRoot tmp;
    tmp.Write("sfxmod", "mod.json", kSfxManifest);
    tmp.Write("sfxmod", "assets/sfx/index.json",
              R"({ "id": "sfx", "slots": { "sound": [
                   { "tier": "low", "file": "roll.ogg" } ] } })");
    WriteAudioFile(tmp, "sfxmod/assets/sfx", "roll.ogg",
                   test_audio::OpusFile());

    LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK(HasCheck(result.errors, "asset.sound.value"));
    CHECK(result.mods.empty());
}

TEST_CASE("modloader: a cue file over 512 KiB is rejected") {
    TempModsRoot tmp;
    WriteSfxMod(tmp, SfxBundle(R"({ "takes": [ { "src": "big.m4a" } ] })"));
    test_audio::Bytes bytes = test_audio::AacFile();
    const test_audio::Bytes padding(600 * 1024, 0);
    test_audio::Append(bytes, test_audio::Box("mdat", padding));
    WriteAudioFile(tmp, "sfxmod/assets/sfx", "big.m4a", bytes);

    LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK(HasCheck(result.errors, "asset.sound.size"));
    CHECK(result.mods.empty());
}

namespace {

/* INFO: an AAC container padded to exactly `total_bytes` so the per-file cap
 *       can be reached without tripping it. */
test_audio::Bytes AacPaddedTo(std::size_t total_bytes) {
    test_audio::Bytes bytes = test_audio::AacFile();
    constexpr std::size_t kBoxHeader = 8;
    if (total_bytes <= bytes.size() + kBoxHeader) return bytes;
    const std::size_t padding =
        total_bytes - bytes.size() - kBoxHeader;
    test_audio::Append(bytes,
                       test_audio::Box("mdat", test_audio::Bytes(padding, 0)));
    return bytes;
}

std::string SoundBundle(const nlohmann::json& cues) {
    return nlohmann::json{{"id", "sfx"},
                          {"license", "CC0-1.0"},
                          {"author", "eldyn"},
                          {"slots", nlohmann::json::object()},
                          {"uni:sounds",
                           {{"format_version", "1.0.0"}, {"cues", cues}}}}
        .dump();
}

bool HasErrorMentioning(const std::vector<LoadError>& errors,
                        const std::string& check,
                        const std::string& needle) {
    for (const LoadError& error : errors) {
        if (error.check != check) continue;
        if (error.message.find(needle) != std::string::npos) return true;
    }
    return false;
}

}  // namespace

TEST_CASE("modloader: more than 32 cues is rejected") {
    TempModsRoot tmp;
    nlohmann::json cues = nlohmann::json::object();
    for (int index = 0; index < 33; ++index) {
        const std::string id = "c" + std::to_string(index);
        const std::string src = id + ".m4a";
        cues[id] = {{"takes", nlohmann::json::array({{{"src", src}}})}};
        WriteAudioFile(tmp, "sfxmod/assets/sfx", src, test_audio::AacFile());
    }
    WriteSfxMod(tmp, SoundBundle(cues));

    const LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK(HasCheck(result.errors, "asset.sound.count"));
    CHECK(result.mods.empty());
}

TEST_CASE("modloader: more than 128 audio files is rejected") {
    TempModsRoot tmp;
    nlohmann::json cues = nlohmann::json::object();
    // INFO: a cue carries at most four takes, so with 32 cues the 128-file cap
    //       cannot be exceeded without also exceeding the 32-cue cap. This
    //       test therefore asserts the shared count code and the file-limit
    //       message, which is the check that fires for the file total.
    for (int index = 0; index < 33; ++index) {
        const std::string id = "c" + std::to_string(index);
        nlohmann::json takes = nlohmann::json::array();
        for (const char* suffix : {"a.m4a", "b.m4a", "a.ogg", "b.ogg"}) {
            const std::string src = id + suffix;
            takes.push_back({{"src", src}});
            if (std::string(suffix).find(".ogg") != std::string::npos) {
                WriteAudioFile(tmp, "sfxmod/assets/sfx", src,
                               test_audio::OpusFile());
            } else {
                WriteAudioFile(tmp, "sfxmod/assets/sfx", src,
                               test_audio::AacFile());
            }
        }
        cues[id] = {{"takes", takes}};
    }
    WriteSfxMod(tmp, SoundBundle(cues));

    const LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK(HasCheck(result.errors, "asset.sound.count"));
    CHECK(HasErrorMentioning(result.errors, "asset.sound.count", "audio files"));
    CHECK(result.mods.empty());
}

TEST_CASE("modloader: a cue over the 1 MiB cue budget is rejected") {
    TempModsRoot tmp;
    nlohmann::json takes = nlohmann::json::array();
    takes.push_back({{"src", "a.m4a"}});
    takes.push_back({{"src", "b.m4a"}});
    takes.push_back({{"src", "a.ogg"}});
    WriteSfxMod(tmp, SoundBundle(
        {{"apple", {{"takes", takes}}}}));
    WriteAudioFile(tmp, "sfxmod/assets/sfx", "a.m4a",
                   AacPaddedTo(512 * 1024));
    WriteAudioFile(tmp, "sfxmod/assets/sfx", "b.m4a",
                   AacPaddedTo(512 * 1024));
    WriteAudioFile(tmp, "sfxmod/assets/sfx", "a.ogg",
                   test_audio::OpusFile());

    const LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK(HasCheck(result.errors, "asset.sound.budget"));
    CHECK(HasErrorMentioning(result.errors, "asset.sound.budget",
                             "cue 'apple' uses"));
    CHECK(result.mods.empty());
}

TEST_CASE("modloader: mod audio over the 1 MiB mod budget is rejected") {
    TempModsRoot tmp;
    nlohmann::json cues = nlohmann::json::object();
    for (const char* id : {"a", "b", "c"}) {
        const std::string src = std::string(id) + ".m4a";
        cues[id] = {{"takes", nlohmann::json::array({{{"src", src}}})}};
        WriteAudioFile(tmp, "sfxmod/assets/sfx", src,
                       AacPaddedTo(400 * 1024));
    }
    WriteSfxMod(tmp, SoundBundle(cues));

    const LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK(HasCheck(result.errors, "asset.sound.budget"));
    CHECK(HasErrorMentioning(result.errors, "asset.sound.budget",
                             "mod audio total"));
    CHECK(result.mods.empty());
}

TEST_CASE("modloader: a cue longer than 30 seconds is rejected") {
    TempModsRoot tmp;
    WriteSfxMod(tmp, SfxBundle(R"({ "takes": [ { "src": "long.m4a" } ] })"));
    WriteAudioFile(tmp, "sfxmod/assets/sfx", "long.m4a",
                   test_audio::AacFile(1000, 30'001));

    const LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK(HasCheck(result.errors, "asset.sound.duration"));
    CHECK(result.mods.empty());
}

TEST_CASE("modloader: a sample rate outside 8-48 kHz is rejected") {
    TempModsRoot tmp;
    WriteSfxMod(tmp, SfxBundle(R"({ "takes": [ { "src": "rate.m4a" } ] })"));
    WriteAudioFile(tmp, "sfxmod/assets/sfx", "rate.m4a",
                   test_audio::AacFile(1000, 1240, 0x40, false, 64'000, 2));

    const LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK(HasCheck(result.errors, "asset.sound.rate"));
    CHECK(result.mods.empty());
}

TEST_CASE("modloader: more than two channels is rejected") {
    TempModsRoot tmp;
    WriteSfxMod(tmp, SfxBundle(R"({ "takes": [ { "src": "wide.m4a" } ] })"));
    WriteAudioFile(tmp, "sfxmod/assets/sfx", "wide.m4a",
                   test_audio::AacFile(1000, 1240, 0x40, false, 44'100, 3));

    const LoadResult result = ScanModsDirectory(tmp.root.string());
    CHECK(HasCheck(result.errors, "asset.sound.channels"));
    CHECK(result.mods.empty());
}

TEST_CASE("ScanOfficialModIds: reads manifests and skips a broken one") {
    TempModsRoot tmp;
    tmp.Write("alpha", "mod.json", R"({
        "format_version": "1.0.0",
        "mod": {
            "identifier": "alpha",
            "name": "Alpha",
            "version": "1.0.0",
            "description": "",
            "author": "test",
            "requires": []
        }
    })");
    // INFO: a parse failure must not yield an id, or a broken official folder
    //       would allow a Workshop bundle to claim that id.
    tmp.Write("beta", "mod.json", "{ not json");
    tmp.Write("orphan", "readme.txt", "no manifest here");

    const std::set<std::string> ids = ScanOfficialModIds(tmp.root.string());
    CHECK(ids == std::set<std::string>{"alpha"});
}
