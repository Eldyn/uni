#include <doctest/doctest.h>

#include <match/modload/event_catalogue.hpp>
#include <match/modload/rule_schema.hpp>
#include <match/modload/vocabulary.hpp>

using match::expr::Type;
namespace modload = match::modload;

TEST_CASE("event catalogue: every hook has one binding") {
    CHECK(modload::EventCatalogue().size() == modload::HookCatalog().size());
    CHECK(modload::FindEventBinding("play") != nullptr);
    CHECK(modload::FindEventBinding("not_a_hook") == nullptr);
}

TEST_CASE("event catalogue: play binds played, player and from") {
    const modload::EventBinding* binding = modload::FindEventBinding("play");
    REQUIRE(binding != nullptr);
    REQUIRE(binding->variables.size() == 3);
    CHECK(binding->variables[0].name == "played");
    CHECK(binding->variables[0].payload_path == "card");
    CHECK(binding->variables[0].type == Type::kCard);
    CHECK_FALSE(binding->variables[0].optional);
    CHECK(binding->variables[1].name == "player");
    CHECK(binding->variables[1].type == Type::kSeat);
    CHECK(binding->variables[2].name == "from");
    CHECK(binding->variables[2].payload_path == "from.kind");
    CHECK(binding->variables[2].type == Type::kString);
}

TEST_CASE("event catalogue: win_check player is optional") {
    const modload::EventBinding* binding = modload::FindEventBinding("win_check");
    REQUIRE(binding != nullptr);
    REQUIRE(binding->variables.size() == 1);
    CHECK(binding->variables[0].name == "player");
    CHECK(binding->variables[0].optional);
}

TEST_CASE("rule schema: event variables and built-ins are declared") {
    const modload::ExprTypeMap slots{{"left", Type::kMemberSet}};
    const match::expr::Schema play = modload::RuleSchema("play", {}, {}, slots);
    CHECK(play.variables.at("event").type == Type::kString);
    CHECK(play.variables.at("played").type == Type::kCard);
    CHECK_FALSE(play.variables.at("played").optional);
    CHECK(play.seat_properties.at("hand_size") == Type::kInt);
    CHECK(play.card_properties.at("kind") == Type::kString);
    CHECK(play.card_slots.at("color") == Type::kMemberSet);
    CHECK(play.card_slots.at("left") == Type::kMemberSet);
    CHECK(play.match_properties.at("top") == Type::kCard);
}

TEST_CASE("rule schema: a mod card schema supplies properties and slots") {
    match::cardschema::ModSchema schema;
    match::cardschema::PropertyDef property;
    property.identifier = "uni:stunned";
    property.scope = "card";
    property.type = "boolean";
    schema.properties.push_back(property);
    match::cardschema::KindTemplate kind;
    match::cardschema::SlotBinding slot;
    slot.attribute = "uni:color";
    slot.name = "left";
    kind.slots.push_back(slot);
    schema.kinds.push_back(kind);
    const modload::ExprTypeMap properties = modload::CardPropertySchema(schema);
    const modload::ExprTypeMap slots = modload::CardSlotSchema(schema);
    CHECK(properties.at("uni:stunned") == Type::kBool);
    CHECK(slots.at("left") == Type::kMemberSet);
    const match::expr::Schema rule = modload::RuleSchema("play", {}, properties, slots);
    CHECK(rule.card_properties.at("uni:stunned") == Type::kBool);
    CHECK(rule.card_slots.at("left") == Type::kMemberSet);
}

TEST_CASE("rule schema: a settings manifest maps namespaced names") {
    modload::ModManifest manifest;
    manifest.id = "uni";
    modload::SettingDecl setting;
    setting.id = "wild_count";
    setting.type = "int";
    manifest.settings.push_back(setting);
    const modload::ExprTypeMap settings = modload::SettingsSchema(manifest);
    CHECK(settings.at("uni:wild_count") == Type::kInt);
    CHECK(modload::RuleSchema("play", settings).settings.at("uni:wild_count") == Type::kInt);
}

TEST_CASE("rule schema: an unknown hook still declares event only") {
    const match::expr::Schema schema = modload::RuleSchema("not_a_hook");
    CHECK(schema.variables.size() == 1);
    CHECK(schema.variables.contains("event"));
}
