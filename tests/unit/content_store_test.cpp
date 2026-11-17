#include <doctest/doctest.h>

#include <common/crypto_hash.hpp>
#include <content/content_store.hpp>

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

/**
 * @file content_store_test.cpp
 * @brief `ContentStore`: staging, activation, rollback and assets on disk.
 */

namespace fs = std::filesystem;
using nlohmann::json;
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

json RepoBundle() {
    json bundle = uni::content::BuildBundleFromDirectory(
        (ProjectRoot() / "avatar" / "catalogue").string(), 1);
    bundle.erase("content_version");
    return bundle;
}

std::string PngBytes(char filler) {
    return std::string("\x89PNG\r\n\x1a\n", 8) + std::string(32, filler);
}

/** @brief A fresh store folder, removed again when the test ends. */
struct TempStore {
    fs::path root;
    explicit TempStore(const std::string& name)
        : root(fs::temp_directory_path() / ("uni_content_store_" + name)) {
        fs::remove_all(root);
    }
    ~TempStore() {
        std::error_code error;
        fs::remove_all(root, error);
    }
};

}  // namespace

TEST_CASE("content store: staging numbers versions from one") {
    TempStore temp("stage");
    ContentStore store(temp.root);

    CHECK(store.Stage(RepoBundle()) == 1);
    CHECK(store.Stage(RepoBundle()) == 2);
    const auto versions = store.List();
    REQUIRE(versions.size() == 2);
    CHECK(versions[0].version == 1);
    CHECK_FALSE(versions[0].active);
    CHECK(fs::exists(temp.root / "versions" / "2" / "bundle.json"));
    CHECK(fs::exists(temp.root / "versions" / "2" / "manifest.json"));
}

TEST_CASE("content store: an invalid bundle writes nothing") {
    TempStore temp("invalid");
    ContentStore store(temp.root);
    json bundle = RepoBundle();
    bundle["catalogue"]["curation"]["hero"].push_back("uni:nope");

    CHECK_THROWS_AS(store.Stage(bundle), std::runtime_error);
    CHECK(store.List().empty());
    CHECK_FALSE(fs::exists(temp.root / "versions" / "1"));
}

TEST_CASE("content store: a wrong claimed content_version is rejected") {
    TempStore temp("claimed");
    ContentStore store(temp.root);
    json bundle = RepoBundle();

    bundle["content_version"] = 9;
    CHECK_THROWS_AS(store.Stage(bundle), std::runtime_error);
    bundle["content_version"] = 1;
    CHECK(store.Stage(bundle) == 1);
}

TEST_CASE("content store: a content asset must be stored before staging") {
    TempStore temp("assets");
    ContentStore store(temp.root);
    const std::string png = PngBytes('x');
    const std::string sha256 = Sha256Hex(png);
    json bundle = RepoBundle();
    bundle["catalogue"]["items"][0]["asset"]["path"] = "content:" + sha256;

    CHECK_THROWS_AS(store.Stage(bundle), std::runtime_error);
    CHECK(store.PutAsset(png) == sha256);
    CHECK(store.HasAsset(sha256));
    CHECK(store.Stage(bundle) == 1);
}

TEST_CASE("content store: PutAsset is idempotent and checks the PNG signature") {
    TempStore temp("put");
    ContentStore store(temp.root);
    const std::string png = PngBytes('y');

    const std::string first = store.PutAsset(png);
    CHECK(store.PutAsset(png) == first);
    CHECK(fs::file_size(store.AssetPath(first)) == png.size());
    CHECK_THROWS_AS(store.PutAsset("not a png at all"), std::runtime_error);
    CHECK_THROWS_AS(store.PutAsset(""), std::runtime_error);
    CHECK_THROWS_AS(
        store.PutAsset(PngBytes('z') + std::string(uni::content::kMaxAssetBytes, 'z')),
        std::runtime_error);
    CHECK_FALSE(store.HasAsset("../../etc/passwd"));
    CHECK_THROWS_AS(store.AssetPath("../x"), std::runtime_error);
}

TEST_CASE("content store: activate, rollback and the pointers") {
    TempStore temp("activate");
    ContentStore store(temp.root);
    REQUIRE(store.Stage(RepoBundle()) == 1);
    REQUIRE(store.Stage(RepoBundle()) == 2);

    CHECK_FALSE(store.Active().has_value());
    CHECK_THROWS_AS(store.Rollback(), std::runtime_error);
    CHECK_THROWS_AS(store.Activate(7), std::runtime_error);

    store.Activate(1);
    store.Activate(2);
    CHECK(store.Active() == 2);
    CHECK(store.Rollback() == 1);
    CHECK(store.Active() == 1);
    CHECK(store.Rollback() == 2);

    store.MarkLastGood(1);
    CHECK(store.LastGood() == 1);
    const auto versions = store.List();
    CHECK(versions[0].last_good);
    CHECK(versions[1].active);
}

TEST_CASE("content store: Activate re-validates a damaged version") {
    TempStore temp("damaged");
    ContentStore store(temp.root);
    REQUIRE(store.Stage(RepoBundle()) == 1);
    std::ofstream(temp.root / "versions" / "1" / "bundle.json", std::ios::trunc)
        << "{broken";

    CHECK_THROWS_AS(store.Activate(1), std::runtime_error);
    CHECK_FALSE(store.Active().has_value());
}

TEST_CASE("content store: ValidateBundleFile reports the failure text") {
    TempStore temp("dryrun");
    fs::create_directories(temp.root);
    const fs::path file = temp.root / "bundle.json";

    json good = RepoBundle();
    good["content_version"] = 1;
    std::ofstream(file, std::ios::trunc) << good.dump();
    CHECK(uni::content::ValidateBundleFile(file, temp.root).empty());

    good["catalogue"]["curation"]["hero"].push_back("uni:nope");
    std::ofstream(file, std::ios::trunc) << good.dump();
    CHECK_FALSE(uni::content::ValidateBundleFile(file, temp.root).empty());
    CHECK_FALSE(uni::content::ValidateBundleFile(temp.root / "missing.json", temp.root).empty());
}
