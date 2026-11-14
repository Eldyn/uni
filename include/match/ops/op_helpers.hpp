#pragma once

#include <match/ecs/components.hpp>
#include <match/ecs/entity_store.hpp>
#include <match/modload/artifacts.hpp>
#include <match/ops/ops.hpp>
#include <match/status.hpp>

#include <nlohmann/json.hpp>

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/**
 * @file op_helpers.hpp
 * @brief Shared card/pile/player traversal and mutation helpers for the ops.
 *
 * Every 10.x op family shares the same view of the entity store: a match
 * entity, player entities ordered by seat, player hands, draw/discard pile
 * entities, cards with an `in_zone` component and a moving card that must keep
 * `in_zone` / `hand` / `pile_contents` consistent. The op layer freezes that
 * vocabulary here so later slices and the timer layer and the engine consume it
 * rather than re-walking the store.
 *
 * Also frozen here:
 * - the event-descriptor shape (`{ "type", "payload" }`) via `MakeEvent`;
 * - the `rolled` / `turns_elapsed` condition seams (reserved `ResolutionFrame`
 *   prompt keys) so the op layer's `roll` op and the engine's turn tracking can
 *   bind them;
 * - the card tag table `has_card_tag` reads (content preparation
 *   populates `MatchRegistries::content->card_tags` from loaded `CardDef`s);
 * - `RegisterDefaultConditions`, the one place the evaluators are bound
 *   to the `ConditionRegistry` (the condition analogue of
 *   `RegisterDefaultOps`).
 */

namespace match::resolver {
class ConditionRegistry;
}  // namespace match::resolver

namespace match::ops {

// --- reserved ResolutionFrame keys -----------------------------------------
//
// INFO: Frame exposes `prompt_values` (node id -> result) and `selectors`
//       (token -> entities). Conditions are single-purpose and carry no new
//       state slot, so the two cross-invocation facts they need (`rolled`,
//       `turns_elapsed`) ride the frame's prompt-value map under reserved keys.
//       Node ids never start with `$`, so there is no collision.

/** @brief Frame key holding the most recent `roll` result object. */
inline constexpr std::string_view kLastRollFrameKey = "$last_roll";

/**
 * @brief Frame key holding the most recent `roll_table` outcome object.
 *
 * `roll_table` binds `{table,key,value}` here (or
 * under the op's `into` override); `outcome_is` / `outcome_value` read it back.
 */
inline constexpr std::string_view kLastOutcomeFrameKey = "$last_outcome";

/** @brief Frame key holding the match's turns-elapsed counter. */
inline constexpr std::string_view kTurnsElapsedFrameKey = "$turns_elapsed";

/**
 * @brief Resolve the draw-debt status id from the status declared with the
 *        `draw_debt` role.
 *
 * `draw_cards` with `n_from_debt: true` draws this status's magnitude for its
 * target. Returns an empty string when no loaded status declares the role;
 * every debt path then does nothing.
 */
std::string DrawDebtStatusId(const engine::MatchRegistries* registries);

/**
 * @brief Resolve a status id by its declared role/tag from loaded content.
 *
 * Returns the full `namespace:id` of the first matching status, or an empty
 * string when none is declared (or no content is available).
 */
std::string StatusIdByRole(const engine::MatchRegistries* registries,
                           std::string_view role);

/**
 * @brief The stored value of card property `key` on `card`.
 *
 * Reads, in order: the card's `CardState` override, the kind template's
 * `properties` value, the declared property default. Returns nullopt when
 * the property is undeclared and no value is stored.
 */
std::optional<nlohmann::json> CardPropertyValue(
    const ecs::EntityStore& store, const engine::MatchRegistries* registries,
    ecs::Entity card, std::string_view key);

// --- traversal -------------------------------------------------------------

/**
 * @brief The match entity (first `match_meta` carrier), or nullopt.
 */
std::optional<ecs::Entity> FindMatch(ecs::EntityStore& store);

/**
 * @brief Every player entity in ascending seat order, ties by slot index.
 */
std::vector<ecs::Entity> PlayersBySeat(ecs::EntityStore& store);

/**
 * @brief Race target fixed at assembly; 0 when the match is not a race.
 */
uint32_t RaceTarget(ecs::EntityStore& store);

/**
 * @brief Whether `player` already finished a race and left the table.
 *
 * Always false outside race mode, so standard turn order and selectors are
 * untouched even when a mod records placements mid-match.
 */
bool FinishedRace(ecs::EntityStore& store, ecs::Entity player);

/**
 * @brief `PlayersBySeat` minus seats that already finished a race.
 */
std::vector<ecs::Entity> ActivePlayersBySeat(ecs::EntityStore& store);

/**
 * @brief The player whose `turn_state.is_current` is set, or nullopt.
 */
std::optional<ecs::Entity> FindCurrentPlayer(ecs::EntityStore& store);

/**
 * @brief The pile entity carrying `pile_contents.kind == kind`, or nullopt.
 */
std::optional<ecs::Entity> FindPile(ecs::EntityStore& store,
                                    ecs::PileKind kind);

/**
 * @brief Copy of `player`'s hand card refs; empty when not a hand carrier.
 */
std::vector<ecs::Entity> HandOf(const ecs::EntityStore& store,
                                ecs::Entity player);

/** @brief Number of cards in `player`'s hand; 0 when not a hand carrier. */
std::size_t HandSizeOf(const ecs::EntityStore& store, ecs::Entity player);

/**
 * @brief `player`'s live `hand` component, or nullptr (dead/missing).
 */
const ecs::Hand* HandComponent(const ecs::EntityStore& store,
                               ecs::Entity player);

/**
 * @brief Copy of `pile`'s card refs; empty when not a pile carrier.
 */
std::vector<ecs::Entity> PileOf(const ecs::EntityStore& store,
                                ecs::Entity pile);

/**
 * @brief `pile`'s mutable `pile_contents`, or nullptr (dead/missing).
 */
ecs::PileContents* PileComponent(ecs::EntityStore& store, ecs::Entity pile);

/**
 * @brief Copy of a card's current zone, or nullopt (dead / not a card).
 */
std::optional<ecs::ZoneRef> FindCardZone(const ecs::EntityStore& store,
                                         ecs::Entity card);

/**
 * @brief A card's ordinal within its zone, or nullopt (dead / not a card).
 */
std::optional<uint32_t> CardOrdinal(const ecs::EntityStore& store,
                                    ecs::Entity card);

/** @brief True when a card's `in_zone.kind` is `kind`. */
bool CardInZone(const ecs::EntityStore& store, ecs::Entity card,
                ecs::ZoneKind kind);

/** @brief A card's frozen `kind_id`, or empty string. */
std::string CardKindId(const ecs::EntityStore& store, ecs::Entity card);

/**
 * @brief Cards "held by" an entity: a hand player, a pile, or a card itself.
 *
 * Lets a single target selector (player / pile / card) feed the card queries
 * the conditions and ops share. Unknown carriers yield an empty
 * vector (fail-safe).
 */
std::vector<ecs::Entity> CardsHeldBy(const ecs::EntityStore& store,
                                     ecs::Entity owner);

// --- mutation --------------------------------------------------------------

/**
 * @brief Move a card into `to`, keeping zone / hand / pile in sync.
 *
 * Removes the card from its old container, updates its `in_zone`, appends it
 * to the destination container and renumbers ordinals. A pile destination
 * pushes at the back (top); a hand destination appends (display order end).
 *
 * @return false on a dead card, a card without `in_zone`, a hand destination
 *         whose owner lacks a `hand`, or a pile destination with no pile
 *         entity. A rejected move leaves the card in `limbo` rather than
 *         stranded in its old container.
 */
bool MoveCardToZone(ecs::EntityStore& store, ecs::Entity card,
                    const ecs::ZoneRef& to);

/**
 * @brief Remove and return the top (back) card of a pile; nullopt when empty.
 *
 * The drawn card is placed in `limbo`; the caller routes it onward with
 * `MoveCardToZone`.
 */
std::optional<ecs::Entity> DrawTop(ecs::EntityStore& store, ecs::Entity pile);

/**
 * @brief Replace a player's hand order and renumber the listed cards.
 *
 * Sets `hand.cards = cards`; for each listed card present in the store, sets
 * its `in_zone` to that player's hand with the matching ordinal.
 *
 * @return false when `player` has no `hand` component.
 */
bool SetHandOrder(ecs::EntityStore& store, ecs::Entity player,
                  const std::vector<ecs::Entity>& cards);

// --- event descriptors ------------------------------------------------

/**
 * @brief Build `{ "type": type, "payload": payload }` for `OpResult.events`.
 *
 * No `sequence`; the view layer assigns ordering. `effects` stay reserved and empty.
 */
nlohmann::json MakeEvent(std::string_view type,
                         nlohmann::json payload = nlohmann::json::object());

// --- rng stream -------------------------------------------------------

/**
 * @brief One splitmix64 stream step; advances `state`.
 *
 * The canonical splitmix64 constants. Shared by the `roll` op and
 * any op that draws a deterministic random index, so there is exactly one RNG.
 */
uint64_t SplitMix64(uint64_t& state);

/**
 * @brief Advance the match `RngState` and seed its splitmix64 stream.
 *
 * Increments `RngState.op_counter` and returns the new counter plus the
 * splitmix64 state seeded from `seed + counter`, so a random
 * draw shares the `roll` op's exact stream. Nullopt when the store has no
 * match or no `rng_state`.
 */
struct RngDraw {
    uint64_t counter = 0;  /**< post-increment op counter. */
    uint64_t state = 0;    /**< splitmix64 state (seed + counter). */
};
std::optional<RngDraw> AdvanceRng(ecs::EntityStore& store);

// --- `rolled` / `turns_elapsed` seams --------------------------------------

/**
 * @brief Bind the most recent roll result (total + outcomes) to `frame`.
 *
 * The op layer's `roll` op calls this after computing outcomes; the `rolled`
 * condition reads it back through `LastRollTotal`.
 */
void BindLastRoll(ResolutionFrame& frame, int64_t total,
                  nlohmann::json outcomes = nlohmann::json::array());

/** @brief The raw last-roll object, or nullptr when none is bound. */
const nlohmann::json* LastRoll(const ResolutionFrame& frame);

/** @brief The last roll's total, or nullopt when unbound / malformed. */
std::optional<int64_t> LastRollTotal(const ResolutionFrame& frame);

/**
 * @brief Bind the match's turns-elapsed counter to `frame`.
 *
 * The engine's turn tracking owns the counter;
 * the `turns_elapsed` condition reads it back here.
 */
void BindTurnsElapsed(ResolutionFrame& frame, int64_t turns);

/** @brief The bound turns-elapsed counter, or nullopt when unbound. */
std::optional<int64_t> TurnsElapsed(const ResolutionFrame& frame);

// --- `$last_outcome` seam -----------------------------

/**
 * @brief Immutable full-`namespace:id` -> table map for one mod set.
 *
 * Mirrors `CardTagTable`: shared per mod set, filled once during content
 * preparation from the loaded `TableDef`s and read-only during play, so
 * concurrent matches cannot clobber each other's outcome content.
 */
using TableRegistry =
    std::map<std::string, modload::TableDef, std::less<>>;

/**
 * @brief Bind the last `roll_table` outcome into `frame`.
 *
 * Stores `{table,key,value}` under `into` (default `$last_outcome`). `table`
 * and `key` are the full `namespace:id` / `namespace:key` tokens.
 */
void BindLastOutcome(ResolutionFrame& frame,
                     std::string_view table,
                     std::string_view key,
                     int64_t value,
                     std::string_view into = kLastOutcomeFrameKey);

/** @brief The raw last-outcome object under `into`, or nullptr. */
const nlohmann::json* LastOutcome(const ResolutionFrame& frame,
                                  std::string_view into = kLastOutcomeFrameKey);

/** @brief The last outcome's full key, or nullopt when unbound/malformed. */
std::optional<std::string> LastOutcomeKey(
    const ResolutionFrame& frame,
    std::string_view into = kLastOutcomeFrameKey);

/** @brief The last outcome's value, or nullopt when unbound/malformed. */
std::optional<int64_t> LastOutcomeValue(
    const ResolutionFrame& frame,
    std::string_view into = kLastOutcomeFrameKey);

/** @brief The last outcome's full table id, or nullopt when unbound. */
std::optional<std::string> LastOutcomeTable(
    const ResolutionFrame& frame,
    std::string_view into = kLastOutcomeFrameKey);

// --- card legality (legacy drawn-card bridge) ------------------------------

/**
 * @brief True when `card` is playable under the uni colour/value rules.
 *
 * The one implementation of the legacy `drawn_card_playable` predicate, shared
 * by that condition and the canonical `playable(card)` expression function
 * (spec §5.9 amendment, Decision D5), so the two cannot drift. Playable means
 * the face is wild (`white`), or its colour is the active type, or its face
 * label equals the discard top's label. Fail-safe false when the card is dead
 * or its face facts are unknown.
 *
 * This is a Phase-4 bridge: deck legality is still hardcoded (§5.12), and the
 * real rule replaces this once legality is canonical.
 */
bool IsCardPlayable(ecs::EntityStore& store, ecs::Entity card,
                                 const engine::MatchRegistries* registries = nullptr);

// --- card tag table (`has_card_tag`) ---------------------------------------

/**
 * @brief Map of card kind id -> declared tags.
 *
 * Tags live in a card's definition and are not part of any the store
 * component. moved the table off a process-global static and onto the
 * shared `MatchRegistries::content` (`card_tags`), so two concurrent matches
 * with different content can no longer clobber each other's tag semantics.
 * Content preparation fills it once before resolution starts; it is never
 * mutated during play and is read-only thereafter.
 */
using CardTagTable =
    std::map<std::string, std::vector<std::string>, std::less<>>;

/**
 * @brief True when `kind_id` declares `tag` in `registries.card_tags`.
 *
 * There is no process-global fallback: the caller must pass the
 * match's frozen registries, threaded through `OpContext::registries`. A null
 * handle (bare-op tests that assembled no match) yields false, so a tag lookup
 * can never read another match's table.
 */
bool CardHasTag(const engine::MatchRegistries* registries,
                std::string_view kind_id, std::string_view tag);

// --- status transfer --------------------------------------------------

/**
 * @brief Outcome of `MoveStatusInstances`.
 */
struct StatusMove {
    bool moved = false;
    int32_t magnitude = 0;                 /**< actual delta applied to `to`. */
    std::vector<ecs::Status> removed;      /**< source instances, list order. */
    status::ApplyResult applied;           /**< target instance after apply. */
};

/**
 * @brief Move every instance of `status_id` from `from` to `to`.
 *
 * The source instances are read first and the total is summed in `int64` with
 * saturating adds. A non-positive total (negative, or instances that cancel to
 * zero) is a true no-op: nothing is mutated and `moved` stays false. A positive
 * total is applied to `to` before anything is removed from `from`, so a
 * rejected apply cannot lose state. `from == to` is a no-op.
 *
 * The transferred magnitude is the total clamped into `int32` range. The
 * reported `magnitude` is the actual delta on the target: a `cap:N` target may
 * absorb less than the total, and the excess is lost with the source instances.
 * A target whose cap is already at its ceiling absorbs nothing and leaves the
 * source untouched (no destructive no-op).
 *
 * The target's stored policy and cap are kept (`has_stack_policy == false`); a
 * missing target instance takes the `replace` default. A new target instance
 * (no existing instance, or an `independent` append) keeps the remaining
 * duration and `hidden` flag of the first moved source instance (list order);
 * a merged existing target instance keeps its own duration, policy, cap and
 * `hidden` flag. A `replace` target can therefore report a negative
 * `magnitude` when the incoming total is below its stored magnitude.
 *
 * The hardcoded draw-debt path keeps its own behaviour; 3c/4 may switch it to
 * this primitive.
 */
StatusMove MoveStatusInstances(ecs::EntityStore& store, ecs::Entity from,
                               ecs::Entity to, std::string_view status_id);

// --- condition registration -----------------------------------------

/**
 * @brief Install every condition evaluator into `registry`.
 *
 * The condition analogue of `RegisterDefaultOps`: The op layer-d, the engine
 * and tests call this once so the Resolver's `branch` / `where` / `veto` paths
 * have real bodies. Registration is idempotent (replace-on-conflict), matching
 * `ConditionRegistry::Register`.
 */
void RegisterDefaultConditions(resolver::ConditionRegistry& registry);

/**
 * @brief The process-wide default condition registry (engine 10.2 evaluators).
 *
 * Ops that must evaluate a condition against the store but receive no
 * Resolver registry on `OpContext` (e.g. `draw_cards.filter`, `roll_table`
 * `where`) use this shared instance. The Resolver's own registry still governs
 * `branch`/`where`/`veto`. Built once via `RegisterDefaultConditions`.
 */
resolver::ConditionRegistry& StoreDefaultConditions();

}  // namespace match::ops
