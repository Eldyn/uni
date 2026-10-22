#include <doctest/doctest.h>

#include <match/ops/ops.hpp>
#include <match/status.hpp>

#include <cstdint>
#include <set>
#include <string>
#include <string_view>
#include <vector>

using match::ecs::DurationSpec;
using match::ecs::DurationUnit;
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
    match::ecs::Entity from{};
    match::ecs::Entity to{};

    Fixture() {
        from = store.Create();
        store.Add(from, match::ecs::PlayerInfo{});
        to = store.Create();
        store.Add(to, match::ecs::PlayerInfo{});
    }

    void AddStatus(match::ecs::Entity seat, int32_t magnitude,
                   StackPolicy policy = StackPolicy::kAccumulate,
                   uint32_t cap = 0, DurationSpec duration = {},
                   std::string_view status_id = kStatus, bool hidden = false,
                   bool has_hidden = false) {
        match::status::ApplyRequest request;
        request.status_id = std::string(status_id);
        request.magnitude = magnitude;
        request.has_stack_policy = true;
        request.stack_policy = policy;
        request.cap = cap;
        request.duration = duration;
        request.hidden = hidden;
        request.has_hidden = has_hidden;
        REQUIRE(match::status::Apply(store, seat, request).applied);
    }

    void AddIndependent(match::ecs::Entity seat, int32_t magnitude,
                        DurationSpec duration = {},
                        std::string_view status_id = kStatus,
                        bool hidden = false, bool has_hidden = false) {
        AddStatus(seat, magnitude, StackPolicy::kIndependent, 0, duration,
                  status_id, hidden, has_hidden);
    }

    OpResult Transfer(match::ecs::Entity source, match::ecs::Entity target) {
        OpRuntime runtime = match::ops::MakeDefaultRuntime();
        OpArgs args("transfer_status", json{{"from", "@from"},
                                            {"to", "@to"},
                                            {"status", std::string(kStatus)}});
        args.BindSelector("from", {source});
        args.BindSelector("to", {target});
        return runtime.Invoke("transfer_status", store, args, context);
    }

    OpResult Transfer() { return Transfer(from, to); }

    std::vector<match::ecs::Status> Instances(
        match::ecs::Entity seat) const {
        return match::status::List(store, seat);
    }
};

}  // namespace

TEST_CASE("transfer_status: sums independent instances into an empty target") {
    Fixture fixture;
    fixture.AddIndependent(fixture.from, 2);
    fixture.AddIndependent(fixture.from, 3);
    std::set<uint32_t> expected_ids;
    for (const match::ecs::Status& instance : fixture.Instances(fixture.from)) {
        expected_ids.insert(instance.instance_id);
    }

    const OpResult result = fixture.Transfer();
    CHECK(result.status == match::ops::OpStatus::kResolved);
    CHECK(fixture.Instances(fixture.from).empty());

    const match::ecs::Status* target =
        match::status::Find(fixture.store, fixture.to, kStatus);
    REQUIRE(target != nullptr);
    CHECK(target->magnitude == 5);

    REQUIRE(result.value.is_object());
    CHECK(result.value.at("from").at("index") == fixture.from.index);
    CHECK(result.value.at("to").at("index") == fixture.to.index);
    CHECK(result.value.at("status") == kStatus);
    CHECK(result.value.at("magnitude") == 5);

    REQUIRE(result.events.size() == 3);
    std::set<uint32_t> removed_ids;
    for (std::size_t i = 0; i < 2; ++i) {
        const json& event = result.events[i];
        CHECK(event.at("type") == "status_removed");
        const json& payload = event.at("payload");
        CHECK(payload.at("target").at("index") == fixture.from.index);
        CHECK(payload.at("status_kind") == kStatus);
        const uint32_t instance = payload.at("instance").get<uint32_t>();
        CHECK(instance != 0);
        removed_ids.insert(instance);
    }
    CHECK(removed_ids.size() == 2);
    CHECK(removed_ids == expected_ids);

    const json& applied = result.events.back();
    CHECK(applied.at("type") == "status_applied");
    const json& payload = applied.at("payload");
    CHECK(payload.at("target").at("index") == fixture.to.index);
    CHECK(payload.at("status_kind") == kStatus);
    CHECK(payload.at("magnitude") == 5);
    CHECK(payload.at("duration_unit") == "turns");
    CHECK(payload.at("instance").get<uint32_t>() == target->instance_id);
}

TEST_CASE("transfer_status: accumulates onto an existing target instance") {
    Fixture fixture;
    fixture.AddStatus(fixture.to, 1, StackPolicy::kAccumulate);
    fixture.AddIndependent(fixture.from, 2);
    fixture.AddIndependent(fixture.from, 3);

    const OpResult result = fixture.Transfer();
    const match::ecs::Status* target =
        match::status::Find(fixture.store, fixture.to, kStatus);
    REQUIRE(target != nullptr);
    CHECK(target->magnitude == 6);
    CHECK(target->stack_policy == StackPolicy::kAccumulate);
    CHECK(fixture.Instances(fixture.from).empty());
    CHECK(result.value.at("magnitude") == 5);
    CHECK(result.events.back().at("payload").at("magnitude") == 5);
}

TEST_CASE("transfer_status: a capped target reports only the applied delta") {
    Fixture fixture;
    fixture.AddStatus(fixture.to, 3, StackPolicy::kCap, 4);
    fixture.AddIndependent(fixture.from, 2);

    const OpResult result = fixture.Transfer();
    const match::ecs::Status* target =
        match::status::Find(fixture.store, fixture.to, kStatus);
    REQUIRE(target != nullptr);
    CHECK(target->magnitude == 4);
    CHECK(target->stack_policy == StackPolicy::kCap);
    CHECK(target->cap == 4);
    CHECK(fixture.Instances(fixture.from).empty());
    CHECK(result.value.at("magnitude") == 1);
    CHECK(result.events.back().at("payload").at("magnitude") == 1);
}

TEST_CASE("transfer_status: a full capped target leaves the source intact") {
    Fixture fixture;
    fixture.AddStatus(fixture.to, 4, StackPolicy::kCap, 4);
    fixture.AddIndependent(fixture.from, 2);

    const OpResult result = fixture.Transfer();
    const match::ecs::Status* target =
        match::status::Find(fixture.store, fixture.to, kStatus);
    REQUIRE(target != nullptr);
    CHECK(target->magnitude == 4);
    CHECK(result.value.is_null());
    CHECK(result.events.empty());
    const std::vector<match::ecs::Status> source =
        fixture.Instances(fixture.from);
    REQUIRE(source.size() == 1);
    CHECK(source.front().magnitude == 2);
}

TEST_CASE("transfer_status: an independent target gains a separate instance") {
    Fixture fixture;
    fixture.AddIndependent(fixture.to, 1,
                           DurationSpec{DurationUnit::kRounds, 2});
    fixture.AddIndependent(fixture.from, 2,
                           DurationSpec{DurationUnit::kTurns, 3});

    const OpResult result = fixture.Transfer();
    const std::vector<match::ecs::Status> target =
        fixture.Instances(fixture.to);
    REQUIRE(target.size() == 2);
    CHECK(target[0].magnitude == 1);
    CHECK(target[0].duration.unit == DurationUnit::kRounds);
    CHECK(target[0].duration.value == 2);
    CHECK(target[1].magnitude == 2);
    CHECK(target[1].duration.unit == DurationUnit::kTurns);
    CHECK(target[1].duration.value == 3);
    CHECK(target[1].instance_id != target[0].instance_id);
    CHECK(fixture.Instances(fixture.from).empty());
    CHECK(result.value.at("magnitude") == 2);
}

TEST_CASE("transfer_status: hidden follows a new target instance only") {
    SUBCASE("an empty target inherits the source flag") {
        Fixture fixture;
        fixture.AddIndependent(fixture.from, 2, {}, kStatus, true, true);

        fixture.Transfer();
        const match::ecs::Status* target =
            match::status::Find(fixture.store, fixture.to, kStatus);
        REQUIRE(target != nullptr);
        CHECK(target->hidden);
    }

    SUBCASE("an existing target keeps its own flag") {
        Fixture fixture;
        fixture.AddStatus(fixture.to, 1, StackPolicy::kAccumulate);
        fixture.AddIndependent(fixture.from, 2, {}, kStatus, true, true);

        fixture.Transfer();
        const match::ecs::Status* target =
            match::status::Find(fixture.store, fixture.to, kStatus);
        REQUIRE(target != nullptr);
        CHECK_FALSE(target->hidden);
        CHECK(target->magnitude == 3);
    }
}

TEST_CASE("transfer_status: carries duration to an empty target only") {
    SUBCASE("empty target keeps the source duration") {
        Fixture fixture;
        fixture.AddIndependent(fixture.from, 2,
                               DurationSpec{DurationUnit::kTurns, 3});

        const OpResult result = fixture.Transfer();
        const match::ecs::Status* target =
            match::status::Find(fixture.store, fixture.to, kStatus);
        REQUIRE(target != nullptr);
        CHECK(target->duration.unit == DurationUnit::kTurns);
        CHECK(target->duration.value == 3);
        CHECK(result.events.back().at("payload").at("duration_unit")
              == "turns");
    }

    SUBCASE("existing target keeps its own duration") {
        Fixture fixture;
        fixture.AddStatus(fixture.to, 1, StackPolicy::kReplace, 0,
                          DurationSpec{DurationUnit::kRounds, 2});
        fixture.AddIndependent(fixture.from, 2,
                               DurationSpec{DurationUnit::kTurns, 3});

        fixture.Transfer();
        const match::ecs::Status* target =
            match::status::Find(fixture.store, fixture.to, kStatus);
        REQUIRE(target != nullptr);
        CHECK(target->duration.unit == DurationUnit::kRounds);
        CHECK(target->duration.value == 2);
    }
}

TEST_CASE("transfer_status: a non-positive total leaves the source untouched") {
    SUBCASE("zero magnitude") {
        Fixture fixture;
        fixture.AddIndependent(fixture.from, 0);

        const OpResult result = fixture.Transfer();
        CHECK(result.status == match::ops::OpStatus::kResolved);
        CHECK(result.value.is_null());
        CHECK(result.events.empty());
        const std::vector<match::ecs::Status> source =
            fixture.Instances(fixture.from);
        REQUIRE(source.size() == 1);
        CHECK(source.front().magnitude == 0);
        CHECK(fixture.Instances(fixture.to).empty());
    }

    SUBCASE("negative magnitude") {
        Fixture fixture;
        fixture.AddIndependent(fixture.from, -2);

        const OpResult result = fixture.Transfer();
        CHECK(result.value.is_null());
        CHECK(result.events.empty());
        const std::vector<match::ecs::Status> source =
            fixture.Instances(fixture.from);
        REQUIRE(source.size() == 1);
        CHECK(source.front().magnitude == -2);
        CHECK(fixture.Instances(fixture.to).empty());
    }

    SUBCASE("instances cancel to zero") {
        Fixture fixture;
        fixture.AddIndependent(fixture.from, 2);
        fixture.AddIndependent(fixture.from, -2);

        const OpResult result = fixture.Transfer();
        CHECK(result.value.is_null());
        CHECK(result.events.empty());
        const std::vector<match::ecs::Status> source =
            fixture.Instances(fixture.from);
        REQUIRE(source.size() == 2);
        CHECK(source[0].magnitude == 2);
        CHECK(source[1].magnitude == -2);
        CHECK(fixture.Instances(fixture.to).empty());
    }
}

TEST_CASE("transfer_status: a missing status is a no-op") {
    Fixture fixture;
    fixture.AddStatus(fixture.from, 2, StackPolicy::kAccumulate, 0, {},
                      "uni:shield");
    fixture.AddStatus(fixture.to, 1, StackPolicy::kAccumulate, 0, {},
                      "uni:burn");
    const std::vector<match::ecs::Status> source_before =
        fixture.Instances(fixture.from);
    const std::vector<match::ecs::Status> target_before =
        fixture.Instances(fixture.to);

    const OpResult result = fixture.Transfer();
    CHECK(result.value.is_null());
    CHECK(result.events.empty());
    CHECK(match::status::Find(fixture.store, fixture.from, kStatus) == nullptr);
    CHECK(match::status::Find(fixture.store, fixture.to, kStatus) == nullptr);
    REQUIRE(fixture.Instances(fixture.from).size() == source_before.size());
    REQUIRE(fixture.Instances(fixture.to).size() == target_before.size());
    CHECK(fixture.Instances(fixture.from).front().instance_id
          == source_before.front().instance_id);
    CHECK(fixture.Instances(fixture.to).front().instance_id
          == target_before.front().instance_id);
}

TEST_CASE("transfer_status: from == to is a no-op") {
    Fixture fixture;
    fixture.AddIndependent(fixture.from, 2);
    fixture.AddIndependent(fixture.from, 3);
    const std::vector<match::ecs::Status> before =
        fixture.Instances(fixture.from);

    const OpResult result = fixture.Transfer(fixture.from, fixture.from);
    CHECK(result.status == match::ops::OpStatus::kResolved);
    CHECK(result.value.is_null());
    CHECK(result.events.empty());

    const std::vector<match::ecs::Status> after =
        fixture.Instances(fixture.from);
    REQUIRE(after.size() == before.size());
    for (std::size_t i = 0; i < before.size(); ++i) {
        CHECK(after[i].instance_id == before[i].instance_id);
        CHECK(after[i].magnitude == before[i].magnitude);
    }
}

TEST_CASE("add_status: magnitude is a first-class argument") {
    Fixture fixture;
    OpRuntime runtime = match::ops::MakeDefaultRuntime();
    OpArgs args("apply_status", json{{"target", "@to"},
                                     {"status_kind", "uni:draw_debt"},
                                     {"magnitude", 4}});
    args.BindSelector("target", {fixture.to});
    const OpResult result =
        runtime.Invoke("apply_status", fixture.store, args, fixture.context);
    CHECK(result.status == match::ops::OpStatus::kResolved);
    const match::ecs::Status* applied =
        match::status::Find(fixture.store, fixture.to, "uni:draw_debt");
    REQUIRE(applied != nullptr);
    CHECK(applied->magnitude == 4);
}

TEST_CASE("apply_status: a non-integer magnitude is a no-op") {
    Fixture fixture;
    OpRuntime runtime = match::ops::MakeDefaultRuntime();
    OpArgs args("apply_status", json{{"target", "@to"},
                                     {"status_kind", "uni:draw_debt"},
                                     {"magnitude", "four"}});
    args.BindSelector("target", {fixture.to});
    const OpResult result =
        runtime.Invoke("apply_status", fixture.store, args, fixture.context);
    CHECK(result.status == match::ops::OpStatus::kResolved);
    CHECK(result.value.is_null());
    CHECK(result.events.empty());
    CHECK(fixture.Instances(fixture.to).empty());
}
