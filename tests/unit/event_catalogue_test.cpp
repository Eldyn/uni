#include <doctest/doctest.h>

#include <match/modload/event_catalogue.hpp>
#include <match/modload/rule_schema.hpp>
#include <match/modload/vocabulary.hpp>

#include <set>
#include <string>
#include <vector>

using match::expr::Type;
namespace modload = match::modload;

namespace {

struct ExpectedVariable {
    const char* name;
    const char* payload_path;
    Type type;
    bool optional;
};

struct ExpectedBinding {
    const char* hook;
    std::vector<ExpectedVariable> variables;
};

// INFO: the payload contract of every HookCatalog() row, read off the emit
//       sites in the engine and the ops. `match_start` / `match_end` expose no
//       variable on purpose: their payload is a settings object and objects
//       have no expression type.
std::vector<ExpectedBinding> ExpectedCatalogue() {
    return {
        {"match_start", {}},
        {"match_end", {}},
        {"round_start", {{"round", "round", Type::kInt, false}}},
        {"round_end", {{"round", "round", Type::kInt, false}}},
        {"turn_start", {{"player", "player", Type::kSeat, false}}},
        {"turn_end", {{"player", "player", Type::kSeat, false}}},
        {"play",
         {{"played", "card", Type::kCard, false},
          {"player", "player", Type::kSeat, false},
          {"from", "from.kind", Type::kString, false}}},
        {"draw_attempt",
         {{"player", "player", Type::kSeat, false},
          {"source", "source", Type::kString, false},
          {"cause", "cause", Type::kString, false}}},
        {"draw",
         {{"card", "card", Type::kCard, false},
          {"player", "player", Type::kSeat, false},
          {"cause", "cause", Type::kString, false}}},
        {"shuffle",
         {{"draw_size", "draw_size", Type::kInt, false},
          {"discard_size", "discard_size", Type::kInt, false}}},
        {"pile_empty", {{"pile", "pile", Type::kString, false}}},
        {"hand_empty", {{"player", "player", Type::kSeat, false}}},
        {"win_check", {{"player", "player", Type::kSeat, true}}},
        {"status_applied",
         {{"target", "target", Type::kSeat, false},
          {"status", "status_kind", Type::kString, false},
          {"magnitude", "magnitude", Type::kInt, false}}},
        {"status_removed",
         {{"target", "target", Type::kSeat, false},
          {"status", "status_kind", Type::kString, false},
          {"instance", "instance", Type::kInt, false}}},
        {"window_open", {{"window", "window.id", Type::kInt, false}}},
        {"window_close", {{"window", "window.id", Type::kInt, false}}},
        {"effect_applied", {{"op", "op", Type::kString, false}}},
        {"card_entered_zone",
         {{"card", "card", Type::kCard, false},
          {"from", "from.kind", Type::kString, true},
          {"to", "to.kind", Type::kString, false}}},
        {"card_left_zone",
         {{"card", "card", Type::kCard, false},
          {"from", "from.kind", Type::kString, true},
          {"to", "to.kind", Type::kString, false}}},
        {"roll", {{"sides", "spec.sides", Type::kInt, false}}},
        {"visibility_granted",
         {{"viewer", "viewer", Type::kSeat, false},
          {"target", "target", Type::kSeat, false},
          {"aspects", "aspects", Type::kMemberSet, false}}},
        {"visibility_revoked",
         {{"viewer", "viewer", Type::kSeat, false},
          {"target", "target", Type::kSeat, false},
          {"aspects", "aspects", Type::kMemberSet, false}}},
    };
}

}  // namespace

TEST_CASE("event catalogue: every hook has exactly one binding") {
    const std::vector<ExpectedBinding> expected = ExpectedCatalogue();
    REQUIRE(expected.size() == 23);
    std::set<std::string> expected_names;
    for (const ExpectedBinding& row : expected) {
        expected_names.insert(row.hook);
    }
    REQUIRE(expected_names.size() == expected.size());

    std::set<std::string> catalogued;
    for (const modload::EventBinding& binding : modload::EventCatalogue()) {
        CAPTURE(binding.hook);
        CHECK(catalogued.insert(binding.hook).second);
    }
    std::set<std::string> hook_names;
    for (const modload::HookSpec& hook : modload::HookCatalog()) {
        hook_names.insert(hook.name);
        CHECK(modload::FindEventBinding(hook.name) != nullptr);
    }
    CHECK(catalogued == expected_names);
    CHECK(hook_names == expected_names);
    CHECK(modload::FindEventBinding("not_a_hook") == nullptr);
}

TEST_CASE("event catalogue: every hook binds its payload fields") {
    const std::vector<ExpectedBinding> expected = ExpectedCatalogue();
    REQUIRE(expected.size() == modload::EventCatalogue().size());
    for (const ExpectedBinding& row : expected) {
        CAPTURE(row.hook);
        const modload::EventBinding* binding = modload::FindEventBinding(row.hook);
        REQUIRE(binding != nullptr);
        REQUIRE(binding->variables.size() == row.variables.size());
        for (std::size_t index = 0; index < row.variables.size(); ++index) {
            CAPTURE(index);
            const modload::EventVariable& actual = binding->variables[index];
            const ExpectedVariable& wanted = row.variables[index];
            CHECK(actual.name == wanted.name);
            CHECK(actual.payload_path == wanted.payload_path);
            CHECK(actual.type == wanted.type);
            CHECK(actual.optional == wanted.optional);
        }
    }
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

TEST_CASE("rule schema: a caller table overwrites a built-in fallback") {
    const modload::ExprTypeMap properties{{"kind", Type::kInt}};
    const modload::ExprTypeMap slots{{"color", Type::kBool}};
    const match::expr::Schema rule = modload::RuleSchema("play", {}, properties, slots);
    CHECK(rule.card_properties.at("kind") == Type::kInt);
    CHECK(rule.card_slots.at("color") == Type::kBool);
    CHECK(rule.card_slots.at("value") == Type::kMemberSet);
    CHECK(rule.match_properties.at("top") == Type::kCard);
}

TEST_CASE("rule schema: only card-scope properties are card properties") {
    match::cardschema::ModSchema schema;
    auto add = [&schema](const char* identifier, const char* scope, const char* type) {
        match::cardschema::PropertyDef property;
        property.identifier = identifier;
        property.scope = scope;
        property.type = type;
        schema.properties.push_back(property);
    };
    add("uni:stunned", "card", "boolean");
    add("uni:seated", "seat", "int");
    add("uni:seen", "match", "int");
    add("uni:mystery", "card", "blob");
    const modload::ExprTypeMap properties = modload::CardPropertySchema(schema);
    REQUIRE(properties.size() == 1);
    CHECK(properties.contains("uni:stunned"));
}

TEST_CASE("rule schema: a slot name falls back to its attribute") {
    match::cardschema::ModSchema schema;
    match::cardschema::KindTemplate kind;
    match::cardschema::SlotBinding named;
    named.attribute = "uni:color";
    named.name = "colour_slot";
    match::cardschema::SlotBinding namespaced;
    namespaced.attribute = "uni:shape";
    match::cardschema::SlotBinding plain;
    plain.attribute = "size";
    match::cardschema::SlotBinding unnamed;
    kind.slots = {named, namespaced, plain, unnamed};
    schema.kinds.push_back(kind);
    const modload::ExprTypeMap slots = modload::CardSlotSchema(schema);
    REQUIRE(slots.size() == 3);
    CHECK(slots.at("colour_slot") == Type::kMemberSet);
    CHECK(slots.at("shape") == Type::kMemberSet);
    CHECK(slots.at("size") == Type::kMemberSet);
}

TEST_CASE("rule schema: property type names map to expression types") {
    CHECK(modload::ExprTypeOfPropertyType("int") == Type::kInt);
    CHECK(modload::ExprTypeOfPropertyType("float") == Type::kFloat);
    CHECK(modload::ExprTypeOfPropertyType("number") == Type::kFloat);
    CHECK(modload::ExprTypeOfPropertyType("bool") == Type::kBool);
    CHECK(modload::ExprTypeOfPropertyType("boolean") == Type::kBool);
    CHECK(modload::ExprTypeOfPropertyType("string") == Type::kString);
    CHECK(modload::ExprTypeOfPropertyType("member") == Type::kMemberSet);
    CHECK_FALSE(modload::ExprTypeOfPropertyType("blob").has_value());
    CHECK_FALSE(modload::ExprTypeOfPropertyType("").has_value());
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

TEST_CASE("rule schema: the runtime settings key is the bare deck-bag key") {
    CHECK(modload::RuntimeSettingKey("uni:wild_count") == "wild_count");
    CHECK(modload::RuntimeSettingKey("wild_count") == "wild_count");
}

TEST_CASE("rule schema: match properties come from the loaded schema") {
    match::cardschema::ModSchema schema;
    match::cardschema::PropertyDef active_color;
    active_color.identifier = "uni:active_color";
    active_color.scope = "match";
    active_color.type = "member";
    schema.properties.push_back(active_color);
    match::cardschema::PropertyDef charges;
    charges.identifier = "uni:charges";
    charges.scope = "card";
    charges.type = "int";
    schema.properties.push_back(charges);

    const modload::ExprTypeMap properties =
        modload::MatchPropertySchema(schema);
    REQUIRE(properties.size() == 1);
    CHECK(properties.at("uni:active_color") == Type::kMemberSet);
    CHECK_FALSE(properties.contains("uni:charges"));
    // INFO: the hardcoded fallback row is gone; only the data declares it.
    CHECK_FALSE(modload::RuleSchema("play")
                    .match_properties.contains("uni:active_color"));
    CHECK(modload::RuleSchema("play", {}, {}, {}, properties)
              .match_properties.at("uni:active_color")
          == Type::kMemberSet);
}

TEST_CASE("rule schema: an unknown hook still declares event only") {
    const match::expr::Schema schema = modload::RuleSchema("not_a_hook");
    CHECK(schema.variables.size() == 1);
    CHECK(schema.variables.contains("event"));
}
