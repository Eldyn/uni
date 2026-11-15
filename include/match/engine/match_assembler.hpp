#pragma once

#include <match/ecs/compact_card.hpp>
#include <match/ecs/components.hpp>
#include <match/ecs/entity_store.hpp>
#include <match/ecs/event_bus.hpp>
#include <match/ecs/hooks.hpp>
#include <match/modload/artifacts.hpp>
#include <match/modload/event_catalogue.hpp>
#include <match/modload/play_conditions.hpp>
#include <match/ops/op_helpers.hpp>
#include <match/ops/ops.hpp>
#include <match/resolver.hpp>

#include <nlohmann/json.hpp>

#include <functional>

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

/**
 * @file match_assembler.hpp
 * @brief Match assembly: freeze registries and build the ECS store.
 *
 * The assembler is the only place a per-match registry is frozen. From the
 * active mod set (the deck's `mods` list, in priority
 * order), the deck's card multiset and the seated players it:
 *
 * - freezes the mod list order into `MatchMeta.mods` (dispatch priority);
 * - freezes the per-mod kind table and the `CompactCardV2` index maps,
 *   assigning deterministic kind-sorted instance ids and enforcing the
 *   256 / 4096 / 4096 index-space bounds with a structured error;
 * - creates card entities (`CardIdentity` / `InZone` / `FaceSpec` /
 *   `CardBehavior` / `WindowSpec`), player entities (`PlayerInfo` / `Hand` /
 *   `TurnState`), draw and discard pile entities (`PileContents`) and the
 *   match entity (`MatchMeta` / `Placements` / `RngState` / `PlayRestriction` /
 *   `ActiveTypeReq` / `PendingSchedule` / `BudgetLedger`);
 * - seeds the RNG,
 *   shuffles the draw pile, deals `starting_cards` to each player in seat order
 *   and opens the discard with a numeric starter card (legacy `GenerateDeck` /
 *   `Start` semantics);
 * - subscribes every rule hook and card behavior as a mod system on the
 *   `EventBus` in frozen order (mod list order, then registration order) and
 *   dispatches `match_start`, which is what installs the uni restriction
 *   entries shipped as `after:match_start` data
 * - installs the `PlayConditionMatcher` and populates the per-match the op
 *   layer `CardTagTable` (`MatchRegistries::card_tags`) from the loaded card
 *   defs.
 *
 * ADDITIVE: the legacy `match::MatchInstance` keeps its own
 * files until the swap. Everything here lives in `match::engine`.
 */

namespace match::engine {

/**
 * @struct MatchPlayerSpec
 * @brief One seated player handed to assembly (seat order = vector order).
 */
struct MatchPlayerSpec {
    std::string username;
    bool is_bot = false;
    bool connected = true;
    bool ready = false;
    /**< Public avatar loadout (spec 1D), copied onto the player entity. */
    nlohmann::json loadout = nullptr;
};

/**
 * @struct MatchAssemblyOptions
 * @brief Non-content inputs to assembly.
 */
struct MatchAssemblyOptions {
    std::vector<MatchPlayerSpec> players;  /**< seat order, seat 0 first. */
    int starting_cards = 7;                /**< legacy `starting_cards`. */
    std::optional<uint64_t> seed;          /**< explicit; else env / random. */
    /**
     * Race finishers that end the match. 0 keeps the standard mode; with
     * fewer than two seats it resolves to 0, otherwise it is capped at
     * seats - 1 at assembly.
     */
    uint32_t race_target = 0;
};

/**
 * @struct KindIndex
 * @brief Frozen position of a card kind in the `CompactCardV2` index space.
 */
struct KindIndex {
    uint32_t mod_index = 0;   /**< position in the frozen mod list. */
    uint32_t kind_index = 0;  /**< position in that mod's sorted kind list. */
};

struct AssemblyContent;

/**
 * @struct MatchRegistries
 * @brief The frozen per-match index maps and root entity handles plus the
 *        content shared by every match with the same mod set.
 *
 * Only the entity handles and their index maps are per match; anything derived
 * from the mods or the deck's mod list lives in `content` and is shared.
 * Kind ids are sorted per mod so `kind_index` is deterministic; instance ids
 * are assigned kind-sorted with a per-kind counter, so two assemblies of the
 * same content produce identical `CompactCardV2` values.
 */
struct MatchRegistries {
    /** @brief Build with an empty shared content (unit fixtures). */
    MatchRegistries();

    /**
     * @brief Frozen content shared by every match with the same mod set.
     *
     * Owned through a shared pointer so lobbies that play the same content pay
     * for one copy of the mod-derived registries and system graphs. The
     * default content is empty, so this pointer is never null; fixtures can
     * populate it directly.
     */
    std::shared_ptr<const AssemblyContent> content;

    /**
     * @brief Answers "would this card be a legal play now?" for `playable()`.
     *
     * Set by the owning `MatchInstance`; it asks the same restriction
     * pipeline a real play uses. Unset (unit fixtures without an engine), so
     * every card reads as playable.
     */
    std::function<bool(ecs::Entity card)> playable_probe;

    /** Card entities in creation (kind-sorted) order. */
    std::vector<ecs::Entity> cards;
    /** Compact identity parallel to `cards`. */
    std::vector<ecs::CompactCardV2> card_ids;
    /** Player entities in seat order. */
    std::vector<ecs::Entity> players;
    ecs::Entity match{};
    ecs::Entity draw_pile{};
    ecs::Entity discard_pile{};

    /** @brief Frozen position of `kind_id`, or nullopt when not active. */
    std::optional<KindIndex> FindKind(const std::string& kind_id) const;

    /** @brief Compact identity of an assembled card, or nullopt. */
    std::optional<ecs::CompactCardV2> CardId(ecs::Entity card) const;

    /** @brief Assembled card entity for a compact identity, or nullopt. */
    std::optional<ecs::Entity> CardEntity(ecs::CompactCardV2 id) const;

    /**
     * @brief Record `card` under its compact identity in both index maps.
     *
     * The one place `EntityKey` packing happens; assembly uses it per created
     * card and tests use it to build a fixture map. `card_ids` is appended in
     * call order, so `cards[i]` and `card_ids[i]` stay parallel when both are
     * pushed together.
     */
    void AddCard(ecs::Entity card, ecs::CompactCardV2 id);

    /** @brief Internal: packed-entity lookup table for `CardId`. */
    std::unordered_map<uint64_t, uint32_t> card_by_entity;
    /** @brief Internal: reverse `CompactCardV2.bits` -> card entity. */
    std::unordered_map<uint32_t, ecs::Entity> entity_by_card;
};

/**
 * @class SharedGraph
 * @brief Immutable behavior graph shared by every consumer of one mod set.
 *
 * Mod systems and card kinds reference the same compiled graph instead of
 * copying its JSON per match. Assignment from a `BehaviorGraph` copies once;
 * copying a `SharedGraph` only bumps a reference count. A default-constructed
 * graph owns an empty `BehaviorGraph`, so dereferencing is always safe, and
 * only const access is published.
 */
class SharedGraph {
public:
    SharedGraph() : graph_(std::make_shared<modload::BehaviorGraph>()) {}
    SharedGraph(const modload::BehaviorGraph& graph)
        : graph_(std::make_shared<modload::BehaviorGraph>(graph)) {}
    SharedGraph(modload::BehaviorGraph&& graph)
        : graph_(std::make_shared<modload::BehaviorGraph>(std::move(graph))) {}

    SharedGraph& operator=(const modload::BehaviorGraph& graph) {
        graph_ = std::make_shared<modload::BehaviorGraph>(graph);
        return *this;
    }
    SharedGraph& operator=(modload::BehaviorGraph&& graph) {
        graph_ = std::make_shared<modload::BehaviorGraph>(std::move(graph));
        return *this;
    }

    const modload::BehaviorGraph& operator*() const { return *graph_; }
    const modload::BehaviorGraph* operator->() const { return graph_.get(); }
    operator const modload::BehaviorGraph&() const { return *graph_; }

private:
    std::shared_ptr<modload::BehaviorGraph> graph_;
};

/**
 * @struct ModSystem
 * @brief One subscribed mod system: a rule hook or a card behavior.
 *
 * `card_kind` is set for card behaviors so the hook filter only runs the
 * played card's own behavior; rule hooks leave it empty and use `where`.
 */
struct ModSystem {
    std::string mod_id;                    /**< owner mod (dispatch order). */
    uint32_t registration_index = 0;       /**< order within the mod. */
    ecs::HookId hook;                      /**< resolved hook identity. */
    std::string source_id;                 /**< rule id or card kind id. */
    std::optional<std::string> card_kind;  /**< set for card behaviors. */
    std::optional<nlohmann::json> where;   /**< hook condition filter. */
    std::optional<match::expr::Condition> when; /**< Canonical expression guard. */
    SharedGraph graph;                     /**< behavior graph to walk. */
};

/**
 * @struct CardKindContent
 * @brief ECS components derived from one card kind at prepare time.
 *
 * Built once per mod set; assembly copies the (small) components onto each
 * card entity. Behavior graphs inside `behavior` are shared.
 */
struct CardKindContent {
    ecs::FaceSpec face;
    ecs::CardBehavior behavior;
    std::optional<ecs::WindowSpec> window;
    std::optional<ecs::AutoTrigger> auto_trigger;
};

/**
 * @brief One declared member of an attribute and the spellings a write may use.
 *
 * A member write accepts the canonical identifier, its declared
 * `identifier_alias`, or its local name; the rule runtime normalises any of
 * them through this row before storing the legacy local token.
 */
struct AttributeMember {
    std::string identifier;  /**< canonical `namespace:local` id. */
    std::string alias;       /**< declared `identifier_alias`; empty when none. */
    std::string local;       /**< local name of the identifier. */
};

/**
 * @struct AssemblyContent
 * @brief Mod-derived state shared by every match with the same content.
 *
 * Everything here depends only on the loaded mods and the deck's ordered mod
 * list, never on seats, seed or deck cards. `MatchAssembler::PrepareContent`
 * builds it once and `LobbyController` caches it per mod set, so concurrent
 * lobbies share one copy instead of each freezing its own registries.
 */
struct AssemblyContent {
    std::vector<ecs::ModRef> mods;  /**< frozen mod list, priority order. */
    /** Sorted kind ids per `mod_index` (position in `mods`). */
    std::vector<std::vector<std::string>> kinds_by_mod;
    /** `kind_id` -> frozen position. */
    std::unordered_map<std::string, KindIndex> kind_index;
    /** Content facts for the lookup, keyed by kind id. */
    std::map<std::string, modload::PlayCardFacts> card_facts;
    /** `kind_id` -> ECS components derived from its definition. */
    std::map<std::string, CardKindContent> kinds;
    /** `kind_id` -> declared card-property defaults from the kind template. */
    std::map<std::string, nlohmann::json> kind_properties;
    /** `kind_id` -> declared tags (`has_card_tag` / `draw_penalty`). */
    ops::CardTagTable card_tags;
    /** Full-`namespace:id` -> outcome table (`roll_table`). */
    ops::TableRegistry tables;
    /** Card-schema data for the card-state ops. */
    std::map<std::string, std::map<std::string, std::string>> kind_slot_members;
    std::map<std::string, std::string> attribute_visibility;
    std::map<std::string, std::string> member_attribute;
    /** Attribute id -> its declared members, from every active mod. */
    std::map<std::string, std::vector<AttributeMember>> attribute_members;
    /** Match-scoped member property id -> the attribute it reads and writes. */
    std::map<std::string, std::string> match_property_attributes;
    std::map<std::string, cardschema::PropertyDef> card_properties;
    /** Full-`namespace:id` -> loaded status definition (`add_status` reads it). */
    std::map<std::string, modload::StatusDef, std::less<>> status_defs;
    /** Full-`namespace:id` -> entity / presentation / event defs. */
    modload::EntityRegistry entities;
    modload::PresentationRegistry presentations;
    modload::EventRegistry events;
    modload::StreakRegistry streaks;
    modload::DerivedRegistry derived;
    modload::BindingRegistry bindings;
    /** Every subscribed mod system, in frozen dispatch order. */
    std::vector<ModSystem> systems;
    /**
     * @brief The client-facing `defs` table derived from this content.
     *
     * Filled once by whoever publishes the content (`LobbyController` in
     * production) and then read-only: `match::server::MatchSession` serves the
     * same DOM to every match with this mod set instead of building one per
     * session. Null means "not built yet"; sessions then build their own copy,
     * which keeps fixtures and the three-argument `Assemble` working.
     */
    std::shared_ptr<const nlohmann::json> defs;
};

/**
 * @struct HookRun
 * @brief Outcome of one mod-system invocation, logged.
 */
struct HookRun {
    std::string mod_id;
    std::string source_id;
    ecs::HookId hook;
    resolver::ResolveStatus status = resolver::ResolveStatus::kComplete;
    std::vector<nlohmann::json> events;
    std::vector<nlohmann::json> effects;  /**< op effect descriptors. */
    std::string error;

    // INFO: Additive pause continuation. When a walk pauses
    //       (`kNeedsInput` / `kWindow` / `kSchedule`) the engine (and the
    //       engine for windows) resumes it from these fields; all empty means
    //       the run completed without pausing. No frozen signature changes.
    std::size_t system_index = 0;            /**< index into `systems`. */
    resolver::SelectorContext context;       /**< selectors at the pause. */
    std::optional<ops::InputRequest> input_request;
    std::optional<resolver::WindowRequest> window;
    std::optional<resolver::ScheduleRequest> schedule;
    std::optional<resolver::ResumeToken> resume;
    /**
     * @brief Frame facts captured when the walk paused.
     *
     * Every continuation (`kNeedsInput`, `kWindow`, `kSchedule`) resumes as a
     * fresh chain, so it carries the catalogue variables, `$event`, prior
     * `let` bindings and step results the paused chain bound; without them the
     * resumed graph reads them unbound.
     */
    std::map<std::string, nlohmann::json, std::less<>> facts;
};

/**
 * @brief Bind a hook payload's typed variables into a resolution frame.
 *
 * One fact per `EventBinding::variables` entry, encoded as the rule-context
 * JSON value: `{kind,index,generation}` for an entity, the JSON scalar for a
 * scalar, and the array for a member set. A missing optional key binds nothing.
 */
void BindEventVariables(const modload::EventBinding& binding,
                        const ecs::HookPayload& payload,
                        ops::ResolutionFrame& frame);

/**
 * @struct AssemblyError
 * @brief Structured assembly failure in the shape.
 */
struct AssemblyError {
    std::string check;    /**< short machine-readable check id. */
    std::string message;  /**< human-readable explanation with counts. */
};

class MatchAssembler;

/**
 * @struct MatchDeckSnapshot
 * @brief Retained deck identity + settings for the wire `match_start`.
 *
 * The engine freezes only the deck's mod list and card multiset; the view layer
 * also needs the deck id / name and the lobby settings bag to build
 * `match_start` and to carry real settings into `match_ended`. Retained
 * additively at assembly time (this resolves the former `match_instance.cpp`
 * TODO).
 */
struct MatchDeckSnapshot {
    std::string deck_id;    /**< Full `namespace:id`, or empty. */
    std::string name;       /**< Human-readable deck name, or empty. */
    nlohmann::json settings = nlohmann::json::object(); /**< Settings bag. */
};

/**
 * @class MatchAssembly
 * @brief The frozen per-match state: store, bus and registries.
 *
 * Heap-pinned (owned by `std::unique_ptr`) because the Resolver holds
 * references into `store`, `runtime`, `bus`, `budget` and `conditions`; the
 * object is non-copyable and non-movable so those references stay valid.
 */
class MatchAssembly {
public:
    MatchAssembly() = default;
    MatchAssembly(const MatchAssembly&) = delete;
    MatchAssembly& operator=(const MatchAssembly&) = delete;
    MatchAssembly(MatchAssembly&&) = delete;
    MatchAssembly& operator=(MatchAssembly&&) = delete;
    ~MatchAssembly() = default;

    /** @brief Entity store holding every assembled entity. */
    ecs::EntityStore store;
    /** @brief Hook bus with every mod system subscribed in frozen order. */
    ecs::EventBus bus;
    /** @brief Frozen registries and root entity handles. */
    MatchRegistries registries;
    /** @brief Default op bodies (`RegisterDefaultOps`). */
    ops::OpRuntime runtime;
    /** @brief Default condition evaluators. */
    resolver::ConditionRegistry conditions;
    /** @brief Match budget ledger (mirrored into `MatchMeta.budgets`). */
    ecs::BudgetLedger budget;
    /** @brief Behavior-graph walker bound to the members above. */
    std::unique_ptr<resolver::Resolver> resolver;
    /** @brief Matcher installed for the restriction pipeline. */
    std::unique_ptr<modload::PlayConditionMatcher> play_matcher;
    /** @brief Content facts for the lookup, keyed by kind id. */
    const std::map<std::string, modload::PlayCardFacts>& CardFacts() const {
        return registries.content->card_facts;
    }
    /** @brief Every subscribed mod system, in frozen dispatch order. */
    std::vector<ModSystem> systems;
    /** @brief Log of every system invocation (assembly and later hooks). */
    std::vector<HookRun> runs;

    /**
     * @brief Deck identity + settings retained from the assembly input.
     *
     * Populated by `MatchAssembler::Assemble`; the view layer reads it through
     * `Deck()` to build `match_start` and `match_ended` settings.
     */
    MatchDeckSnapshot deck;

    /** @brief Retained deck identity + settings snapshot. */
    const MatchDeckSnapshot& Deck() const { return deck; }

    /** @brief Every subscribed system, in frozen dispatch order. */
    const std::vector<ModSystem>& Systems() const { return systems; }

    /**
     * @brief Run system `index` for `payload` (the EventBus callback body).
     *
     * Public so the engine can dispatch the in-play hooks through the bus and
     * reuse exactly the same system execution path. A no-op when `index` is out
     * of range, the owning mod is disarmed, the card-kind filter fails or a
     * `where` filter evaluates false.
     */
    void RunSystem(std::size_t index, ecs::HookPayload& payload);

private:
    friend class MatchAssembler;
};

/**
 * @struct AssemblyResult
 * @brief `Assemble` outcome: the pinned assembly or a structured error.
 */
struct AssemblyResult {
    std::unique_ptr<MatchAssembly> assembly;
    std::optional<AssemblyError> error;

    /** @brief True when `assembly` is present. */
    bool ok() const { return assembly != nullptr; }
};

/**
 * @struct AssemblyContentResult
 * @brief `PrepareContent` outcome: shared content or a structured error.
 */
struct AssemblyContentResult {
    std::shared_ptr<AssemblyContent> content;
    std::optional<AssemblyError> error;

    /** @brief True when `content` is present. */
    bool ok() const { return content != nullptr; }
};

/**
 * @class MatchAssembler
 * @brief Builds a `MatchAssembly` from loaded mods, a deck and players.
 */
class MatchAssembler {
public:
    /**
     * @brief Freeze the mod-derived state shared by every match with this deck.
     *
     * Validates the deck's mod list and builds the registries, content facts,
     * tag/table maps and def registries. The result depends only on the loaded
     * mods and the ordered `deck.mods`, so callers may cache it per mod set.
     *
     * @param mods  Every loaded mod (from `ScanModsDirectory`).
     * @param deck  The deck snapshot; `deck.mods` is the frozen mod order.
     * @return Shared content, or a structured error (never both).
     */
    static AssemblyContentResult PrepareContent(
        const std::vector<modload::LoadedMod>& mods,
        const modload::DeckDef& deck);

    /**
     * @brief Build a match's ECS store on top of shared content.
     *
     * @param content  Content from `PrepareContent`, shared between matches.
     * @param deck     The deck snapshot (cards, identity, settings).
     * @param options  Seated players, starting hand size and optional seed.
     * @return The pinned assembly, or a structured error (never both).
     */
    static AssemblyResult Assemble(
        std::shared_ptr<const AssemblyContent> content,
        const modload::DeckDef& deck,
        const MatchAssemblyOptions& options);

    /**
     * @brief Freeze content for this call and build the match.
     *
     * Convenience overload for tests and one-off use; production callers that
     * start several matches from the same mods should call `PrepareContent`
     * once and cache it.
     *
     * @param mods     Every loaded mod (from `ScanModsDirectory`).
     * @param deck     The deck snapshot; `deck.mods` is the frozen mod order.
     * @param options  Seated players, starting hand size and optional seed.
     * @return The pinned assembly, or a structured error (never both).
     */
    static AssemblyResult Assemble(const std::vector<modload::LoadedMod>& mods,
                                   const modload::DeckDef& deck,
                                   const MatchAssemblyOptions& options);
};

}  // namespace match::engine
