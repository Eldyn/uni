#include <doctest/doctest.h>

#include <avatar/rules.hpp>
#include <common/mod_access.hpp>

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

/**
 * @file mod_access_test.cpp
 * @brief The pure lobby seam: official mods, owned rule sets, `requires_mods`
 *        chains and the reconcile that runs when a provider leaves.
 */

namespace fs = std::filesystem;
using nlohmann::json;
using uni::avatar::RuleCatalogue;
using uni::lobby::AvailableMods;
using uni::lobby::ModProvider;
using uni::lobby::Reconcile;

namespace {

/** @brief A minimal sellable item that passes every catalogue rule. */
json Item(const std::string& id, const std::vector<std::string>& mods,
          const std::vector<std::string>& requires_mods = {}) {
    return json{{"id", id},
                {"name", id},
                {"mods", mods},
                {"requires_mods", requires_mods},
                {"rarity", "rare"}};
}

ModProvider Provider(std::vector<std::string> mods) {
    return ModProvider{std::move(mods)};
}

/**
 * @brief Writes a fresh `rules/` tree under the temp folder and loads it.
 *
 * `official` is the content of `official.json`; an empty list becomes a
 * sentinel mod that no test loads, because the catalogue rejects an empty
 * official list. `items` maps a file stem to a rule-set document. Loading it
 * installs the process-wide catalogue that `AvailableMods` reads.
 */
void Load(const std::string& name, const std::vector<std::string>& official,
          const std::vector<std::pair<std::string, json>>& items) {
    const fs::path root =
        fs::temp_directory_path() / ("uni_mod_access_" + name);
    fs::remove_all(root);
    fs::create_directories(root / "rules");

    const std::vector<std::string> official_mods =
        official.empty() ? std::vector<std::string>{"official_only"} : official;
    std::ofstream(root / "rules" / "official.json", std::ios::binary)
        << json{{"mods", official_mods}}.dump();
    for (const auto& [stem, item] : items) {
        std::ofstream(root / "rules" / (stem + ".json"), std::ios::binary)
            << item.dump();
    }

    RuleCatalogue::LoadGlobal(root.string());
}

}  // namespace

TEST_CASE("available mods start from the official set") {
    Load("official", {"draw_stacking", "jump_in"}, {});

    CHECK(AvailableMods({"draw_stacking", "jump_in", "progressive"}, {})
          == std::vector<std::string>{"draw_stacking", "jump_in"});
}

TEST_CASE("an owned rule set adds its mods") {
    Load("owned", {},
         {{"party", Item("uni:rules_party", {"progressive", "draw_stacking"})}});

    CHECK(AvailableMods({"draw_stacking", "progressive"},
                        {Provider({"uni:rules_party"})})
          == std::vector<std::string>{"draw_stacking", "progressive"});
}

TEST_CASE("an unowned rule set adds nothing") {
    Load("unowned", {},
         {{"party", Item("uni:rules_party", {"progressive"})}});

    CHECK(AvailableMods({"progressive"}, {}).empty());
}

TEST_CASE("a bundle adds every mod it grants") {
    Load("bundle", {},
         {{"bundle",
           Item("uni:rules_bundle",
                {"progressive", "draw_stacking", "jump_in"})}});

    CHECK(AvailableMods({"progressive", "draw_stacking", "jump_in"},
                        {Provider({"uni:rules_bundle"})})
          == std::vector<std::string>{"draw_stacking", "jump_in",
                                      "progressive"});
}

TEST_CASE("a starter rule set is available without a provider") {
    json starter = Item("uni:rules_starter", {"progressive"});
    starter["starter"] = true;
    Load("starter", {}, {{"starter", starter}});

    CHECK(AvailableMods({"progressive"}, {})
          == std::vector<std::string>{"progressive"});
}

TEST_CASE("requires_mods that are not available keep the item out") {
    Load("requires_missing", {},
         {{"party",
           Item("uni:rules_party", {"progressive"}, {"seven_zero"})}});

    // INFO: seven_zero is loaded but no provider makes it available.
    CHECK(AvailableMods({"progressive", "seven_zero"},
                        {Provider({"uni:rules_party"})})
              .empty());
}

TEST_CASE("requires_mods satisfied by another owned item get the item in") {
    Load("chain", {},
         {{"first", Item("uni:a_first", {"progressive"}, {"draw_stacking"})},
          {"second", Item("uni:b_second", {"draw_stacking"})}});

    // INFO: uni:a_first is resolved first and only passes on a later pass,
    //       after uni:b_second grants draw_stacking.
    CHECK(AvailableMods({"draw_stacking", "progressive"},
                        {Provider({"uni:a_first", "uni:b_second"})})
          == std::vector<std::string>{"draw_stacking", "progressive"});
}

TEST_CASE("a requires_mods cycle terminates without granting mods") {
    Load("cycle", {},
         {{"a", Item("uni:a", {"alpha"}, {"beta"})},
          {"b", Item("uni:b", {"beta"}, {"alpha"})}});

    CHECK(AvailableMods({"alpha", "beta"},
                        {Provider({"uni:a", "uni:b"})})
              .empty());
}

TEST_CASE("unknown mod ids are dropped") {
    Load("unknown", {"ghost"},
         {{"party", Item("uni:rules_party", {"progressive", "phantom"})}});

    CHECK(AvailableMods({"progressive"},
                        {Provider({"uni:rules_party", "phantom"})})
          == std::vector<std::string>{"progressive"});
}

TEST_CASE("a provider can name a loaded mod directly") {
    Load("member_mod", {}, {});

    CHECK(AvailableMods({"progressive"}, {Provider({"progressive"})})
          == std::vector<std::string>{"progressive"});
}

TEST_CASE("available mods are deterministic") {
    Load("deterministic", {"jump_in"},
         {{"party", Item("uni:rules_party", {"progressive"})}});

    const std::vector<std::string> loaded{"jump_in", "progressive"};
    const std::vector<ModProvider> providers{Provider({"uni:rules_party"})};

    CHECK(AvailableMods(loaded, providers) == AvailableMods(loaded, providers));
}

TEST_CASE("reconcile keeps the active order and drops unavailable mods") {
    CHECK(Reconcile({"jump_in", "progressive", "draw_stacking"},
                    {"draw_stacking", "jump_in"})
          == std::vector<std::string>{"jump_in", "draw_stacking"});
}

TEST_CASE("reconcile drops a dependent when its provider leaves") {
    Load("reconcile_dependent", {},
         {{"provider", Item("uni:b_provider", {"draw_stacking"})},
          {"dependent", Item("uni:a_dependent", {"progressive"},
                             {"draw_stacking"})}});

    const std::vector<std::string> loaded{"draw_stacking", "progressive"};
    CHECK(AvailableMods(loaded,
                        {Provider({"uni:a_dependent", "uni:b_provider"})})
          == std::vector<std::string>{"draw_stacking", "progressive"});

    // INFO: the provider item leaves, so the dependent mod turns off.
    const std::vector<std::string> provider_gone =
        AvailableMods(loaded, {Provider({"uni:a_dependent"})});
    CHECK(provider_gone.empty());
    CHECK(Reconcile({"progressive", "draw_stacking"}, provider_gone).empty());
}
