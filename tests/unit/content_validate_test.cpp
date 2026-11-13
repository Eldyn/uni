#include <doctest/doctest.h>

#include <content/content_validate.hpp>

#include <nlohmann/json.hpp>

#include <filesystem>
#include <stdexcept>
#include <string>

/**
 * @file content_validate_test.cpp
 * @brief `ValidateBundle`: the C++ gate a published content bundle must pass.
 */

namespace fs = std::filesystem;
using nlohmann::json;
using uni::content::ValidateBundle;

namespace {

const std::string kSha(64, 'a');
const std::string kOtherSha(64, 'b');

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

json RepoBundle() {
    return uni::content::BuildBundleFromDirectory(
        (ProjectRoot() / "avatar" / "catalogue").string(), 3);
}

bool NoAssets(const std::string&) { return false; }

bool OnlyKnownAsset(const std::string& sha256) { return sha256 == kSha; }

json& FirstItem(json& bundle) { return bundle["catalogue"]["items"][0]; }

}  // namespace

TEST_CASE("content bundle: the repo catalogue is a valid bundle") {
    const auto validated = ValidateBundle(RepoBundle(), NoAssets);
    CHECK(validated.content_version == 3);
    CHECK(validated.catalogue.FindItem("uni:eyes_wide") != nullptr);
    CHECK(validated.rules.Find("uni:rules_rebound") != nullptr);
}

TEST_CASE("content bundle: a rule-set hero is accepted, an unknown hero is not") {
    json bundle = RepoBundle();
    bundle["catalogue"]["curation"]["hero"].push_back("uni:rules_rebound");
    CHECK_NOTHROW(ValidateBundle(bundle, NoAssets));

    bundle["catalogue"]["curation"]["hero"].push_back("uni:nope");
    CHECK_THROWS_AS(ValidateBundle(bundle, NoAssets), std::runtime_error);
}

TEST_CASE("content bundle: a row may only name items") {
    json bundle = RepoBundle();
    bundle["catalogue"]["curation"]["rows"][0]["itemIds"].push_back("uni:rules_rebound");
    CHECK_THROWS_AS(ValidateBundle(bundle, NoAssets), std::runtime_error);
}

TEST_CASE("content bundle: content assets must exist in the store") {
    json bundle = RepoBundle();
    FirstItem(bundle)["asset"]["path"] = "content:" + kSha;

    CHECK_NOTHROW(ValidateBundle(bundle, OnlyKnownAsset));
    CHECK_THROWS_AS(ValidateBundle(bundle, NoAssets), std::runtime_error);

    FirstItem(bundle)["asset"]["path"] = "content:" + kOtherSha;
    CHECK_THROWS_AS(ValidateBundle(bundle, OnlyKnownAsset), std::runtime_error);

    FirstItem(bundle)["asset"]["path"] = "content:ABC";
    CHECK_THROWS_AS(ValidateBundle(bundle, OnlyKnownAsset), std::runtime_error);
}

TEST_CASE("content bundle: mask references are checked too") {
    json bundle = RepoBundle();
    FirstItem(bundle)["asset"]["masks"] = json::array({"content:" + kOtherSha});
    CHECK_THROWS_AS(ValidateBundle(bundle, OnlyKnownAsset), std::runtime_error);
}

TEST_CASE("content bundle: card face references are checked too") {
    json bundle = RepoBundle();
    json* card_face = nullptr;
    for (json& item : bundle["catalogue"]["items"]) {
        if (item["slot"] == "card_face") card_face = &item;
    }
    REQUIRE(card_face != nullptr);

    (*card_face)["asset"]["faces"] = {{"skip", "content:" + kSha}};
    CHECK_NOTHROW(ValidateBundle(bundle, OnlyKnownAsset));

    (*card_face)["asset"]["faces"] = {{"skip", "content:" + kOtherSha}};
    CHECK_THROWS_AS(ValidateBundle(bundle, OnlyKnownAsset), std::runtime_error);
}

TEST_CASE("content bundle: rejects a bad envelope") {
    SUBCASE("no content_version") {
        json bundle = RepoBundle();
        bundle.erase("content_version");
        CHECK_THROWS_AS(ValidateBundle(bundle, NoAssets), std::runtime_error);
    }
    SUBCASE("a zero content_version") {
        json bundle = RepoBundle();
        bundle["content_version"] = 0;
        CHECK_THROWS_AS(ValidateBundle(bundle, NoAssets), std::runtime_error);
    }
    SUBCASE("no rules") {
        json bundle = RepoBundle();
        bundle.erase("rules");
        CHECK_THROWS_AS(ValidateBundle(bundle, NoAssets), std::runtime_error);
    }
    SUBCASE("an invalid rule set") {
        json bundle = RepoBundle();
        bundle["rules"]["items"][0]["price"] = -5;
        CHECK_THROWS_AS(ValidateBundle(bundle, NoAssets), std::runtime_error);
    }
    SUBCASE("an invalid catalogue item") {
        json bundle = RepoBundle();
        FirstItem(bundle)["rarity"] = "mythic";
        CHECK_THROWS_AS(ValidateBundle(bundle, NoAssets), std::runtime_error);
    }
    SUBCASE("not an object") {
        CHECK_THROWS_AS(ValidateBundle(json::array(), NoAssets), std::runtime_error);
    }
}

TEST_CASE("content bundle: IsSha256Hex wants 64 lowercase hex characters") {
    CHECK(uni::content::IsSha256Hex(kSha));
    CHECK_FALSE(uni::content::IsSha256Hex(std::string(63, 'a')));
    CHECK_FALSE(uni::content::IsSha256Hex(std::string(64, 'A')));
    CHECK_FALSE(uni::content::IsSha256Hex(std::string(64, 'g')));
}
