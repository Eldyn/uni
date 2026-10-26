#include <doctest/doctest.h>
#include <match/modload/asset_index.hpp>
#include <match/modload/mod_loader.hpp>

#include <filesystem>
#include <fstream>
#include <string>

#include <unistd.h>

#include "audio_fixtures.hpp"

namespace fs = std::filesystem;
using namespace match::modload;

namespace {

/** INFO: scratch mods root, removed by the destructor. */
struct TempRoot {
    fs::path root;

    TempRoot() {
        static int counter = 0;
        root = fs::temp_directory_path()
             / ("uni_asset_index_test_" + std::to_string(::getpid()) + "_"
                + std::to_string(counter++));
        fs::remove_all(root);
        fs::create_directories(root);
    }

    ~TempRoot() { fs::remove_all(root); }

    void Write(const std::string& folder,
               const std::string& name,
               const std::string& contents) const {
        fs::path file = root / folder / name;
        fs::create_directories(file.parent_path());
        std::ofstream out(file);
        out << contents;
    }

    void WriteBytes(const std::string& folder,
                    const std::string& name,
                    const test_audio::Bytes& bytes) const {
        fs::path file = root / folder / name;
        fs::create_directories(file.parent_path());
        std::ofstream out(file, std::ios::binary);
        out.write(reinterpret_cast<const char*>(bytes.data()),
                  static_cast<std::streamsize>(bytes.size()));
    }
};

void WriteImageMod(TempRoot& tmp, const std::string& bundle) {
    tmp.Write("artmod", "mod.json",
              R"({"format_version":"1.0.0","mod":{"identifier":"artmod","name":"A","version":"1.0.0"}})");
    tmp.Write("artmod", "kinds/bomb.json",
              R"({ "format_version": "1.0.0", "kind": { "identifier": "artmod:bomb",
                   "face": { "kind": "image", "art": "bomb" } } })");
    tmp.Write("artmod", "assets/bomb/index.json", bundle);
}

}  // namespace

TEST_CASE("asset index: resolves a variant by id tuple and hash") {
    TempRoot tmp;
    WriteImageMod(tmp,
                  R"({ "id": "bomb", "card": "bomb",
                       "slots": { "art": [ { "tier": "high", "file": "art.png" } ] } })");
    tmp.Write("artmod", "assets/bomb/art.png", "PNGDATA");

    LoadResult loaded = ScanModsDirectory(tmp.root.string());
    REQUIRE(loaded.ok());
    AssetIndex index = AssetIndex::Build(loaded);
    REQUIRE(index.entries().size() == 1);

    const std::string hash = ShortContentHash("PNGDATA");
    CHECK(index.entries()[0].hash == hash);
    CHECK(index.entries()[0].full_hash.size() == 64);
    CHECK(index.entries()[0].full_hash.substr(0, 16) == hash);
    CHECK(index.entries()[0].content_type == "image/png");
    CHECK(index.entries()[0].tier == AssetTier::kHigh);

    const AssetEntry* entry = index.Resolve("artmod", "bomb", "art", "high", hash);
    REQUIRE(entry != nullptr);
    CHECK(entry->slot == "art");
    CHECK(entry->size == 7);

    // Unknown tier, stale hash and traversal-shaped ids all miss.
    CHECK(index.Resolve("artmod", "bomb", "art", "low", hash) == nullptr);
    CHECK(index.Resolve("artmod", "bomb", "art", "high", "deadbeef") == nullptr);
    CHECK(index.Resolve("../etc", "bomb", "art", "high", hash) == nullptr);
    CHECK(index.Resolve("artmod", "../bomb", "art", "high", hash) == nullptr);
    CHECK(index.Resolve("artmod", "bomb", "../art", "high", hash) == nullptr);

    CHECK(AssetIndex::Url("artmod", "bomb", "art", AssetTier::kHigh, hash)
          == "/assets/artmod/bomb/art/high/" + hash);
}

TEST_CASE("asset index: variants are ordered richest tier first") {
    TempRoot tmp;
    WriteImageMod(tmp,
                  R"({ "id": "bomb", "card": "bomb",
                       "slots": { "art": [
                         { "tier": "low", "file": "art.png" },
                         { "tier": "high", "file": "art@2x.png" } ] } })");
    tmp.Write("artmod", "assets/bomb/art.png", "LOW");
    tmp.Write("artmod", "assets/bomb/art@2x.png", "HIGH");

    LoadResult loaded = ScanModsDirectory(tmp.root.string());
    REQUIRE(loaded.ok());
    AssetIndex index = AssetIndex::Build(loaded);

    std::vector<const AssetEntry*> variants =
        index.Variants("artmod", "bomb", "art");
    REQUIRE(variants.size() == 2);
    CHECK(variants[0]->tier == AssetTier::kHigh);
    CHECK(variants[1]->tier == AssetTier::kLow);
    CHECK(variants[0]->hash != variants[1]->hash);
}

TEST_CASE("asset index: content types follow the allowlist") {
    CHECK(AssetContentType("a.png") == "image/png");
    CHECK(AssetContentType("a.webp") == "image/webp");
    CHECK(AssetContentType("a.jpg") == "image/jpeg");
    CHECK(AssetContentType("a.gif") == "image/gif");
    CHECK(AssetContentType("a.json") == "application/json");
    CHECK(AssetContentType("a.m4a") == "audio/mp4");
    CHECK(AssetContentType("a.ogg") == "audio/ogg");
    CHECK(AssetContentType("a.bmp").empty());
    CHECK(AssetContentType("a").empty());
}

TEST_CASE("asset index: a cue take is indexed under sound/low") {
    TempRoot tmp;
    tmp.Write("sfxmod", "mod.json",
              R"({"format_version":"1.0.0","mod":{"identifier":"sfxmod","name":"S","version":"1.0.0"}})");
    tmp.Write("sfxmod", "assets/sfx/index.json",
              R"({ "id": "sfx", "slots": {},
                   "uni:sounds": { "format_version": "1.0.0",
                     "cues": { "apple": {
                       "takes": [ { "src": "apple.m4a" }, { "src": "apple.ogg" } ] } } } })");
    tmp.WriteBytes("sfxmod/assets/sfx", "apple.m4a", test_audio::AacFile());
    tmp.WriteBytes("sfxmod/assets/sfx", "apple.ogg", test_audio::OpusFile());

    LoadResult loaded = ScanModsDirectory(tmp.root.string());
    REQUIRE(loaded.ok());
    AssetIndex index = AssetIndex::Build(loaded);
    REQUIRE(index.entries().size() == 2);

    for (const AssetEntry& entry : index.entries()) {
        CHECK(entry.slot == "sound");
        CHECK(entry.tier == AssetTier::kLow);
        CHECK(entry.sound_cue == "apple");
        CHECK(entry.full_hash.size() == 64);
        CHECK(entry.hash == entry.full_hash.substr(0, 16));
        CHECK(entry.content_type == (entry.codec == "aac" ? "audio/mp4"
                                                          : "audio/ogg"));
    }
    const std::string url = AssetIndex::Url(
        "sfxmod", "sfx", "sound", AssetTier::kLow, index.entries()[0].hash);
    CHECK(url == "/assets/sfxmod/sfx/sound/low/" + index.entries()[0].hash);
    CHECK(index.Resolve("sfxmod", "sfx", "sound", "low",
                        index.entries()[0].hash)
          != nullptr);
}

TEST_CASE("asset index: hashes are stable and short") {
    CHECK(ShortContentHash("PNGDATA") == ShortContentHash("PNGDATA"));
    CHECK(ShortContentHash("a") != ShortContentHash("b"));
    CHECK(ShortContentHash("PNGDATA").size() == 16);
}
