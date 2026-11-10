#include <doctest/doctest.h>

#include <avatar/rules.hpp>

#include <nlohmann/json.hpp>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

/**
 * @file rules_catalogue_test.cpp
 * @brief The C++ side of the rule-set catalogue: the parse rules, the bundle
 *        lookup and the buyable window the shop and the lobby rely on.
 */

namespace fs = std::filesystem;
using nlohmann::json;
using uni::avatar::RuleCatalogue;
using uni::avatar::RuleSet;

namespace {

/* INFO: locate the repo root from this test file so the shipped
 *       `avatar/catalogue/rules` folder loads cwd-independently (mirrors
 *       avatar_catalogue_test). */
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

/** @brief Writes `files` (relative path to text) under a fresh temp folder. */
fs::path WriteTree(const std::string& name,
                   const std::map<std::string, std::string>& files) {
    const fs::path root = fs::temp_directory_path() / ("uni_rules_" + name);
    fs::remove_all(root);
    for (const auto& [relative, text] : files) {
        fs::create_directories((root / relative).parent_path());
        std::ofstream(root / relative, std::ios::binary) << text;
    }
    return root;
}

/** @brief A rules folder with `official` and one item per entry. */
std::map<std::string, std::string> Tree(
    const json& official,
    const std::vector<std::pair<std::string, json>>& items) {
    std::map<std::string, std::string> files;
    files["rules/official.json"] = official.dump();
    for (const auto& [stem, item] : items) {
        files["rules/" + stem + ".json"] = item.dump();
    }
    return files;
}

json OfficialDoc() { return json::parse(R"({"mods":["jump_in","force_play"]})"); }

/** @brief A minimal sellable item that passes every rule. */
json PartyDoc() {
    return json::parse(R"({
        "id": "uni:rules_party",
        "order": 10,
        "name": "Party Rules",
        "mods": ["progressive", "draw_stacking"],
        "requires_mods": [],
        "rarity": "rare",
        "price": 250,
        "starter": false,
        "hidden": false
    })");
}

}  // namespace

TEST_CASE("rule catalogue: loads a valid rules folder") {
    const fs::path root = WriteTree(
        "valid", Tree(OfficialDoc(), {{"uni_rules_party", PartyDoc()}}));

    const RuleCatalogue catalogue = RuleCatalogue::LoadDirectory(root.string());

    CHECK(catalogue.OfficialMods()
          == std::vector<std::string>{"jump_in", "force_play"});
    CHECK(catalogue.All().size() == 1);

    const RuleSet* party = catalogue.Find("uni:rules_party");
    REQUIRE(party != nullptr);
    CHECK(party->name == "Party Rules");
    CHECK(party->rarity == "rare");
    CHECK(party->price == 250);
    CHECK(party->order == 10);
    CHECK_FALSE(party->starter);
    CHECK(catalogue.Find("uni:nope") == nullptr);
    CHECK(catalogue.PriceOf("uni:rules_party") == 250);
    CHECK_FALSE(catalogue.PriceOf("uni:nope").has_value());
}

TEST_CASE("rule catalogue: a bundle item returns all its mods") {
    const fs::path root = WriteTree(
        "bundle", Tree(OfficialDoc(), {{"uni_rules_party", PartyDoc()}}));

    const RuleCatalogue catalogue = RuleCatalogue::LoadDirectory(root.string());

    CHECK(catalogue.ModsOf("uni:rules_party")
          == std::vector<std::string>{"progressive", "draw_stacking"});
    CHECK(catalogue.ModsOf("uni:nope").empty());
}

TEST_CASE("rule catalogue: shipped catalogue lists the premium rule sets") {
    const fs::path root = ProjectRoot();
    REQUIRE_FALSE(root.empty());

    const RuleCatalogue catalogue =
        RuleCatalogue::LoadDirectory((root / "avatar" / "catalogue").string());

    CHECK(catalogue.OfficialMods()
          == std::vector<std::string>{
                 "draw_stacking", "force_play", "jump_in", "no_bluffing",
                 "progressive", "reverse_deflection", "seven_zero"});
    REQUIRE(catalogue.All().size() == 3);

    const RuleSet* rebound = catalogue.Find("uni:rules_rebound");
    REQUIRE(rebound != nullptr);
    CHECK(rebound->mods == std::vector<std::string>{"rebound"});
    CHECK(rebound->rarity == "rare");
    CHECK(rebound->price == 300);
    CHECK(rebound->order == 10);

    const RuleSet* wild_skip = catalogue.Find("uni:rules_wild_skip");
    REQUIRE(wild_skip != nullptr);
    CHECK(wild_skip->mods == std::vector<std::string>{"wild_skip"});
    CHECK(wild_skip->rarity == "rare");
    CHECK(wild_skip->price == 300);
    CHECK(wild_skip->order == 20);

    CHECK(catalogue.ModsOf("uni:rules_house_pack")
          == std::vector<std::string>{"rebound", "wild_skip"});
    CHECK(catalogue.PriceOf("uni:rules_house_pack") == 500);
}

TEST_CASE("rule catalogue: starter items are owned") {
    json item = PartyDoc();
    item["starter"] = true;
    const fs::path root =
        WriteTree("starter", Tree(OfficialDoc(), {{"uni_rules_party", item}}));

    const RuleCatalogue catalogue = RuleCatalogue::LoadDirectory(root.string());

    CHECK(catalogue.IsStarter("uni:rules_party"));
    CHECK_FALSE(catalogue.IsStarter("uni:nope"));
}

TEST_CASE("rule catalogue: IsBuyable follows flags and the window") {
    /* 2026-05-01T00:00:00Z and 2026-06-01T00:00:00Z, the window used below. */
    constexpr std::int64_t kWindowStart = 1777593600;
    constexpr std::int64_t kWindowEnd = 1780272000;

    const auto load = [](const json& item, const std::string& name) {
        return RuleCatalogue::LoadDirectory(
            WriteTree(name, Tree(OfficialDoc(), {{"uni_rules_party", item}}))
                .string());
    };

    SUBCASE("with no window it is buyable") {
        const RuleCatalogue catalogue = load(PartyDoc(), "buyable_none");
        CHECK(catalogue.IsBuyable("uni:rules_party", kWindowStart));
    }
    SUBCASE("a starter is not buyable") {
        json item = PartyDoc();
        item["starter"] = true;
        CHECK_FALSE(load(item, "buyable_starter")
                        .IsBuyable("uni:rules_party", kWindowStart));
    }
    SUBCASE("a hidden item is not buyable") {
        json item = PartyDoc();
        item["hidden"] = true;
        CHECK_FALSE(load(item, "buyable_hidden")
                        .IsBuyable("uni:rules_party", kWindowStart));
    }
    SUBCASE("an unlisted item is not buyable") {
        json item = PartyDoc();
        item["unlisted"] = true;
        CHECK_FALSE(load(item, "buyable_unlisted")
                        .IsBuyable("uni:rules_party", kWindowStart));
    }
    SUBCASE("the window bounds the buyable dates") {
        json item = PartyDoc();
        item["available_from"] = kWindowStart;
        item["available_until"] = kWindowEnd;
        const RuleCatalogue catalogue = load(item, "buyable_window");
        CHECK_FALSE(catalogue.IsBuyable("uni:rules_party", kWindowStart - 1));
        CHECK(catalogue.IsBuyable("uni:rules_party", kWindowStart));
        CHECK(catalogue.IsBuyable("uni:rules_party", kWindowEnd));
        CHECK_FALSE(catalogue.IsBuyable("uni:rules_party", kWindowEnd + 1));
    }
    SUBCASE("an unknown id is not buyable") {
        const RuleCatalogue catalogue = load(PartyDoc(), "buyable_unknown");
        CHECK_FALSE(catalogue.IsBuyable("uni:nope", kWindowStart));
    }
}

TEST_CASE("rule catalogue: items may share a mod") {
    json single = PartyDoc();
    single["id"] = "uni:rules_single";
    single["mods"] = json::array({"draw_stacking"});
    json bundle = PartyDoc();
    bundle["id"] = "uni:rules_bundle";
    bundle["order"] = 20;
    const fs::path root =
        WriteTree("shared_mod", Tree(OfficialDoc(), {{"uni_rules_single", single},
                                                   {"uni_rules_bundle", bundle}}));

    const RuleCatalogue catalogue = RuleCatalogue::LoadDirectory(root.string());

    REQUIRE(catalogue.All().size() == 2);
    CHECK(catalogue.ModsOf("uni:rules_single")
          == std::vector<std::string>{"draw_stacking"});
    CHECK(catalogue.ModsOf("uni:rules_bundle")
          == std::vector<std::string>{"progressive", "draw_stacking"});
}

TEST_CASE("rule catalogue: parses min_client and requires") {
    json item = PartyDoc();
    item["min_client"] = "0.7.2";
    item["requires"] = json::array({"rule_graph_v2"});
    const fs::path root =
        WriteTree("gating", Tree(OfficialDoc(), {{"uni_rules_party", item}}));
    const RuleCatalogue catalogue = RuleCatalogue::LoadDirectory(root.string());
    const RuleSet* party = catalogue.Find("uni:rules_party");
    REQUIRE(party != nullptr);
    CHECK(party->min_client == "0.7.2");
    CHECK(party->requires_features == std::vector<std::string>{"rule_graph_v2"});
}

TEST_CASE("rule catalogue: rejects bad or misplaced gating fields") {
    SUBCASE("a malformed min_client") {
        json item = PartyDoc();
        item["min_client"] = "0.7";
        CHECK_THROWS_AS(
            RuleCatalogue::LoadDirectory(
                WriteTree("gating_bad_version",
                          Tree(OfficialDoc(), {{"uni_rules_party", item}}))
                    .string()),
            std::runtime_error);
    }
    SUBCASE("requires holding an empty string") {
        json item = PartyDoc();
        item["requires"] = json::array({""});
        CHECK_THROWS_AS(
            RuleCatalogue::LoadDirectory(
                WriteTree("gating_bad_requires",
                          Tree(OfficialDoc(), {{"uni_rules_party", item}}))
                    .string()),
            std::runtime_error);
    }
    SUBCASE("gating on a starter rule set") {
        json item = PartyDoc();
        item["starter"] = true;
        item["min_client"] = "0.7.0";
        CHECK_THROWS_AS(
            RuleCatalogue::LoadDirectory(
                WriteTree("gating_starter",
                          Tree(OfficialDoc(), {{"uni_rules_party", item}}))
                    .string()),
            std::runtime_error);
    }
    SUBCASE("gating on the official rules") {
        json official = OfficialDoc();
        official["requires"] = json::array({"x"});
        CHECK_THROWS_AS(
            RuleCatalogue::LoadDirectory(
                WriteTree("gating_official", Tree(official, {})).string()),
            std::runtime_error);
    }
}

TEST_CASE("rule catalogue: rejects invalid rule sets") {
    SUBCASE("a missing id") {
        json item = PartyDoc();
        item.erase("id");
        CHECK_THROWS_WITH_AS(
            RuleCatalogue::LoadDirectory(
                WriteTree("reject_id",
                          Tree(OfficialDoc(), {{"uni_rules_party", item}}))
                    .string()),
            "rule catalogue: 'uni_rules_party.json' is missing 'id'",
            std::runtime_error);
    }
    SUBCASE("a missing name") {
        json item = PartyDoc();
        item.erase("name");
        CHECK_THROWS_WITH_AS(
            RuleCatalogue::LoadDirectory(
                WriteTree("reject_name",
                          Tree(OfficialDoc(), {{"uni_rules_party", item}}))
                    .string()),
            "rule catalogue: 'uni_rules_party.json' is missing 'name'",
            std::runtime_error);
    }
    SUBCASE("missing mods") {
        json item = PartyDoc();
        item.erase("mods");
        CHECK_THROWS_WITH_AS(
            RuleCatalogue::LoadDirectory(
                WriteTree("reject_mods_missing",
                          Tree(OfficialDoc(), {{"uni_rules_party", item}}))
                    .string()),
            "rule catalogue: 'uni_rules_party.json' is missing 'mods'",
            std::runtime_error);
    }
    SUBCASE("empty mods") {
        json item = PartyDoc();
        item["mods"] = json::array();
        CHECK_THROWS_WITH_AS(
            RuleCatalogue::LoadDirectory(
                WriteTree("reject_mods_empty",
                          Tree(OfficialDoc(), {{"uni_rules_party", item}}))
                    .string()),
            "rule catalogue: 'uni_rules_party.json' 'mods' must not be empty",
            std::runtime_error);
    }
    SUBCASE("a duplicate rule-set id") {
        const json item = PartyDoc();
        CHECK_THROWS_WITH_AS(
            RuleCatalogue::LoadDirectory(
                WriteTree("reject_duplicate",
                          Tree(OfficialDoc(), {{"uni_rules_a", item},
                                               {"uni_rules_b", item}}))
                    .string()),
            "rule catalogue: duplicate rule-set id 'uni:rules_party' in "
            "'uni_rules_a.json' and 'uni_rules_b.json'",
            std::runtime_error);
    }
    SUBCASE("an id with no namespace") {
        json item = PartyDoc();
        item["id"] = "rules_party";
        CHECK_THROWS_WITH_AS(
            RuleCatalogue::LoadDirectory(
                WriteTree("reject_namespace",
                          Tree(OfficialDoc(), {{"uni_rules_party", item}}))
                    .string()),
            "rule catalogue: 'uni_rules_party.json' id 'rules_party' must be "
            "namespaced, e.g. uni:rules_party",
            std::runtime_error);
    }
    SUBCASE("a negative price") {
        json item = PartyDoc();
        item["price"] = -1;
        CHECK_THROWS_WITH_AS(
            RuleCatalogue::LoadDirectory(
                WriteTree("reject_price",
                          Tree(OfficialDoc(), {{"uni_rules_party", item}}))
                    .string()),
            "rule catalogue: 'uni_rules_party.json' 'price' must not be "
            "negative",
            std::runtime_error);
    }
    SUBCASE("an unknown rarity") {
        json item = PartyDoc();
        item["rarity"] = "legendary";
        CHECK_THROWS_WITH_AS(
            RuleCatalogue::LoadDirectory(
                WriteTree("reject_rarity",
                          Tree(OfficialDoc(), {{"uni_rules_party", item}}))
                    .string()),
            "rule catalogue: 'uni_rules_party.json' rarity 'legendary' is not "
            "a rarity",
            std::runtime_error);
    }
    SUBCASE("an inverted availability window") {
        json item = PartyDoc();
        item["available_from"] = 200;
        item["available_until"] = 100;
        CHECK_THROWS_WITH_AS(
            RuleCatalogue::LoadDirectory(
                WriteTree("reject_window",
                          Tree(OfficialDoc(), {{"uni_rules_party", item}}))
                    .string()),
            "rule catalogue: rule set 'uni:rules_party' available_until is "
            "before available_from",
            std::runtime_error);
    }
}
