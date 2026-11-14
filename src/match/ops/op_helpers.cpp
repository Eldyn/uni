#include <match/ops/op_helpers.hpp>

#include <match/engine/match_assembler.hpp>
#include <match/resolver.hpp>
#include <match/rng.hpp>
#include <match/saturate.hpp>
#include <match/status.hpp>

#include <algorithm>
#include <cstdint>
#include <limits>
#include <map>
#include <string>
#include <utility>

/**
 * @file op_helpers.cpp
 * @brief Implementation of the shared op helper vocabulary.
 */

namespace match::ops {
namespace {

/** @brief Erase `card` from `hand.cards`. */
void EraseCard(std::vector<ecs::Entity>& cards, ecs::Entity card) {
    cards.erase(std::remove(cards.begin(), cards.end(), card), cards.end());
}

/** @brief Remove `card` from whichever container its zone names. */
void DetachCard(ecs::EntityStore& store, ecs::Entity card,
                const ecs::ZoneRef& zone) {
    switch (zone.kind) {
        case ecs::ZoneKind::kHand: {
            ecs::Hand* hand = store.Get<ecs::Hand>(zone.owner);
            if (hand != nullptr) EraseCard(hand->cards, card);
            break;
        }
        case ecs::ZoneKind::kDrawPile:
        case ecs::ZoneKind::kDiscardPile: {
            const ecs::PileKind kind =
                zone.kind == ecs::ZoneKind::kDrawPile
                    ? ecs::PileKind::kDraw
                    : ecs::PileKind::kDiscard;
            std::optional<ecs::Entity> pile = FindPile(store, kind);
            if (pile.has_value()) {
                ecs::PileContents* contents =
                    store.Get<ecs::PileContents>(*pile);
                if (contents != nullptr) EraseCard(contents->cards, card);
            }
            break;
        }
        case ecs::ZoneKind::kLimbo:
            break;
    }
}

/** @brief Renumber every hand card's ordinal to its display index. */
void ReindexHand(ecs::EntityStore& store, ecs::Entity owner,
                 const std::vector<ecs::Entity>& cards) {
    for (std::size_t i = 0; i < cards.size(); ++i) {
        ecs::InZone* in = store.Get<ecs::InZone>(cards[i]);
        if (in == nullptr) continue;
        in->zone = ecs::ZoneRef{ecs::ZoneKind::kHand, owner};
        in->ordinal = static_cast<uint32_t>(i);
    }
}

/** @brief Renumber every pile card's ordinal to its position (top = back). */
void ReindexPile(ecs::EntityStore& store, ecs::Entity pile,
                 const std::vector<ecs::Entity>& cards) {
    const ecs::PileContents* contents = store.Get<ecs::PileContents>(pile);
    const ecs::PileKind kind =
        contents != nullptr ? contents->kind : ecs::PileKind::kDraw;
    const ecs::ZoneKind zone_kind = kind == ecs::PileKind::kDraw
                                        ? ecs::ZoneKind::kDrawPile
                                        : ecs::ZoneKind::kDiscardPile;
    for (std::size_t i = 0; i < cards.size(); ++i) {
        ecs::InZone* in = store.Get<ecs::InZone>(cards[i]);
        if (in == nullptr) continue;
        in->zone = ecs::ZoneRef{zone_kind, ecs::Entity{}};
        in->ordinal = static_cast<uint32_t>(i);
    }
}

}  // namespace

std::optional<ecs::Entity> FindMatch(ecs::EntityStore& store) {
    const std::vector<ecs::Entity> matches =
        store.EntitiesWith<ecs::MatchMeta>();
    if (matches.empty()) return std::nullopt;
    return matches.front();
}

uint64_t SplitMix64(uint64_t& state) {
    state += 0x9E3779B97F4A7C15ULL;
    uint64_t z = state;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

std::optional<RngDraw> AdvanceRng(ecs::EntityStore& store) {
    const std::optional<ecs::Entity> match = FindMatch(store);
    if (!match.has_value()) return std::nullopt;
    ecs::RngState* rng = store.Get<ecs::RngState>(*match);
    if (rng == nullptr) return std::nullopt;
    const Rng::Roll roll = AdvanceRngState(*rng);
    RngDraw draw;
    draw.counter = roll.counter;
    draw.state = roll.state;
    return draw;
}

std::vector<ecs::Entity> PlayersBySeat(ecs::EntityStore& store) {
    std::vector<ecs::Entity> players = store.EntitiesWith<ecs::PlayerInfo>();
    std::stable_sort(players.begin(), players.end(),
                     [&store](ecs::Entity a, ecs::Entity b) {
                         const ecs::PlayerInfo* pa =
                             store.Get<ecs::PlayerInfo>(a);
                         const ecs::PlayerInfo* pb =
                             store.Get<ecs::PlayerInfo>(b);
                         const uint32_t sa = pa == nullptr ? 0 : pa->seat;
                         const uint32_t sb = pb == nullptr ? 0 : pb->seat;
                         if (sa != sb) return sa < sb;
                         return a.index < b.index;
                     });
    return players;
}

uint32_t RaceTarget(ecs::EntityStore& store) {
    const std::optional<ecs::Entity> match = FindMatch(store);
    if (!match.has_value()) return 0;
    const ecs::MatchMeta* meta = store.Get<ecs::MatchMeta>(*match);
    return meta == nullptr ? 0 : meta->race_target;
}

bool FinishedRace(ecs::EntityStore& store, ecs::Entity player) {
    if (RaceTarget(store) == 0) return false;
    const std::optional<ecs::Entity> match = FindMatch(store);
    if (!match.has_value()) return false;
    const ecs::Placements* placements = store.Get<ecs::Placements>(*match);
    if (placements == nullptr) return false;
    return std::find(placements->order.begin(), placements->order.end(),
                     player)
           != placements->order.end();
}

std::vector<ecs::Entity> ActivePlayersBySeat(ecs::EntityStore& store) {
    std::vector<ecs::Entity> players = PlayersBySeat(store);
    if (RaceTarget(store) == 0) return players;
    players.erase(std::remove_if(players.begin(), players.end(),
                                 [&store](ecs::Entity player) {
                                     return FinishedRace(store, player);
                                 }),
                  players.end());
    return players;
}

std::optional<ecs::Entity> FindCurrentPlayer(ecs::EntityStore& store) {
    for (ecs::Entity entity : store.EntitiesWith<ecs::TurnState>()) {
        const ecs::TurnState* turn = store.Get<ecs::TurnState>(entity);
        if (turn != nullptr && turn->is_current) return entity;
    }
    return std::nullopt;
}

std::optional<ecs::Entity> FindPile(ecs::EntityStore& store,
                                    ecs::PileKind kind) {
    for (ecs::Entity entity : store.EntitiesWith<ecs::PileContents>()) {
        const ecs::PileContents* pile = store.Get<ecs::PileContents>(entity);
        if (pile != nullptr && pile->kind == kind) return entity;
    }
    return std::nullopt;
}

std::vector<ecs::Entity> HandOf(const ecs::EntityStore& store,
                                ecs::Entity player) {
    const ecs::Hand* hand = store.Get<ecs::Hand>(player);
    return hand == nullptr ? std::vector<ecs::Entity>() : hand->cards;
}

std::size_t HandSizeOf(const ecs::EntityStore& store, ecs::Entity player) {
    const ecs::Hand* hand = store.Get<ecs::Hand>(player);
    return hand == nullptr ? 0 : hand->cards.size();
}

const ecs::Hand* HandComponent(const ecs::EntityStore& store,
                               ecs::Entity player) {
    return store.Get<ecs::Hand>(player);
}

std::vector<ecs::Entity> PileOf(const ecs::EntityStore& store,
                                ecs::Entity pile) {
    const ecs::PileContents* contents = store.Get<ecs::PileContents>(pile);
    return contents == nullptr ? std::vector<ecs::Entity>() : contents->cards;
}

ecs::PileContents* PileComponent(ecs::EntityStore& store, ecs::Entity pile) {
    return store.Get<ecs::PileContents>(pile);
}

std::optional<ecs::ZoneRef> FindCardZone(const ecs::EntityStore& store,
                                         ecs::Entity card) {
    const ecs::InZone* in = store.Get<ecs::InZone>(card);
    if (in == nullptr) return std::nullopt;
    return in->zone;
}

std::optional<uint32_t> CardOrdinal(const ecs::EntityStore& store,
                                    ecs::Entity card) {
    const ecs::InZone* in = store.Get<ecs::InZone>(card);
    if (in == nullptr) return std::nullopt;
    return in->ordinal;
}

bool CardInZone(const ecs::EntityStore& store, ecs::Entity card,
                ecs::ZoneKind kind) {
    const std::optional<ecs::ZoneRef> zone = FindCardZone(store, card);
    return zone.has_value() && zone->kind == kind;
}

std::string CardKindId(const ecs::EntityStore& store, ecs::Entity card) {
    const ecs::CardIdentity* identity = store.Get<ecs::CardIdentity>(card);
    return identity == nullptr ? std::string() : identity->kind_id;
}

std::vector<ecs::Entity> CardsHeldBy(const ecs::EntityStore& store,
                                     ecs::Entity owner) {
    if (const ecs::Hand* hand = store.Get<ecs::Hand>(owner)) {
        return hand->cards;
    }
    if (const ecs::PileContents* pile = store.Get<ecs::PileContents>(owner)) {
        return pile->cards;
    }
    if (store.Has<ecs::CardIdentity>(owner)) {
        return std::vector<ecs::Entity>{owner};
    }
    return std::vector<ecs::Entity>();
}

bool MoveCardToZone(ecs::EntityStore& store, ecs::Entity card,
                    const ecs::ZoneRef& to) {
    if (!store.IsAlive(card)) return false;
    const ecs::InZone* current = store.Get<ecs::InZone>(card);
    if (current == nullptr) return false;

    // INFO: detach first so an in-place move (same container) cannot duplicate
    //       the card; the InZone pool is untouched by detach, so the zone copy
    //       below is read before any reindex.
    const ecs::ZoneRef from = current->zone;
    DetachCard(store, card, from);

    ecs::InZone* in = store.Get<ecs::InZone>(card);
    if (in == nullptr) return false;
    in->zone = ecs::ZoneRef{ecs::ZoneKind::kLimbo, ecs::Entity{}};
    in->ordinal = 0;

    switch (to.kind) {
        case ecs::ZoneKind::kHand: {
            ecs::Hand* hand = store.Get<ecs::Hand>(to.owner);
            if (hand == nullptr) return false;
            hand->cards.push_back(card);
            ReindexHand(store, to.owner, hand->cards);
            return true;
        }
        case ecs::ZoneKind::kDrawPile:
        case ecs::ZoneKind::kDiscardPile: {
            const ecs::PileKind kind = to.kind == ecs::ZoneKind::kDrawPile
                                           ? ecs::PileKind::kDraw
                                           : ecs::PileKind::kDiscard;
            std::optional<ecs::Entity> pile = FindPile(store, kind);
            if (!pile.has_value()) return false;
            ecs::PileContents* contents = store.Get<ecs::PileContents>(*pile);
            if (contents == nullptr) return false;
            contents->cards.push_back(card);
            ReindexPile(store, *pile, contents->cards);
            return true;
        }
        case ecs::ZoneKind::kLimbo:
            return true;
    }
    return false;
}

std::optional<ecs::Entity> DrawTop(ecs::EntityStore& store, ecs::Entity pile) {
    ecs::PileContents* contents = store.Get<ecs::PileContents>(pile);
    if (contents == nullptr || contents->cards.empty()) return std::nullopt;
    const ecs::Entity card = contents->cards.back();
    contents->cards.pop_back();
    if (ecs::InZone* in = store.Get<ecs::InZone>(card)) {
        in->zone = ecs::ZoneRef{ecs::ZoneKind::kLimbo, ecs::Entity{}};
        in->ordinal = 0;
    }
    ReindexPile(store, pile, contents->cards);
    return card;
}

bool SetHandOrder(ecs::EntityStore& store, ecs::Entity player,
                  const std::vector<ecs::Entity>& cards) {
    ecs::Hand* hand = store.Get<ecs::Hand>(player);
    if (hand == nullptr) return false;
    hand->cards = cards;
    ReindexHand(store, player, hand->cards);
    return true;
}

nlohmann::json MakeEvent(std::string_view type, nlohmann::json payload) {
    return nlohmann::json{{"type", std::string(type)},
                          {"payload", std::move(payload)}};
}

void StampCausalFrame(const ecs::EntityStore& store, const CausalFrame& frame,
                      nlohmann::json& event) {
    if (!event.is_object() || event.contains("causal_frame")) return;
    nlohmann::json actor = nullptr;
    if (frame.actor.has_value()) {
        const ecs::PlayerInfo* info = store.Get<ecs::PlayerInfo>(*frame.actor);
        if (info != nullptr) actor = info->username;
    }
    uint32_t turn = 0;
    uint32_t round = 0;
    for (ecs::Entity match : store.EntitiesWith<ecs::MatchMeta>()) {
        const ecs::MatchMeta* meta = store.Get<ecs::MatchMeta>(match);
        turn = meta->turn;
        round = meta->round;
        break;
    }
    nlohmann::json stamp = nlohmann::json{{"actor", std::move(actor)},
                                          {"cause", frame.cause},
                                          {"turn", turn},
                                          {"round", round}};
    if (frame.cause_event.has_value()) {
        stamp["cause_event"] = *frame.cause_event;
    }
    event["causal_frame"] = std::move(stamp);
}

void BindLastRoll(ResolutionFrame& frame, int64_t total,
                  nlohmann::json outcomes) {
    frame.BindPromptValue(std::string(kLastRollFrameKey),
                          nlohmann::json{{"total", total},
                                         {"outcomes", std::move(outcomes)}});
}

const nlohmann::json* LastRoll(const ResolutionFrame& frame) {
    return frame.FindPromptValue(kLastRollFrameKey);
}

std::optional<int64_t> LastRollTotal(const ResolutionFrame& frame) {
    const nlohmann::json* value = LastRoll(frame);
    if (value == nullptr || !value->is_object()) return std::nullopt;
    auto it = value->find("total");
    if (it == value->end() || !it->is_number_integer()) return std::nullopt;
    return it->get<int64_t>();
}

void BindTurnsElapsed(ResolutionFrame& frame, int64_t turns) {
    frame.BindPromptValue(std::string(kTurnsElapsedFrameKey),
                          nlohmann::json(turns));
}

std::optional<int64_t> TurnsElapsed(const ResolutionFrame& frame) {
    const nlohmann::json* value =
        frame.FindPromptValue(kTurnsElapsedFrameKey);
    if (value == nullptr || !value->is_number_integer()) return std::nullopt;
    return value->get<int64_t>();
}

void BindLastOutcome(ResolutionFrame& frame,
                     std::string_view table,
                     std::string_view key,
                     int64_t value,
                     std::string_view into) {
    frame.BindPromptValue(std::string(into),
                          nlohmann::json{{"table", std::string(table)},
                                         {"key", std::string(key)},
                                         {"value", value}});
}

const nlohmann::json* LastOutcome(const ResolutionFrame& frame,
                                  std::string_view into) {
    return frame.FindPromptValue(into);
}

std::optional<std::string> LastOutcomeKey(const ResolutionFrame& frame,
                                          std::string_view into) {
    const nlohmann::json* value = LastOutcome(frame, into);
    if (value == nullptr || !value->is_object()) return std::nullopt;
    auto it = value->find("key");
    if (it == value->end() || !it->is_string()) return std::nullopt;
    return it->get<std::string>();
}

std::optional<int64_t> LastOutcomeValue(const ResolutionFrame& frame,
                                        std::string_view into) {
    const nlohmann::json* value = LastOutcome(frame, into);
    if (value == nullptr || !value->is_object()) return std::nullopt;
    auto it = value->find("value");
    if (it == value->end() || !it->is_number_integer()) return std::nullopt;
    return it->get<int64_t>();
}

std::optional<std::string> LastOutcomeTable(const ResolutionFrame& frame,
                                            std::string_view into) {
    const nlohmann::json* value = LastOutcome(frame, into);
    if (value == nullptr || !value->is_object()) return std::nullopt;
    auto it = value->find("table");
    if (it == value->end() || !it->is_string()) return std::nullopt;
    return it->get<std::string>();
}

bool CardHasTag(const engine::MatchRegistries* registries,
                std::string_view kind_id, std::string_view tag) {
    // INFO: The table is shared per mod set
    //       (`MatchRegistries::content->card_tags`), never a process global,
    //       so a concurrent match with different content cannot change this
    //       result. A null handle means no assembled match (bare-op tests).
    if (registries == nullptr) return false;
    const CardTagTable& table = registries->content->card_tags;
    auto it = table.find(std::string(kind_id));
    if (it == table.end()) return false;
    for (const std::string& declared : it->second) {
        if (declared == tag) return true;
    }
    return false;
}

StatusMove MoveStatusInstances(ecs::EntityStore& store, ecs::Entity from,
                               ecs::Entity to, std::string_view status_id) {
    StatusMove move;
    if (!store.IsAlive(from) || !store.IsAlive(to) || status_id.empty()) {
        return move;
    }
    if (from == to) return move;

    // INFO: read the source first and only mutate once the total is known
    //       positive; a non-positive total must leave every instance in place.
    int64_t total = 0;
    for (const ecs::Status& instance : status::List(store, from)) {
        if (std::string_view(instance.status_id) != status_id) continue;
        move.removed.push_back(instance);
        total = match::SaturatingAdd(total, instance.magnitude);
    }
    if (total <= 0) {
        move.removed.clear();
        return move;
    }

    const ecs::Status* existing = status::Find(store, to, status_id);
    const bool had_existing = existing != nullptr;
    const int32_t previous = existing == nullptr ? 0 : existing->magnitude;
    // INFO: snapshot the stored policy before `Apply`; the `independent` branch
    //       appends to `StatusList::instances` and may invalidate `existing`.
    const ecs::StackPolicy stored_policy =
        existing == nullptr ? ecs::StackPolicy::kReplace : existing->stack_policy;
    const bool appends =
        had_existing && stored_policy == ecs::StackPolicy::kIndependent;

    status::ApplyRequest request;
    request.status_id = std::string(status_id);
    request.magnitude = static_cast<int32_t>(
        std::min<int64_t>(total, std::numeric_limits<int32_t>::max()));
    // INFO: no explicit policy: an existing target keeps its stored policy and
    //       cap; a missing target takes the `replace` default.
    request.has_stack_policy = false;
    if (had_existing && !appends) {
        // INFO: pass the target's own duration back so even the `replace`
        //       branch cannot overwrite it; accumulate/cap ignore the leg.
        request.duration = existing->duration;
    } else {
        // INFO: a brand-new instance (no target instance, or an `independent`
        //       append) carries the source's remaining duration and hidden
        //       flag; a merged existing instance keeps its own.
        request.duration = move.removed.front().duration;
        request.has_hidden = true;
        request.hidden = move.removed.front().hidden;
    }

    // INFO: apply before removing so a rejected apply cannot lose state.
    move.applied = status::Apply(store, to, request);
    if (!move.applied.applied) {
        move.removed.clear();
        return move;
    }

    // INFO: a created instance (first apply or an `independent` append) adds
    //       its whole magnitude; a merged instance adds only the difference.
    const int64_t delta =
        move.applied.created
            ? static_cast<int64_t>(move.applied.magnitude)
            : static_cast<int64_t>(move.applied.magnitude) - previous;
    move.magnitude = static_cast<int32_t>(
        std::clamp<int64_t>(delta, std::numeric_limits<int32_t>::min(),
                            std::numeric_limits<int32_t>::max()));
    // INFO: a non-`replace` target that absorbed nothing (its cap is already at
    //       the ceiling, or an `accumulate` instance is saturated) must not
    //       erase the source: that is the destructive no-op this primitive
    //       exists to prevent. `replace` is exempt because the target's own
    //       policy legitimately moves its magnitude to the incoming total.
    const bool replaced =
        had_existing && stored_policy == ecs::StackPolicy::kReplace;
    if (delta == 0 && !replaced) {
        move.applied = status::ApplyResult{};
        move.removed.clear();
        return move;
    }
    move.removed = status::Remove(store, from, status_id);
    move.moved = true;
    return move;
}

}  // namespace match::ops

namespace match::ops {

std::string DrawDebtStatusId(const engine::MatchRegistries* registries) {
    return StatusIdByRole(registries, "draw_debt");
}

std::string StatusIdByRole(const engine::MatchRegistries* registries,
                           std::string_view role) {
    if (registries == nullptr || registries->content == nullptr) return {};
    for (const auto& [id, def] : registries->content->status_defs) {
        if (def.role == role) return id;
        if (std::find(def.tags.begin(), def.tags.end(), role)
            != def.tags.end()) {
            return id;
        }
    }
    return {};
}

std::optional<nlohmann::json> CardPropertyValue(
    const ecs::EntityStore& store, const engine::MatchRegistries* registries,
    ecs::Entity card, std::string_view key) {
    if (!store.IsAlive(card)) return std::nullopt;
    const std::string property_id(key);

    if (const ecs::CardState* state = store.Get<ecs::CardState>(card)) {
        const auto stored = state->properties.find(property_id);
        if (stored != state->properties.end()) return stored->second;
    }
    if (registries == nullptr || registries->content == nullptr) {
        return std::nullopt;
    }

    const engine::AssemblyContent& content = *registries->content;
    if (const ecs::CardIdentity* identity = store.Get<ecs::CardIdentity>(card)) {
        const auto kind = content.kind_properties.find(identity->kind_id);
        if (kind != content.kind_properties.end()) {
            const auto value = kind->second.find(property_id);
            if (value != kind->second.end()) return *value;
        }
    }
    const auto declared = content.card_properties.find(property_id);
    if (declared != content.card_properties.end()) {
        return declared->second.default_value;
    }
    return std::nullopt;
}

resolver::ConditionRegistry& StoreDefaultConditions() {
    // INFO: built once via the same registration point the engine uses
    //       (`RegisterDefaultConditions`), so ops without a Resolver registry
    //       evaluate exactly the engine's 10.2 semantics.
    static resolver::ConditionRegistry registry = [] {
        resolver::ConditionRegistry created;
        RegisterDefaultConditions(created);
        return created;
    }();
    return registry;
}

}  // namespace match::ops
