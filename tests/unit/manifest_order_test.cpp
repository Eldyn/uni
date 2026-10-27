#include <doctest/doctest.h>

#include <match/modload/mod_loader.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include <unistd.h>

/**
 * @file manifest_order_test.cpp
 * @brief Mod load order: topological by `requires`, then manifest id (§5.14).
 *
 * The verifier still owns cycle and unsatisfied-requirement diagnostics; the
 * loader must only produce a deterministic order and never hang on a bad set.
 */

namespace fs = std::filesystem;
using match::modload::LoadResult;
using match::modload::ScanModsDirectory;
using match::modload::TopologicalModOrder;

namespace {

struct TempModsRoot {
    fs::path root;

    TempModsRoot() {
        static int counter = 0;
        root = fs::temp_directory_path()
             / ("uni_manifest_order_test_" + std::to_string(::getpid()) + "_"
                + std::to_string(counter++));
        fs::remove_all(root);
        fs::create_directories(root);
    }

    ~TempModsRoot() { fs::remove_all(root); }

    void WriteManifest(const std::string& folder, const std::string& id,
                       const std::vector<std::string>& required_mods = {}) const {
        nlohmann::json body = {
            {"identifier", id}, {"name", id}, {"version", "1.0.0"}};
        if (!required_mods.empty()) {
            nlohmann::json list = nlohmann::json::array();
            for (const std::string& required : required_mods) {
                list.push_back(
                    nlohmann::json{{"mod", required}, {"version", "1.x"}});
            }
            body["requires"] = std::move(list);
        }
        nlohmann::json manifest = {{"format_version", "1.0.0"},
                                   {"mod", std::move(body)}};
        const fs::path dir = root / folder;
        fs::create_directories(dir);
        std::ofstream out(dir / "mod.json");
        out << manifest.dump();
    }
};

std::vector<std::string> Order(
    const std::map<std::string, std::vector<std::string>>& required_mods) {
    return TopologicalModOrder(required_mods);
}

}  // namespace

TEST_CASE("manifest order: a requires chain comes before its dependants") {
    // INFO: id order alone would emit charlie, mike, zulu; the chain must win.
    const std::vector<std::string> order =
        Order({{"charlie", {"zulu"}},
               {"zulu", {"mike"}},
               {"mike", {}}});
    CHECK(order == std::vector<std::string>{"mike", "zulu", "charlie"});
}

TEST_CASE("manifest order: unrelated mods keep manifest-id order") {
    const std::vector<std::string> order =
        Order({{"zulu", {}}, {"alpha", {}}, {"mike", {}}});
    CHECK(order == std::vector<std::string>{"alpha", "mike", "zulu"});
}

TEST_CASE("manifest order: a satisfied requirement only reorders its chain") {
    const std::vector<std::string> order =
        Order({{"bravo", {"zulu"}}, {"zulu", {}}, {"aa", {}}});
    CHECK(order == std::vector<std::string>{"aa", "zulu", "bravo"});
}

TEST_CASE("manifest order: an inactive requirement is ignored") {
    const std::vector<std::string> order =
        Order({{"bravo", {"not_loaded"}}, {"alpha", {}}});
    CHECK(order == std::vector<std::string>{"alpha", "bravo"});
}

TEST_CASE("manifest order: a cycle falls back to id order without hanging") {
    const std::vector<std::string> order =
        Order({{"bravo", {"alpha"}}, {"alpha", {"bravo"}}});
    CHECK(order == std::vector<std::string>{"alpha", "bravo"});
}

TEST_CASE("manifest order: the loader returns the topological order") {
    TempModsRoot tmp;
    // INFO: folder order is irrelevant; the manifest graph decides.
    tmp.WriteManifest("alpha", "alpha", {"zulu"});
    tmp.WriteManifest("bravo", "bravo");
    tmp.WriteManifest("delta", "delta");
    tmp.WriteManifest("zulu", "zulu");

    const LoadResult result = ScanModsDirectory(tmp.root.string());
    REQUIRE(result.ok());
    REQUIRE(result.mods.size() == 4);
    // INFO: not alpha, bravo, delta, zulu (id order): alpha waits for zulu.
    CHECK(result.mods[0].manifest.id == "bravo");
    CHECK(result.mods[1].manifest.id == "delta");
    CHECK(result.mods[2].manifest.id == "zulu");
    CHECK(result.mods[3].manifest.id == "alpha");
}
