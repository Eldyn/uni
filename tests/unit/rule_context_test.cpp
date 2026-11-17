#include <doctest/doctest.h>

#include "playable_probe_support.hpp"

#include "rule_test_support.hpp"

#include <match/ops/op_helpers.hpp>

#include <set>
#include <string>
#include <utility>
#include <vector>

#include <cstdint>
#include <limits>

using match::engine::RuleContext;
using match::engine::testing::RuleWorld;
using match::expr::EntityRef;
using match::expr::Type;
using match::expr::Value;

namespace {

match::cardschema::PropertyDef Property(std::string identifier, std::string type) {
    match::cardschema::PropertyDef def;
    def.identifier = std::move(identifier);
    def.scope = "card";
    def.type = std::move(type);
    return def;
}

}  // namespace

TEST_CASE("rule context: selectors resolve from the store") {
    RuleWorld world;
    RuleContext context(world.Deps());

    const auto self = context.ResolveSelector("self");
    REQUIRE(self.size() == 1);
    CHECK(self[0].id == world.ana.index);

    const auto all = context.ResolveSelector("all");
    REQUIRE(all.size() == 3);
    CHECK(all[0].id == world.ana.index);
    CHECK(all[1].id == world.bo.index);
    CHECK(all[2].id == world.cy.index);

    const auto others = context.ResolveSelector("others");
    REQUIRE(others.size() == 2);
    CHECK(others[0].id == world.bo.index);
    CHECK(others[1].id == world.cy.index);

    const auto next = context.ResolveSelector("next");
    REQUIRE(next.size() == 1);
    CHECK(next[0].id == world.bo.index);

    const auto prev = context.ResolveSelector("prev");
    REQUIRE(prev.size() == 1);
    CHECK(prev[0].id == world.cy.index);

    const auto match_selector = context.ResolveSelector("match");
    REQUIRE(match_selector.size() == 1);
    CHECK(match_selector[0].kind == Type::kMatch);

    const auto settings = context.ResolveSelector("settings");
    REQUIRE(settings.size() == 1);
    CHECK(settings[0].kind == Type::kSettings);

    CHECK(context.ResolveSelector("target").empty());
    CHECK(context.ResolveSelector("").empty());
}

TEST_CASE("rule context: others needs a self context") {
    RuleWorld world;
    auto deps = world.Deps();
    deps.selectors.self = std::nullopt;
    RuleContext context(deps);

    CHECK(context.ResolveSelector("self").empty());
    CHECK(context.ResolveSelector("others").empty());
    CHECK(context.ResolveSelector("all").size() == 3);
    CHECK(context.ResolveSelector("next").empty());
    CHECK(context.ResolveSelector("prev").empty());
}

TEST_CASE("rule context: random selectors take one seeded draw each") {
    RuleWorld world;
    RuleContext context(world.Deps());
    const match::ecs::RngState* rng = world.store.Get<match::ecs::RngState>(world.match);
    REQUIRE(rng != nullptr);
    REQUIRE(rng->op_counter == 0);

    // `rand` excludes self, so the candidates are bo and cy.
    uint64_t state = RuleWorld::kSeed + 1;
    const uint64_t first = match::ops::SplitMix64(state);
    const auto rand = context.ResolveSelector("rand");
    REQUIRE(rand.size() == 1);
    CHECK(rand[0].id == (first % 2 == 0 ? world.bo.index : world.cy.index));
    CHECK(rng->op_counter == 1);

    // The next resolution continues the same stream, one draw later.
    state = RuleWorld::kSeed + 2;
    const uint64_t second = match::ops::SplitMix64(state);
    const std::vector<match::ecs::Entity> seats{world.ana, world.bo, world.cy};
    const auto rand_all = context.ResolveSelector("rand_all");
    REQUIRE(rand_all.size() == 1);
    CHECK(rand_all[0].id == seats[second % 3].index);
    CHECK(rng->op_counter == 2);
}

TEST_CASE("rule context: seat properties") {
    RuleWorld world;
    RuleContext context(world.Deps());
    const EntityRef ana_seat{Type::kSeat, world.ana.index};
    const EntityRef bo_seat{Type::kSeat, world.bo.index};

    const auto hand_size = context.ReadProperty(ana_seat, "hand_size");
    REQUIRE(hand_size.has_value());
    CHECK(std::get<int64_t>(*hand_size) == 1);
    const auto empty_hand = context.ReadProperty(bo_seat, "hand_size");
    REQUIRE(empty_hand.has_value());
    CHECK(std::get<int64_t>(*empty_hand) == 0);

    const auto name = context.ReadProperty(ana_seat, "name");
    REQUIRE(name.has_value());
    CHECK(std::get<std::string>(*name) == "ana");
    const auto seat = context.ReadProperty(bo_seat, "seat");
    REQUIRE(seat.has_value());
    CHECK(std::get<int64_t>(*seat) == 1);

    const auto hand = context.ReadProperty(ana_seat, "hand");
    REQUIRE(hand.has_value());
    const auto& cards = std::get<std::vector<EntityRef>>(*hand);
    REQUIRE(cards.size() == 1);
    CHECK(cards[0].kind == Type::kCard);
    CHECK(cards[0].id == world.hand_card.index);

    CHECK_FALSE(context.ReadProperty(ana_seat, "kind").has_value());
}

TEST_CASE("rule context: match counters, direction and piles") {
    RuleWorld world;
    RuleContext context(world.Deps());
    const EntityRef match{Type::kMatch, 0};

    const auto turn = context.ReadProperty(match, "turn");
    REQUIRE(turn.has_value());
    CHECK(std::get<int64_t>(*turn) == 3);

    const auto forward = context.ReadProperty(match, "direction");
    REQUIRE(forward.has_value());
    CHECK(std::get<std::string>(*forward) == "forward");
    world.store.Get<match::ecs::MatchMeta>(world.match)->direction =
        match::ecs::Direction::kReverse;
    const auto reverse = context.ReadProperty(match, "direction");
    REQUIRE(reverse.has_value());
    CHECK(std::get<std::string>(*reverse) == "reverse");

    const auto deck_size = context.ReadProperty(match, "deck_size");
    REQUIRE(deck_size.has_value());
    CHECK(std::get<int64_t>(*deck_size) == 2);
    const auto discard_size = context.ReadProperty(match, "discard_size");
    REQUIRE(discard_size.has_value());
    CHECK(std::get<int64_t>(*discard_size) == 2);
    const auto top = context.ReadProperty(match, "top");
    REQUIRE(top.has_value());
    CHECK(std::get<EntityRef>(*top).kind == Type::kCard);
    CHECK(std::get<EntityRef>(*top).id == world.discard_top.index);

    CHECK_FALSE(context.ReadProperty(match, "unknown").has_value());
}

TEST_CASE("rule context: a missing pile does not read as zero") {
    RuleWorld world;
    world.store.Destroy(world.draw);
    world.store.Destroy(world.discard);
    RuleContext context(world.Deps());
    const EntityRef match{Type::kMatch, 0};

    CHECK_FALSE(context.ReadProperty(match, "deck_size").has_value());
    CHECK_FALSE(context.ReadProperty(match, "discard_size").has_value());
    CHECK_FALSE(context.ReadProperty(match, "top").has_value());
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
    CHECK_FALSE(context.HasTag(card, "uni:draw_bonus"));
}

TEST_CASE("rule context: playable cards") {
    RuleWorld world;
    match::testing::InstallFacePlayableProbe(world.store, world.registries);
    // INFO: RuleWorld has no face facts, so the predicate needs real cards:
    // active colour is red and the discard top is red_7 (legacy tokens).
    world.store.Add(world.match, match::ecs::ActiveTypeReq{"red"});
    match::ecs::FaceSpec top_face;
    top_face.color = "red";
    top_face.label = "7";
    world.store.Add(world.discard_top, top_face);

    const auto make_card = [&world](const std::string& color,
                                    const std::string& label) {
        const match::ecs::Entity card = world.store.Create();
        match::ecs::CardIdentity identity;
        identity.kind_id = (color == "white" ? "uni:wild" : "uni:x");
        world.store.Add(card, identity);
        world.store.Add(card, match::ecs::InZone{});
        match::ecs::FaceSpec face;
        face.color = color;
        face.label = label;
        world.store.Add(card, face);
        return card;
    };

    RuleContext context(world.Deps());
    const auto playable = [&context](match::ecs::Entity card) {
        return context.IsPlayable(
            EntityRef{Type::kCard, static_cast<uint64_t>(card.index)});
    };

    CHECK(playable(make_card("red", "3")));    // colour match
    CHECK(playable(make_card("blue", "7")));   // label match
    CHECK(playable(make_card("white", "")));   // wild
    CHECK_FALSE(playable(make_card("blue", "2")));
    CHECK_FALSE(playable(world.store.Create()));  // no face facts
    CHECK_FALSE(context.IsPlayable(EntityRef{Type::kCard, 99999}));
    CHECK_FALSE(context.IsPlayable(
        EntityRef{Type::kSeat, static_cast<uint64_t>(world.ana.index)}));
}

TEST_CASE("rule context: settings are read-only") {
    RuleWorld world;
    auto deps = world.Deps();
    deps.settings = nlohmann::json{{"uni:wild_count", 4}};
    RuleContext context(deps);
    // INFO: the bag key and the declared name are the same spelling.
    const auto value = context.ReadProperty(EntityRef{Type::kSettings, 0}, "uni:wild_count");
    REQUIRE(value.has_value());
    CHECK(std::get<int64_t>(*value) == 4);
    CHECK_FALSE(context.WriteProperty(EntityRef{Type::kSettings, 0}, "uni:wild_count", Value(int64_t{5})));
    CHECK_FALSE(context.ReadProperty(EntityRef{Type::kSettings, 0}, "uni:missing").has_value());
}

TEST_CASE("rule context: take changes drains the log") {
    RuleWorld world;
    world.content->card_properties["uni:stunned"] = Property("uni:stunned", "boolean");
    RuleContext context(world.Deps());
    const EntityRef card{Type::kCard, world.card.index};

    CHECK(context.WriteProperty(card, "uni:stunned", Value(true)));
    CHECK(context.TakeChanges().size() == 1);
    CHECK(context.TakeChanges().empty());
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
    const auto changes = context.TakeChanges();
    REQUIRE(changes.size() == 1);
    CHECK(changes[0].entity == card);
    CHECK(changes[0].key == "uni:stunned");
    CHECK(std::get<bool>(changes[0].previous) == false);
    CHECK(std::get<bool>(changes[0].value) == true);
}

TEST_CASE("rule context: previous is the declared type's zero") {
    RuleWorld world;
    world.content->card_properties["uni:charges"] = Property("uni:charges", "int");
    world.content->card_properties["uni:label"] = Property("uni:label", "string");
    world.content->card_properties["uni:mark"] = Property("uni:mark", "member");
    RuleContext context(world.Deps());
    const EntityRef card{Type::kCard, world.card.index};

    const auto charges = context.ReadProperty(card, "uni:charges");
    REQUIRE(charges.has_value());
    CHECK(std::get<int64_t>(*charges) == 0);
    const auto label = context.ReadProperty(card, "uni:label");
    REQUIRE(label.has_value());
    CHECK(std::get<std::string>(*label).empty());
    const auto mark = context.ReadProperty(card, "uni:mark");
    REQUIRE(mark.has_value());
    CHECK(std::get<std::set<std::string>>(*mark).empty());

    CHECK(context.WriteProperty(card, "uni:charges", Value(int64_t{2})));
    CHECK(context.WriteProperty(card, "uni:label", Value(std::string("burn"))));
    CHECK(context.WriteProperty(card, "uni:mark", Value(std::set<std::string>{"uni:red"})));

    const auto changes = context.TakeChanges();
    REQUIRE(changes.size() == 3);
    CHECK(std::get<int64_t>(changes[0].previous) == 0);
    CHECK(std::get<std::string>(changes[1].previous).empty());
    CHECK(std::get<std::set<std::string>>(changes[2].previous).empty());
}

TEST_CASE("rule context: numeric writes clamp to the declared range") {
    RuleWorld world;
    match::cardschema::PropertyDef count = Property("uni:charges", "int");
    count.range = match::cardschema::PropertyRange::Integer(0, 5);
    world.content->card_properties["uni:charges"] = count;
    match::cardschema::PropertyDef ratio = Property("uni:ratio", "float");
    ratio.range = match::cardschema::PropertyRange::Number(0.0, 1.0);
    world.content->card_properties["uni:ratio"] = ratio;

    RuleContext context(world.Deps());
    const EntityRef card{Type::kCard, world.card.index};
    const match::ecs::CardState* state = nullptr;

    CHECK(context.WriteProperty(card, "uni:charges", Value(int64_t{15})));
    auto changes = context.TakeChanges();
    REQUIRE(changes.size() == 1);
    CHECK(std::get<int64_t>(changes[0].value) == 5);
    state = world.store.Get<match::ecs::CardState>(world.card);
    REQUIRE(state != nullptr);
    CHECK(state->properties.at("uni:charges") == 5);

    CHECK(context.WriteProperty(card, "uni:charges", Value(int64_t{-9})));
    changes = context.TakeChanges();
    REQUIRE(changes.size() == 1);
    CHECK(std::get<int64_t>(changes[0].previous) == 5);
    CHECK(std::get<int64_t>(changes[0].value) == 0);

    CHECK(context.WriteProperty(card, "uni:ratio", Value(2.5)));
    changes = context.TakeChanges();
    REQUIRE(changes.size() == 1);
    CHECK(std::get<double>(changes[0].value) == doctest::Approx(1.0));

    CHECK(context.WriteProperty(card, "uni:ratio", Value(-0.25)));
    changes = context.TakeChanges();
    REQUIRE(changes.size() == 1);
    CHECK(std::get<double>(changes[0].value) == doctest::Approx(0.0));
}

TEST_CASE("rule context: an in-range int is not rounded through double") {
    RuleWorld world;
    match::cardschema::PropertyDef def = Property("uni:charges", "int");
    def.range = match::cardschema::PropertyRange::Integer(0, std::numeric_limits<int64_t>::max());
    world.content->card_properties["uni:charges"] = def;

    RuleContext context(world.Deps());
    const EntityRef card{Type::kCard, world.card.index};
    constexpr int64_t kAboveDoublePrecision = 9007199254740993;  // 2^53 + 1
    CHECK(context.WriteProperty(card, "uni:charges", Value(kAboveDoublePrecision)));
    const auto changes = context.TakeChanges();
    REQUIRE(changes.size() == 1);
    CHECK(std::get<int64_t>(changes[0].value) == kAboveDoublePrecision);

    const auto stored = context.ReadProperty(card, "uni:charges");
    REQUIRE(stored.has_value());
    CHECK(std::get<int64_t>(*stored) == kAboveDoublePrecision);
}

TEST_CASE("rule context: clamping a huge int stays defined") {
    RuleWorld world;
    match::cardschema::PropertyDef def = Property("uni:charges", "int");
    def.range = match::cardschema::PropertyRange::Integer(0, std::numeric_limits<int64_t>::max());
    world.content->card_properties["uni:charges"] = def;

    RuleContext context(world.Deps());
    const EntityRef card{Type::kCard, world.card.index};
    CHECK(context.WriteProperty(card, "uni:charges",
                                Value(std::numeric_limits<int64_t>::max())));
    const auto changes = context.TakeChanges();
    REQUIRE(changes.size() == 1);
    CHECK(std::get<int64_t>(changes[0].value)
          == std::numeric_limits<int64_t>::max());
}

TEST_CASE("rule context: an in-range write matching the clamped value is a no-op") {
    RuleWorld world;
    match::cardschema::PropertyDef def = Property("uni:charges", "int");
    def.range = match::cardschema::PropertyRange::Integer(0, 5);
    world.content->card_properties["uni:charges"] = def;

    RuleContext context(world.Deps());
    const EntityRef card{Type::kCard, world.card.index};
    CHECK(context.WriteProperty(card, "uni:charges", Value(int64_t{15})));
    auto changes = context.TakeChanges();
    REQUIRE(changes.size() == 1);
    CHECK(std::get<int64_t>(changes[0].value) == 5);

    CHECK(context.WriteProperty(card, "uni:charges", Value(int64_t{5})));
    CHECK(context.TakeChanges().empty());
    const auto stored = context.ReadProperty(card, "uni:charges");
    REQUIRE(stored.has_value());
    CHECK(std::get<int64_t>(*stored) == 5);
}

TEST_CASE("rule context: a float default reads and writes as float") {
    RuleWorld world;
    match::cardschema::PropertyDef def = Property("uni:charge", "float");
    def.default_value = 0;
    world.content->card_properties["uni:charge"] = def;

    RuleContext context(world.Deps());
    const EntityRef card{Type::kCard, world.card.index};
    const auto value = context.ReadProperty(card, "uni:charge");
    REQUIRE(value.has_value());
    REQUIRE(std::holds_alternative<double>(*value));
    CHECK(std::get<double>(*value) == doctest::Approx(0.0));

    CHECK(context.WriteProperty(card, "uni:charge", Value(1.5)));
    const auto written = context.ReadProperty(card, "uni:charge");
    REQUIRE(written.has_value());
    REQUIRE(std::holds_alternative<double>(*written));
    CHECK(std::get<double>(*written) == doctest::Approx(1.5));
}

TEST_CASE("rule context: a float write records its previous value") {
    RuleWorld world;
    match::cardschema::PropertyDef def = Property("uni:ratio", "float");
    def.default_value = 0.5;
    world.content->card_properties["uni:ratio"] = def;

    RuleContext context(world.Deps());
    const EntityRef card{Type::kCard, world.card.index};
    CHECK(context.WriteProperty(card, "uni:ratio", Value(1.5)));
    const auto changes = context.TakeChanges();
    REQUIRE(changes.size() == 1);
    REQUIRE(std::holds_alternative<double>(changes[0].previous));
    CHECK(std::get<double>(changes[0].previous) == doctest::Approx(0.5));
    REQUIRE(std::holds_alternative<double>(changes[0].value));
    CHECK(std::get<double>(changes[0].value) == doctest::Approx(1.5));
}

TEST_CASE("rule context: an int property does not read a JSON double") {
    RuleWorld world;
    match::cardschema::PropertyDef def = Property("uni:charges", "int");
    def.default_value = 2.5;
    world.content->card_properties["uni:charges"] = def;

    RuleContext context(world.Deps());
    const EntityRef card{Type::kCard, world.card.index};
    CHECK_FALSE(context.ReadProperty(card, "uni:charges").has_value());
    // The write path already refuses a float for an int property; the read
    // stays just as strict instead of truncating the stored double.
    CHECK_FALSE(context.WriteProperty(card, "uni:charges", Value(2.5)));
}

TEST_CASE("rule context: a no-op write to a dead card is refused") {
    RuleWorld world;
    world.content->card_properties["uni:stunned"] = Property("uni:stunned", "boolean");
    const EntityRef card{Type::kCard, world.card.index};
    world.store.Destroy(world.card);

    RuleContext context(world.Deps());
    CHECK_FALSE(context.WriteProperty(card, "uni:stunned", Value(false)));
    CHECK(context.TakeChanges().empty());
}

TEST_CASE("rule context: a refused member write leaves no card state") {
    RuleWorld world;
    world.content->card_properties["uni:color_mark"] = Property("uni:color_mark", "member");
    RuleContext context(world.Deps());
    const EntityRef card{Type::kCard, world.card.index};

    CHECK_FALSE(context.WriteProperty(card, "uni:color_mark",
                                      Value(std::set<std::string>{"uni:red", "uni:blue"})));
    CHECK(world.store.Get<match::ecs::CardState>(world.card) == nullptr);
    CHECK(context.TakeChanges().empty());

    CHECK(context.WriteProperty(card, "uni:color_mark",
                                Value(std::set<std::string>{"uni:red"})));
    const match::ecs::CardState* state = world.store.Get<match::ecs::CardState>(world.card);
    REQUIRE(state != nullptr);
    CHECK(state->properties.at("uni:color_mark") == "uni:red");
    const auto changes = context.TakeChanges();
    REQUIRE(changes.size() == 1);
    CHECK(std::get<std::set<std::string>>(changes[0].previous).empty());
}

TEST_CASE("rule context: a no-op write is accepted but not recorded") {
    RuleWorld world;
    world.content->card_properties["uni:stunned"] = Property("uni:stunned", "boolean");
    RuleContext context(world.Deps());
    const EntityRef card{Type::kCard, world.card.index};

    CHECK(context.WriteProperty(card, "uni:stunned", Value(true)));
    CHECK(context.TakeChanges().size() == 1);
    CHECK(context.WriteProperty(card, "uni:stunned", Value(true)));
    CHECK(context.TakeChanges().empty());
}

TEST_CASE("rule context: active color is a member set") {
    RuleWorld world;
    RuleContext context(world.Deps());
    const EntityRef match{Type::kMatch, 0};

    const auto empty = context.ReadProperty(match, "uni:active_color");
    REQUIRE(empty.has_value());
    CHECK(std::get<std::set<std::string>>(*empty).empty());

    CHECK(context.WriteProperty(match, "uni:active_color",
                                Value(std::set<std::string>{"uni:red"})));
    const auto written = context.ReadProperty(match, "uni:active_color");
    REQUIRE(written.has_value());
    CHECK(std::get<std::set<std::string>>(*written) == std::set<std::string>{"uni:red"});
    auto changes = context.TakeChanges();
    REQUIRE(changes.size() == 1);
    CHECK(std::get<std::set<std::string>>(changes[0].previous).empty());
    CHECK(std::get<std::set<std::string>>(changes[0].value) == std::set<std::string>{"uni:red"});

    // Re-setting the current colour is accepted and records nothing.
    CHECK(context.WriteProperty(match, "uni:active_color",
                                Value(std::set<std::string>{"uni:red"})));
    CHECK(context.TakeChanges().empty());

    CHECK_FALSE(context.WriteProperty(match, "uni:active_color",
                                      Value(std::set<std::string>{"uni:red", "uni:blue"})));

    CHECK(context.WriteProperty(match, "uni:active_color", Value(std::set<std::string>{})));
    const auto cleared = context.ReadProperty(match, "uni:active_color");
    REQUIRE(cleared.has_value());
    CHECK(std::get<std::set<std::string>>(*cleared).empty());
    CHECK(context.TakeChanges().size() == 1);
}

TEST_CASE("rule context: variables decode frame facts") {
    RuleWorld world;
    world.frame.BindFact("draw_cause", nlohmann::json("stack"));
    world.frame.BindFact("members", nlohmann::json::array({"uni:red", "uni:blue"}));
    world.frame.BindFact("ints", nlohmann::json::array({1, 2}));
    world.frame.BindFact("drawn", match::ops::EntityFactJson(world.card, "card"));
    world.frame.BindFact("stale", nlohmann::json{{"kind", "card"},
                                                 {"index", world.card.index},
                                                 {"generation", world.card.generation + 1}});
    world.frame.BindFact("ungenerated", nlohmann::json{{"kind", "card"},
                                                       {"index", world.card.index}});

    RuleContext context(world.Deps());

    const auto cause = context.GetVariable("draw_cause");
    REQUIRE(cause.has_value());
    CHECK(std::get<std::string>(*cause) == "stack");

    const auto members = context.GetVariable("members");
    REQUIRE(members.has_value());
    CHECK(std::get<std::set<std::string>>(*members) == std::set<std::string>{"uni:red", "uni:blue"});

    CHECK_FALSE(context.GetVariable("ints").has_value());
    CHECK_FALSE(context.GetVariable("missing").has_value());

    const auto drawn = context.GetVariable("drawn");
    REQUIRE(drawn.has_value());
    const EntityRef ref = std::get<EntityRef>(*drawn);
    CHECK(ref.kind == Type::kCard);
    CHECK(ref.id == world.card.index);
    const auto resolved = context.ToEntity(ref);
    REQUIRE(resolved.has_value());
    CHECK(*resolved == world.card);

    CHECK_FALSE(context.GetVariable("stale").has_value());
    CHECK_FALSE(context.GetVariable("ungenerated").has_value());
}

TEST_CASE("rule context: the outcome key reads the frame binding") {
    RuleWorld world;
    RuleContext context(world.Deps());
    CHECK_FALSE(context.OutcomeKey().has_value());

    match::ops::BindLastOutcome(world.frame, "uni:loot", "uni:six", 6);
    const std::optional<std::string> key = context.OutcomeKey();
    REQUIRE(key.has_value());
    CHECK(*key == "uni:six");
}

TEST_CASE("rule context: status magnitude") {
    RuleWorld world;
    RuleContext context(world.Deps());
    CHECK(context.StatusMagnitude(EntityRef{Type::kSeat, world.bo.index}, "uni:burn") == 2);
    CHECK(context.StatusMagnitude(EntityRef{Type::kSeat, world.ana.index}, "uni:burn") == 0);
    CHECK(context.StatusMagnitude(EntityRef{Type::kSeat, world.bo.index}, "uni:absent") == 0);
    CHECK(context.StatusMagnitude(EntityRef{Type::kSeat, 999}, "uni:burn") == 0);
}

TEST_CASE("rule context: a card property reads the kind value, then a CardState override") {
    RuleWorld world;
    world.content->card_properties["uni:draw_penalty"] = Property("uni:draw_penalty", "int");
    world.content->kind_properties["uni:draw2"]["uni:draw_penalty"] = 2;
    RuleContext context(world.Deps());
    const EntityRef card{Type::kCard, world.card.index};

    const auto kind_value = context.ReadProperty(card, "uni:draw_penalty");
    REQUIRE(kind_value.has_value());
    CHECK(std::get<int64_t>(*kind_value) == 2);

    CHECK(context.WriteProperty(card, "uni:draw_penalty", Value(int64_t{5})));
    const auto overridden = context.ReadProperty(card, "uni:draw_penalty");
    REQUIRE(overridden.has_value());
    CHECK(std::get<int64_t>(*overridden) == 5);
}

TEST_CASE("rule context: a card property without a kind value reads its default") {
    RuleWorld world;
    world.content->card_properties["uni:draw_penalty"] = Property("uni:draw_penalty", "int");
    RuleContext context(world.Deps());
    const auto value =
        context.ReadProperty(EntityRef{Type::kCard, world.card.index}, "uni:draw_penalty");
    REQUIRE(value.has_value());
    CHECK(std::get<int64_t>(*value) == 0);
}

TEST_CASE("rule context: seat steps follow the turn order from any seat") {
    RuleWorld world;
    RuleContext context(world.Deps());
    const auto seat_ref = [](match::ecs::Entity seat) {
        return EntityRef{Type::kSeat, seat.index};
    };

    const auto after_bo = context.SeatStep(seat_ref(world.bo), true);
    REQUIRE(after_bo.has_value());
    CHECK(after_bo->id == world.cy.index);
    const auto before_bo = context.SeatStep(seat_ref(world.bo), false);
    REQUIRE(before_bo.has_value());
    CHECK(before_bo->id == world.ana.index);

    CHECK_FALSE(context.SeatStep(EntityRef{Type::kCard, world.card.index}, true).has_value());
    CHECK_FALSE(context.SeatStep(EntityRef{Type::kSeat, 99999}, true).has_value());
}

TEST_CASE("rule context: @attacker selects the seat a window answers") {
    RuleWorld world;
    RuleContext unbound(world.Deps());
    CHECK(unbound.ResolveSelector("attacker").empty());

    auto deps = world.Deps();
    deps.selectors.attacker = world.cy;
    RuleContext context(std::move(deps));
    const auto attacker = context.ResolveSelector("attacker");
    REQUIRE(attacker.size() == 1);
    CHECK(attacker[0].id == world.cy.index);
    CHECK(attacker[0].kind == Type::kSeat);
}
