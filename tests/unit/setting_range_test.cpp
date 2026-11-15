#include <doctest/doctest.h>

#include <match/modload/mod_loader.hpp>
#include <match/modload/setting_range.hpp>

#include <filesystem>
#include <string>

namespace {

using match::modload::SettingDecl;

SettingDecl IntSetting(nlohmann::json range) {
    SettingDecl decl;
    decl.id = "starting_cards";
    decl.type = "int";
    decl.default_value = 7;
    decl.range = std::move(range);
    return decl;
}

std::filesystem::path ProjectRoot() {
    std::filesystem::path path(__FILE__);
    while (!path.empty() && !std::filesystem::exists(path / "mods")) {
        path = path.parent_path();
    }
    return path;
}

}  // namespace

TEST_CASE("setting range: the object form clamps both sides") {
    const SettingDecl decl = IntSetting({{"min", 2}, {"max", 20}});
    CHECK(match::modload::ClampSettingValue(decl, 1) == 2);
    CHECK(match::modload::ClampSettingValue(decl, 7) == 7);
    CHECK(match::modload::ClampSettingValue(decl, 99) == 20);
}

TEST_CASE("setting range: the array form is read and a missing range does not clamp") {
    CHECK(match::modload::ClampSettingValue(IntSetting({3, 5}), 9) == 5);
    SettingDecl open;
    open.type = "int";
    CHECK(match::modload::ClampSettingValue(open, -4) == -4);
    CHECK_FALSE(match::modload::BoundsOf(open).low.has_value());
}

TEST_CASE("setting range: a one sided range clamps one side only") {
    const SettingDecl decl = IntSetting({{"min", 1}});
    CHECK(match::modload::ClampSettingValue(decl, 0) == 1);
    CHECK(match::modload::ClampSettingValue(decl, 500) == 500);
}

TEST_CASE("manifest settings: optional lobby fields default to a hidden step 1") {
    const match::modload::LoadResult load =
        match::modload::ScanModsDirectory((ProjectRoot() / "mods").string());
    REQUIRE(load.ok());
    const match::modload::LoadedMod* base = nullptr;
    for (const match::modload::LoadedMod& mod : load.mods) {
        if (mod.manifest.id == "uni") base = &mod;
    }
    REQUIRE(base != nullptr);
    REQUIRE_FALSE(base->manifest.settings.empty());
    for (const match::modload::SettingDecl& decl : base->manifest.settings) {
        if (decl.id.rfind("count_", 0) != 0) continue;
        CHECK_FALSE(decl.lobby_visible);
        CHECK(decl.step == 1);
        CHECK(decl.label.empty());
    }
}
