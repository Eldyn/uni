#include <doctest/doctest.h>

#include <match/cardschema/model.hpp>
#include <match/modload/artifacts.hpp>
#include <match/modload/color_options.hpp>

#include <string>
#include <utility>
#include <vector>

/**
 * @file color_options_test.cpp
 * @brief The `uni:color` member list that backs the prompt enum and the scene
 *        validator.
 */

namespace {

match::modload::LoadedMod ModWithColors(
    const std::vector<std::pair<std::string, int>>& members) {
    match::modload::LoadedMod mod;
    mod.manifest.id = "uni";
    for (const auto& [local, order] : members) {
        match::cardschema::MemberDef member;
        member.attribute = "uni:color";
        member.identifier = "uni:" + local;
        member.order = order;
        mod.card_schema.members.push_back(std::move(member));
    }
    return mod;
}

}  // namespace

TEST_CASE("color options: members come back in declared order") {
    const match::modload::LoadedMod mod = ModWithColors(
        {{"green", 2}, {"red", 0}, {"blue", 1}, {"yellow", 3}});
    CHECK(match::modload::ColorMemberLocals({mod})
          == std::vector<std::string>{"red", "blue", "green", "yellow"});
}

TEST_CASE("color options: a fifth member joins the list") {
    const match::modload::LoadedMod mod =
        ModWithColors({{"red", 0}, {"blue", 1}, {"magenta", 4}});
    const std::vector<std::string> colors =
        match::modload::ColorMemberLocals({mod});
    REQUIRE(colors.size() == 3);
    CHECK(colors.back() == "magenta");
}

TEST_CASE("color options: a member of another attribute is ignored") {
    match::modload::LoadedMod mod = ModWithColors({{"red", 0}});
    match::cardschema::MemberDef value;
    value.attribute = "uni:value";
    value.identifier = "uni:seven";
    value.order = 7;
    mod.card_schema.members.push_back(std::move(value));
    CHECK(match::modload::ColorMemberLocals({mod})
          == std::vector<std::string>{"red"});
}
