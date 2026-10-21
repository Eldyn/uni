#include <doctest/doctest.h>

#include <match/ops/ops.hpp>
#include <match/status.hpp>

using match::ecs::EntityStore;
using match::ops::OpArgs;
using match::ops::OpContext;
using match::ops::OpResult;
using match::ops::OpRuntime;

namespace {

struct Fixture {
    EntityStore store;
    match::ecs::EventBus bus;
    match::ecs::BudgetLedger budgets;
    match::ops::ResolutionFrame frame;
    OpContext context{bus, budgets, frame};
    match::ecs::Entity match{};
    match::ecs::Entity from{};
    match::ecs::Entity to{};

    Fixture() {
        match = store.Create();
        store.Add(match, match::ecs::MatchMeta{});
        from = store.Create();
        store.Add(from, match::ecs::PlayerInfo{});
        to = store.Create();
        store.Add(to, match::ecs::PlayerInfo{});
    }

    void AddDebt(match::ecs::Entity seat, int32_t magnitude) {
        match::status::ApplyRequest request;
        request.status_id = "uni:draw_debt";
        request.magnitude = magnitude;
        request.has_stack_policy = true;
        request.stack_policy = match::ecs::StackPolicy::kAccumulate;
        REQUIRE(match::status::Apply(store, seat, request).applied);
    }
};

}  // namespace

TEST_CASE("transfer_status: moves the summed magnitude") {
    Fixture fixture;
    fixture.AddDebt(fixture.from, 2);
    fixture.AddDebt(fixture.from, 3);
    OpRuntime runtime = match::ops::MakeDefaultRuntime();
    const nlohmann::json raw{{"from", "@from"}, {"to", "@to"}, {"status", "uni:draw_debt"}};
    OpArgs args("transfer_status", raw);
    args.BindSelector("from", {fixture.from});
    args.BindSelector("to", {fixture.to});
    const OpResult result = runtime.Invoke("transfer_status", fixture.store, args, fixture.context);
    CHECK(result.status == match::ops::OpStatus::kResolved);
    CHECK(match::status::Find(fixture.store, fixture.from, "uni:draw_debt") == nullptr);
    const match::ecs::Status* moved =
        match::status::Find(fixture.store, fixture.to, "uni:draw_debt");
    REQUIRE(moved != nullptr);
    CHECK(moved->magnitude == 5);
}

TEST_CASE("add_status: magnitude is a first-class argument") {
    Fixture fixture;
    OpRuntime runtime = match::ops::MakeDefaultRuntime();
    OpArgs args("apply_status", nlohmann::json{{"target", "@to"},
                                               {"status_kind", "uni:draw_debt"},
                                               {"magnitude", 4}});
    args.BindSelector("target", {fixture.to});
    const OpResult result = runtime.Invoke("apply_status", fixture.store, args, fixture.context);
    CHECK(result.status == match::ops::OpStatus::kResolved);
    const match::ecs::Status* applied =
        match::status::Find(fixture.store, fixture.to, "uni:draw_debt");
    REQUIRE(applied != nullptr);
    CHECK(applied->magnitude == 4);
}
