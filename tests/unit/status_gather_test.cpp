#include <doctest/doctest.h>

#include <match/ops/ops.hpp>
#include <match/status.hpp>

#include <cstdint>
#include <string>
#include <vector>

using match::ecs::EntityStore;
using match::ecs::StackPolicy;
using match::ops::OpArgs;
using match::ops::OpContext;
using match::ops::OpResult;
using match::ops::OpRuntime;
using nlohmann::json;

namespace {

const char kStatus[] = "uni:draw_debt";

struct Fixture {
    EntityStore store;
    match::ecs::EventBus bus;
    match::ecs::BudgetLedger budgets;
    match::ops::ResolutionFrame frame;
    OpContext context{bus, budgets, frame};
    match::ecs::Entity ana{};
    match::ecs::Entity bo{};
    match::ecs::Entity cy{};

    Fixture() {
        ana = AddSeat();
        bo = AddSeat();
        cy = AddSeat();
    }

    match::ecs::Entity AddSeat() {
        const match::ecs::Entity seat = store.Create();
        store.Add(seat, match::ecs::PlayerInfo{});
        return seat;
    }

    void AddDebt(match::ecs::Entity seat, int32_t magnitude,
                 StackPolicy policy = StackPolicy::kAccumulate) {
        match::status::ApplyRequest request;
        request.status_id = kStatus;
        request.magnitude = magnitude;
        request.has_stack_policy = true;
        request.stack_policy = policy;
        REQUIRE(match::status::Apply(store, seat, request).applied);
    }

    int32_t DebtOf(match::ecs::Entity seat) const {
        int32_t total = 0;
        for (const match::ecs::Status& instance : match::status::List(store, seat)) {
            if (instance.status_id == kStatus) total += instance.magnitude;
        }
        return total;
    }

    OpResult Gather(match::ecs::Entity into, json extra = json::object(),
                    std::vector<match::ecs::Entity> except = {}) {
        OpRuntime runtime = match::ops::MakeDefaultRuntime();
        json raw = {{"into", "@into"}, {"status", std::string(kStatus)}};
        raw.update(extra);
        OpArgs args("gather_status", raw);
        args.BindSelector("into", {into});
        if (!except.empty()) args.BindSelector("except", except);
        return runtime.Invoke("gather_status", store, args, context);
    }
};

std::vector<std::string> EventTypes(const OpResult& result) {
    std::vector<std::string> types;
    for (const json& event : result.events) types.push_back(event.value("type", ""));
    return types;
}

}  // namespace

TEST_CASE("gather_status: sums every other seat and adds onto the target") {
    Fixture f;
    f.AddDebt(f.ana, 2);
    f.AddDebt(f.cy, 4);
    f.AddDebt(f.bo, 1);

    const OpResult result = f.Gather(f.bo, {{"add", 2}});
    CHECK(f.DebtOf(f.ana) == 0);
    CHECK(f.DebtOf(f.cy) == 0);
    CHECK(f.DebtOf(f.bo) == 9);
    CHECK(EventTypes(result) ==
          std::vector<std::string>{"status_removed", "status_removed", "status_applied"});
    const json& applied = result.events.back()["payload"];
    CHECK(applied["magnitude"] == 9);
    CHECK(applied["duration_unit"].is_string());
}

TEST_CASE("gather_status: add alone creates the debt on an empty target") {
    Fixture f;
    const OpResult result = f.Gather(f.bo, {{"add", 4}});
    CHECK(f.DebtOf(f.bo) == 4);
    CHECK(EventTypes(result) == std::vector<std::string>{"status_applied"});
}

TEST_CASE("gather_status: gathering without add moves the debt") {
    Fixture f;
    f.AddDebt(f.ana, 3);
    f.Gather(f.cy);
    CHECK(f.DebtOf(f.ana) == 0);
    CHECK(f.DebtOf(f.cy) == 3);
}

TEST_CASE("gather_status: a non-positive total changes nothing") {
    Fixture f;
    f.AddDebt(f.bo, 2);
    const OpResult result = f.Gather(f.bo);
    CHECK(result.events.empty());
    CHECK(f.DebtOf(f.bo) == 2);

    f.AddDebt(f.ana, 1);
    const OpResult negative = f.Gather(f.cy, {{"add", -5}});
    CHECK(negative.events.empty());
    CHECK(f.DebtOf(f.ana) == 1);
    CHECK(f.DebtOf(f.cy) == 0);
}

TEST_CASE("gather_status: except seats keep their debt") {
    Fixture f;
    f.AddDebt(f.ana, 2);
    f.AddDebt(f.cy, 5);
    f.Gather(f.bo, json::object(), {f.ana});
    CHECK(f.DebtOf(f.ana) == 2);
    CHECK(f.DebtOf(f.cy) == 0);
    CHECK(f.DebtOf(f.bo) == 5);
}

TEST_CASE("gather_status: a missing target or status is a no-op") {
    Fixture f;
    f.AddDebt(f.ana, 2);
    OpRuntime runtime = match::ops::MakeDefaultRuntime();

    OpArgs unbound("gather_status", json{{"into", "@into"}, {"status", kStatus}});
    CHECK(runtime.Invoke("gather_status", f.store, unbound, f.context).events.empty());

    OpArgs blank("gather_status", json{{"into", "@into"}, {"status", ""}});
    blank.BindSelector("into", {f.bo});
    CHECK(runtime.Invoke("gather_status", f.store, blank, f.context).events.empty());
    CHECK(f.DebtOf(f.ana) == 2);
}
