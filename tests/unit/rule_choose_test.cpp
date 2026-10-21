#include <doctest/doctest.h>

#include <match/engine/match_assembler.hpp>
#include <match/ops/ops.hpp>

#include <memory>

TEST_CASE("choose sets the member of the named attribute") {
    match::ecs::EntityStore store;
    match::engine::MatchRegistries registries;
    auto content = std::make_shared<match::engine::AssemblyContent>();
    content->member_attribute = {{"uni:red", "uni:color"}, {"uni:blue", "uni:color"}};
    content->kind_slot_members["uni:draw2"] = {{"color", "uni:red"}};
    registries.content = content;

    const match::ecs::Entity match = store.Create();
    store.Add(match, match::ecs::MatchMeta{});
    match::ecs::RngState rng;
    rng.seed = 42;
    store.Add(match, rng);
    registries.match = match;

    const match::ecs::Entity card = store.Create();
    match::ecs::CardIdentity identity;
    identity.kind_id = "uni:draw2";
    store.Add(card, identity);
    store.Add(card, match::ecs::InZone{});

    match::ecs::EventBus bus;
    match::ecs::BudgetLedger budgets;
    match::ops::ResolutionFrame frame;
    match::ops::OpContext context(bus, budgets, frame);
    context.registries = &registries;

    match::ops::OpArgs args("choose", nlohmann::json{
        {"card", "@card"}, {"attribute", "uni:color"}});
    args.BindSelector("card", {card});
    match::ops::OpRuntime runtime = match::ops::MakeDefaultRuntime();
    const match::ops::OpResult result =
        runtime.Invoke("choose", store, args, context);
    CHECK(result.status == match::ops::OpStatus::kResolved);
    const match::ecs::CardState* state = store.Get<match::ecs::CardState>(card);
    REQUIRE(state != nullptr);
    REQUIRE(state->member_overrides.contains("color"));
    const std::string member = state->member_overrides.at("color");
    CHECK((member == "uni:red" || member == "uni:blue"));
}
