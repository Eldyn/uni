#include <doctest/doctest.h>

#include <match/engine/match_assembler.hpp>
#include <match/modload/asset_index.hpp>
#include <match/modload/mod_loader.hpp>
#include <match/view/defs_builder.hpp>
#include <match/view/event_sink.hpp>

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include <unistd.h>

#include "audio_fixtures.hpp"
#include "model_fixtures.hpp"

/**
 * @file view_defs_builder_test.cpp
 * @brief `DefsBuilder` acceptance tests.
 *
 * Assembles the real uni classic match, then asserts the `defs` and
 * `match_start` packets carry the frozen mod list, the full kind table with
 * face + tags, and a stable digest that is identical across rebuilds.
 */

namespace fs = std::filesystem;
using namespace match::engine;
using namespace match::modload;

namespace {

std::string AssemblyMessage(const AssemblyResult& result) {
    return result.error.has_value() ? result.error->message
                                    : std::string("assembly failed");
}

/* INFO: locate the project root from this file, mirroring the engine tests, so
 *       the fixture is cwd-independent. */
fs::path ProjectRoot() {
    fs::path p(__FILE__);
    while (!p.empty()) {
        std::error_code ec;
        if (fs::is_directory(p / "contract" / "schemas", ec)) return p;
        fs::path parent = p.parent_path();
        if (parent == p) break;
        p = parent;
    }
    return {};
}

struct Content {
    std::vector<LoadedMod> mods;
    DeckDef classic;
};

bool LoadContent(Content& out) {
    const fs::path root = ProjectRoot();
    if (root.empty()) return false;
    LoadResult load = ScanModsDirectory((root / "mods").string());
    if (!load.ok()) return false;
    out.mods = std::move(load.mods);
    for (const LoadedMod& mod : out.mods) {
        for (const DeckDef& deck : mod.decks) {
            if (deck.deck_id == "uni:classic") out.classic = deck;
        }
    }
    return !out.classic.deck_id.empty();
}

std::unique_ptr<MatchAssembly> AssembleClassic(Content& content,
                                                std::size_t players) {
    MatchAssemblyOptions options;
    options.seed = 42;
    for (std::size_t i = 0; i < players; ++i) {
        MatchPlayerSpec spec;
        spec.username = "player" + std::to_string(i);
        options.players.push_back(spec);
    }
    AssemblyResult result =
        MatchAssembler::Assemble(content.mods, content.classic, options);
    REQUIRE_MESSAGE(result.ok(), AssemblyMessage(result));
    return std::move(result.assembly);
}

const nlohmann::json* FindKindDef(const nlohmann::json& defs,
                                  const std::string& string_id) {
    for (const nlohmann::json& kind : defs["kinds"]) {
        if (kind["string_id"] == string_id) return &kind;
    }
    return nullptr;
}

LoadedMod* FindMod(Content& content, const std::string& mod_id) {
    for (LoadedMod& mod : content.mods) {
        if (mod.manifest.id == mod_id) return &mod;
    }
    return nullptr;
}

match::cardschema::KindTemplate* FindTemplate(LoadedMod& mod,
                                              const std::string& identifier) {
    for (match::cardschema::KindTemplate& kind : mod.card_schema.kinds) {
        if (kind.identifier == identifier) return &kind;
    }
    return nullptr;
}

const nlohmann::json* FindSchemaEntry(const nlohmann::json& array,
                                      const std::string& id) {
    for (const nlohmann::json& entry : array) {
        if (entry["id"] == id) return &entry;
    }
    return nullptr;
}

}  // namespace

TEST_CASE("view defs: builds the frozen mod and kind table") {
    Content content;
    REQUIRE(LoadContent(content));
    std::unique_ptr<MatchAssembly> assembly = AssembleClassic(content, 4);
    REQUIRE(assembly != nullptr);

    const nlohmann::json defs =
        match::view::DefsBuilder::Build(assembly->registries, content.mods);

    REQUIRE(defs["mods"].is_array());
    CHECK(defs["mods"].size() == assembly->registries.content->mods.size());
    CHECK(defs["mods"][0]["id"] == "uni");
    CHECK_FALSE(defs["mods"][0]["version"].get<std::string>().empty());
    CHECK(defs["mods"][0]["index"] == 0);

    std::size_t expected_kinds = 0;
    for (const std::vector<std::string>& kinds :
         assembly->registries.content->kinds_by_mod) {
        expected_kinds += kinds.size();
    }
    REQUIRE(defs["kinds"].is_array());
    CHECK(defs["kinds"].size() == expected_kinds);

    const std::optional<match::engine::KindIndex> index =
        assembly->registries.FindKind("uni:wild");
    REQUIRE(index.has_value());
    const nlohmann::json* wild = FindKindDef(defs, "uni:wild");
    REQUIRE(wild != nullptr);
    CHECK((*wild)["index"] == static_cast<int>(index->kind_index));
    CHECK((*wild)["face"]["kind"] == "text");
    CHECK((*wild)["face"]["color"] == "white");
    CHECK((*wild)["face"]["label"] == "jolly");
    CHECK((*wild)["tags"].is_array());

    const std::string digest = defs["defs_digest"].get<std::string>();
    CHECK(digest.size() == 16);
    CHECK(digest == match::view::DefsBuilder::Digest(defs));

    // INFO: defs is content-derived and must be byte-identical for every
    //       recipient, so a rebuild from the same registries matches.
    const nlohmann::json again =
        match::view::DefsBuilder::Build(assembly->registries, content.mods);
    CHECK(again == defs);
}

TEST_CASE("view defs: publishes the additive card schema sections") {
    Content content;
    REQUIRE(LoadContent(content));
    std::unique_ptr<MatchAssembly> assembly = AssembleClassic(content, 4);
    REQUIRE(assembly != nullptr);

    const nlohmann::json defs =
        match::view::DefsBuilder::Build(assembly->registries, content.mods);

    REQUIRE(defs["attributes"].is_array());
    REQUIRE(defs["members"].is_array());
    REQUIRE(defs["properties"].is_array());
    // INFO: the shipped uni mod declares its match-active colour, the numeric
    //       draw penalty, the starter flag and the two bot hints as property
    //       files.
    REQUIRE(defs["properties"].size() == 5u);
    const nlohmann::json* active_color =
        FindSchemaEntry(defs["properties"], "uni:active_color");
    REQUIRE(active_color != nullptr);
    CHECK((*active_color)["scope"] == "match");
    CHECK((*active_color)["type"] == "member");

    const nlohmann::json* draw_penalty =
        FindSchemaEntry(defs["properties"], "uni:draw_penalty");
    REQUIRE(draw_penalty != nullptr);
    CHECK((*draw_penalty)["scope"] == "card");
    CHECK((*draw_penalty)["type"] == "int");
    CHECK((*draw_penalty)["default"] == 0);

    const nlohmann::json* starter =
        FindSchemaEntry(defs["properties"], "uni:starter");
    REQUIRE(starter != nullptr);
    CHECK((*starter)["scope"] == "card");
    CHECK((*starter)["type"] == "boolean");
    CHECK((*starter)["default"] == false);

    const nlohmann::json* bot_priority =
        FindSchemaEntry(defs["properties"], "uni:bot_priority");
    REQUIRE(bot_priority != nullptr);
    CHECK((*bot_priority)["type"] == "int");
    const nlohmann::json* bot_hold =
        FindSchemaEntry(defs["properties"], "uni:bot_hold");
    REQUIRE(bot_hold != nullptr);
    CHECK((*bot_hold)["type"] == "boolean");

    const nlohmann::json* color =
        FindSchemaEntry(defs["attributes"], "uni:color");
    REQUIRE(color != nullptr);
    CHECK((*color)["visibility"] == "public");
    CHECK((*color)["extensible"] == true);
    CHECK_FALSE(color->contains("file"));

    const nlohmann::json* red = FindSchemaEntry(defs["members"], "uni:red");
    REQUIRE(red != nullptr);
    CHECK((*red)["attribute"] == "uni:color");
    CHECK((*red)["display_name"] == "uni:color.red");
    CHECK((*red)["order"] == 0);
    CHECK((*red)["tags"] == nlohmann::json::array({"colored", "red"}));
    CHECK((*red)["properties"].is_object());
    CHECK((*red)["contribute"].is_null());

    const nlohmann::json* draw2 = FindKindDef(defs, "uni:red_draw2");
    REQUIRE(draw2 != nullptr);
    REQUIRE((*draw2)["slots"].size() == 1);
    CHECK((*draw2)["slots"][0]["name"] == "color");
    CHECK((*draw2)["slots"][0]["attribute"] == "uni:color");
    CHECK_FALSE((*draw2)["slots"][0].contains("surface"));
    CHECK((*draw2)["slot_members"]["color"] == "uni:red");
    CHECK((*draw2)["contribute"].is_null());
    CHECK((*draw2)["label_key"] == "uni:draw2.label");
    CHECK((*draw2)["description_key"] == "uni:draw2.description");
    CHECK((*draw2)["title_format"] == "{color} Draw Two");
}

TEST_CASE("view defs: serializes contributions and properties") {
    Content content;
    REQUIRE(LoadContent(content));
    std::unique_ptr<MatchAssembly> assembly = AssembleClassic(content, 4);
    REQUIRE(assembly != nullptr);

    LoadedMod* uni = FindMod(content, "uni");
    REQUIRE(uni != nullptr);

    match::cardschema::KindTemplate* numbered =
        FindTemplate(*uni, "uni:numbered");
    REQUIRE(numbered != nullptr);
    match::cardschema::Contribution contribution;
    contribution.sprite = "frame.png";
    contribution.tint = "#112233";
    contribution.shader = "glow";
    contribution.when = "value > 1";
    contribution.parameters = nlohmann::json{{"speed", 2}};
    contribution.surfaces["frame"] = {"border", "red"};
    contribution.band = match::cardschema::Band::kOverride;
    contribution.explicit_override = true;
    contribution.pointer = "/server/only";
    numbered->contribute["frame"] = contribution;

    match::cardschema::MemberDef* red = nullptr;
    for (match::cardschema::MemberDef& member : uni->card_schema.members) {
        if (member.identifier == "uni:red") red = &member;
    }
    REQUIRE(red != nullptr);
    match::cardschema::Contribution member_contribution;
    member_contribution.tint = "#e5383b";
    member_contribution.band = match::cardschema::Band::kAttribute;
    red->contribute["base"] = member_contribution;

    match::cardschema::PropertyDef power;
    power.identifier = "uni:power";
    power.scope = "card";
    power.type = "int";
    power.default_value = 0;
    power.range = match::cardschema::PropertyRange::Integer(0, 5);
    power.visibility = "public";
    power.sync_to_clients = false;
    uni->card_schema.properties.push_back(power);

    match::cardschema::PropertyDef target;
    target.identifier = "uni:target";
    target.scope = "card";
    target.type = "member";
    target.default_value = "uni:red";
    target.visibility = "owner";
    target.member_attribute = "uni:color";
    uni->card_schema.properties.push_back(target);

    // INFO: a bound above 2^53 must survive `defs` as an exact JSON integer.
    match::cardschema::PropertyDef huge;
    huge.identifier = "uni:huge";
    huge.scope = "card";
    huge.type = "int";
    huge.default_value = 0;
    huge.range = match::cardschema::PropertyRange::Integer(
        0, 9007199254740993LL);
    huge.visibility = "public";
    huge.sync_to_clients = true;
    uni->card_schema.properties.push_back(huge);

    const nlohmann::json defs =
        match::view::DefsBuilder::Build(assembly->registries, content.mods);

    const nlohmann::json* one = FindKindDef(defs, "uni:red_1");
    REQUIRE(one != nullptr);
    const nlohmann::json& kind_contribution = (*one)["contribute"]["frame"];
    CHECK(kind_contribution["sprite"] == "frame.png");
    CHECK(kind_contribution["tint"] == "#112233");
    CHECK(kind_contribution["shader"] == "glow");
    CHECK(kind_contribution["when"] == "value > 1");
    CHECK(kind_contribution["parameters"] == nlohmann::json{{"speed", 2}});
    CHECK(kind_contribution["surfaces"]["frame"]["mask"] == "border");
    CHECK(kind_contribution["surfaces"]["frame"]["channel"] == "red");
    CHECK(kind_contribution["band"] == "override");
    CHECK(kind_contribution["explicit_override"] == true);
    CHECK_FALSE(kind_contribution.contains("pointer"));

    const nlohmann::json* red_json =
        FindSchemaEntry(defs["members"], "uni:red");
    REQUIRE(red_json != nullptr);
    CHECK((*red_json)["contribute"]["base"]["tint"] == "#e5383b");
    CHECK((*red_json)["contribute"]["base"]["band"] == "attribute");
    CHECK_FALSE((*red_json)["contribute"]["base"].contains("explicit_override"));

    const nlohmann::json* power_json =
        FindSchemaEntry(defs["properties"], "uni:power");
    REQUIRE(power_json != nullptr);
    CHECK((*power_json)["scope"] == "card");
    CHECK((*power_json)["type"] == "int");
    CHECK((*power_json)["default"] == 0);
    CHECK((*power_json)["range"] == nlohmann::json::array({0.0, 5.0}));
    CHECK((*power_json)["visibility"] == "public");
    CHECK((*power_json)["sync_to_clients"] == false);
    CHECK_FALSE(power_json->contains("values"));
    CHECK_FALSE(power_json->contains("member_attribute"));

    const nlohmann::json* target_json =
        FindSchemaEntry(defs["properties"], "uni:target");
    REQUIRE(target_json != nullptr);
    CHECK((*target_json)["type"] == "member");
    CHECK((*target_json)["default"] == "uni:red");
    CHECK((*target_json)["member_attribute"] == "uni:color");

    const nlohmann::json* huge_json =
        FindSchemaEntry(defs["properties"], "uni:huge");
    REQUIRE(huge_json != nullptr);
    REQUIRE((*huge_json)["range"].is_array());
    CHECK((*huge_json)["range"][1].is_number_integer());
    CHECK((*huge_json)["range"][1].get<int64_t>() == 9007199254740993LL);
    CHECK((*huge_json)["range"]
          == nlohmann::json::array({0, 9007199254740993LL}));
}

TEST_CASE("view defs: digest covers attributes, members and properties") {
    Content content;
    REQUIRE(LoadContent(content));
    std::unique_ptr<MatchAssembly> assembly = AssembleClassic(content, 4);
    REQUIRE(assembly != nullptr);

    LoadedMod* uni = FindMod(content, "uni");
    REQUIRE(uni != nullptr);
    const std::string baseline =
        match::view::DefsBuilder::Build(assembly->registries, content.mods)
            ["defs_digest"]
                .get<std::string>();

    REQUIRE_FALSE(uni->card_schema.attributes.empty());
    const std::string visibility = uni->card_schema.attributes[0].visibility;
    uni->card_schema.attributes[0].visibility = "hidden";
    CHECK(match::view::DefsBuilder::Build(assembly->registries, content.mods)
              ["defs_digest"]
                  .get<std::string>()
          != baseline);
    uni->card_schema.attributes[0].visibility = visibility;
    CHECK(match::view::DefsBuilder::Build(assembly->registries, content.mods)
              ["defs_digest"]
                  .get<std::string>()
          == baseline);

    REQUIRE_FALSE(uni->card_schema.members.empty());
    match::cardschema::MemberDef& member = uni->card_schema.members[0];
    const std::string display_name = member.display_name;
    member.display_name = display_name + " changed";
    CHECK(match::view::DefsBuilder::Build(assembly->registries, content.mods)
              ["defs_digest"]
                  .get<std::string>()
          != baseline);
    member.display_name = display_name;

    match::cardschema::PropertyDef property;
    property.identifier = "uni:test_digest";
    property.scope = "card";
    property.type = "int";
    property.default_value = 0;
    uni->card_schema.properties.push_back(property);
    CHECK(match::view::DefsBuilder::Build(assembly->registries, content.mods)
              ["defs_digest"]
                  .get<std::string>()
          != baseline);
    uni->card_schema.properties.pop_back();
    CHECK(match::view::DefsBuilder::Build(assembly->registries, content.mods)
              ["defs_digest"]
                  .get<std::string>()
          == baseline);
}

TEST_CASE("view defs: match_start mirrors the defs digest and mod list") {
    Content content;
    REQUIRE(LoadContent(content));
    std::unique_ptr<MatchAssembly> assembly = AssembleClassic(content, 4);
    REQUIRE(assembly != nullptr);

    const nlohmann::json defs =
        match::view::DefsBuilder::Build(assembly->registries, content.mods);
    const nlohmann::json settings = nlohmann::json{{"count_zeros", 1}};
    const nlohmann::json start = match::view::DefsBuilder::BuildMatchStart(
        assembly->registries, content.mods, "uni:classic", "Classic",
        settings);

    CHECK(start["defs_digest"] == defs["defs_digest"]);
    CHECK(start["mods"] == defs["mods"]);
    CHECK(start["deck_id"] == "uni:classic");
    CHECK(start["deck_name"] == "Classic");
    CHECK(start["settings"] == settings);
}

TEST_CASE("view defs: a mod with sounds publishes full hashes and URLs") {
    struct TempRoot {
        fs::path root = fs::temp_directory_path()
                        / ("uni_defs_sfx_" + std::to_string(::getpid()));
        TempRoot() {
            fs::remove_all(root);
            fs::create_directories(root);
        }
        ~TempRoot() { fs::remove_all(root); }
    } tmp;

    auto write_audio = [&](const std::string& name,
                           const test_audio::Bytes& bytes) {
        std::ofstream out(tmp.root / name, std::ios::binary);
        out.write(reinterpret_cast<const char*>(bytes.data()),
                  static_cast<std::streamsize>(bytes.size()));
    };
    write_audio("apple.m4a", test_audio::AacFile());
    write_audio("apple.ogg", test_audio::OpusFile());

    LoadedMod mod;
    mod.manifest.id = "sfxmod";
    AssetBundleDef bundle;
    bundle.id = "sfx";
    bundle.namespace_id = "sfxmod";
    bundle.bundle_id = "sfxmod:sfx";
    bundle.folder = tmp.root.string();
    SoundCueDef cue;
    cue.id = "apple";
    SoundTakeDef aac;
    aac.path = "apple.m4a";
    aac.codec = "aac";
    aac.duration_ms = 1240;
    SoundTakeDef opus;
    opus.path = "apple.ogg";
    opus.codec = "opus";
    opus.duration_ms = 1000;
    cue.takes = {aac, opus};
    cue.gain = 0.8;
    cue.channel = SoundChannel::kUi;
    bundle.sounds.push_back(cue);
    mod.assets.push_back(bundle);

    AssemblyContent content;
    content.mods.push_back(match::ecs::ModRef{"sfxmod", "1.0.0"});
    MatchRegistries registries;
    registries.content = std::make_shared<AssemblyContent>(content);

    const nlohmann::json defs = match::view::DefsBuilder::Build(registries, {mod});
    REQUIRE(defs["mods"].size() == 1);
    REQUIRE(defs["mods"][0].contains("sounds"));
    const nlohmann::json& sounds = defs["mods"][0]["sounds"];
    REQUIRE(sounds.size() == 1);
    CHECK(sounds[0]["id"] == "sfxmod:apple");
    CHECK(sounds[0]["channel"] == "ui");
    REQUIRE(sounds[0]["takes"].size() == 2);
    for (const nlohmann::json& take : sounds[0]["takes"]) {
        CHECK(take["hash"].get<std::string>().size() == 64);
        CHECK(take["url"].get<std::string>().find(
                  "/assets/sfxmod/sfx/sound/low/")
              == 0);
        CHECK(take["bytes"].get<int>() > 0);
    }

    // A cue with no take is omitted and does not change the payload shape.
    mod.assets[0].sounds[0].takes.clear();
    const nlohmann::json empty_defs = match::view::DefsBuilder::Build(registries, {mod});
    CHECK_FALSE(empty_defs["mods"][0].contains("sounds"));
    CHECK(empty_defs["defs_digest"] != defs["defs_digest"]);
}

TEST_CASE("view defs: resolves entity sprite tokens to asset URLs") {
    struct TempRoot {
        fs::path root = fs::temp_directory_path()
                        / ("uni_defs_sprite_" + std::to_string(::getpid()));
        TempRoot() {
            fs::remove_all(root);
            fs::create_directories(root);
        }
        ~TempRoot() { fs::remove_all(root); }
    } tmp;

    const std::string high_bytes = "high-tier-sprite-bytes";
    const std::string low_bytes = "low-tier-sprite-bytes";
    auto write_file = [&tmp](const std::string& rel,
                             const std::string& bytes) {
        const fs::path path = tmp.root / rel;
        fs::create_directories(path.parent_path());
        std::ofstream out(path, std::ios::binary);
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    };

    write_file("sprite_mod/mod.json",
               R"({"format_version":"1.0.0","mod":{"identifier":"sprite_mod",)"
               R"("name":"t","version":"1"}})");
    write_file("sprite_mod/entities/coin.json",
               R"({"id":"coin","components":{"visual.sprite":)"
               R"({"sprite":"coin","size":2,)"
               R"("url":"/assets/evil/coin.png","hash":"deadbeef"}}})");
    write_file("sprite_mod/entities/ghost.json",
               R"({"id":"ghost","components":{"visual.sprite":)"
               R"({"sprite":"ghost",)"
               R"("url":"/assets/evil/ghost.png","hash":"deadbeef"}}})");
    write_file("sprite_mod/entities/emoji.json",
               R"({"id":"emoji","components":{"visual.emoji":{"glyph":"🎲"}}})");
    write_file("sprite_mod/assets/art/index.json",
               R"({"id":"art","license":"CC0-1.0","author":"t","slots":{)"
               R"("sprite":[{"tier":"high","file":"high/coin.png"},)"
               R"({"tier":"medium","value":"ghost"},)"
               R"({"tier":"low","file":"low/coin.png"}]}})");
    write_file("sprite_mod/assets/art/high/coin.png", high_bytes);
    write_file("sprite_mod/assets/art/low/coin.png", low_bytes);

    LoadResult loaded = ScanModsDirectory(tmp.root.string());
    std::string load_detail = "no errors reported";
    if (!loaded.errors.empty()) {
        load_detail = loaded.errors.front().check + ": "
                      + loaded.errors.front().message;
    }
    REQUIRE_MESSAGE(loaded.ok(),
                    "scratch sprite mod must load: " << load_detail);
    REQUIRE(loaded.mods.size() == 1);
    const LoadedMod& mod = loaded.mods[0];

    AssemblyContent content;
    content.mods.push_back(
        match::ecs::ModRef{mod.manifest.id, mod.manifest.version});
    const EntityDef* coin_def = nullptr;
    const EntityDef* ghost_def = nullptr;
    const EntityDef* emoji_def = nullptr;
    for (const EntityDef& entity : mod.entities) {
        content.entities[entity.entity_id] = entity;
        if (entity.id == "coin") coin_def = &entity;
        if (entity.id == "ghost") ghost_def = &entity;
        if (entity.id == "emoji") emoji_def = &entity;
    }
    REQUIRE(coin_def != nullptr);
    REQUIRE(ghost_def != nullptr);
    REQUIRE(emoji_def != nullptr);
    MatchRegistries registries;
    registries.content = std::make_shared<AssemblyContent>(content);

    const nlohmann::json defs =
        match::view::DefsBuilder::Build(registries, loaded.mods);
    REQUIRE(defs["entities"].size() == 3);

    auto find_entity = [](const nlohmann::json& payload,
                          const std::string& id) -> const nlohmann::json* {
        for (const nlohmann::json& entry : payload["entities"]) {
            if (entry["id"] == id) return &entry;
        }
        return nullptr;
    };
    auto legacy_entry = [](const nlohmann::json& raw,
                           const std::string& full_id) {
        nlohmann::json entry = raw;
        entry["id"] = full_id;
        entry.erase("def_hash");
        entry["def_hash"] = match::view::StableDigest(entry.dump());
        return entry;
    };

    const nlohmann::json* coin = find_entity(defs, "sprite_mod:coin");
    REQUIRE(coin != nullptr);
    REQUIRE((*coin).contains("components"));
    const nlohmann::json& sprite = (*coin)["components"]["visual.sprite"];
    CHECK(sprite["sprite"] == "coin");
    CHECK(sprite["size"] == 2);
    // INFO: the builder works on a copy, so the mod's raw def keeps the
    //       authored (bogus) values it loaded with.
    CHECK(coin_def->raw["components"]["visual.sprite"]["url"]
          == "/assets/evil/coin.png");

    const std::string full_hash = FullContentHash(high_bytes);
    REQUIRE(sprite["hash"].is_string());
    const std::string hash = sprite["hash"].get<std::string>();
    CHECK(hash.size() == 64);
    CHECK(hash.find_first_not_of("0123456789abcdef") == std::string::npos);
    CHECK(hash == full_hash);
    CHECK(hash != "deadbeef");
    REQUIRE(sprite["url"].is_string());
    CHECK(sprite["url"] == "/assets/sprite_mod/art/sprite/high/"
                              + ShortContentHash(high_bytes));
    CHECK(sprite["url"].get<std::string>().find("/low/")
          == std::string::npos);
    CHECK(sprite["url"] != "/assets/evil/coin.png");

    const std::string old_hash =
        legacy_entry(coin_def->raw, "sprite_mod:coin")["def_hash"]
            .get<std::string>();
    CHECK((*coin)["def_hash"] != old_hash);

    // INFO: `url`/`hash` are server-owned, so they are dropped even when the
    //       token is a validator-only glyph variant with no servable file.
    const nlohmann::json* ghost = find_entity(defs, "sprite_mod:ghost");
    REQUIRE(ghost != nullptr);
    const nlohmann::json& ghost_sprite =
        (*ghost)["components"]["visual.sprite"];
    CHECK(ghost_sprite["sprite"] == "ghost");
    CHECK_FALSE(ghost_sprite.contains("url"));
    CHECK_FALSE(ghost_sprite.contains("hash"));

    // INFO: an emoji-only entity gains nothing, so its entry keeps the exact
    //       bytes the old manifest emitted.
    const nlohmann::json* emoji = find_entity(defs, "sprite_mod:emoji");
    REQUIRE(emoji != nullptr);
    const nlohmann::json emoji_legacy =
        legacy_entry(emoji_def->raw, "sprite_mod:emoji");
    CHECK(emoji->dump() == emoji_legacy.dump());
    CHECK((*emoji)["def_hash"] == emoji_legacy["def_hash"]);
}

TEST_CASE("view defs: resolves entity model tokens to asset URLs") {
    struct TempRoot {
        fs::path root = fs::temp_directory_path()
                        / ("uni_defs_model_" + std::to_string(::getpid()));
        TempRoot() {
            fs::remove_all(root);
            fs::create_directories(root);
        }
        ~TempRoot() { fs::remove_all(root); }
    } tmp;

    const std::string model_bytes = uni_test::MinimalGlb();
    auto write_file = [&tmp](const std::string& rel,
                             const std::string& bytes) {
        const fs::path path = tmp.root / rel;
        fs::create_directories(path.parent_path());
        std::ofstream out(path, std::ios::binary);
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    };

    write_file("model_mod/mod.json",
               R"({"format_version":"1.0.0","mod":{"identifier":"model_mod",)"
               R"("name":"t","version":"1"}})");
    write_file("model_mod/entities/dice.json",
               R"({"id":"dice","components":{"visual.model":)"
               R"({"model":"dice","animation":"tumble","size":0.4,)"
               R"("url":"/assets/evil/dice.glb","hash":"deadbeef"}}})");
    write_file("model_mod/entities/ghost.json",
               R"({"id":"ghost","components":{"visual.model":)"
               R"({"model":"ghost"}}})");
    write_file("model_mod/assets/art/index.json",
               R"({"id":"art","license":"CC0-1.0","author":"t","slots":{)"
               R"("model":[{"tier":"high","file":"dice.glb"}]}})");
    write_file("model_mod/assets/art/dice.glb", model_bytes);

    LoadResult loaded = ScanModsDirectory(tmp.root.string());
    REQUIRE(loaded.ok());
    REQUIRE(loaded.mods.size() == 1);
    const LoadedMod& mod = loaded.mods[0];

    AssemblyContent content;
    content.mods.push_back(
        match::ecs::ModRef{mod.manifest.id, mod.manifest.version});
    const EntityDef* dice_def = nullptr;
    for (const EntityDef& entity : mod.entities) {
        content.entities[entity.entity_id] = entity;
        if (entity.id == "dice") dice_def = &entity;
    }
    REQUIRE(dice_def != nullptr);
    MatchRegistries registries;
    registries.content = std::make_shared<AssemblyContent>(content);

    const nlohmann::json defs =
        match::view::DefsBuilder::Build(registries, loaded.mods);
    auto find_entity = [](const nlohmann::json& payload,
                          const std::string& id) -> const nlohmann::json* {
        for (const nlohmann::json& entry : payload["entities"]) {
            if (entry["id"] == id) return &entry;
        }
        return nullptr;
    };

    const nlohmann::json* dice = find_entity(defs, "model_mod:dice");
    REQUIRE(dice != nullptr);
    const nlohmann::json& model = (*dice)["components"]["visual.model"];
    CHECK(model["model"] == "dice");
    CHECK(model["animation"] == "tumble");
    CHECK(model["size"] == 0.4);
    CHECK(model["hash"] == FullContentHash(model_bytes));
    CHECK(model["url"] == "/assets/model_mod/art/model/high/"
                              + ShortContentHash(model_bytes));
    CHECK(model["url"] != "/assets/evil/dice.glb");
    CHECK(dice_def->raw["components"]["visual.model"]["url"]
          == "/assets/evil/dice.glb");

    const nlohmann::json* ghost = find_entity(defs, "model_mod:ghost");
    REQUIRE(ghost != nullptr);
    const nlohmann::json& ghost_model =
        (*ghost)["components"]["visual.model"];
    CHECK(ghost_model["model"] == "ghost");
    CHECK_FALSE(ghost_model.contains("url"));
    CHECK_FALSE(ghost_model.contains("hash"));
}

TEST_CASE("view defs: resolves contribution and entity shader tokens") {
    Content content;
    REQUIRE(LoadContent(content));
    std::unique_ptr<MatchAssembly> assembly = AssembleClassic(content, 4);
    REQUIRE(assembly != nullptr);

    LoadedMod* uni = FindMod(content, "uni");
    REQUIRE(uni != nullptr);

    const std::string shader_bytes =
        "vec4 modFragment(vec2 uv, vec4 face) { return face; }\n";
    const fs::path shader_root =
        fs::temp_directory_path()
        / ("uni_defs_shader_" + std::to_string(::getpid()));
    fs::remove_all(shader_root);
    fs::create_directories(shader_root);
    {
        std::ofstream out(shader_root / "glow.frag", std::ios::binary);
        out.write(shader_bytes.data(),
                  static_cast<std::streamsize>(shader_bytes.size()));
    }

    AssetBundleDef bundle;
    bundle.id = "glow";
    bundle.namespace_id = "uni";
    bundle.bundle_id = "uni:glow";
    bundle.folder = shader_root.string();
    AssetVariant variant;
    variant.tier = AssetTier::kHigh;
    variant.file = "glow.frag";
    bundle.slots.push_back(AssetSlot{"shader", {variant}});
    uni->assets.push_back(std::move(bundle));

    match::cardschema::KindTemplate* numbered =
        FindTemplate(*uni, "uni:numbered");
    REQUIRE(numbered != nullptr);
    match::cardschema::Contribution contribution;
    contribution.shader = "glow";
    numbered->contribute["frame"] = contribution;
    match::cardschema::Contribution unresolved;
    unresolved.shader = "ghost";
    numbered->contribute["base"] = unresolved;

    EntityDef entity;
    entity.id = "glow";
    entity.namespace_id = "uni";
    entity.entity_id = "uni:glow";
    const nlohmann::json entity_visual{
        {"shader", "glow"},
        {"size", 0.5},
        {"url", "/assets/evil/glow.frag"},
        {"hash", "deadbeef"},
    };
    entity.components.push_back(ComponentDef{"visual.shader", entity_visual});
    entity.raw = nlohmann::json{{"id", "glow"},
                                {"components",
                                 {{"visual.shader", entity_visual}}}};
    EntityDef face_gap;
    face_gap.id = "glow_face";
    face_gap.namespace_id = "uni";
    face_gap.entity_id = "uni:glow_face";
    const nlohmann::json face_gap_visual{
        {"shader", "glow"},
        {"face", "no_such_sprite"},
        {"face_url", "https://evil/face.png"},
        {"face_hash", "deadbeef"},
    };
    face_gap.components.push_back(
        ComponentDef{"visual.shader", face_gap_visual});
    face_gap.raw =
        nlohmann::json{{"id", "glow_face"},
                       {"components", {{"visual.shader", face_gap_visual}}}};
    AssemblyContent mutable_content = *assembly->registries.content;
    mutable_content.entities["uni:glow"] = entity;
    mutable_content.entities["uni:glow_face"] = face_gap;
    MatchRegistries registries;
    registries.content =
        std::make_shared<AssemblyContent>(std::move(mutable_content));

    const nlohmann::json defs =
        match::view::DefsBuilder::Build(registries, content.mods);

    const nlohmann::json* one = FindKindDef(defs, "uni:red_1");
    REQUIRE(one != nullptr);
    const nlohmann::json& resolved = (*one)["contribute"]["frame"];
    CHECK(resolved["shader"] == "glow");
    CHECK(resolved["shader_hash"] == FullContentHash(shader_bytes));
    CHECK(resolved["shader_url"]
          == "/assets/uni/glow/shader/high/"
              + ShortContentHash(shader_bytes));

    const nlohmann::json& ghost = (*one)["contribute"]["base"];
    CHECK(ghost["shader"] == "ghost");
    CHECK_FALSE(ghost.contains("shader_url"));
    CHECK_FALSE(ghost.contains("shader_hash"));

    const nlohmann::json* glow = nullptr;
    for (const nlohmann::json& entry : defs["entities"]) {
        if (entry["id"] == "uni:glow") glow = &entry;
    }
    REQUIRE(glow != nullptr);
    const nlohmann::json& visual =
        (*glow)["components"]["visual.shader"];
    CHECK(visual["shader"] == "glow");
    CHECK(visual["size"] == 0.5);
    CHECK(visual["hash"] == FullContentHash(shader_bytes));
    CHECK(visual["url"] == "/assets/uni/glow/shader/high/"
                               + ShortContentHash(shader_bytes));
    CHECK(visual["url"] != "/assets/evil/glow.frag");
    CHECK(visual["hash"] != "deadbeef");

    const nlohmann::json* gap = nullptr;
    for (const nlohmann::json& entry : defs["entities"]) {
        if (entry["id"] == "uni:glow_face") gap = &entry;
    }
    REQUIRE(gap != nullptr);
    const nlohmann::json& gap_visual =
        (*gap)["components"]["visual.shader"];
    CHECK(gap_visual["shader"] == "glow");
    CHECK(gap_visual["face"] == "no_such_sprite");
    CHECK(gap_visual.contains("url"));
    CHECK_FALSE(gap_visual.contains("face_url"));
    CHECK_FALSE(gap_visual.contains("face_hash"));

    fs::remove_all(shader_root);
}

TEST_CASE("view defs: the shipped dice model resolves") {
    const fs::path root = ProjectRoot();
    REQUIRE_FALSE(root.empty());
    LoadResult loaded = ScanModsDirectory((root / "mods").string());
    REQUIRE(loaded.ok());

    const LoadedMod* test_mod = nullptr;
    for (const LoadedMod& mod : loaded.mods) {
        if (mod.manifest.id == "test") test_mod = &mod;
    }
    REQUIRE(test_mod != nullptr);

    AssemblyContent content;
    content.mods.push_back(
        match::ecs::ModRef{test_mod->manifest.id, test_mod->manifest.version});
    for (const EntityDef& entity : test_mod->entities) {
        content.entities[entity.entity_id] = entity;
    }
    MatchRegistries registries;
    registries.content = std::make_shared<AssemblyContent>(content);

    const nlohmann::json defs =
        match::view::DefsBuilder::Build(registries, {*test_mod});
    const nlohmann::json* dice = nullptr;
    for (const nlohmann::json& entry : defs["entities"]) {
        if (entry["id"] == "test:dice") dice = &entry;
    }
    REQUIRE(dice != nullptr);
    const nlohmann::json& model = (*dice)["components"]["visual.model"];
    CHECK(model["model"] == "dice");
    CHECK(model["animation"] == "tumble");
    CHECK(model["size"] == 0.4);
    CHECK(model["url"] == "/assets/test/dice/model/high/f39a81e9848efd9c");
    CHECK(model["hash"]
          == "f39a81e9848efd9c9aa655bd66e6b7f54baccd2afd29f5d7740a95edaa204d27");
}

TEST_CASE("view defs: the shipped bomb shader resolves its face sprite") {
    const fs::path root = ProjectRoot();
    REQUIRE_FALSE(root.empty());
    LoadResult loaded = ScanModsDirectory((root / "mods").string());
    REQUIRE(loaded.ok());

    const LoadedMod* test_mod = nullptr;
    for (const LoadedMod& mod : loaded.mods) {
        if (mod.manifest.id == "test") test_mod = &mod;
    }
    REQUIRE(test_mod != nullptr);

    AssemblyContent content;
    content.mods.push_back(
        match::ecs::ModRef{test_mod->manifest.id, test_mod->manifest.version});
    for (const EntityDef& entity : test_mod->entities) {
        content.entities[entity.entity_id] = entity;
    }
    MatchRegistries registries;
    registries.content = std::make_shared<AssemblyContent>(content);

    const nlohmann::json defs =
        match::view::DefsBuilder::Build(registries, {*test_mod});
    const nlohmann::json* bomb = nullptr;
    for (const nlohmann::json& entry : defs["entities"]) {
        if (entry["id"] == "test:bomb_visual") bomb = &entry;
    }
    REQUIRE(bomb != nullptr);
    const nlohmann::json& shader = (*bomb)["components"]["visual.shader"];
    CHECK(shader["shader"] == "bomb");
    CHECK(shader["face"] == "bomb_sprite");
    REQUIRE(shader.contains("url"));
    REQUIRE(shader.contains("face_url"));
    CHECK(shader["url"].get<std::string>().rfind(
              "/assets/test/bomb/shader/", 0)
          == 0);
    CHECK(shader["face_url"].get<std::string>().rfind(
              "/assets/test/bomb/sprite/", 0)
          == 0);
    CHECK(shader["face_hash"].get<std::string>().size() == 64);
}
