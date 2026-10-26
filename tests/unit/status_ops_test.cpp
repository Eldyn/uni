#include <doctest/doctest.h>

#include <match/engine/match_assembler.hpp>
#include <match/modload/mod_loader.hpp>
#include <match/ops/op_helpers.hpp>
#include <match/ops/ops.hpp>
#include <match/status.hpp>

#include <nlohmann/json.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using match::ecs::BudgetLedger;
using match::ecs::DurationUnit;
using match::ecs::Entity;
using match::ecs::EntityStore;
using match::ecs::EventBus;
using match::ecs::PlayerInfo;
using match::ecs::StackPolicy;
using match::ecs::Status;
using match::ops::MakeDefaultRuntime;
using match::ops::OpArgs;
using match::ops::OpContext;
using match::ops::OpResult;
using match::ops::OpRuntime;
using match::ops::OpStatus;
using match::ops::ResolutionFrame;

using nlohmann::json;

namespace {

Entity AddPlayer(EntityStore& store, const std::string& name, uint32_t seat) {
    Entity entity = store.Create();
    PlayerInfo info;
    info.username = name;
    info.seat = seat;
    store.Add(entity, info);
    return entity;
}

/** INFO: one store/bus/runtime fixture per case. */
struct Harness {
    EntityStore store;
    BudgetLedger ledger;
    EventBus bus = EventBus(std::vector<std::string>{"m"});
    ResolutionFrame frame;
    OpRuntime runtime = MakeDefaultRuntime();

    OpResult Invoke(
        const std::string& op, json raw,
        std::initializer_list<std::pair<std::string, std::vector<Entity>>>
            bindings = {},
        const match::engine::MatchRegistries* registries = nullptr,
        const std::string& mod_id = {}) {
        OpArgs args(op, std::move(raw));
        for (const auto& binding : bindings) {
            args.BindSelector(binding.first, binding.second);
        }
        OpContext ctx(bus, ledger, frame);
        ctx.registries = registries;
        if (!mod_id.empty()) ctx.mod_id = &mod_id;
        return runtime.Invoke(op, store, args, ctx);
    }
};

const json* FindEvent(const OpResult& result, const std::string& type) {
    for (const json& event : result.events) {
        if (event.value("type", std::string()) == type) return &event;
    }
    return nullptr;
}

const Status* FindStatus(EntityStore& store, Entity entity,
                         const std::string& kind) {
    return match::status::Find(store, entity, kind);
}

std::size_t StatusCount(EntityStore& store, Entity entity) {
    return match::status::List(store, entity).size();
}

}  // namespace

TEST_CASE("status_ops: apply_status stores a replace instance and emits") {
    Harness h;
    Entity target = AddPlayer(h.store, "p0", 0);

    const OpResult result = h.Invoke(
        "apply_status",
        json{{"status_kind", "uni:draw_debt"},
             {"params", {{"magnitude", 2}}},
             {"duration", {{"unit", "turns"}, {"value", 3}}}},
        {{"target", {target}}});

    CHECK(result.status == OpStatus::kResolved);
    const Status* status = FindStatus(h.store, target, "uni:draw_debt");
    REQUIRE(status != nullptr);
    CHECK(status->status_id == "uni:draw_debt");
    CHECK(status->magnitude == 2);
    CHECK(status->stack_policy == StackPolicy::kReplace);
    CHECK(status->duration.unit == DurationUnit::kTurns);
    CHECK(status->duration.value == 3);
    CHECK(status->instance_id == 1);
    CHECK(StatusCount(h.store, target) == 1);

    const json* event = FindEvent(result, "status_applied");
    REQUIRE(event != nullptr);
    CHECK((*event)["payload"]["status_kind"] == "uni:draw_debt");
    CHECK((*event)["payload"]["magnitude"] == 2);
    CHECK((*event)["payload"]["duration_unit"] == "turns");
    CHECK((*event)["payload"]["instance"] == 1);
    CHECK((*event)["payload"]["target"]["index"] == target.index);
}

TEST_CASE("status_ops: apply_status defaults magnitude 1 and policy replace") {
    Harness h;
    Entity target = AddPlayer(h.store, "p0", 0);

    const OpResult result = h.Invoke(
        "apply_status", json{{"status_kind", "space:shielded"}},
        {{"target", {target}}});

    CHECK(result.status == OpStatus::kResolved);
    const Status* status = FindStatus(h.store, target, "space:shielded");
    REQUIRE(status != nullptr);
    CHECK(status->magnitude == 1);
    CHECK(status->stack_policy == StackPolicy::kReplace);
    CHECK(status->duration.unit == DurationUnit::kTurns);
    CHECK(status->duration.value == 0);
    CHECK(status->instance_id == 1);
}

TEST_CASE("status_ops: apply_status stack_policy arg overrides existing") {
    Harness h;
    Entity target = AddPlayer(h.store, "p0", 0);

    h.Invoke("apply_status",
             json{{"status_kind", "uni:draw_debt"},
                  {"stack_policy", "accumulate"},
                  {"params", {{"magnitude", 2}}}},
             {{"target", {target}}});

    // INFO: an omitted arg falls back to the existing instance's policy, so
    //       magnitudes still add.
    const OpResult fallback = h.Invoke(
        "apply_status",
        json{{"status_kind", "uni:draw_debt"},
             {"params", {{"magnitude", 3}}}},
        {{"target", {target}}});
    CHECK(fallback.status == OpStatus::kResolved);
    const Status* accumulated =
        FindStatus(h.store, target, "uni:draw_debt");
    REQUIRE(accumulated != nullptr);
    CHECK(accumulated->magnitude == 5);
    CHECK(accumulated->stack_policy == StackPolicy::kAccumulate);

    // INFO: a present arg is authoritative and overrides the stored policy.
    const OpResult result = h.Invoke(
        "apply_status",
        json{{"status_kind", "uni:draw_debt"},
             {"stack_policy", "replace"},
             {"params", {{"magnitude", 4}}}},
        {{"target", {target}}});
    CHECK(result.status == OpStatus::kResolved);
    const Status* replaced = FindStatus(h.store, target, "uni:draw_debt");
    REQUIRE(replaced != nullptr);
    CHECK(replaced->magnitude == 4);
    CHECK(replaced->stack_policy == StackPolicy::kReplace);
    CHECK(replaced->instance_id == 1);
}

TEST_CASE("status_ops: apply_status replace resets magnitude and duration") {
    Harness h;
    Entity target = AddPlayer(h.store, "p0", 0);

    h.Invoke("apply_status",
             json{{"status_kind", "uni:draw_debt"},
                  {"stack_policy", "replace"},
                  {"params", {{"magnitude", 5}}},
                  {"duration", {{"unit", "turns"}, {"value", 3}}}},
             {{"target", {target}}});
    h.Invoke("apply_status",
             json{{"status_kind", "uni:draw_debt"},
                  {"params", {{"magnitude", 2}}},
                  {"duration", {{"unit", "rounds"}, {"value", 7}}}},
             {{"target", {target}}});

    const Status* status = FindStatus(h.store, target, "uni:draw_debt");
    REQUIRE(status != nullptr);
    CHECK(status->magnitude == 2);
    CHECK(status->duration.unit == DurationUnit::kRounds);
    CHECK(status->duration.value == 7);
    CHECK(status->instance_id == 1);
}

TEST_CASE("status_ops: apply_status independent keeps separate instances") {
    Harness h;
    Entity target = AddPlayer(h.store, "p0", 0);

    h.Invoke("apply_status",
             json{{"status_kind", "space:shielded"},
                  {"stack_policy", "independent"},
                  {"params", {{"magnitude", 2}}},
                  {"duration", {{"unit", "turns"}, {"value", 2}}}},
             {{"target", {target}}});
    const Status* first = FindStatus(h.store, target, "space:shielded");
    REQUIRE(first != nullptr);
    const uint32_t first_id = first->instance_id;
    CHECK(first_id == 1);

    h.Invoke("apply_status",
             json{{"status_kind", "space:shielded"},
                  {"stack_policy", "independent"},
                  {"params", {{"magnitude", 3}}},
                  {"duration", {{"unit", "rounds"}, {"value", 5}}}},
             {{"target", {target}}});

    // INFO: true multi-instance — the first instance is retained alongside the
    //       second, each with its own magnitude, duration and instance id.
    CHECK(StatusCount(h.store, target) == 2);
    const Status* retained = match::status::FindByInstance(
        h.store, target, first_id);
    REQUIRE(retained != nullptr);
    CHECK(retained->magnitude == 2);
    CHECK(retained->duration.unit == DurationUnit::kTurns);
    CHECK(retained->duration.value == 2);

    const Status* second = match::status::FindByInstance(
        h.store, target, first_id + 1);
    REQUIRE(second != nullptr);
    CHECK(second->instance_id == first_id + 1);
    CHECK(second->magnitude == 3);
    CHECK(second->duration.unit == DurationUnit::kRounds);
    CHECK(second->duration.value == 5);
    CHECK(second->stack_policy == StackPolicy::kIndependent);
}

TEST_CASE("status_ops: apply_status cap:N accumulates up to the cap") {
    Harness h;
    Entity target = AddPlayer(h.store, "p0", 0);

    h.Invoke("apply_status",
             json{{"status_kind", "uni:draw_debt"},
                  {"stack_policy", "cap:5"},
                  {"params", {{"magnitude", 3}}}},
             {{"target", {target}}});
    const Status* status = FindStatus(h.store, target, "uni:draw_debt");
    REQUIRE(status != nullptr);
    CHECK(status->stack_policy == StackPolicy::kCap);
    CHECK(status->cap == 5);
    CHECK(status->magnitude == 3);

    h.Invoke("apply_status",
             json{{"status_kind", "uni:draw_debt"},
                  {"params", {{"magnitude", 4}}}},
             {{"target", {target}}});
    CHECK(FindStatus(h.store, target, "uni:draw_debt")->magnitude == 5);

    h.Invoke("apply_status",
             json{{"status_kind", "uni:draw_debt"},
                  {"params", {{"magnitude", 1}}}},
             {{"target", {target}}});
    CHECK(FindStatus(h.store, target, "uni:draw_debt")->magnitude == 5);
}

TEST_CASE("status_ops: apply_status a different kind coexists") {
    Harness h;
    Entity target = AddPlayer(h.store, "p0", 0);

    h.Invoke("apply_status",
             json{{"status_kind", "uni:draw_debt"},
                  {"params", {{"magnitude", 2}}}},
             {{"target", {target}}});
    h.Invoke("apply_status",
             json{{"status_kind", "space:shielded"},
                  {"params", {{"magnitude", 4}}}},
             {{"target", {target}}});

    CHECK(StatusCount(h.store, target) == 2);
    const Status* debt = FindStatus(h.store, target, "uni:draw_debt");
    REQUIRE(debt != nullptr);
    CHECK(debt->magnitude == 2);
    CHECK(debt->instance_id == 1);
    const Status* shield = FindStatus(h.store, target, "space:shielded");
    REQUIRE(shield != nullptr);
    CHECK(shield->magnitude == 4);
    CHECK(shield->instance_id == 2);
}

TEST_CASE("status_ops: apply_status compound duration keeps the ms leg") {
    Harness h;
    Entity target = AddPlayer(h.store, "p0", 0);

    h.Invoke("apply_status",
             json{{"status_kind", "space:shielded"},
                  {"duration",
                   json::array(
                       {json{{"unit", "turns"}, {"value", 2}},
                        json{{"unit", "ms"}, {"value", 30000}}})}},
             {{"target", {target}}});

    const Status* status = FindStatus(h.store, target, "space:shielded");
    REQUIRE(status != nullptr);
    CHECK(status->duration.unit == DurationUnit::kMs);
    CHECK(status->duration.value == 30000);
}

TEST_CASE("status_ops: apply_status fail-safe paths leave state untouched") {
    Harness h;
    Entity target = AddPlayer(h.store, "p0", 0);
    Entity dead = AddPlayer(h.store, "ghost", 1);
    h.store.Destroy(dead);

    SUBCASE("unbound selector") {
        const OpResult result =
            h.Invoke("apply_status", json{{"status_kind", "space:shielded"}});
        CHECK(result.status == OpStatus::kResolved);
        CHECK(result.events.empty());
        CHECK(FindStatus(h.store, target, "space:shielded") == nullptr);
    }
    SUBCASE("dead entity") {
        const OpResult result = h.Invoke(
            "apply_status", json{{"status_kind", "space:shielded"}},
            {{"target", {dead}}});
        CHECK(result.status == OpStatus::kResolved);
        CHECK(result.events.empty());
    }
    SUBCASE("empty status_kind") {
        const OpResult result = h.Invoke(
            "apply_status", json{{"status_kind", ""}}, {{"target", {target}}});
        CHECK(result.status == OpStatus::kResolved);
        CHECK(result.events.empty());
    }
    SUBCASE("missing status_kind") {
        const OpResult result =
            h.Invoke("apply_status", json::object(), {{"target", {target}}});
        CHECK(result.status == OpStatus::kResolved);
        CHECK(result.events.empty());
    }
    SUBCASE("invalid stack policy") {
        const OpResult result = h.Invoke(
            "apply_status",
            json{{"status_kind", "space:shielded"}, {"stack_policy", "bogus"}},
            {{"target", {target}}});
        CHECK(result.status == OpStatus::kResolved);
        CHECK(result.events.empty());
        CHECK(FindStatus(h.store, target, "space:shielded") == nullptr);
    }
    SUBCASE("malformed duration") {
        const OpResult result = h.Invoke(
            "apply_status",
            json{{"status_kind", "space:shielded"},
                 {"duration", {{"unit", "eons"}, {"value", 3}}}},
            {{"target", {target}}});
        CHECK(result.status == OpStatus::kResolved);
        CHECK(result.events.empty());
        CHECK(FindStatus(h.store, target, "space:shielded") == nullptr);
    }
}

TEST_CASE("status_ops: remove_status removes by kind and emits") {
    Harness h;
    Entity target = AddPlayer(h.store, "p0", 0);
    h.Invoke("apply_status",
             json{{"status_kind", "uni:draw_debt"},
                  {"params", {{"magnitude", 2}}}},
             {{"target", {target}}});

    const OpResult result = h.Invoke(
        "remove_status", json{{"status_kind", "uni:draw_debt"}},
        {{"target", {target}}});

    CHECK(result.status == OpStatus::kResolved);
    CHECK(FindStatus(h.store, target, "uni:draw_debt") == nullptr);
    CHECK(StatusCount(h.store, target) == 0);
    const json* event = FindEvent(result, "status_removed");
    REQUIRE(event != nullptr);
    CHECK((*event)["payload"]["status_kind"] == "uni:draw_debt");
    CHECK((*event)["payload"]["instance"] == 1);
    CHECK((*event)["payload"]["target"]["index"] == target.index);
}

TEST_CASE("status_ops: remove_status by kind clears every instance") {
    Harness h;
    Entity target = AddPlayer(h.store, "p0", 0);
    h.Invoke("apply_status",
             json{{"status_kind", "space:shielded"},
                  {"stack_policy", "independent"}},
             {{"target", {target}}});
    h.Invoke("apply_status",
             json{{"status_kind", "space:shielded"},
                  {"stack_policy", "independent"}},
             {{"target", {target}}});
    REQUIRE(StatusCount(h.store, target) == 2);

    const OpResult result = h.Invoke(
        "remove_status", json{{"status_kind", "space:shielded"}},
        {{"target", {target}}});

    CHECK(result.status == OpStatus::kResolved);
    CHECK(StatusCount(h.store, target) == 0);
    CHECK(result.events.size() == 2);
    CHECK(FindEvent(result, "status_removed") != nullptr);
}

TEST_CASE("status_ops: remove_status removes by instance id") {
    Harness h;
    Entity target = AddPlayer(h.store, "p0", 0);
    h.Invoke("apply_status",
             json{{"status_kind", "space:shielded"},
                  {"stack_policy", "independent"}},
             {{"target", {target}}});

    SUBCASE("matching instance") {
        const OpResult result = h.Invoke(
            "remove_status", json{{"instance", 1}}, {{"target", {target}}});
        CHECK(result.status == OpStatus::kResolved);
        CHECK(StatusCount(h.store, target) == 0);
        CHECK(FindEvent(result, "status_removed") != nullptr);
    }
    SUBCASE("non-matching instance is a no-op") {
        const OpResult result = h.Invoke(
            "remove_status", json{{"instance", 99}}, {{"target", {target}}});
        CHECK(result.status == OpStatus::kResolved);
        CHECK(result.events.empty());
        CHECK(StatusCount(h.store, target) == 1);
    }
}

TEST_CASE("status_ops: remove_status either_of contract") {
    Harness h;
    Entity target = AddPlayer(h.store, "p0", 0);
    h.Invoke("apply_status", json{{"status_kind", "uni:draw_debt"}},
             {{"target", {target}}});

    SUBCASE("status_kind wins when both are present") {
        const OpResult result = h.Invoke(
            "remove_status",
            json{{"status_kind", "uni:draw_debt"}, {"instance", 99}},
            {{"target", {target}}});
        CHECK(result.status == OpStatus::kResolved);
        CHECK(StatusCount(h.store, target) == 0);
    }
    SUBCASE("neither arg is a no-op") {
        const OpResult result =
            h.Invoke("remove_status", json::object(), {{"target", {target}}});
        CHECK(result.status == OpStatus::kResolved);
        CHECK(result.events.empty());
        CHECK(StatusCount(h.store, target) == 1);
    }
    SUBCASE("mismatched kind is a no-op") {
        const OpResult result = h.Invoke(
            "remove_status", json{{"status_kind", "space:shielded"}},
            {{"target", {target}}});
        CHECK(result.status == OpStatus::kResolved);
        CHECK(result.events.empty());
        CHECK(StatusCount(h.store, target) == 1);
    }
}

TEST_CASE("status_ops: remove_status fail-safe paths are no-ops") {
    Harness h;
    Entity target = AddPlayer(h.store, "p0", 0);
    Entity dead = AddPlayer(h.store, "ghost", 1);
    h.store.Destroy(dead);

    SUBCASE("unbound selector") {
        const OpResult result =
            h.Invoke("remove_status", json{{"status_kind", "space:shielded"}});
        CHECK(result.status == OpStatus::kResolved);
        CHECK(result.events.empty());
    }
    SUBCASE("dead entity") {
        const OpResult result = h.Invoke(
            "remove_status", json{{"status_kind", "space:shielded"}},
            {{"target", {dead}}});
        CHECK(result.status == OpStatus::kResolved);
        CHECK(result.events.empty());
    }
    SUBCASE("no status present") {
        const OpResult result = h.Invoke(
            "remove_status", json{{"status_kind", "space:shielded"}},
            {{"target", {target}}});
        CHECK(result.status == OpStatus::kResolved);
        CHECK(result.events.empty());
    }
    SUBCASE("negative instance is a miss") {
        const OpResult result = h.Invoke(
            "remove_status", json{{"instance", -1}}, {{"target", {target}}});
        CHECK(result.status == OpStatus::kResolved);
        CHECK(result.events.empty());
    }
}

TEST_CASE("status_ops: modify_status adjusts and reports the magnitude") {
    Harness h;
    Entity target = AddPlayer(h.store, "p0", 0);
    h.Invoke("apply_status",
             json{{"status_kind", "uni:draw_debt"},
                  {"stack_policy", "accumulate"},
                  {"params", {{"magnitude", 2}}}},
             {{"target", {target}}});

    const OpResult result = h.Invoke(
        "modify_status",
        json{{"kind", "uni:draw_debt"}, {"delta", 3}},
        {{"target", {target}}});

    CHECK(result.status == OpStatus::kResolved);
    CHECK(FindStatus(h.store, target, "uni:draw_debt")->magnitude == 5);
    CHECK(result.value["magnitude"] == 5);
    CHECK(result.value["delta"] == 3);
    REQUIRE(result.events.size() == 1);
    CHECK(result.events[0]["type"] == "status_modified");
    CHECK(result.events[0]["payload"]["magnitude"] == 5);
    CHECK(result.events[0]["payload"]["delta"] == 3);
}

TEST_CASE("status_ops: modify_status clamps delta to declared bounds") {
    Harness h;
    Entity target = AddPlayer(h.store, "p0", 0);
    h.Invoke("apply_status",
             json{{"status_kind", "uni:draw_debt"},
                  {"stack_policy", "accumulate"}},
             {{"target", {target}}});

    h.Invoke("modify_status",
             json{{"kind", "uni:draw_debt"}, {"delta", 5000}},
             {{"target", {target}}});
    CHECK(FindStatus(h.store, target, "uni:draw_debt")->magnitude == 1001);

    h.Invoke("modify_status",
             json{{"kind", "uni:draw_debt"}, {"delta", -5000}},
             {{"target", {target}}});
    CHECK(FindStatus(h.store, target, "uni:draw_debt")->magnitude == 1);
}

TEST_CASE("status_ops: modify_status respects the cap ceiling") {
    Harness h;
    Entity target = AddPlayer(h.store, "p0", 0);
    h.Invoke("apply_status",
             json{{"status_kind", "uni:draw_debt"},
                  {"stack_policy", "cap:5"},
                  {"params", {{"magnitude", 3}}}},
             {{"target", {target}}});

    h.Invoke("modify_status",
             json{{"kind", "uni:draw_debt"}, {"delta", 10}},
             {{"target", {target}}});
    CHECK(FindStatus(h.store, target, "uni:draw_debt")->magnitude == 5);
}

TEST_CASE("status_ops: modify_status fail-safe paths are no-ops") {
    Harness h;
    Entity target = AddPlayer(h.store, "p0", 0);
    Entity dead = AddPlayer(h.store, "ghost", 1);
    h.store.Destroy(dead);
    h.Invoke("apply_status",
             json{{"status_kind", "uni:draw_debt"},
                  {"params", {{"magnitude", 2}}}},
             {{"target", {target}}});

    SUBCASE("unbound selector") {
        const OpResult result = h.Invoke(
            "modify_status",
            json{{"kind", "uni:draw_debt"}, {"delta", 1}});
        CHECK(result.status == OpStatus::kResolved);
        CHECK(result.value.is_null());
    }
    SUBCASE("dead entity") {
        const OpResult result = h.Invoke(
            "modify_status",
            json{{"kind", "uni:draw_debt"}, {"delta", 1}},
            {{"target", {dead}}});
        CHECK(result.status == OpStatus::kResolved);
        CHECK(result.value.is_null());
    }
    SUBCASE("missing kind") {
        const OpResult result = h.Invoke(
            "modify_status", json{{"delta", 1}}, {{"target", {target}}});
        CHECK(result.status == OpStatus::kResolved);
        CHECK(FindStatus(h.store, target, "uni:draw_debt")->magnitude == 2);
    }
    SUBCASE("mismatched kind") {
        const OpResult result = h.Invoke(
            "modify_status",
            json{{"kind", "space:shielded"}, {"delta", 1}},
            {{"target", {target}}});
        CHECK(result.status == OpStatus::kResolved);
        CHECK(FindStatus(h.store, target, "uni:draw_debt")->magnitude == 2);
    }
    SUBCASE("missing delta") {
        const OpResult result = h.Invoke(
            "modify_status", json{{"kind", "uni:draw_debt"}},
            {{"target", {target}}});
        CHECK(result.status == OpStatus::kResolved);
        CHECK(FindStatus(h.store, target, "uni:draw_debt")->magnitude == 2);
    }
}

namespace {

/** @brief A registries fixture whose content declares one `StatusDef`. */
struct DefFixture {
    match::engine::MatchRegistries registries;
    std::shared_ptr<match::engine::AssemblyContent> content =
        std::make_shared<match::engine::AssemblyContent>();

    explicit DefFixture(match::modload::StatusDef def) {
        content->status_defs[def.status_id] = std::move(def);
        registries.content = content;
    }
};

match::modload::StatusDef MakeStatusDef(const std::string& status_id,
                                        const std::string& stack) {
    match::modload::StatusDef def;
    def.id = status_id.substr(status_id.find(':') + 1);
    def.namespace_id = status_id.substr(0, status_id.find(':'));
    def.status_id = status_id;
    def.stack_policy = stack;
    return def;
}

/** @brief Locate the project root from this file, for the shipped mods. */
std::filesystem::path ProjectRoot() {
    std::filesystem::path path(__FILE__);
    while (!path.empty()) {
        std::error_code error;
        if (std::filesystem::is_directory(path / "contract" / "schemas",
                                          error)) {
            return path;
        }
        std::filesystem::path parent = path.parent_path();
        if (parent == path) break;
        path = parent;
    }
    return {};
}

/** @brief Load the shipped mods and the `uni:classic` deck snapshot. */
bool LoadClassicContent(std::vector<match::modload::LoadedMod>& mods,
                        match::modload::DeckDef& deck) {
    const std::filesystem::path root = ProjectRoot();
    if (root.empty()) return false;
    match::modload::LoadResult load =
        match::modload::ScanModsDirectory((root / "mods").string());
    if (!load.ok()) return false;
    mods = std::move(load.mods);
    for (const match::modload::LoadedMod& mod : mods) {
        for (const match::modload::DeckDef& candidate : mod.decks) {
            if (candidate.deck_id == "uni:classic") deck = candidate;
        }
    }
    return !deck.deck_id.empty();
}

}  // namespace

TEST_CASE("status_ops: add_status resolves the loaded status definition") {
    Harness h;
    Entity target = AddPlayer(h.store, "p0", 0);
    DefFixture fixture(MakeStatusDef("space:frozen", "refresh"));

    const OpResult first = h.Invoke(
        "apply_status",
        json{{"status_kind", "space:frozen"},
             {"magnitude", 2},
             {"duration", {{"unit", "turns"}, {"value", 3}}}},
        {{"target", {target}}}, &fixture.registries);
    CHECK(first.status == OpStatus::kResolved);
    const Status* status = FindStatus(h.store, target, "space:frozen");
    REQUIRE(status != nullptr);
    CHECK(status->stack_policy == StackPolicy::kRefresh);
    CHECK(status->magnitude == 2);

    // INFO: no explicit policy this time: the definition's `refresh` applies,
    //       so the magnitude stays and only the duration resets.
    const OpResult second = h.Invoke(
        "apply_status",
        json{{"status_kind", "space:frozen"},
             {"magnitude", 9},
             {"duration", {{"unit", "rounds"}, {"value", 7}}}},
        {{"target", {target}}}, &fixture.registries);
    CHECK(second.status == OpStatus::kResolved);
    status = FindStatus(h.store, target, "space:frozen");
    REQUIRE(status != nullptr);
    CHECK(status->magnitude == 2);
    CHECK(status->duration.unit == DurationUnit::kRounds);
    CHECK(status->duration.value == 7);
}

TEST_CASE("status_ops: an ignore definition leaves the instance unchanged") {
    Harness h;
    Entity target = AddPlayer(h.store, "p0", 0);
    DefFixture fixture(MakeStatusDef("space:ward", "ignore"));

    h.Invoke("apply_status",
             json{{"status_kind", "space:ward"},
                  {"magnitude", 3},
                  {"duration", {{"unit", "turns"}, {"value", 2}}}},
             {{"target", {target}}}, &fixture.registries);

    const OpResult second = h.Invoke(
        "apply_status",
        json{{"status_kind", "space:ward"},
             {"magnitude", 8},
             {"duration", {{"unit", "rounds"}, {"value", 9}}}},
        {{"target", {target}}}, &fixture.registries);
    CHECK(second.status == OpStatus::kResolved);
    const Status* status = FindStatus(h.store, target, "space:ward");
    REQUIRE(status != nullptr);
    CHECK(status->magnitude == 3);
    CHECK(status->duration.unit == DurationUnit::kTurns);
    CHECK(status->duration.value == 2);
    CHECK(status->stack_policy == StackPolicy::kIgnore);
}

TEST_CASE("status_ops: an explicit stack_policy arg beats the definition") {
    Harness h;
    Entity target = AddPlayer(h.store, "p0", 0);
    DefFixture fixture(MakeStatusDef("space:ward", "ignore"));

    const OpResult result = h.Invoke(
        "apply_status",
        json{{"status_kind", "space:ward"},
             {"magnitude", 4},
             {"stack_policy", "accumulate"}},
        {{"target", {target}}}, &fixture.registries);
    CHECK(result.status == OpStatus::kResolved);
    const Status* status = FindStatus(h.store, target, "space:ward");
    REQUIRE(status != nullptr);
    CHECK(status->stack_policy == StackPolicy::kAccumulate);
}

TEST_CASE("status_ops: a hidden definition marks the applied instance") {
    Harness h;
    Entity target = AddPlayer(h.store, "p0", 0);
    match::modload::StatusDef def = MakeStatusDef("space:curse", "replace");
    def.visibility = "hidden";
    def.hidden = true;
    DefFixture fixture(def);

    h.Invoke("apply_status",
             json{{"status_kind", "space:curse"}, {"magnitude", 1}},
             {{"target", {target}}}, &fixture.registries);
    const Status* status = FindStatus(h.store, target, "space:curse");
    REQUIRE(status != nullptr);
    CHECK(status->hidden);
    CHECK(match::status::IsHidden(h.store, target, "space:curse"));
}

TEST_CASE("status_ops: a bare status ref resolves the loaded definition") {
    Harness h;
    Entity target = AddPlayer(h.store, "p0", 0);
    DefFixture fixture(MakeStatusDef("space:frozen", "refresh"));

    const OpResult first = h.Invoke(
        "apply_status",
        json{{"status_kind", "frozen"},
             {"magnitude", 2},
             {"duration", {{"unit", "turns"}, {"value", 3}}}},
        {{"target", {target}}}, &fixture.registries, "space");
    CHECK(first.status == OpStatus::kResolved);
    const Status* status = FindStatus(h.store, target, "space:frozen");
    REQUIRE(status != nullptr);
    CHECK(status->status_id == "space:frozen");
    CHECK(status->stack_policy == StackPolicy::kRefresh);
    CHECK(status->magnitude == 2);

    // INFO: the definition's `refresh` applies through the bare ref too.
    h.Invoke("apply_status",
             json{{"status_kind", "frozen"}, {"magnitude", 9}},
             {{"target", {target}}}, &fixture.registries, "space");
    status = FindStatus(h.store, target, "space:frozen");
    REQUIRE(status != nullptr);
    CHECK(status->magnitude == 2);
    CHECK(StatusCount(h.store, target) == 1);
}

TEST_CASE("status_ops: an unresolvable bare status ref is rejected") {
    Harness h;
    Entity target = AddPlayer(h.store, "p0", 0);
    DefFixture fixture(MakeStatusDef("space:frozen", "replace"));

    const OpResult bare = h.Invoke(
        "apply_status", json{{"status_kind", "missing"}, {"magnitude", 1}},
        {{"target", {target}}}, &fixture.registries, "space");
    CHECK(bare.status == OpStatus::kResolved);
    CHECK(bare.value.is_null());
    CHECK(bare.events.empty());
    CHECK(StatusCount(h.store, target) == 0);

    // INFO: a qualified ref without a definition stays usable, as legacy
    //       content predates the status registry.
    h.Invoke("apply_status",
             json{{"status_kind", "space:legacy"}, {"magnitude", 1}},
             {{"target", {target}}}, &fixture.registries, "space");
    const Status* legacy = FindStatus(h.store, target, "space:legacy");
    REQUIRE(legacy != nullptr);
    CHECK(legacy->status_id == "space:legacy");
}

TEST_CASE("status_ops: a loaded mod status definition drives add_status") {
    std::vector<match::modload::LoadedMod> mods;
    match::modload::DeckDef deck;
    REQUIRE(LoadClassicContent(mods, deck));

    match::engine::AssemblyContentResult prepared =
        match::engine::MatchAssembler::PrepareContent(mods, deck);
    REQUIRE(prepared.ok());
    const auto debt = prepared.content->status_defs.find("uni:draw_debt");
    REQUIRE(debt != prepared.content->status_defs.end());
    CHECK(debt->second.stack_policy == "accumulate");

    match::engine::MatchRegistries registries;
    registries.content = prepared.content;

    Harness h;
    Entity target = AddPlayer(h.store, "p0", 0);
    // INFO: the bare v1 ref resolves through the invoking mod, so the loaded
    //       `accumulate` definition (not the stored default) applies.
    h.Invoke("apply_status",
             json{{"status_kind", "draw_debt"}, {"magnitude", 2}},
             {{"target", {target}}}, &registries, "uni");
    h.Invoke("apply_status",
             json{{"status_kind", "draw_debt"}, {"magnitude", 9}},
             {{"target", {target}}}, &registries, "uni");

    const Status* status = FindStatus(h.store, target, "uni:draw_debt");
    REQUIRE(status != nullptr);
    CHECK(status->status_id == "uni:draw_debt");
    CHECK(status->stack_policy == StackPolicy::kAccumulate);
    CHECK(status->magnitude == 11);
    CHECK(StatusCount(h.store, target) == 1);
}
