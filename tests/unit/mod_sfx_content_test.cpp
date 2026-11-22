#include <doctest/doctest.h>

#include <match/engine/match_assembler.hpp>
#include <match/modload/mod_loader.hpp>
#include <match/view/defs_builder.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <regex>
#include <set>
#include <string>
#include <string_view>
#include <vector>

/**
 * @file mod_sfx_content_test.cpp
 * @brief Content gate for the shipped sound packs.
 *
 * The `uni` pack owns seven match cues, each with an AAC-LC `.m4a` and an Ogg
 * Opus `.ogg` take, and `mods/test` keeps its dice click and explosion in
 * explicit `uni:sounds` cues. The assertions live at the loader and `defs`
 * seams so a content edit cannot pass by changing a fixture.
 */

namespace fs = std::filesystem;
using match::modload::AssetBundleDef;
using match::modload::LoadResult;
using match::modload::LoadWarning;
using match::modload::LoadedMod;
using match::modload::ModReport;
using match::modload::ScanModsDirectory;
using match::modload::SoundChannel;
using match::modload::SoundCueDef;

namespace {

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

LoadResult LoadShippedMods() {
    const fs::path root = ProjectRoot();
    REQUIRE_MESSAGE(!root.empty(), "could not locate the project root");
    return ScanModsDirectory((root / "mods").string());
}

const LoadedMod* FindMod(const LoadResult& load, std::string_view id) {
    const auto found = std::find_if(load.mods.begin(), load.mods.end(),
                                    [&](const LoadedMod& mod) {
                                        return mod.manifest.id == id;
                                    });
    return found == load.mods.end() ? nullptr : &*found;
}

const ModReport* FindReport(const LoadResult& load, std::string_view id) {
    const auto found = std::find_if(load.reports.begin(), load.reports.end(),
                                    [&](const ModReport& report) {
                                        return report.mod_id == id;
                                    });
    return found == load.reports.end() ? nullptr : &*found;
}

const AssetBundleDef* FindBundle(const LoadedMod& mod, std::string_view id) {
    const auto found = std::find_if(mod.assets.begin(), mod.assets.end(),
                                    [&](const AssetBundleDef& bundle) {
                                        return bundle.id == id;
                                    });
    return found == mod.assets.end() ? nullptr : &*found;
}

const SoundCueDef* FindCue(const AssetBundleDef& bundle, std::string_view id) {
    const auto found = std::find_if(bundle.sounds.begin(), bundle.sounds.end(),
                                    [&](const SoundCueDef& cue) {
                                        return cue.id == id;
                                    });
    return found == bundle.sounds.end() ? nullptr : &*found;
}

bool HasWarning(const std::vector<LoadWarning>& warnings,
                std::string_view check) {
    return std::any_of(warnings.begin(), warnings.end(),
                       [&](const LoadWarning& warning) {
                           return warning.check == check;
                       });
}

std::vector<std::string> CueIds(const AssetBundleDef& bundle) {
    std::vector<std::string> ids;
    ids.reserve(bundle.sounds.size());
    for (const SoundCueDef& cue : bundle.sounds) ids.push_back(cue.id);
    return ids;
}

std::set<std::string> Codecs(const SoundCueDef& cue) {
    std::set<std::string> codecs;
    for (const auto& take : cue.takes) codecs.insert(take.codec);
    return codecs;
}

const std::set<std::string> kBothCodecs = {"aac", "opus"};

bool IsFullSha256Hex(std::string_view value) {
    static const std::regex kPattern("^[0-9a-f]{64}$");
    return std::regex_match(value.begin(), value.end(), kPattern);
}

}  // namespace

TEST_CASE("mod sfx: the uni pack lists seven cues with both codecs") {
    const LoadResult load = LoadShippedMods();
    REQUIRE_MESSAGE(load.ok(), "shipped mods failed to load");
    const LoadedMod* uni = FindMod(load, "uni");
    REQUIRE(uni != nullptr);
    REQUIRE(uni->assets.size() == 1);

    const AssetBundleDef& bundle = uni->assets.front();
    CHECK(bundle.id == "sfx");
    REQUIRE(bundle.sounds.size() == 7);
    CHECK(CueIds(bundle) == std::vector<std::string>{
                                "defeat", "draw", "play", "reverse", "skip",
                                "wild", "win"});

    long long total_audio_bytes = 0;
    for (const SoundCueDef& cue : bundle.sounds) {
        CAPTURE(cue.id);
        REQUIRE(cue.takes.size() == 2);
        CHECK(Codecs(cue) == kBothCodecs);

        long long cue_bytes = 0;
        for (const auto& take : cue.takes) {
            CAPTURE(take.path);
            CHECK(take.bytes > 0);
            CHECK(take.bytes <= 512 * 1024);
            CHECK(take.duration_ms > 0);
            CHECK(take.duration_ms <= 30'000);
            CHECK(take.rate_hz >= 8'000);
            CHECK(take.rate_hz <= 48'000);
            CHECK(take.channels >= 1);
            CHECK(take.channels <= 2);
            cue_bytes += take.bytes;
        }
        CHECK(cue_bytes <= 1024 * 1024);
        total_audio_bytes += cue_bytes;
    }
    CHECK(total_audio_bytes <= 1024 * 1024);

    const ModReport* report = FindReport(load, "uni");
    REQUIRE(report != nullptr);
    for (const LoadWarning& warning : report->warnings) {
        CAPTURE(warning.check);
        CAPTURE(warning.message);
        CHECK_MESSAGE(warning.check.rfind("asset.sound.", 0) != 0,
                      "unexpected sound warning for the uni pack");
    }
}

TEST_CASE("mod sfx: the uni pack carries the planned mix values") {
    struct Expected {
        std::string_view id;
        double gain;
        int cooldown_ms;
        int max_concurrent;
        SoundChannel channel;
        int priority;
    };
    const std::vector<Expected> expected = {
        {"play", 1.0, 0, 4, SoundChannel::kBoard, 5},
        {"draw", 1.0, 0, 4, SoundChannel::kBoard, 5},
        {"skip", 0.5, 100, 4, SoundChannel::kBoard, 5},
        {"reverse", 0.4, 200, 4, SoundChannel::kUi, 5},
        {"wild", 0.4, 300, 4, SoundChannel::kUi, 5},
        {"win", 0.5, 0, 4, SoundChannel::kUi, 5},
        {"defeat", 0.12, 0, 4, SoundChannel::kUi, 5},
    };

    const LoadResult load = LoadShippedMods();
    REQUIRE_MESSAGE(load.ok(), "shipped mods failed to load");
    const LoadedMod* uni = FindMod(load, "uni");
    REQUIRE(uni != nullptr);
    REQUIRE(uni->assets.size() == 1);

    for (const Expected& want : expected) {
        CAPTURE(want.id);
        const SoundCueDef* cue = FindCue(uni->assets.front(), want.id);
        REQUIRE(cue != nullptr);
        CHECK(cue->gain == doctest::Approx(want.gain));
        CHECK(cue->cooldown_ms == want.cooldown_ms);
        CHECK(cue->max_concurrent == want.max_concurrent);
        CHECK(cue->channel == want.channel);
        CHECK(cue->priority == want.priority);
        CHECK(cue->pitch_min == doctest::Approx(1.0));
        CHECK(cue->pitch_max == doctest::Approx(1.0));
    }
}

TEST_CASE("mod sfx: the test mod's roll and boom cues resolve to both codecs") {
    const LoadResult load = LoadShippedMods();
    REQUIRE_MESSAGE(load.ok(), "shipped mods failed to load");
    const LoadedMod* test_mod = FindMod(load, "test");
    REQUIRE(test_mod != nullptr);
    const AssetBundleDef* bundle = FindBundle(*test_mod, "sfx");
    REQUIRE(bundle != nullptr);

    for (const std::string_view cue_id : {"roll", "boom"}) {
        CAPTURE(cue_id);
        const SoundCueDef* cue = FindCue(*bundle, cue_id);
        REQUIRE(cue != nullptr);
        CHECK_FALSE(cue->from_slot);
        REQUIRE(cue->takes.size() == 2);
        CHECK(Codecs(*cue) == kBothCodecs);
        for (const auto& take : cue->takes) {
            CAPTURE(take.path);
            CHECK(take.bytes > 0);
            CHECK(take.duration_ms > 0);
        }
    }

    const ModReport* report = FindReport(load, "test");
    REQUIRE(report != nullptr);
    CHECK_FALSE(HasWarning(report->warnings, "asset.sound.slot_form"));
    CHECK_FALSE(HasWarning(report->warnings, "asset.sound.silent"));
    CHECK_FALSE(HasWarning(report->warnings, "asset.sound.cover"));
}

TEST_CASE("mod sfx: defs publishes the seven uni cue ids with full hashes") {
    const LoadResult load = LoadShippedMods();
    REQUIRE_MESSAGE(load.ok(), "shipped mods failed to load");
    const LoadedMod* uni = FindMod(load, "uni");
    REQUIRE(uni != nullptr);
    REQUIRE(uni->assets.size() == 1);

    auto content = std::make_shared<match::engine::AssemblyContent>();
    for (const LoadedMod& mod : load.mods) {
        content->mods.push_back({mod.manifest.id, mod.manifest.version});
        content->kinds_by_mod.emplace_back();
    }
    match::engine::MatchRegistries registries;
    registries.content = std::move(content);

    const nlohmann::json defs =
        match::view::DefsBuilder::Build(registries, load.mods);
    const nlohmann::json* listing = nullptr;
    for (const nlohmann::json& mod : defs["mods"]) {
        if (mod.value("id", "") == "uni") listing = &mod;
    }
    REQUIRE(listing != nullptr);
    REQUIRE(listing->contains("sounds"));
    const nlohmann::json& sounds = (*listing)["sounds"];
    REQUIRE(sounds.size() == 7);

    std::set<std::string> ids;
    for (const nlohmann::json& sound : sounds) {
        const std::string id = sound.value("id", "");
        CAPTURE(id);
        ids.insert(id);
        REQUIRE(sound.contains("takes"));
        REQUIRE(sound["takes"].size() == 2);
        for (const nlohmann::json& take : sound["takes"]) {
            CAPTURE(take.value("hash", ""));
            CHECK(IsFullSha256Hex(take.value("hash", "")));
            CHECK(take.value("url", "").rfind(
                      "/assets/uni/sfx/sound/low/", 0)
                  == 0);
            CHECK(take.value("bytes", 0) > 0);
            CHECK(take.value("duration_ms", 0) > 0);
        }
    }
    CHECK(ids == std::set<std::string>{"uni:play", "uni:draw", "uni:skip",
                                       "uni:reverse", "uni:wild", "uni:win",
                                       "uni:defeat"});
}
