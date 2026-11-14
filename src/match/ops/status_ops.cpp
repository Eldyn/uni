#include <match/engine/match_assembler.hpp>
#include <match/ops/op_helpers.hpp>
#include <match/ops/ops.hpp>
#include <match/saturate.hpp>
#include <match/status.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

/**
 * @file status_ops.cpp
 * @brief Status op bodies.
 *
 * Every body is a total, bounded function over the store: it reads its
 * declared args through the fail-safe `OpArgs` getters, addresses statuses
 * through the `match::status` helper API (the additive `status_list`
 * component), and emits event descriptors via `MakeEvent`. A missing or
 * unbound selector, a dead entity, a malformed duration or an unknown stack
 * policy is a fail-safe `kResolved` no-op, never a crash.
 *
 * The op layer fix-round-1 rule preserved: a present `stack_policy` arg is
 * authoritative; an absent arg falls back to the stored policy (then
 * `replace`). `independent` now appends a real second instance with its own
 * duration, instead of overwriting the one the store slot.
 */

namespace match::ops::detail {
namespace {

using nlohmann::json;

/** @brief Entity handle as a JSON object. */
json EntityJson(ecs::Entity entity) {
    return json{{"index", entity.index}, {"generation", entity.generation}};
}

/** @brief Wire token for a duration unit. */
std::string_view UnitToken(ecs::DurationUnit unit) {
    switch (unit) {
        case ecs::DurationUnit::kMs:
            return "ms";
        case ecs::DurationUnit::kTurns:
            return "turns";
        case ecs::DurationUnit::kRounds:
            return "rounds";
        case ecs::DurationUnit::kCardsPlayed:
            return "cards_played";
    }
    return "turns";
}

/** @brief Parse an unit token; false on an unknown token. */
bool ParseUnit(const std::string& token, ecs::DurationUnit& out) {
    if (token == "ms") {
        out = ecs::DurationUnit::kMs;
    } else if (token == "turns") {
        out = ecs::DurationUnit::kTurns;
    } else if (token == "rounds") {
        out = ecs::DurationUnit::kRounds;
    } else if (token == "cards_played") {
        out = ecs::DurationUnit::kCardsPlayed;
    } else {
        return false;
    }
    return true;
}

/** @brief Parse one `{unit, value}` leg; false on a malformed leg. */
bool ParseDurationLeg(const json& leg, ecs::DurationSpec& out) {
    if (!leg.is_object()) return false;
    const auto unit_it = leg.find("unit");
    const auto value_it = leg.find("value");
    if (unit_it == leg.end() || value_it == leg.end()) return false;
    if (!unit_it->is_string() || !value_it->is_number_integer()) return false;
    ecs::DurationUnit unit{};
    if (!ParseUnit(unit_it->get<std::string>(), unit)) return false;
    const int64_t value = value_it->get<int64_t>();
    if (value < 0) return false;
    out.unit = unit;
    out.value = value;
    return true;
}

/**
 * @brief Parse a `duration` arg (object or compound array) to one leg.
 *
 * The store's `Status.duration` is a single `DurationSpec`, so a compound
 * duration collapses to the leg that would elapse first: the smallest `ms` leg
 * when one exists, otherwise the smallest value among the remaining units.
 * Every leg must be well formed or the whole parse fails (fail-safe no-op). The
 * timer layer owns true compound-duration evaluation.
 */
bool ParseDuration(const json& duration, ecs::DurationSpec& out) {
    if (duration.is_object()) return ParseDurationLeg(duration, out);
    if (!duration.is_array() || duration.empty()) return false;

    bool have = false;
    bool best_is_ms = false;
    ecs::DurationSpec best{};
    for (const json& leg : duration) {
        ecs::DurationSpec parsed{};
        if (!ParseDurationLeg(leg, parsed)) return false;
        const bool is_ms = parsed.unit == ecs::DurationUnit::kMs;
        if (!have) {
            best = parsed;
            best_is_ms = is_ms;
            have = true;
            continue;
        }
        if (is_ms && !best_is_ms) {
            best = parsed;
            best_is_ms = true;
        } else if (is_ms == best_is_ms && parsed.value < best.value) {
            best = parsed;
        }
    }
    if (!have) return false;
    out = best;
    return true;
}

/**
 * @brief Parse a `kStackPolicy` token into its enum.
 *
 * The token grammar is frozen by `modload::IsValidStackPolicy`: the closed set
 * `replace|accumulate|refresh|ignore`. `cap:N` and `independent` are no longer
 * authorable, so a status a definition may declare is always a token a step
 * may pass.
 */
bool ParseStackPolicy(const std::string& token, ecs::StackPolicy& policy,
                      uint32_t& cap) {
    const std::optional<status::StackSpec> spec =
        status::ParseStackToken(token);
    if (!spec.has_value()) return false;
    policy = spec->policy;
    cap = spec->cap;
    return true;
}

/**
 * @brief Applied magnitude from `params` (`params.magnitude`), default 1.
 *
 * `params` is optional and its shape is not schema-validated for a magnitude,
 * so a missing / non-integer value falls back to 1 (documented seam: The timer
 * layer may broaden the parameter vocabulary).
 */
int32_t MagnitudeFrom(const json* params) {
    if (params == nullptr || !params->is_object()) return 1;
    const auto it = params->find("magnitude");
    if (it == params->end() || !it->is_number_integer()) return 1;
    const int64_t value = it->get<int64_t>();
    if (value > std::numeric_limits<int32_t>::max()) {
        return std::numeric_limits<int32_t>::max();
    }
    if (value < std::numeric_limits<int32_t>::min()) {
        return std::numeric_limits<int32_t>::min();
    }
    return static_cast<int32_t>(value);
}

/** @brief Clamp `value` into the declared bounds of `spec` (fail-safe). */
int64_t ClampToDeclaredBounds(const modload::ArgSpec* spec, int64_t value) {
    if (spec == nullptr || !spec->has_bounds) return value;
    const int64_t lo = static_cast<int64_t>(spec->min_value);
    const int64_t hi = static_cast<int64_t>(spec->max_value);
    if (value < lo) return lo;
    if (value > hi) return hi;
    return value;
}

/**
 * @brief Resolve a `status` ref to its loaded definition and full id.
 *
 * A token with `:` is exact. A bare token is scoped to the invoking mod
 * (`namespace:ref`), matching the verifier's normalization; failing that it
 * tail-matches exactly one loaded `namespace:id`. A bare token that resolves
 * to nothing returns null, so the caller rejects it instead of storing an id
 * no definition describes. `resolved_id` receives the full id.
 */
const modload::StatusDef* ResolveStatusDef(
    const std::map<std::string, modload::StatusDef, std::less<>>* defs,
    const std::string& ref, const std::string* invoking_mod,
    std::string& resolved_id) {
    if (defs == nullptr) return nullptr;
    if (const auto exact = defs->find(ref); exact != defs->end()) {
        resolved_id = exact->first;
        return &exact->second;
    }
    if (ref.find(':') != std::string::npos) return nullptr;

    if (invoking_mod != nullptr && !invoking_mod->empty()) {
        if (const auto scoped = defs->find(*invoking_mod + ":" + ref);
            scoped != defs->end()) {
            resolved_id = scoped->first;
            return &scoped->second;
        }
    }

    const modload::StatusDef* unique = nullptr;
    for (const auto& [full, definition] : *defs) {
        const bool tail_match =
            full.size() > ref.size() + 1
            && full.compare(full.size() - ref.size(), ref.size(), ref) == 0
            && full[full.size() - ref.size() - 1] == ':';
        if (!tail_match) continue;
        if (unique != nullptr) return nullptr;  // ambiguous: fail closed
        unique = &definition;
        resolved_id = full;
    }
    return unique;
}

/**
 * @brief Normalize a status ref against the loaded definitions.
 *
 * Returns false when the op must fail closed: a bare token no definition
 * describes (a qualified token without a definition stays usable for legacy
 * content that predates the status registry).
 */
bool NormalizeStatusRef(const OpContext& ctx, const std::string& raw,
                        std::string& full_id,
                        const modload::StatusDef*& definition) {
    const engine::AssemblyContent* content =
        ctx.registries == nullptr ? nullptr : ctx.registries->content.get();
    full_id = raw;
    definition = ResolveStatusDef(
        content == nullptr ? nullptr : &content->status_defs, raw,
        ctx.mod_id, full_id);
    if (definition != nullptr) return true;
    return raw.find(':') != std::string::npos;
}

/** @brief `NormalizeStatusRef` for the ops that only need the full id. */
bool NormalizeStatusId(const OpContext& ctx, const std::string& raw,
                       std::string& full_id) {
    const modload::StatusDef* definition = nullptr;
    return NormalizeStatusRef(ctx, raw, full_id, definition);
}

}  // namespace

OpResult OpApplyStatus(ecs::EntityStore& store, const OpArgs& args,
                       OpContext& ctx) {
    const std::optional<ecs::Entity> target = args.FirstEntity("target");
    if (!target.has_value() || !store.IsAlive(*target)) {
        return OpResult::Resolved();
    }

    std::string raw_kind;
    if (!args.GetString("status_kind", raw_kind) || raw_kind.empty()) {
        return OpResult::Resolved();
    }

    // INFO: the stored id is the full `namespace:id`; a bare v1 ref is
    //       normalized through the invoking mod, and a bare ref no definition
    //       describes is rejected rather than stored without its policy.
    std::string kind;
    const modload::StatusDef* definition = nullptr;
    if (!NormalizeStatusRef(ctx, raw_kind, kind, definition)) {
        return OpResult::Resolved();
    }

    // INFO: duration is optional; absent means "no duration leg stored". A
    //       present-but-malformed duration is a fail-safe no-op. When the step
    //       supplies none, a loaded definition's v1 `duration` is the default
    //       leg (`until_removed` maps to no expiry); an unknown token keeps the
    //       engine default so a hand-built definition cannot arm a bogus leg.
    ecs::DurationSpec duration{ecs::DurationUnit::kTurns, 0};
    const json* raw_duration = args.GetObject("duration");
    if (raw_duration == nullptr) raw_duration = args.GetArray("duration");
    if (raw_duration != nullptr && !ParseDuration(*raw_duration, duration)) {
        return OpResult::Resolved();
    }
    if (raw_duration == nullptr && definition != nullptr) {
        const std::optional<ecs::DurationSpec> declared =
            status::ParseStatusDuration(definition->duration);
        if (declared.has_value()) duration = *declared;
    }

    status::ApplyRequest request;
    request.status_id = kind;
    int64_t magnitude = 0;
    if (args.Has("magnitude")) {
        // INFO: a present-but-malformed magnitude is a fail-safe no-op rather
        //       than a silent fallback to the `params` default.
        if (!args.GetInt("magnitude", magnitude)) return OpResult::Resolved();
        if (magnitude > std::numeric_limits<int32_t>::max()) {
            magnitude = std::numeric_limits<int32_t>::max();
        }
        if (magnitude < std::numeric_limits<int32_t>::min()) {
            magnitude = std::numeric_limits<int32_t>::min();
        }
        request.magnitude = static_cast<int32_t>(magnitude);
    } else {
        request.magnitude = MagnitudeFrom(args.GetObject("params"));
    }
    request.duration = duration;

    // INFO: stack_policy is optional; an explicit arg wins. Absent, the loaded
    //       status definition supplies its `stack`/`stack_policy` token and
    //       privacy flag; without a definition the stored policy (then
    //       "replace") applies inside `status::Apply`. A present-but-invalid
    //       token is a fail-safe no-op.
    std::string policy_token;
    if (!args.GetString("stack_policy", policy_token)) {
        if (args.Has("stack_policy")) return OpResult::Resolved();
        if (definition != nullptr) {
            const std::optional<status::StackSpec> spec =
                status::ParseStackToken(definition->stack_policy);
            if (spec.has_value()) {
                request.stack_policy = spec->policy;
                request.cap = spec->cap;
                request.has_stack_policy = true;
            }
        }
    } else {
        if (!ParseStackPolicy(policy_token, request.stack_policy,
                              request.cap)) {
            return OpResult::Resolved();
        }
        request.has_stack_policy = true;
    }
    if (definition != nullptr) {
        request.hidden = definition->hidden;
        request.has_hidden = true;
    }

    const status::ApplyResult applied = status::Apply(store, *target, request);
    if (!applied.applied) return OpResult::Resolved();

    const std::string duration_unit(UnitToken(applied.duration.unit));
    json payload = {{"target", EntityJson(*target)},
                    {"status_kind", applied.status_id},
                    {"magnitude", applied.magnitude},
                    {"duration_unit", duration_unit},
                    {"instance", applied.instance_id}};
    OpResult result = OpResult::Resolved(payload);
    result.events.push_back(MakeEvent("status_applied", payload));
    return result;
}

OpResult OpRemoveStatus(ecs::EntityStore& store, const OpArgs& args,
                        OpContext& ctx) {
    const std::optional<ecs::Entity> target = args.FirstEntity("target");
    if (!target.has_value() || !store.IsAlive(*target)) {
        return OpResult::Resolved();
    }

    // INFO: catalog `either_of` {status_kind, instance}; `status_kind` wins
    //       when both are present. Negative / out-of-range instance ids are a
    //       fail-safe miss. A kind removes every instance of that kind (the
    //       cleanse semantics under true multi-instance storage); an instance
    //       removes exactly one.
    std::string raw_kind;
    const bool has_kind =
        args.GetString("status_kind", raw_kind) && !raw_kind.empty();
    int64_t instance = 0;
    const bool has_instance = args.GetInt("instance", instance)
        && instance >= 0
        && instance <= static_cast<int64_t>(
               std::numeric_limits<uint32_t>::max());

    if (has_kind) {
        std::string kind;
        if (!NormalizeStatusId(ctx, raw_kind, kind)) {
            return OpResult::Resolved();
        }
        const std::vector<ecs::Status> removed =
            status::Remove(store, *target, kind);
        if (removed.empty()) return OpResult::Resolved();
        OpResult result = OpResult::Resolved(
            json{{"target", EntityJson(*target)},
                 {"status_kind", removed.front().status_id},
                 {"instance", removed.front().instance_id}});
        for (const ecs::Status& entry : removed) {
            json payload = {{"target", EntityJson(*target)},
                            {"status_kind", entry.status_id},
                            {"instance", entry.instance_id}};
            result.events.push_back(MakeEvent("status_removed", payload));
        }
        return result;
    }
    if (has_instance) {
        const std::optional<ecs::Status> removed =
            status::RemoveByInstance(store, *target,
                                     static_cast<uint32_t>(instance));
        if (!removed.has_value()) return OpResult::Resolved();
        json payload = {{"target", EntityJson(*target)},
                        {"status_kind", removed->status_id},
                        {"instance", removed->instance_id}};
        OpResult result = OpResult::Resolved(payload);
        result.events.push_back(MakeEvent("status_removed", payload));
        return result;
    }
    return OpResult::Resolved();
}

OpResult OpModifyStatus(ecs::EntityStore& store, const OpArgs& args,
                        OpContext& ctx) {
    const std::optional<ecs::Entity> target = args.FirstEntity("target");
    if (!target.has_value() || !store.IsAlive(*target)) {
        return OpResult::Resolved();
    }

    std::string raw_kind;
    if (!args.GetString("kind", raw_kind) || raw_kind.empty()) {
        return OpResult::Resolved();
    }
    std::string kind;
    if (!NormalizeStatusId(ctx, raw_kind, kind)) {
        return OpResult::Resolved();
    }
    int64_t raw_delta = 0;
    if (!args.GetInt("delta", raw_delta)) return OpResult::Resolved();
    // INFO: delta is declared IntArg(-1000, 1000); the validator rejects an
    //       out-of-range literal at load time, and this clamps as a runtime
    //       fail-safe so a stray value cannot exceed the declared adjustment
    //       budget.
    const int64_t delta =
        ClampToDeclaredBounds(args.Spec("delta"), raw_delta);

    // INFO: every instance of `kind` is adjusted (cap-clamped); the reported
    //       magnitude and instance id are the first adjusted instance's.
    const std::optional<status::ModifyResult> modified =
        status::Modify(store, *target, kind, delta);
    if (!modified.has_value() || modified->adjusted.empty()) {
        return OpResult::Resolved();
    }
    const ecs::Status& first = modified->adjusted.front();

    const json payload = {{"target", EntityJson(*target)},
                          {"status_kind", first.status_id},
                          {"magnitude", first.magnitude},
                          {"delta", delta},
                          {"instance", first.instance_id}};
    OpResult result = OpResult::Resolved(payload);
    result.events.push_back(MakeEvent("status_modified", payload));
    return result;
}

OpResult OpTransferStatus(ecs::EntityStore& store, const OpArgs& args,
                          OpContext& ctx) {
    const std::optional<ecs::Entity> from = args.FirstEntity("from");
    const std::optional<ecs::Entity> to = args.FirstEntity("to");
    if (!from.has_value() || !to.has_value()) return OpResult::Resolved();
    std::string raw_status_id;
    if (!args.GetString("status", raw_status_id) || raw_status_id.empty()) {
        return OpResult::Resolved();
    }
    std::string status_id;
    if (!NormalizeStatusId(ctx, raw_status_id, status_id)) {
        return OpResult::Resolved();
    }
    const StatusMove move =
        MoveStatusInstances(store, *from, *to, status_id);
    if (!move.moved) return OpResult::Resolved();
    OpResult result = OpResult::Resolved(
        json{{"from", EntityJson(*from)}, {"to", EntityJson(*to)},
             {"status", status_id}, {"magnitude", move.magnitude}});
    for (const ecs::Status& removed : move.removed) {
        result.events.push_back(MakeEvent(
            "status_removed",
            json{{"target", EntityJson(*from)},
                 {"status_kind", removed.status_id},
                 {"instance", removed.instance_id}}));
    }
    const std::string duration_unit(UnitToken(move.applied.duration.unit));
    result.events.push_back(MakeEvent(
        "status_applied",
        json{{"target", EntityJson(*to)},
             {"status_kind", move.applied.status_id},
             {"magnitude", move.magnitude},
             {"duration_unit", duration_unit},
             {"instance", move.applied.instance_id}}));
    return result;
}

OpResult OpGatherStatus(ecs::EntityStore& store, const OpArgs& args,
                        OpContext& ctx) {
    const std::optional<ecs::Entity> into = args.FirstEntity("into");
    if (!into.has_value() || !store.IsAlive(*into)) return OpResult::Resolved();
    std::string raw_status_id;
    if (!args.GetString("status", raw_status_id) || raw_status_id.empty()) {
        return OpResult::Resolved();
    }
    std::string status_id;
    if (!NormalizeStatusId(ctx, raw_status_id, status_id)) {
        return OpResult::Resolved();
    }
    int64_t add = 0;
    if (args.Has("add") && !args.GetInt("add", add)) return OpResult::Resolved();

    std::vector<ecs::Entity> skipped = {*into};
    if (const std::vector<ecs::Entity>* excluded = args.FindEntities("except")) {
        skipped.insert(skipped.end(), excluded->begin(), excluded->end());
    }
    const auto is_skipped = [&skipped](ecs::Entity seat) {
        return std::find(skipped.begin(), skipped.end(), seat) != skipped.end();
    };

    // INFO: read first; a non-positive total mutates nothing, so a rejected
    //       gather cannot lose debt that sits on another seat.
    std::vector<ecs::Entity> sources;
    int64_t total = add;
    for (ecs::Entity seat : store.EntitiesWith<ecs::PlayerInfo>()) {
        if (is_skipped(seat)) continue;
        for (const ecs::Status& instance : status::List(store, seat)) {
            if (std::string_view(instance.status_id) != status_id) continue;
            total = SaturatingAdd(total, instance.magnitude);
            if (sources.empty() || sources.back() != seat) sources.push_back(seat);
        }
    }
    if (total <= 0) return OpResult::Resolved();

    OpResult result = OpResult::Resolved();
    for (ecs::Entity seat : sources) {
        for (const ecs::Status& removed : status::Remove(store, seat, status_id)) {
            result.events.push_back(MakeEvent(
                "status_removed", json{{"target", EntityJson(seat)},
                                       {"status_kind", removed.status_id},
                                       {"instance", removed.instance_id}}));
        }
    }

    status::ApplyRequest request;
    request.status_id = status_id;
    request.magnitude = static_cast<int32_t>(
        std::min<int64_t>(total, std::numeric_limits<int32_t>::max()));
    request.has_stack_policy = true;
    request.stack_policy = ecs::StackPolicy::kAccumulate;
    const status::ApplyResult applied = status::Apply(store, *into, request);
    if (!applied.applied) return result;

    const json payload = {{"into", EntityJson(*into)},
                          {"status", status_id},
                          {"magnitude", applied.magnitude}};
    result.value = payload;
    result.events.push_back(MakeEvent(
        "status_applied",
        json{{"target", EntityJson(*into)},
             {"status_kind", applied.status_id},
             {"magnitude", applied.magnitude},
             {"duration_unit", std::string(UnitToken(applied.duration.unit))},
             {"instance", applied.instance_id}}));
    return result;
}

}  // namespace match::ops::detail
