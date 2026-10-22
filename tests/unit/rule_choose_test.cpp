#include <doctest/doctest.h>

#include <match/engine/match_assembler.hpp>
#include <match/ops/ops.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <utility>

#include <nlohmann/json.hpp>

namespace {

using nlohmann::json;

constexpr const char* kColor = "uni:color";
constexpr const char* kShape = "uni:shape";

struct Fixture {
    match::ecs::EntityStore store;
    match::engine::MatchRegistries registries;
    std::shared_ptr<match::engine::AssemblyContent> content;
    match::ecs::EventBus bus;
    match::ecs::BudgetLedger budgets;
    match::ops::ResolutionFrame frame;
    match::ops::OpContext context{bus, budgets, frame};
    match::ecs::Entity match{};
    match::ecs::Entity card{};

    explicit Fixture(std::string kind_id = "uni:draw2", bool with_rng = true,
                     uint64_t seed = 42) {
        content = std::make_shared<match::engine::AssemblyContent>();
        content->member_attribute = {
            {"uni:blue", kColor},
            {"uni:red", kColor},
            {"uni:green", kShape},
        };
        content->kind_slot_members["uni:draw2"] = {{"color", "uni:red"}};
        registries.content = content;

        match = store.Create();
        store.Add(match, match::ecs::MatchMeta{});
        if (with_rng) {
            match::ecs::RngState rng;
            rng.seed = seed;
            store.Add(match, rng);
        }
        registries.match = match;

        card = store.Create();
        match::ecs::CardIdentity identity;
        identity.kind_id = std::move(kind_id);
        store.Add(card, identity);
        store.Add(card, match::ecs::InZone{});
        context.registries = &registries;
    }

    match::ops::OpResult Run(json raw) {
        match::ops::OpArgs args("choose", std::move(raw));
        args.BindSelector("card", {card});
        match::ops::OpRuntime runtime = match::ops::MakeDefaultRuntime();
        return runtime.Invoke("choose", store, args, context);
    }

    uint64_t Counter() {
        const match::ecs::RngState* rng =
            store.Get<match::ecs::RngState>(match);
        return rng == nullptr ? 0 : rng->op_counter;
    }

    const match::ecs::CardState* State() {
        return store.Get<match::ecs::CardState>(card);
    }
};

}  // namespace

TEST_CASE("choose: seed 42 picks a deterministic member and consumes one draw") {
    Fixture fixture;
    const match::ops::OpResult result =
        fixture.Run(json{{"card", "@card"}, {"attribute", kColor}});
    CHECK(result.status == match::ops::OpStatus::kResolved);
    CHECK(fixture.Counter() == 1);

    const match::ecs::CardState* state = fixture.State();
    REQUIRE(state != nullptr);
    REQUIRE(state->member_overrides.contains("color"));
    CHECK(state->member_overrides.at("color") == "uni:blue");
}

TEST_CASE("choose: a second draw advances the stream") {
    Fixture fixture;
    fixture.Run(json{{"card", "@card"}, {"attribute", kColor}});
    CHECK(fixture.Counter() == 1);

    fixture.Run(json{{"card", "@card"}, {"attribute", kColor}});
    CHECK(fixture.Counter() == 2);
    const match::ecs::CardState* state = fixture.State();
    REQUIRE(state != nullptr);
    REQUIRE(state->member_overrides.contains("color"));
    CHECK(state->member_overrides.at("color") == "uni:red");
}

TEST_CASE("choose: a draw on the previous member is a no-op") {
    Fixture fixture;
    // INFO: seed 42's first draw selects `uni:blue`; dealing blue makes the
    //       draw land on the effective member, so no component is created but
    //       the draw is still consumed.
    fixture.content->kind_slot_members["uni:draw2"] = {{"color", "uni:blue"}};
    const match::ops::OpResult result =
        fixture.Run(json{{"card", "@card"}, {"attribute", kColor}});
    CHECK(result.status == match::ops::OpStatus::kResolved);
    CHECK(result.value.is_null());
    CHECK(result.events.empty());
    CHECK(fixture.Counter() == 1);
    CHECK(fixture.State() == nullptr);
}

TEST_CASE("choose: an explicit from list narrows the candidates") {
    Fixture fixture;
    // INFO: deal a different colour so the narrowed choice is a real write;
    //       the catalogue draw for this seed would land on `uni:blue`.
    fixture.content->kind_slot_members["uni:draw2"] = {{"color", "uni:blue"}};
    const match::ops::OpResult result =
        fixture.Run(json{{"card", "@card"},
                         {"attribute", kColor},
                         {"from", json::array({"uni:red"})}});
    CHECK(result.status == match::ops::OpStatus::kResolved);
    CHECK(fixture.Counter() == 1);
    const match::ecs::CardState* state = fixture.State();
    REQUIRE(state != nullptr);
    REQUIRE(state->member_overrides.contains("color"));
    CHECK(state->member_overrides.at("color") == "uni:red");
}

TEST_CASE("choose: a wrong-attribute candidate is rejected") {
    Fixture fixture;
    const match::ops::OpResult result =
        fixture.Run(json{{"card", "@card"},
                         {"attribute", kColor},
                         {"from", json::array({"uni:green"})}});
    CHECK(result.status == match::ops::OpStatus::kResolved);
    CHECK(result.value.is_null());
    CHECK(result.events.empty());
    CHECK(fixture.Counter() == 0);
    CHECK(fixture.State() == nullptr);
}

TEST_CASE("choose: unknown attributes and missing slots are no-ops") {
    SUBCASE("unknown attribute") {
        Fixture fixture;
        const match::ops::OpResult result =
            fixture.Run(json{{"card", "@card"},
                             {"attribute", "uni:unknown"}});
        CHECK(result.value.is_null());
        CHECK(result.events.empty());
        CHECK(fixture.Counter() == 0);
        CHECK(fixture.State() == nullptr);
    }

    SUBCASE("kind has no slot for the attribute") {
        Fixture fixture("uni:plain");
        fixture.content->kind_slot_members["uni:plain"] = {
            {"shape", "uni:green"}};
        const match::ops::OpResult result =
            fixture.Run(json{{"card", "@card"}, {"attribute", kColor}});
        CHECK(result.value.is_null());
        CHECK(result.events.empty());
        CHECK(fixture.Counter() == 0);
        CHECK(fixture.State() == nullptr);
    }

    SUBCASE("kind has no slots at all") {
        Fixture fixture("uni:plain");
        const match::ops::OpResult result =
            fixture.Run(json{{"card", "@card"}, {"attribute", kColor}});
        CHECK(result.value.is_null());
        CHECK(result.events.empty());
        CHECK(fixture.Counter() == 0);
        CHECK(fixture.State() == nullptr);
    }
}

TEST_CASE("choose: a missing rng_state is a warn-only no-op") {
    Fixture fixture("uni:draw2", false);
    const match::ops::OpResult result =
        fixture.Run(json{{"card", "@card"}, {"attribute", kColor}});
    CHECK(result.status == match::ops::OpStatus::kResolved);
    CHECK(result.value.is_null());
    CHECK(result.events.empty());
    CHECK(fixture.State() == nullptr);
}

TEST_CASE("choose: a present-but-non-array from is a no-op") {
    Fixture fixture;
    const match::ops::OpResult result =
        fixture.Run(json{{"card", "@card"},
                         {"attribute", kColor},
                         {"from", "uni:red"}});
    CHECK(result.value.is_null());
    CHECK(result.events.empty());
    CHECK(fixture.Counter() == 0);
    CHECK(fixture.State() == nullptr);
}

TEST_CASE("choose: card_changed carries the attribute visibility") {
    SUBCASE("public attribute") {
        Fixture fixture;
        fixture.content->attribute_visibility[kColor] = "public";
        const match::ops::OpResult result =
            fixture.Run(json{{"card", "@card"}, {"attribute", kColor}});
        REQUIRE(result.events.size() == 1);
        CHECK(result.events.front().at("type") == "card_changed");
        CHECK(result.events.front().at("payload").at("visibility")
              == "public");
    }

    SUBCASE("undeclared attribute defaults to hidden") {
        Fixture fixture;
        const match::ops::OpResult result =
            fixture.Run(json{{"card", "@card"}, {"attribute", kColor}});
        REQUIRE(result.events.size() == 1);
        CHECK(result.events.front().at("type") == "card_changed");
        CHECK(result.events.front().at("payload").at("visibility")
              == "hidden");
    }
}
