#include <match/ops/op_helpers.hpp>
#include <match/ops/ops.hpp>
#include <match/engine/match_assembler.hpp>
#include <match/resolver.hpp>
#include <match/status.hpp>

#include <logger.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

/**
 * @file card_pile_ops.cpp
 * @brief Card and pile op bodies.
 *
 * Every body is a total, bounded function over the store: it reads its
 * declared args through the fail-safe `OpArgs` getters, mutates only through
 * the helpers (`MoveCardToZone` / `DrawTop` / `SetHandOrder`) and the
 * checked component wrappers, and emits event descriptors via `MakeEvent`.
 * A missing/unbound selector, a dead entity, a malformed arg or an
 * out-of-range `IntArg` is a fail-safe `kResolved` no-op, never a crash.
 *
 * Hooks fire through `ctx.event_bus` (veto semantics belong to the bus):
 * `draw_attempt` / `draw` / `shuffle` / `pile_empty` for draws,
 * `card_left_zone` / `card_entered_zone` for single-card relocations, and
 * `visibility_granted` for reveals. `filter` on `draw_cards` is a
 * condition evaluated per
 * candidate card; an unevaluable filter rejects every candidate. The optional
 * `n_from_debt` arg draws each target's accumulated
 * `uni:draw_debt` status magnitude instead of a static `n`.
 */

namespace match::ops::detail {
namespace {

using nlohmann::json;

/** @brief Entity handle as a JSON object. */
json EntityJson(ecs::Entity entity) {
    return json{{"index", entity.index}, {"generation", entity.generation}};
}

/** @brief Wire token for a zone kind. */
std::string_view ZoneToken(ecs::ZoneKind kind) {
    switch (kind) {
        case ecs::ZoneKind::kHand:
            return "hand";
        case ecs::ZoneKind::kDrawPile:
            return "draw_pile";
        case ecs::ZoneKind::kDiscardPile:
            return "discard_pile";
        case ecs::ZoneKind::kLimbo:
            return "limbo";
    }
    return "limbo";
}

/** @brief Parse a `kZone` token; false on an unknown token. */
bool ParseZone(const std::string& token, ecs::ZoneKind& out) {
    if (token == "hand") {
        out = ecs::ZoneKind::kHand;
    } else if (token == "draw_pile") {
        out = ecs::ZoneKind::kDrawPile;
    } else if (token == "discard_pile") {
        out = ecs::ZoneKind::kDiscardPile;
    } else if (token == "limbo") {
        out = ecs::ZoneKind::kLimbo;
    } else {
        return false;
    }
    return true;
}

/** @brief Parse a `kPileRef` token; false on an unknown token. */
bool ParsePileKind(const std::string& token, ecs::PileKind& out) {
    if (token == "draw" || token == "@draw_pile") {
        out = ecs::PileKind::kDraw;
    } else if (token == "discard" || token == "@discard_pile") {
        out = ecs::PileKind::kDiscard;
    } else {
        return false;
    }
    return true;
}

/** @brief Pile wire token for hook/event payloads. */
std::string_view PileToken(ecs::PileKind kind) {
    return kind == ecs::PileKind::kDraw ? "draw" : "discard";
}

/** @brief Read a bounded `IntArg`; false when absent or out of range. */
bool BoundedInt(const OpArgs& args, std::string_view name, int64_t lo,
                int64_t hi, int64_t& out) {
    if (!args.GetInt(name, out)) return false;
    return out >= lo && out <= hi;
}

/**
 * @brief True when a frozen kind id matches a local or qualified ref.
 *
 * Mirrors the `has_card_kind` rule: a ref carrying `:` matches exactly; a
 * bare local id matches the tail of a `namespace:id` kind id.
 */
bool KindRefMatches(const std::string& kind_id, const std::string& ref) {
    if (kind_id == ref) return true;
    if (ref.find(':') != std::string::npos) return false;
    if (kind_id.size() <= ref.size()) return false;
    const std::size_t offset = kind_id.size() - ref.size();
    return kind_id[offset - 1] == ':'
        && kind_id.compare(offset, ref.size(), ref) == 0;
}

/**
 * @brief The default condition registry, built once per process.
 *
 * `draw_cards`'s `filter` is a condition; the op seam (`OpContext`) does
 * not carry the Resolver's registry, so the op evaluates filters against the
 * engine defaults registered by `RegisterDefaultConditions`. The Resolver's
 * own registry still governs `branch`/`where`/`veto`.
 */
resolver::ConditionRegistry& DefaultConditions() {
    return StoreDefaultConditions();
}

/**
 * @brief True when `card` passes the draw `filter`.
 *
 * `nullptr`/empty means no filter. The shorthand keys `color`,
 * `kind` and `tag` are evaluated directly against the card; any other object,
 * string or boolean is a condition evaluated with the candidate bound as
 * `@card` and `@target`. A malformed or unknown condition evaluates false, so
 * an unevaluable filter rejects the candidate (fail-safe: never draw an
 * unvetted card).
 */
bool CardMatchesFilter(ecs::EntityStore& store, ecs::Entity card,
                       const json* filter, OpContext& ctx) {
    if (filter == nullptr) return true;
    if (filter->is_boolean()) return filter->get<bool>();
    if (filter->is_string()) {
        return DefaultConditions().Evaluate(store, *filter, ctx);
    }
    if (!filter->is_object()) return false;
    if (filter->empty()) return true;

    if (filter->size() == 1) {
        const auto it = filter->begin();
        if (it.key() == "color" && it.value().is_string()) {
            const ecs::FaceSpec* face = store.Get<ecs::FaceSpec>(card);
            return face != nullptr
                && face->color == it.value().get<std::string>();
        }
        if (it.key() == "kind" && it.value().is_string()) {
            return KindRefMatches(CardKindId(store, card),
                                  it.value().get<std::string>());
        }
        if (it.key() == "tag" && it.value().is_string()) {
            return CardHasTag(ctx.registries, CardKindId(store, card),
                              it.value().get<std::string>());
        }
    }

    // INFO: Full condition; bind the candidate so `target: "@card"` (or
    //       `"@target"`) resolves to it, then restore the prior bindings.
    ResolutionFrame& frame = ctx.frame;
    const auto card_it = frame.selectors.find("@card");
    const auto target_it = frame.selectors.find("@target");
    const bool had_card = card_it != frame.selectors.end();
    const bool had_target = target_it != frame.selectors.end();
    const std::vector<ecs::Entity> saved_card =
        had_card ? card_it->second : std::vector<ecs::Entity>();
    const std::vector<ecs::Entity> saved_target =
        had_target ? target_it->second : std::vector<ecs::Entity>();

    frame.BindSelector("@card", {card});
    frame.BindSelector("@target", {card});
    const bool matched = DefaultConditions().Evaluate(store, *filter, ctx);

    if (had_card) {
        frame.BindSelector("@card", saved_card);
    } else {
        frame.selectors.erase("@card");
    }
    if (had_target) {
        frame.BindSelector("@target", saved_target);
    } else {
        frame.selectors.erase("@target");
    }
    return matched;
}

/**
 * @brief Top-most card in `pile` passing `filter`, or nullopt.
 *
 * Piles store the top at the back, so this scans back-to-front; a non-matching
 * card is left in place.
 */
std::optional<ecs::Entity> PickCandidate(ecs::EntityStore& store,
                                         ecs::Entity pile,
                                         const json* filter,
                                         OpContext& ctx) {
    const std::vector<ecs::Entity> cards = PileOf(store, pile);
    for (auto it = cards.rbegin(); it != cards.rend(); ++it) {
        if (CardMatchesFilter(store, *it, filter, ctx)) return *it;
    }
    return std::nullopt;
}

/** @brief Dispatch one before/after hook with `data`. */
void DispatchHook(OpContext& ctx, std::string_view name, ecs::HookPhase phase,
                  const json& data) {
    ecs::HookPayload payload;
    payload.hook = ecs::HookId{std::string(name), phase};
    payload.data = data;
    if (phase == ecs::HookPhase::kBefore) {
        ctx.event_bus.DispatchBefore(payload.hook, payload);
    } else {
        ctx.event_bus.DispatchAfter(payload.hook, payload);
    }
}

/** @brief Zone ref as a payload object. */
json ZoneJson(const ecs::ZoneRef& zone) {
    json owner = zone.kind == ecs::ZoneKind::kHand ? EntityJson(zone.owner)
                                                   : json(nullptr);
    return json{{"kind", std::string(ZoneToken(zone.kind))},
                {"owner", owner}};
}

/** @brief `{card, from, to}` payload for the zone-membership hooks. */
json ZoneTransition(ecs::Entity card, const ecs::ZoneRef& from,
                    const ecs::ZoneRef& to) {
    return json{{"card", EntityJson(card)},
                {"from", ZoneJson(from)},
                {"to", ZoneJson(to)}};
}

/**
 * @brief Move `card` to `to`, firing the zone-membership hooks around it.
 *
 * @return false when the card is dead / lacks `in_zone` or the destination is
 *         rejected; the card then stays put (or lands in limbo per the op layer
 *         helper contract).
 */
bool MoveWithZoneHooks(ecs::EntityStore& store, ecs::Entity card,
                       const ecs::ZoneRef& to, OpContext& ctx) {
    const std::optional<ecs::ZoneRef> from = FindCardZone(store, card);
    if (!from.has_value()) return false;
    const json data = ZoneTransition(card, *from, to);
    DispatchHook(ctx, "card_left_zone", ecs::HookPhase::kBefore, data);
    DispatchHook(ctx, "card_entered_zone", ecs::HookPhase::kBefore, data);
    if (!MoveCardToZone(store, card, to)) return false;
    DispatchHook(ctx, "card_left_zone", ecs::HookPhase::kAfter, data);
    DispatchHook(ctx, "card_entered_zone", ecs::HookPhase::kAfter, data);
    return true;
}

/** @brief True when both zones name the same pile or the same hand. */
bool SameZone(const ecs::ZoneRef& first, const ecs::ZoneRef& second) {
    if (first.kind != second.kind) return false;
    return first.kind != ecs::ZoneKind::kHand || first.owner == second.owner;
}

/** @brief Add `key` with the seat that owns `zone`; a pile adds nothing. */
void AddZoneSeat(json& payload, std::string_view key,
                 const ecs::ZoneRef& zone) {
    if (zone.kind == ecs::ZoneKind::kHand) {
        payload[std::string(key)] = EntityJson(zone.owner);
    }
}

/**
 * @brief Coerce a raw `set_card_property` value to the property's declared
 *        type, clamping numeric values to its range.
 *
 * @return false on a type mismatch, an unlisted string value or a member of a
 *         different attribute; the caller then leaves the state untouched.
 */
bool CoercePropertyValue(
    const match::cardschema::PropertyDef& property,
    const match::engine::MatchRegistries& registries, const json& raw,
    json& out) {
    if (property.type == "int") {
        if (!raw.is_number_integer()) return false;
        if (raw.is_number_unsigned()
            && raw.get<std::uint64_t>()
                   > static_cast<std::uint64_t>(
                       std::numeric_limits<std::int64_t>::max())) {
            return false;
        }
        std::int64_t value = raw.get<std::int64_t>();
        if (property.range.has_value()) {
            value = property.range->ClampInteger(value);
        }
        out = value;
        return true;
    }
    if (property.type == "float") {
        if (!raw.is_number()) return false;
        double value = raw.get<double>();
        if (property.range.has_value()) {
            value = property.range->ClampNumber(value);
        }
        out = value;
        return true;
    }
    if (property.type == "boolean") {
        if (!raw.is_boolean()) return false;
        out = raw;
        return true;
    }
    if (property.type == "string") {
        if (!raw.is_string()) return false;
        const std::string value = raw.get<std::string>();
        if (!property.values.empty()
            && std::find(property.values.begin(), property.values.end(),
                         value) == property.values.end()) {
            return false;
        }
        out = value;
        return true;
    }
    if (property.type == "member") {
        if (!raw.is_string()) return false;
        const std::string member = raw.get<std::string>();
        const auto found = registries.content->member_attribute.find(member);
        if (found == registries.content->member_attribute.end()
            || found->second != property.member_attribute) {
            return false;
        }
        out = member;
        return true;
    }
    return false;
}

/**
 * @brief Wrap one already-built value change into a `card_changed` event.
 *
 * Adds the card handle, the emit-time `in_hand` flag and, when the card is in
 * a hand, the seat target. The flag freezes the value decision for a late-join
 * tail: a later move must not change who may see the value. It is not in the
 * audience table, so it never reaches the wire.
 */
json CardChangedEvent(ecs::Entity card, json payload,
                      const std::optional<ecs::ZoneRef>& zone) {
    payload["card"] = EntityJson(card);
    payload["in_hand"] = zone.has_value() && zone->kind == ecs::ZoneKind::kHand;
    if (zone.has_value()) AddZoneSeat(payload, "target", *zone);
    return MakeEvent("card_changed", std::move(payload));
}

/**
 * @brief Visibility token for `attribute`; hidden when it is not declared.
 *
 * An active mod can deal a card whose attribute belongs to an inactive mod; a
 * missing attribute is hidden, never public.
 */
std::string AttributeVisibility(
    const match::engine::AssemblyContent& content,
    const std::string& attribute) {
    const auto found = content.attribute_visibility.find(attribute);
    return found == content.attribute_visibility.end() ? "hidden"
                                                       : found->second;
}

/** @brief Effective member of `slot` before any write. */
std::string PreviousMember(const ecs::EntityStore& store, ecs::Entity card,
                           const std::map<std::string, std::string>& dealt,
                           const std::string& slot) {
    return ecs::EffectiveMember(store.Get<ecs::CardState>(card), dealt, slot);
}

/**
 * @brief Ensure `card` carries a `CardState` and write `member` into `slot`.
 *
 * Only called once a real write is known to happen, so a no-op op never
 * creates an empty component.
 *
 * @return false when the component cannot be created.
 */
bool WriteMemberOverride(ecs::EntityStore& store, ecs::Entity card,
                         const std::string& slot, const std::string& member) {
    ecs::CardState* state = store.Get<ecs::CardState>(card);
    if (state == nullptr) state = store.Add(card, ecs::CardState{});
    if (state == nullptr) return false;
    state->member_overrides[slot] = member;
    return true;
}

/** @brief `card_changed` descriptor for one member write. */
json MemberChangedEvent(ecs::Entity card, const std::string& slot,
                        const std::string& member,
                        const std::string& previous,
                        const std::string& visibility,
                        const std::optional<ecs::ZoneRef>& zone) {
    return CardChangedEvent(
        card,
        json{{"slot", slot},
             {"member", member},
             {"previous", previous},
             {"visibility", visibility}},
        zone);
}

/** @brief The `card_moved` event of a card that went from `from` to `to`. */
json CardMovedEvent(ecs::Entity card, const ecs::ZoneRef& from,
                    const ecs::ZoneRef& to) {
    json payload = json{{"card", EntityJson(card)},
                        {"from_zone", std::string(ZoneToken(from.kind))},
                        {"to_zone", std::string(ZoneToken(to.kind))}};
    AddZoneSeat(payload, "source", from);
    AddZoneSeat(payload, "target", to);
    // INFO: the identity is public only in the discard pile. The engine
    //       fixes this now, so a later move of the card cannot reveal it.
    payload["card_public"] = to.kind == ecs::ZoneKind::kDiscardPile;
    return MakeEvent("card_moved", std::move(payload));
}

/**
 * @brief Move `card` to `to` and push `card_moved` when its zone changed.
 *
 * @return false when the move failed.
 */
bool MoveAndAnnounce(ecs::EntityStore& store, ecs::Entity card,
                     const ecs::ZoneRef& to, OpContext& ctx,
                     std::vector<json>& events) {
    const std::optional<ecs::ZoneRef> from = FindCardZone(store, card);
    if (!from.has_value()) return false;
    if (!MoveWithZoneHooks(store, card, to, ctx)) return false;
    if (!SameZone(*from, to)) events.push_back(CardMovedEvent(card, *from, to));
    return true;
}

/**
 * @brief Ensure `kind`'s pile has a drawable card, reshuffling when needed.
 *
 * Only the draw pile reshuffles: when empty it moves every discard card back
 * onto the draw pile, unless `before:pile_empty` (or `before:shuffle`, should
 * the bus ever make it veto-capable) vetoes. Emits a `reshuffle` descriptor;
 * when no card can be recycled, it logs why the draw is dry.
 */
bool EnsureDrawSource(ecs::EntityStore& store, ecs::PileKind kind,
                      OpContext& ctx, std::vector<json>& events) {
    const std::optional<ecs::Entity> pile = FindPile(store, kind);
    if (!pile.has_value()) return false;
    if (!PileOf(store, *pile).empty()) return true;
    if (kind != ecs::PileKind::kDraw) return false;

    ecs::HookPayload empty;
    empty.hook = ecs::HookId{"pile_empty", ecs::HookPhase::kBefore};
    empty.data = json{{"pile", std::string(PileToken(kind))}};
    if (ctx.event_bus.DispatchBefore(empty.hook, empty).vetoed) return false;

    const std::optional<ecs::Entity> discard =
        FindPile(store, ecs::PileKind::kDiscard);
    if (!discard.has_value()) return false;
    const std::vector<ecs::Entity> cards = PileOf(store, *discard);
    // INFO: the discard top is the active pile and is never recycled; a
    //       reshuffle needs at least one buried card to move. Report the
    //       exhausted draw instead of skipping it silently.
    if (cards.empty()) {
        Logger::Warn("[Draw] no card to draw: draw and discard piles are empty");
        return false;
    }
    if (cards.size() == 1) {
        Logger::Warn("[Draw] no card to draw: discard holds only the active top");
        return false;
    }

    const std::size_t discard_size = cards.size();
    const json shuffle_data = json{{"draw_size", PileOf(store, *pile).size()},
                                   {"discard_size", discard_size}};
    ecs::HookPayload shuffle;
    shuffle.hook = ecs::HookId{"shuffle", ecs::HookPhase::kBefore};
    shuffle.data = shuffle_data;
    if (ctx.event_bus.DispatchBefore(shuffle.hook, shuffle).vetoed) {
        return false;
    }

    for (auto it = cards.begin(); it != cards.end() - 1; ++it) {
        MoveCardToZone(store, *it,
                       ecs::ZoneRef{ecs::ZoneKind::kDrawPile, ecs::Entity{}});
    }

    const std::size_t draw_size = PileOf(store, *pile).size();
    const json settled = json{{"draw_size", draw_size}, {"discard_size", 1}};
    ecs::HookPayload shuffled;
    shuffled.hook = ecs::HookId{"shuffle", ecs::HookPhase::kAfter};
    shuffled.data = settled;
    ctx.event_bus.DispatchAfter(shuffled.hook, shuffled);
    events.push_back(MakeEvent("reshuffle", settled));
    return !PileOf(store, *pile).empty();
}

/**
 * @brief Draw one card for `target` from `source_kind`, firing the
 *        `draw_attempt` / `draw` hooks around the move.
 *
 * Shared by `draw_cards` and `draw_until_playable` so both use the exact same
 * sourcing / reshuffle / hook choreography. `events` receives any `reshuffle`
 * descriptor `EnsureDrawSource` emits. `cause` rides both hook payloads so
 * mods can tell an effect draw from a draw-until-playable draw.
 *
 * @return the drawn card, or nullopt when nothing was drawn: the source is
 *         dry, a reshuffle was vetoed, no candidate passes `filter`, or a
 *         before-hook vetoed the draw (the candidate then stays put).
 */
std::optional<ecs::Entity> DrawOneCard(ecs::EntityStore& store,
                                       ecs::Entity target,
                                       ecs::PileKind source_kind,
                                       const json* filter,
                                       std::string_view cause, OpContext& ctx,
                                       std::vector<json>& events) {
    if (!EnsureDrawSource(store, source_kind, ctx, events)) {
        return std::nullopt;
    }
    const std::optional<ecs::Entity> source = FindPile(store, source_kind);
    if (!source.has_value()) return std::nullopt;
    const std::optional<ecs::Entity> candidate =
        PickCandidate(store, *source, filter, ctx);
    if (!candidate.has_value()) return std::nullopt;

    ecs::HookPayload attempt;
    attempt.hook = ecs::HookId{"draw_attempt", ecs::HookPhase::kBefore};
    attempt.data = json{{"player", EntityJson(target)},
                        {"source", std::string(PileToken(source_kind))},
                        {"cause", std::string(cause)}};
    if (ctx.event_bus.DispatchBefore(attempt.hook, attempt).vetoed) {
        return std::nullopt;
    }

    const json draw_data = json{{"card", EntityJson(*candidate)},
                                {"player", EntityJson(target)},
                                {"cause", std::string(cause)}};
    ecs::HookPayload draw;
    draw.hook = ecs::HookId{"draw", ecs::HookPhase::kBefore};
    draw.data = draw_data;
    const bool draw_vetoed =
        ctx.event_bus.DispatchBefore(draw.hook, draw).vetoed;

    std::optional<ecs::Entity> drawn;
    if (!draw_vetoed) {
        if (!MoveCardToZone(
                store, *candidate,
                ecs::ZoneRef{ecs::ZoneKind::kHand, target})) {
            return std::nullopt;
        }
        drawn = *candidate;
    }

    DispatchHook(ctx, "draw", ecs::HookPhase::kAfter, draw_data);
    DispatchHook(ctx, "draw_attempt", ecs::HookPhase::kAfter, attempt.data);
    return drawn;
}

/**
 * @brief True when `card` is playable as the just-drawn card.
 *
 * Reuses the `drawn_card_playable` condition by binding `card` as
 * `@drawn_card` for the evaluation and restoring the prior binding, so the
 * wild / colour / value rules live in exactly one place.
 */
bool DrawnCardPlayable(ecs::EntityStore& store, ecs::Entity card,
                       OpContext& ctx) {
    ResolutionFrame& frame = ctx.frame;
    const auto it = frame.selectors.find("@drawn_card");
    const bool had = it != frame.selectors.end();
    const std::vector<ecs::Entity> saved =
        had ? it->second : std::vector<ecs::Entity>();

    frame.BindSelector("@drawn_card", {card});
    const bool playable = DefaultConditions().Evaluate(
        store, json{{"drawn_card_playable", json::object()}}, ctx);

    if (had) {
        frame.BindSelector("@drawn_card", saved);
    } else {
        frame.selectors.erase("@drawn_card");
    }
    return playable;
}

/**
 * @brief Open a `choose_card` prompt over `candidates`.
 *
 * Grants each offered candidate identity visibility to the chooser (the
 * "revealed subset"), emits `visibility_granted`, fills `ctx.input_request`
 * and returns the envelope. The move itself is driven by the response
 * route; ops are single-shot and `from_prompt` binding belongs to the
 * Resolver.
 *
 * INFO: Every option is the card's `CompactCardV2.bits` integer
 *       resolved through the assembly's frozen index map, never an entity
 *       handle. A candidate the map cannot resolve (a runtime-created card) is
 *       dropped so the engine never emits an identity it cannot map back; when
 *       nothing resolves the prompt is declined. The envelope carries
 *       `response_schema {"type":"integer","enum":[offered bits]}` so the
 *       generic renderer is self-describing and the answer is constrained to
 *       the offered subset (S-4).
 */
OpResult OpenChooseCard(ecs::EntityStore& store, ecs::Entity from,
                        ecs::Entity chooser,
                        const std::vector<ecs::Entity>& candidates,
                        OpContext& ctx) {
    json options = json::array();
    std::vector<ecs::Entity> offered;
    for (ecs::Entity card : candidates) {
        if (ctx.registries == nullptr) continue;
        const std::optional<ecs::CompactCardV2> id =
            ctx.registries->CardId(card);
        if (!id.has_value()) continue;
        options.push_back(id->bits);
        offered.push_back(card);
    }
    // INFO: no mappable candidate means no prompt - the engine refuses rather
    //       than reveal a subset the graph could not resolve on resume.
    if (options.empty()) return OpResult::Resolved();

    for (ecs::Entity card : offered) {
        ecs::VisibilityGrant* grant = store.Get<ecs::VisibilityGrant>(card);
        if (grant == nullptr) {
            store.Add(card, ecs::VisibilityGrant{});
            grant = store.Get<ecs::VisibilityGrant>(card);
        }
        if (grant != nullptr) {
            ecs::VisibilityGrant::Entry entry;
            entry.viewer = chooser;
            entry.aspect_mask =
                static_cast<uint32_t>(ecs::Aspect::kIdentity);
            entry.expires_ms = 0;
            grant->entries.push_back(entry);
        }
    }

    // INFO: S-4 - the schema enumerates exactly the offered `bits`, so the
    //       wire validator is self-describing (a value outside the offered
    //       subset is schema-invalid, not merely unmappable).
    const json response_schema =
        json{{"type", "integer"}, {"enum", options}};
    const json payload = json{{"from", EntityJson(from)},
                              {"options", options},
                              {"response_schema", response_schema}};
    ctx.input_request = InputRequest{};
    ctx.input_request->kind = "choose_card";
    ctx.input_request->target = chooser;
    ctx.input_request->payload = payload;

    OpResult result = OpResult::NeedsInput(
        json{{"kind", "choose_card"},
             {"payload", payload},
             {"response_schema", response_schema},
             {"timeout_ms", 0},
             {"default", nullptr}});
    result.events.push_back(MakeEvent(
        "visibility_granted",
        json{{"viewer", EntityJson(chooser)},
             {"target", EntityJson(from)},
             {"aspects", json::array({"identity"})},
             {"count", offered.size()}}));
    return result;
}

}  // namespace

OpResult OpDrawCards(ecs::EntityStore& store, const OpArgs& args,
                     OpContext& ctx) {
    // INFO: a set selector (`@all_players` / `@others`) draws for every bound
    //       player, in the order the Resolver bound them.
    const std::vector<ecs::Entity> targets = args.EntitiesOrEmpty("target");
    if (targets.empty()) return OpResult::Resolved();

    // INFO: `n_from_debt` replaces the static `n` with each
    //       target's accumulated `uni:draw_debt` status magnitude. The
    //       vocabulary enforces exactly one of `n` / `n_from_debt`.
    bool from_debt = false;
    if (args.Has("n_from_debt") && !args.GetBool("n_from_debt", from_debt)) {
        return OpResult::Resolved();
    }

    // INFO: paying a debt consumes the holder's turn. A mod can opt out with
    //       `ends_turn: false` when the draw is not a penalty.
    const bool ends_turn = from_debt && args.BoolOr("ends_turn", true);

    int64_t n = 0;
    if (!from_debt && !BoundedInt(args, "n", 0, 1000, n)) {
        return OpResult::Resolved();
    }

    std::string from_token = "draw";
    if (args.Has("from") && !args.GetString("from", from_token)) {
        return OpResult::Resolved();
    }
    ecs::PileKind source_kind = ecs::PileKind::kDraw;
    if (!ParsePileKind(from_token, source_kind)) return OpResult::Resolved();

    const json* filter = args.Find("filter");
    if (filter != nullptr && !filter->is_object() && !filter->is_string()
        && !filter->is_boolean()) {
        // WARN: a non-condition filter is unevaluable; fail safe with no draw.
        return OpResult::Resolved();
    }

    const std::optional<ecs::Entity> source = FindPile(store, source_kind);
    if (!source.has_value()) return OpResult::Resolved();

    std::vector<json> events;
    int64_t total_drawn = 0;
    std::optional<ecs::Entity> debt_holder;
    for (ecs::Entity target : targets) {
        if (!store.IsAlive(target) || !store.Has<ecs::Hand>(target)) continue;

        // INFO: a missing debt status is a fail-safe 0 draws; the magnitude is
        //       clamped into the declared `n` bounds.
        int64_t target_n = n;
        if (from_debt) {
            const std::string debt_id = DrawDebtStatusId(ctx.registries);
            const ecs::Status* debt =
                status::Find(store, target, debt_id);
            target_n = debt == nullptr ? 0 : debt->magnitude;
            if (target_n < 0) target_n = 0;
            if (target_n > 1000) target_n = 1000;
        }

        int64_t drawn = 0;
        json drawn_cards = json::array();
        for (int64_t i = 0; i < target_n; ++i) {
            const std::optional<ecs::Entity> card =
                DrawOneCard(store, target, source_kind, filter, "effect",
                            ctx, events);
            if (!card.has_value()) break;
            ++drawn;
            drawn_cards.push_back(EntityJson(*card));
        }

        events.push_back(MakeEvent(
            "cards_drawn",
            json{{"player", EntityJson(target)}, {"count", drawn},
                 {"source", std::string(PileToken(source_kind))},
                 {"hand_size_after", HandSizeOf(store, target)},
                 {"from_debt", from_debt},
                 {"cards", std::move(drawn_cards)}}));
        total_drawn += drawn;
        if (ends_turn && drawn > 0) debt_holder = target;
    }

    if (debt_holder.has_value()) {
        const std::optional<ecs::Entity> match = FindMatch(store);
        if (match.has_value()) {
            if (ecs::MatchMeta* meta = store.Get<ecs::MatchMeta>(*match);
                meta != nullptr) {
                meta->debt_turn_end = *debt_holder;
            }
        }
    }

    OpResult result = OpResult::Resolved(json{{"drawn", total_drawn}});
    result.events = std::move(events);
    return result;
}

OpResult OpDrawUntilPlayable(ecs::EntityStore& store, const OpArgs& args,
                             OpContext& ctx) {
    // INFO: Progressive capability. Draws one card at a time and stops
    //       as soon as the freshly drawn card is playable (the engine
    //       `drawn_card_playable` predicate), or when the source is exhausted
    //       (the shared draw path reshuffles the discard when it can). The loop
    //       is bounded by the source pool size - never a balance cap - so it
    //       terminates even if a hook feeds the discard mid-draw. It draws at
    //       least once, matching the legacy progressive draw-then-decide flow.
    const std::vector<ecs::Entity> targets = args.EntitiesOrEmpty("target");
    if (targets.empty()) return OpResult::Resolved();

    std::string from_token = "draw";
    if (args.Has("from") && !args.GetString("from", from_token)) {
        return OpResult::Resolved();
    }
    ecs::PileKind source_kind = ecs::PileKind::kDraw;
    if (!ParsePileKind(from_token, source_kind)) return OpResult::Resolved();

    const std::optional<ecs::Entity> source = FindPile(store, source_kind);
    if (!source.has_value()) return OpResult::Resolved();

    std::size_t bound = PileOf(store, *source).size();
    if (source_kind == ecs::PileKind::kDraw) {
        const std::optional<ecs::Entity> discard =
            FindPile(store, ecs::PileKind::kDiscard);
        if (discard.has_value()) bound += PileOf(store, *discard).size();
    }

    std::vector<json> events;
    int64_t total_drawn = 0;
    for (ecs::Entity target : targets) {
        if (!store.IsAlive(target) || !store.Has<ecs::Hand>(target)) continue;

        int64_t drawn = 0;
        for (std::size_t i = 0; i < bound; ++i) {
            const std::optional<ecs::Entity> card =
                DrawOneCard(store, target, source_kind, nullptr,
                            "until_playable", ctx, events);
            if (!card.has_value()) break;
            ++drawn;
            // INFO: one event per card, in draw order, so every client shows
            //       the draws one after the other at the normal draw speed
            //       instead of as one burst.
            events.push_back(MakeEvent(
                "cards_drawn",
                json{{"player", EntityJson(target)}, {"count", 1},
                     {"source", std::string(PileToken(source_kind))},
                     {"hand_size_after", HandSizeOf(store, target)},
                     {"from_debt", false},
                     {"cards", json::array({EntityJson(*card)})}}));
            if (DrawnCardPlayable(store, *card, ctx)) break;
        }
        total_drawn += drawn;
    }

    OpResult result = OpResult::Resolved(json{{"drawn", total_drawn}});
    result.events = std::move(events);
    return result;
}

OpResult OpMoveCard(ecs::EntityStore& store, const OpArgs& args,
                    OpContext& ctx) {
    const std::optional<ecs::Entity> card = args.FirstEntity("card");
    if (!card.has_value() || !store.IsAlive(*card)) return OpResult::Resolved();
    if (!FindCardZone(store, *card).has_value()) return OpResult::Resolved();

    std::string token;
    if (!args.GetString("to_zone", token)) return OpResult::Resolved();
    ecs::ZoneKind zone_kind = ecs::ZoneKind::kLimbo;
    if (!ParseZone(token, zone_kind)) return OpResult::Resolved();

    ecs::ZoneRef to;
    to.kind = zone_kind;
    if (zone_kind == ecs::ZoneKind::kHand) {
        // INFO: keep a hand reorder on its owner; otherwise relocate to the
        //       acting player (`@self`, else the turn owner).
        const std::optional<ecs::ZoneRef> current = FindCardZone(store, *card);
        if (current.has_value() && current->kind == ecs::ZoneKind::kHand
            && store.IsAlive(current->owner)) {
            to.owner = current->owner;
        } else if (const std::optional<ecs::Entity> self =
                       ctx.frame.FirstSelector("@self");
                   self.has_value()) {
            to.owner = *self;
        } else if (const std::optional<ecs::Entity> current_player =
                       FindCurrentPlayer(store);
                   current_player.has_value()) {
            to.owner = *current_player;
        } else {
            return OpResult::Resolved();
        }
        if (!store.Has<ecs::Hand>(to.owner)) return OpResult::Resolved();
    }

    std::vector<json> events;
    if (!MoveAndAnnounce(store, *card, to, ctx, events)) {
        return OpResult::Resolved();
    }
    OpResult result = OpResult::Resolved(json{{"card", EntityJson(*card)}});
    result.events = std::move(events);
    return result;
}

OpResult OpPlayCard(ecs::EntityStore& store, const OpArgs& args,
                    OpContext& ctx) {
    // INFO: Force-play capability. An op cannot run the engine's play
    //       pipeline itself (restriction -> before:play -> move -> after:play),
    //       so it emits a `play_card` effect descriptor; the engine
    //       (`match::engine::MatchInstance`) routes it through `PlayCard`.
    //       A dead card / unbound selector / non-player actor is a fail-safe
    //       `kResolved` no-op with no effect.
    const std::optional<ecs::Entity> card = args.FirstEntity("card");
    if (!card.has_value() || !store.IsAlive(*card)) return OpResult::Resolved();
    if (!store.Has<ecs::CardIdentity>(*card)) return OpResult::Resolved();
    const std::optional<ecs::ZoneRef> zone = FindCardZone(store, *card);
    if (!zone.has_value()) return OpResult::Resolved();

    std::optional<ecs::Entity> player = args.FirstEntity("player");
    if (player.has_value()) {
        // INFO: an explicitly addressed actor must be a live hand carrier;
        //       refuse rather than silently redirecting to the card's owner.
        if (!store.IsAlive(*player) || !store.Has<ecs::Hand>(*player)) {
            return OpResult::Resolved();
        }
    } else {
        // INFO: default the actor to the card's hand owner, then `@self`, then
        //       the turn owner; only a hand carrier can be played through.
        if (zone->kind == ecs::ZoneKind::kHand && store.IsAlive(zone->owner)
            && store.Has<ecs::Hand>(zone->owner)) {
            player = zone->owner;
        } else if (const std::optional<ecs::Entity> self =
                       ctx.frame.FirstSelector("@self");
                   self.has_value() && store.Has<ecs::Hand>(*self)) {
            player = *self;
        } else {
            player = FindCurrentPlayer(store);
        }
    }
    if (!player.has_value() || !store.IsAlive(*player)
        || !store.Has<ecs::Hand>(*player)) {
        return OpResult::Resolved();
    }

    OpResult result = OpResult::Resolved(
        json{{"card", EntityJson(*card)}, {"player", EntityJson(*player)}});
    result.effects.push_back(
        json{{"type", "play_card"},
             {"payload", json{{"player", EntityJson(*player)},
                              {"card", EntityJson(*card)}}}});
    return result;
}

OpResult OpTransferCard(ecs::EntityStore& store, const OpArgs& args,
                        OpContext& ctx) {
    const std::optional<ecs::Entity> from = args.FirstEntity("from_player");
    const std::optional<ecs::Entity> to = args.FirstEntity("to_player");
    if (!from.has_value() || !to.has_value()) return OpResult::Resolved();
    if (!store.IsAlive(*from) || !store.IsAlive(*to)) {
        return OpResult::Resolved();
    }
    if (!store.Has<ecs::Hand>(*from) || !store.Has<ecs::Hand>(*to)) {
        return OpResult::Resolved();
    }

    std::string selector;
    if (!args.GetString("selector", selector)) return OpResult::Resolved();

    const std::vector<ecs::Entity> candidates = HandOf(store, *from);
    if (candidates.empty()) return OpResult::Resolved();

    if (selector == "chosen") {
        return OpenChooseCard(store, *from, *to, candidates, ctx);
    }

    std::vector<ecs::Entity> matches;
    if (selector == "random") {
        // INFO: Draw a uniform index from the same splitmix64 stream the
        //       `roll` op uses, so the steal is deterministic given the same
        //       RngState and varies as the counter advances.
        const std::optional<RngDraw> rng = AdvanceRng(store);
        if (!rng.has_value()) return OpResult::Resolved();
        uint64_t state = rng->state;
        const uint64_t draw = SplitMix64(state);
        matches.push_back(
            candidates[static_cast<std::size_t>(draw % candidates.size())]);
    } else if (selector.rfind("tag:", 0) == 0) {
        const std::string tag = selector.substr(4);
        for (ecs::Entity card : candidates) {
            if (CardHasTag(ctx.registries, CardKindId(store, card), tag)) {
                matches.push_back(card);
            }
        }
    } else if (selector.rfind("kind:", 0) == 0) {
        const std::string kind = selector.substr(5);
        for (ecs::Entity card : candidates) {
            if (KindRefMatches(CardKindId(store, card), kind)) {
                matches.push_back(card);
            }
        }
    } else {
        return OpResult::Resolved();
    }
    if (matches.empty()) return OpResult::Resolved();

    const ecs::Entity picked = matches.front();
    std::vector<json> events;
    if (!MoveAndAnnounce(store, picked,
                         ecs::ZoneRef{ecs::ZoneKind::kHand, *to}, ctx,
                         events)) {
        return OpResult::Resolved();
    }
    OpResult result = OpResult::Resolved(json{{"card", EntityJson(picked)}});
    result.events = std::move(events);
    return result;
}

OpResult OpPassHands(ecs::EntityStore& store, const OpArgs& args,
                     OpContext& ctx) {
    (void)ctx;
    std::string direction;
    if (!args.GetString("direction", direction)) return OpResult::Resolved();
    int step = 0;
    if (direction == "forward") {
        step = 1;
    } else if (direction == "backward") {
        step = -1;
    } else {
        return OpResult::Resolved();
    }

    std::vector<ecs::Entity> players;
    for (ecs::Entity player : ActivePlayersBySeat(store)) {
        if (store.Has<ecs::Hand>(player)) players.push_back(player);
    }
    if (players.size() < 2) {
        return OpResult::Resolved(json{{"count", players.size()}});
    }

    std::vector<std::vector<ecs::Entity>> hands;
    hands.reserve(players.size());
    for (ecs::Entity player : players) hands.push_back(HandOf(store, player));

    const int count = static_cast<int>(players.size());
    json seats = json::array();
    json counts = json::array();
    for (int i = 0; i < count; ++i) {
        const int dst = ((i + step) % count + count) % count;
        seats.push_back(EntityJson(players[static_cast<std::size_t>(i)]));
        counts.push_back(hands[static_cast<std::size_t>(i)].size());
        SetHandOrder(store, players[static_cast<std::size_t>(dst)],
                     hands[static_cast<std::size_t>(i)]);
    }
    OpResult result = OpResult::Resolved(json{{"count", count}});
    // INFO: `counts` are the hand sizes before the pass, parallel to
    //       `targets`.
    result.events.push_back(MakeEvent(
        "hands_passed", json{{"direction", direction},
                             {"targets", std::move(seats)},
                             {"counts", std::move(counts)}}));
    return result;
}

OpResult OpSwapHands(ecs::EntityStore& store, const OpArgs& args,
                     OpContext& ctx) {
    (void)ctx;
    const std::optional<ecs::Entity> a = args.FirstEntity("a");
    const std::optional<ecs::Entity> b = args.FirstEntity("b");
    if (!a.has_value() || !b.has_value()) return OpResult::Resolved();
    if (!store.IsAlive(*a) || !store.IsAlive(*b)) return OpResult::Resolved();
    if (*a == *b) return OpResult::Resolved();
    if (!store.Has<ecs::Hand>(*a) || !store.Has<ecs::Hand>(*b)) {
        return OpResult::Resolved();
    }

    const std::vector<ecs::Entity> hand_a = HandOf(store, *a);
    const std::vector<ecs::Entity> hand_b = HandOf(store, *b);
    SetHandOrder(store, *a, hand_b);
    SetHandOrder(store, *b, hand_a);
    OpResult result = OpResult::Resolved(
        json{{"a", EntityJson(*a)}, {"b", EntityJson(*b)}});
    // INFO: the counts are the hands before the swap: `count` cards moved
    //       from `source` to `target`, `target_count` cards the other way.
    result.events.push_back(MakeEvent(
        "hands_swapped", json{{"source", EntityJson(*a)},
                              {"target", EntityJson(*b)},
                              {"count", hand_a.size()},
                              {"target_count", hand_b.size()}}));
    return result;
}

OpResult OpRedistributeHands(ecs::EntityStore& store, const OpArgs& args,
                             OpContext& ctx) {
    (void)ctx;
    std::string mode;
    if (!args.GetString("mode", mode)) return OpResult::Resolved();
    if (mode != "even") return OpResult::Resolved();

    std::vector<ecs::Entity> players;
    for (ecs::Entity player : ActivePlayersBySeat(store)) {
        if (store.Has<ecs::Hand>(player)) players.push_back(player);
    }
    if (players.empty()) return OpResult::Resolved();

    std::vector<ecs::Entity> pool;
    for (ecs::Entity player : players) {
        const std::vector<ecs::Entity> hand = HandOf(store, player);
        pool.insert(pool.end(), hand.begin(), hand.end());
    }

    const std::size_t total = pool.size();
    const std::size_t count = players.size();
    const std::size_t base = total / count;
    const std::size_t remainder = total % count;
    std::size_t cursor = 0;
    json seats = json::array();
    json counts = json::array();
    for (std::size_t i = 0; i < count; ++i) {
        // INFO: deterministic deal; the first `remainder` seats (seat order)
        //       take one extra card.
        const std::size_t take = base + (i < remainder ? 1 : 0);
        const std::vector<ecs::Entity> deal(pool.begin() + cursor,
                                            pool.begin() + cursor + take);
        cursor += take;
        SetHandOrder(store, players[i], deal);
        seats.push_back(EntityJson(players[i]));
        counts.push_back(take);
    }
    // INFO: `counts` are the new hand sizes. No card identity rides the
    //       event; a seat reads its new hand from the snapshot.
    OpResult result =
        OpResult::Resolved(json{{"total", total}, {"players", count}});
    result.events.push_back(MakeEvent(
        "hands_redistributed",
        json{{"targets", std::move(seats)}, {"counts", std::move(counts)}}));
    return result;
}

OpResult OpMaterializeCard(ecs::EntityStore& store, const OpArgs& args,
                           OpContext& ctx) {
    const std::optional<ecs::Entity> target =
        args.FirstEntity("target_player");
    if (!target.has_value() || !store.IsAlive(*target)) {
        return OpResult::Resolved();
    }
    std::string kind;
    if (!args.GetString("kind", kind) || kind.empty()) {
        return OpResult::Resolved();
    }

    std::string zone_token = "hand";
    if (args.Has("zone") && !args.GetString("zone", zone_token)) {
        return OpResult::Resolved();
    }
    ecs::ZoneKind zone_kind = ecs::ZoneKind::kHand;
    if (!ParseZone(zone_token, zone_kind)) return OpResult::Resolved();
    if (zone_kind == ecs::ZoneKind::kHand && !store.Has<ecs::Hand>(*target)) {
        return OpResult::Resolved();
    }

    const ecs::Entity card = store.Create();
    ecs::CardIdentity identity;
    identity.kind_id = kind;
    store.Add(card, identity);
    store.Add(card, ecs::InZone{
                        ecs::ZoneRef{ecs::ZoneKind::kLimbo, ecs::Entity{}}, 0});
    store.Add(card, ecs::FaceSpec{});

    ecs::ZoneRef to;
    to.kind = zone_kind;
    if (zone_kind == ecs::ZoneKind::kHand) to.owner = *target;
    if (!MoveWithZoneHooks(store, card, to, ctx)) {
        store.Destroy(card);
        return OpResult::Resolved();
    }
    // INFO: a created card has no packed identity, so the event names the
    //       zone and the seat only.
    json created = json{{"zone", std::string(ZoneToken(to.kind))}};
    AddZoneSeat(created, "target", to);
    OpResult result = OpResult::Resolved(json{{"card", EntityJson(card)}});
    result.events.push_back(MakeEvent("card_created", std::move(created)));
    return result;
}

OpResult OpSetCardMember(ecs::EntityStore& store, const OpArgs& args,
                         OpContext& ctx) {
    if (ctx.registries == nullptr) return OpResult::Resolved();
    const std::optional<ecs::Entity> card = args.FirstEntity("card");
    if (!card.has_value() || !store.IsAlive(*card)) return OpResult::Resolved();

    std::string slot;
    std::string member;
    if (!args.GetString("slot", slot) || slot.empty()) {
        return OpResult::Resolved();
    }
    if (!args.GetString("member", member) || member.empty()) {
        return OpResult::Resolved();
    }

    const ecs::CardIdentity* identity = store.Get<ecs::CardIdentity>(*card);
    if (identity == nullptr) return OpResult::Resolved();
    const auto dealt_slots =
        ctx.registries->content->kind_slot_members.find(identity->kind_id);
    if (dealt_slots == ctx.registries->content->kind_slot_members.end()) {
        return OpResult::Resolved();
    }
    const auto dealt_member = dealt_slots->second.find(slot);
    if (dealt_member == dealt_slots->second.end()) return OpResult::Resolved();

    const auto dealt_attribute =
        ctx.registries->content->member_attribute.find(dealt_member->second);
    const auto candidate_attribute =
        ctx.registries->content->member_attribute.find(member);
    if (dealt_attribute == ctx.registries->content->member_attribute.end()
        || candidate_attribute == ctx.registries->content->member_attribute.end()
        || candidate_attribute->second != dealt_attribute->second) {
        return OpResult::Resolved();
    }

    const std::string previous =
        PreviousMember(store, *card, dealt_slots->second, slot);
    if (previous == member) return OpResult::Resolved();
    if (!WriteMemberOverride(store, *card, slot, member)) {
        return OpResult::Resolved();
    }

    const std::string visibility =
        AttributeVisibility(*ctx.registries->content, dealt_attribute->second);

    OpResult result = OpResult::Resolved();
    result.events.push_back(MemberChangedEvent(
        *card, slot, member, previous, visibility,
        FindCardZone(store, *card)));
    return result;
}

OpResult OpChoose(ecs::EntityStore& store, const OpArgs& args,
                  OpContext& ctx) {
    if (ctx.registries == nullptr || ctx.registries->content == nullptr) {
        return OpResult::Resolved();
    }
    const std::optional<ecs::Entity> card = args.FirstEntity("card");
    if (!card.has_value() || !store.IsAlive(*card)) return OpResult::Resolved();
    std::string attribute;
    if (!args.GetString("attribute", attribute) || attribute.empty()) {
        return OpResult::Resolved();
    }
    const ecs::CardIdentity* identity = store.Get<ecs::CardIdentity>(*card);
    if (identity == nullptr) return OpResult::Resolved();

    // INFO: resolve the slot before touching the RNG, so a card with no slot
    //       for the attribute cannot desync the shared stream.
    const auto slots =
        ctx.registries->content->kind_slot_members.find(identity->kind_id);
    if (slots == ctx.registries->content->kind_slot_members.end()) {
        return OpResult::Resolved();
    }
    std::string slot;
    for (const auto& [name, dealt] : slots->second) {
        const auto owner = ctx.registries->content->member_attribute.find(dealt);
        if (owner != ctx.registries->content->member_attribute.end()
            && owner->second == attribute) {
            slot = name;
            break;
        }
    }
    if (slot.empty()) return OpResult::Resolved();

    std::vector<std::string> candidates;
    if (args.Has("from")) {
        // INFO: a present-but-non-array `from` is malformed, not absent.
        const nlohmann::json* from = args.GetArray("from");
        if (from == nullptr) return OpResult::Resolved();
        for (const nlohmann::json& item : *from) {
            if (!item.is_string()) {
                Logger::Warn("[OpChoose] ignoring a non-string 'from' entry");
                continue;
            }
            const std::string candidate = item.get<std::string>();
            const auto owner =
                ctx.registries->content->member_attribute.find(candidate);
            if (candidate.empty()
                || owner == ctx.registries->content->member_attribute.end()
                || owner->second != attribute) {
                Logger::Warn("[OpChoose] ignoring invalid candidate '",
                             candidate, "' for attribute '", attribute, "'");
                continue;
            }
            // INFO: dedupe so an explicit list cannot weight a member twice.
            if (std::find(candidates.begin(), candidates.end(), candidate)
                == candidates.end()) {
                candidates.push_back(candidate);
            }
        }
    } else {
        for (const auto& [member, owner] :
             ctx.registries->content->member_attribute) {
            if (owner == attribute) candidates.push_back(member);
        }
    }
    if (candidates.empty()) {
        if (args.Has("from")) {
            Logger::Warn("[OpChoose] no valid candidates for attribute '",
                         attribute, "'");
        } else {
            Logger::Warn("[OpChoose] attribute '", attribute,
                         "' has no members");
        }
        return OpResult::Resolved();
    }

    const std::optional<ops::RngDraw> draw = AdvanceRng(store);
    if (!draw.has_value()) {
        Logger::Warn("[OpChoose] no rng_state; choose is a no-op");
        return OpResult::Resolved();
    }
    uint64_t state = draw->state;
    const std::size_t index = static_cast<std::size_t>(
        SplitMix64(state) % static_cast<uint64_t>(candidates.size()));
    const std::string member = candidates[index];

    const std::string previous =
        PreviousMember(store, *card, slots->second, slot);
    // INFO: a draw that lands on the effective member is a no-op; it still
    //       consumed exactly one draw, so the stream stays in step.
    if (previous == member) return OpResult::Resolved();
    if (!WriteMemberOverride(store, *card, slot, member)) {
        return OpResult::Resolved();
    }

    const std::string visibility =
        AttributeVisibility(*ctx.registries->content, attribute);

    OpResult result =
        OpResult::Resolved(json{{"slot", slot}, {"member", member}});
    result.events.push_back(MemberChangedEvent(
        *card, slot, member, previous, visibility,
        FindCardZone(store, *card)));
    return result;
}

OpResult OpSetCardProperty(ecs::EntityStore& store, const OpArgs& args,
                           OpContext& ctx) {
    if (ctx.registries == nullptr) return OpResult::Resolved();
    const std::optional<ecs::Entity> card = args.FirstEntity("card");
    if (!card.has_value() || !store.IsAlive(*card)) return OpResult::Resolved();

    std::string property_id;
    if (!args.GetString("property", property_id) || property_id.empty()) {
        return OpResult::Resolved();
    }
    const auto property = ctx.registries->content->card_properties.find(property_id);
    if (property == ctx.registries->content->card_properties.end()) {
        return OpResult::Resolved();
    }
    const json* raw_value = args.Find("value");
    if (raw_value == nullptr) return OpResult::Resolved();
    json value;
    if (!CoercePropertyValue(property->second, *ctx.registries, *raw_value,
                             value)) {
        return OpResult::Resolved();
    }

    const ecs::CardState* state = store.Get<ecs::CardState>(*card);
    json previous = property->second.default_value;
    if (state != nullptr) {
        const auto override_it = state->properties.find(property_id);
        if (override_it != state->properties.end()) {
            previous = override_it->second;
        }
    }
    if (previous == value) return OpResult::Resolved();

    ecs::CardState* mutable_state = store.Get<ecs::CardState>(*card);
    if (mutable_state == nullptr) {
        mutable_state = store.Add(*card, ecs::CardState{});
    }
    if (mutable_state == nullptr) return OpResult::Resolved();
    mutable_state->properties[property_id] = value;

    OpResult result = OpResult::Resolved();
    result.events.push_back(CardChangedEvent(
        *card,
        json{{"property", property_id},
             {"value", value},
             {"previous", std::move(previous)},
             {"visibility", property->second.visibility}},
        FindCardZone(store, *card)));
    return result;
}

OpResult OpRemoveCard(ecs::EntityStore& store, const OpArgs& args,
                      OpContext& ctx) {
    const std::optional<ecs::Entity> card = args.FirstEntity("card");
    if (!card.has_value() || !store.IsAlive(*card)) return OpResult::Resolved();
    const std::optional<ecs::ZoneRef> from = FindCardZone(store, *card);
    if (!from.has_value()) return OpResult::Resolved();

    if (!MoveWithZoneHooks(
            store, *card, ecs::ZoneRef{ecs::ZoneKind::kLimbo, ecs::Entity{}},
            ctx)) {
        return OpResult::Resolved();
    }
    OpResult result = OpResult::Resolved(json{{"card", EntityJson(*card)}});
    if (from->kind != ecs::ZoneKind::kLimbo) {
        json removed = json{{"card", EntityJson(*card)},
                            {"from_zone", std::string(ZoneToken(from->kind))}};
        AddZoneSeat(removed, "target", *from);
        result.events.push_back(MakeEvent("card_removed", std::move(removed)));
    }
    return result;
}

OpResult OpReplaceCard(ecs::EntityStore& store, const OpArgs& args,
                       OpContext& ctx) {
    (void)ctx;
    const std::optional<ecs::Entity> card = args.FirstEntity("card");
    if (!card.has_value() || !store.IsAlive(*card)) return OpResult::Resolved();
    std::string kind;
    if (!args.GetString("kind", kind) || kind.empty()) {
        return OpResult::Resolved();
    }
    ecs::CardIdentity* identity = store.Get<ecs::CardIdentity>(*card);
    if (identity == nullptr) return OpResult::Resolved();
    const bool changed = identity->kind_id != kind;
    identity->kind_id = kind;
    OpResult result = OpResult::Resolved(
        json{{"card", EntityJson(*card)}, {"kind", kind}});
    const std::optional<ecs::ZoneRef> zone = FindCardZone(store, *card);
    if (changed && zone.has_value()) {
        // INFO: the new kind is card identity, so it never rides the event.
        json replaced = json{{"zone", std::string(ZoneToken(zone->kind))}};
        AddZoneSeat(replaced, "target", *zone);
        result.events.push_back(
            MakeEvent("card_replaced", std::move(replaced)));
    }
    return result;
}

OpResult OpPeekPile(ecs::EntityStore& store, const OpArgs& args,
                    OpContext& ctx) {
    (void)ctx;
    const std::optional<ecs::Entity> viewer = args.FirstEntity("viewer");
    if (!viewer.has_value() || !store.IsAlive(*viewer)) {
        return OpResult::Resolved();
    }

    std::string pile_token;
    if (!args.GetString("pile", pile_token)) return OpResult::Resolved();
    ecs::PileKind kind = ecs::PileKind::kDraw;
    if (!ParsePileKind(pile_token, kind)) return OpResult::Resolved();

    int64_t n = 0;
    if (!BoundedInt(args, "n", 0, 1000, n)) return OpResult::Resolved();

    const std::optional<ecs::Entity> pile = FindPile(store, kind);
    if (!pile.has_value()) return OpResult::Resolved();

    const std::vector<ecs::Entity> cards = PileOf(store, *pile);
    const std::size_t reveal =
        std::min(static_cast<std::size_t>(n), cards.size());
    if (reveal == 0) return OpResult::Resolved(json{{"revealed", 0}});

    json revealed = json::array();
    for (std::size_t i = 0; i < reveal; ++i) {
        // INFO: top-n means the back `reveal` entries, top first.
        const ecs::Entity card = cards[cards.size() - 1 - i];
        ecs::VisibilityGrant* grant = store.Get<ecs::VisibilityGrant>(card);
        if (grant == nullptr) {
            store.Add(card, ecs::VisibilityGrant{});
            grant = store.Get<ecs::VisibilityGrant>(card);
        }
        if (grant != nullptr) {
            ecs::VisibilityGrant::Entry entry;
            entry.viewer = *viewer;
            entry.aspect_mask =
                static_cast<uint32_t>(ecs::Aspect::kIdentity);
            entry.expires_ms = 0;
            grant->entries.push_back(entry);
        }
        revealed.push_back(EntityJson(card));
    }

    OpResult result = OpResult::Resolved(json{{"revealed", reveal}});
    result.events.push_back(MakeEvent(
        "visibility_granted",
        json{{"viewer", EntityJson(*viewer)},
             {"target", EntityJson(*pile)},
             {"aspects", json::array({"identity"})},
             {"count", reveal},
             {"cards", revealed}}));
    return result;
}

}  // namespace match::ops::detail
