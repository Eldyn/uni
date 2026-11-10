#include <doctest/doctest.h>

#include <avatar/catalogue.hpp>
#include <avatar/rules.hpp>
#include <content/content_boot.hpp>
#include <content/content_store.hpp>

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <string>

/**
 * @file content_boot_test.cpp
 * @brief The boot chain: active, then last_good, then the repo tree.
 */

namespace fs = std::filesystem;
using nlohmann::json;
using uni::avatar::Catalogue;
using uni::avatar::RuleCatalogue;
using uni::content::ContentStore;

namespace {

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

std::string RepoDir() { return (ProjectRoot() / "avatar" / "catalogue").string(); }

/** @brief A bundle whose first rule set is renamed, so versions differ. */
json BundleWithPrice(int rebound_price) {
    json bundle = uni::content::BuildBundleFromDirectory(RepoDir(), 1);
    bundle.erase("content_version");
    for (json& rule : bundle["rules"]["items"]) {
        if (rule["id"] == "uni:rules_rebound") rule["price"] = rebound_price;
    }
    return bundle;
}

void Corrupt(const fs::path& store_root, int version) {
    std::ofstream(store_root / "versions" / std::to_string(version) / "bundle.json",
                  std::ios::trunc)
        << "{broken";
}

struct BootFixture {
    fs::path root;
    explicit BootFixture(const std::string& name)
        : root(fs::temp_directory_path() / ("uni_content_boot_" + name)) {
        fs::remove_all(root);
    }
    ~BootFixture() {
        std::error_code error;
        fs::remove_all(root, error);
        /* INFO: put the shipped catalogues back for tests that run later. */
        Catalogue::LoadGlobal(RepoDir());
        RuleCatalogue::LoadGlobal(RepoDir());
    }
};

int ReboundPrice() {
    return *RuleCatalogue::Instance().PriceOf("uni:rules_rebound");
}

}  // namespace

TEST_CASE("content boot: no store falls back to the repo tree") {
    BootFixture fixture("repo");
    uni::content::LoadActiveOrFallback(fixture.root.string(), RepoDir());

    CHECK(uni::content::Live().source == "repo");
    CHECK(uni::content::Live().content_version == 0);
    CHECK(Catalogue::Instance().FindItem("uni:eyes_wide") != nullptr);
}

TEST_CASE("content boot: the active version is served and becomes last_good") {
    BootFixture fixture("active");
    ContentStore store(fixture.root);
    REQUIRE(store.Stage(BundleWithPrice(111)) == 1);
    store.Activate(1);
    CHECK_FALSE(store.LastGood().has_value());

    uni::content::LoadActiveOrFallback(fixture.root.string(), RepoDir());

    CHECK(uni::content::Live().source == "active");
    CHECK(uni::content::Live().content_version == 1);
    CHECK(ReboundPrice() == 111);
    CHECK(store.LastGood() == 1);
    CHECK(uni::content::Live().etag.starts_with("\"cv-1-"));
}

TEST_CASE("content boot: a corrupt active falls back to last_good") {
    BootFixture fixture("lastgood");
    ContentStore store(fixture.root);
    REQUIRE(store.Stage(BundleWithPrice(111)) == 1);
    REQUIRE(store.Stage(BundleWithPrice(222)) == 2);
    store.Activate(1);
    store.MarkLastGood(1);
    store.Activate(2);
    Corrupt(fixture.root, 2);

    uni::content::LoadActiveOrFallback(fixture.root.string(), RepoDir());

    CHECK(uni::content::Live().source == "last_good");
    CHECK(uni::content::Live().content_version == 1);
    CHECK(ReboundPrice() == 111);
    CHECK(store.LastGood() == 1);
}

TEST_CASE("content boot: with both stored versions corrupt the repo tree serves") {
    BootFixture fixture("allbad");
    ContentStore store(fixture.root);
    REQUIRE(store.Stage(BundleWithPrice(111)) == 1);
    REQUIRE(store.Stage(BundleWithPrice(222)) == 2);
    store.Activate(1);
    store.MarkLastGood(1);
    store.Activate(2);
    Corrupt(fixture.root, 1);
    Corrupt(fixture.root, 2);

    uni::content::LoadActiveOrFallback(fixture.root.string(), RepoDir());

    CHECK(uni::content::Live().source == "repo");
    CHECK(store.LastGood() == 1);
}

TEST_CASE("content boot: a broken repo tree with no store aborts the boot") {
    BootFixture fixture("norepo");
    CHECK_THROWS_AS(uni::content::LoadActiveOrFallback(
                        fixture.root.string(), (fixture.root / "missing").string()),
                    std::runtime_error);
}
