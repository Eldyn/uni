#include <doctest/doctest.h>

#include <workshop/bundle.hpp>

#include <common/base64.hpp>

#include <nlohmann/json.hpp>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using nlohmann::json;

namespace {

const char* kManifest =
    R"({"format_version":"1.0.0","mod":{"identifier":"mod","name":"Mod","version":"1.0.0"}})";

std::string Body(const std::string& mod_id,
                 const std::map<std::string, std::string>& files) {
    json document = {{"format_version", "1.0.0"},
                     {"mod_id", mod_id},
                     {"version", "1.0.0"},
                     {"files", json::object()}};
    for (const auto& [path, bytes] : files) {
        const std::vector<std::uint8_t> raw(bytes.begin(), bytes.end());
        document["files"][path] = Base64::Encode(raw);
    }
    return document.dump();
}

std::map<std::string, std::string> Files() {
    return {{"mod.json", kManifest}, {"kinds/x.json", R"({"format_version":"1.0.0"})"}};
}

class ScratchDirectory {
public:
    explicit ScratchDirectory(const std::string& name) {
        static std::size_t counter = 0;
        path_ = fs::temp_directory_path() /
                ("uni_workshop_bundle_" + name + "_" + std::to_string(++counter));
        std::error_code error;
        fs::remove_all(path_, error);
        fs::create_directories(path_);
    }
    ~ScratchDirectory() {
        std::error_code error;
        fs::remove_all(path_, error);
    }
    ScratchDirectory(const ScratchDirectory&) = delete;
    ScratchDirectory& operator=(const ScratchDirectory&) = delete;
    const fs::path& path() const { return path_; }

private:
    fs::path path_;
};

}  // namespace

TEST_CASE("workshop bundle: a valid bundle parses and extracts") {
    const std::string body = Body("author:mod", Files());
    const auto parsed = workshop::ParseBundle(body);
    REQUIRE(parsed.has_value());
    CHECK(parsed->mod_id == "author:mod");
    CHECK(parsed->files.size() == 2);
    CHECK(workshop::BundleHash(body).size() == 64);

    ScratchDirectory scratch("valid");
    const fs::path root = scratch.path() / "stage";
    REQUIRE(workshop::ExtractBundle(*parsed, root).has_value());
    CHECK(fs::exists(root / "mod.json"));
    CHECK(fs::exists(root / "kinds" / "x.json"));
}

TEST_CASE("workshop bundle: mod.json is required and must match mod_id") {
    auto files = Files();
    files.erase("mod.json");
    CHECK_FALSE(workshop::ParseBundle(Body("author:mod", files)).has_value());

    // The namespace may change; the local id must still match the manifest.
    CHECK(workshop::ParseBundle(Body("other:mod", Files())).has_value());
    auto mismatch = Files();
    CHECK_FALSE(workshop::ParseBundle(Body("author:other", mismatch)).has_value());

    // A namespaced manifest id is not a loader id.
    auto namespaced = Files();
    namespaced["mod.json"] =
        R"({"mod":{"identifier":"author:mod"}})";
    CHECK_FALSE(workshop::ParseBundle(Body("author:mod", namespaced)).has_value());
}

TEST_CASE("workshop bundle: unsafe paths are rejected") {
    const std::vector<std::string> paths = {
        "/abs.json", "../up.json", "a\\b.json", "a//b.json",
        "a/./b.json", "a/../b.json", "a/b/c/d/e/f/g/h/i.json", "bad name.json"};
    for (const std::string& path : paths) {
        CAPTURE(path);
        auto files = Files();
        files[path] = "x";
        CHECK_FALSE(workshop::ParseBundle(Body("author:mod", files)).has_value());
    }
}

TEST_CASE("workshop bundle: bad base64 is rejected") {
    json document = json::parse(Body("author:mod", Files()));
    document["files"]["bad.txt"] = "not base64";
    CHECK_FALSE(workshop::ParseBundle(document.dump()).has_value());
}

TEST_CASE("workshop bundle: caps are enforced") {
    auto too_many = Files();
    for (int i = 0; i < 512; ++i) too_many["f" + std::to_string(i) + ".json"] = "x";
    CHECK_FALSE(workshop::ParseBundle(Body("author:mod", too_many)).has_value());

    auto too_big = Files();
    too_big["big.bin"] = std::string(workshop::kMaxBundleFileBytes + 1, 'a');
    CHECK_FALSE(workshop::ParseBundle(Body("author:mod", too_big)).has_value());
}

TEST_CASE("workshop bundle: a dot version is rejected") {
    for (const std::string version : {".", "..", ".1"}) {
        CAPTURE(version);
        json document = json::parse(Body("author:mod", Files()));
        document["version"] = version;
        CHECK_FALSE(workshop::ParseBundle(document.dump()).has_value());
    }
}

TEST_CASE("workshop bundle: extraction rejects a symlink escape") {
    ScratchDirectory scratch("symlink");
    const fs::path outside = scratch.path() / "outside";
    fs::create_directories(outside);
    const fs::path root = scratch.path() / "stage";
    fs::create_directories(root);
    fs::create_symlink(outside, root / "link");

    workshop::Bundle bundle;
    bundle.mod_id = "author:mod";
    bundle.version = "1.0.0";
    bundle.files.push_back({"link/escape.json", "x"});
    CHECK_FALSE(workshop::ExtractBundle(bundle, root).has_value());
    CHECK_FALSE(fs::exists(outside / "escape.json"));
}
