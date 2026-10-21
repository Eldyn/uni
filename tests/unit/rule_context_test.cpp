#include <doctest/doctest.h>

#include "rule_test_support.hpp"

using match::engine::RuleContext;
using match::engine::testing::RuleWorld;
using match::expr::EntityRef;
using match::expr::Type;
using match::expr::Value;

TEST_CASE("rule context: selectors resolve from the store") {
    RuleWorld world;
    RuleContext context(world.Deps());
    CHECK(context.ResolveSelector("all").size() == 2);
    CHECK(context.ResolveSelector("others").size() == 1);
    REQUIRE(context.ResolveSelector("next").size() == 1);
    CHECK(context.ResolveSelector("next")[0].id == world.bo.index);
    CHECK(context.ResolveSelector("match")[0].kind == Type::kMatch);
    CHECK(context.ResolveSelector("settings")[0].kind == Type::kSettings);
}

TEST_CASE("rule context: seat and match properties") {
    RuleWorld world;
    RuleContext context(world.Deps());
    const auto hand = context.ReadProperty(EntityRef{Type::kSeat, world.ana.index}, "hand_size");
    REQUIRE(hand.has_value());
    CHECK(std::get<int64_t>(*hand) == 0);
    const auto turn = context.ReadProperty(EntityRef{Type::kMatch, 0}, "turn");
    REQUIRE(turn.has_value());
    CHECK(std::get<int64_t>(*turn) == 3);
}

TEST_CASE("rule context: card slots and kind") {
    RuleWorld world;
    RuleContext context(world.Deps());
    const EntityRef card{Type::kCard, world.card.index};
    const auto kind = context.ReadProperty(card, "kind");
    REQUIRE(kind.has_value());
    CHECK(std::get<std::string>(*kind) == "uni:draw2");
    const auto color = context.ReadProperty(card, "color");
    REQUIRE(color.has_value());
    CHECK(std::get<std::set<std::string>>(*color) == std::set<std::string>{"uni:red"});
    CHECK(context.HasTag(card, "uni:draw_penalty"));
}

TEST_CASE("rule context: settings are read-only") {
    RuleWorld world;
    auto deps = world.Deps();
    deps.settings = nlohmann::json{{"uni:wild_count", 4}};
    RuleContext context(deps);
    const auto value = context.ReadProperty(EntityRef{Type::kSettings, 0}, "uni:wild_count");
    REQUIRE(value.has_value());
    CHECK(std::get<int64_t>(*value) == 4);
    CHECK_FALSE(context.WriteProperty(EntityRef{Type::kSettings, 0}, "uni:wild_count", Value(int64_t{5})));
}

TEST_CASE("rule context: a card property write is recorded") {
    RuleWorld world;
    match::cardschema::PropertyDef def;
    def.identifier = "uni:stunned";
    def.scope = "card";
    def.type = "boolean";
    world.content->card_properties["uni:stunned"] = def;

    RuleContext context(world.Deps());
    const EntityRef card{Type::kCard, world.card.index};
    CHECK(context.WriteProperty(card, "uni:stunned", Value(true)));
    const match::ecs::CardState* state = world.store.Get<match::ecs::CardState>(world.card);
    REQUIRE(state != nullptr);
    CHECK(state->properties.at("uni:stunned") == true);
    CHECK(context.TakeChanges().size() == 1);
}
