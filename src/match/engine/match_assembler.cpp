#include "match/engine/match_assembler.hpp"

#include "match/content_wiring.hpp"
#include "match/engine/mutation_compiler.hpp"
#include "match/engine/rule_context.hpp"
#include "match/modload/mod_loader.hpp"
#include "match/modload/rule_schema.hpp"
#include "match/modload/vocabulary.hpp"
#include "match/ops/op_helpers.hpp"
#include "match/rng.hpp"

#include <match/expr/condition.hpp>

#include <logger.hpp>

#include <algorithm>
#include <cstddef>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

/**
 * @file match_assembler.cpp
 * @brief Assembly implementation.
 */

namespace match::engine {
namespace {

using nlohmann::json;

/** @brief Copy a modload face kind into the `ecs::FaceKind` enum. */
ecs::FaceKind ToEcsFaceKind(modload::FaceKind kind) {
    switch (kind) {
        case modload::FaceKind::kText:
            return ecs::FaceKind::kText;
        case modload::FaceKind::kImage:
            return ecs::FaceKind::kImage;
        case modload::FaceKind::kEmoji:
            return ecs::FaceKind::kEmoji;
        case modload::FaceKind::kBlank:
            return ecs::FaceKind::kBlank;
    }
    return ecs::FaceKind::kBlank;
}

/** @brief Convert a modload face spec into the component. */
ecs::FaceSpec ToEcsFace(const modload::FaceSpec& face) {
    ecs::FaceSpec out;
    out.kind = ToEcsFaceKind(face.kind);
    out.color = face.color.value_or("");
    out.label = face.label.value_or("");
    out.art = face.art.value_or("");
    out.art_mode = face.art_mode;
    out.art_fit = face.art_fit;
    out.keep = face.keep;
    out.art_version = face.art_version;
    return out;
}

/** @brief Convert a modload window declaration into the component. */
ecs::WindowSpec ToEcsWindow(const modload::WindowSpec& window) {
    ecs::WindowSpec out;
    out.responders = window.responders;
    out.respond_with = window.respond_with.value_or(json::object());
    out.duration = window.duration;
    out.on_response = window.on_response;
    out.default_route = window.default_route;
    out.raw = window.raw;
    return out;
}

/**
 * @brief Convert a modload `auto_trigger` declaration into the component.
 *
 * The graph is stored as the object the engine's `AutoPlayCard` expects: a
 * graph carrying `nodes` is kept verbatim, otherwise its node list is wrapped
 * in `{"nodes": ...}` (mirrors `ToEcsBehavior`).
 */
ecs::AutoTrigger ToEcsAutoTrigger(const modload::AutoTriggerDef& def) {
    ecs::AutoTrigger out;
    out.condition = def.condition;
    if (def.graph.is_object() && def.graph.contains("nodes")) {
        out.graph = def.graph;
    } else {
        out.graph = json{{"nodes", def.graph}};
    }
    out.must_apply = def.must_apply;
    return out;
}

/**
 * @brief Build the `card_behavior` trigger map from a card's defs.
 *
 * The resolver consumes `BehaviorGraph`, so the verbatim graph object is
 * stored; a graph with no raw object is wrapped from its node list. When the
 * card kind is a mutation target, each trigger graph is compiled first, so
 * the component carries the effective graph.
 */
ecs::CardBehavior ToEcsBehavior(
    const modload::CardDef& card,
    const std::map<std::string, std::vector<const modload::MutationDef*>>&
        mutations_by_target,
    const MutationCompileOptions& compile_options) {
    ecs::CardBehavior out;
    const auto target = mutations_by_target.find(card.kind_id);
    const bool mutated = target != mutations_by_target.end();
    for (const modload::BehaviorEntry& entry : card.behaviors) {
        if (mutated) {
            const modload::BehaviorGraph compiled = CompileMutations(
                entry.graph, target->second, compile_options);
            out.triggers[entry.hook] =
                std::make_shared<const json>(compiled.raw);
        } else if (entry.graph.raw.is_object()) {
            out.triggers[entry.hook] =
                std::make_shared<const json>(entry.graph.raw);
        } else {
            out.triggers[entry.hook] =
                std::make_shared<const json>(json{{"nodes", entry.graph.nodes}});
        }
    }
    return out;
}

/**
 * @brief Insert every `add_restriction` entry id declared in `graph`.
 *
 * Mirrors the semantic validator's `CollectGraphDecls`: a mutation
 * `target` that names one of these entries and no behavior kind/rule is a
 * restriction-only mutation and must be WARN-no-opped
 * rather than folded into a colliding graph. Callers scan the same sources the
 * validator scans: card behaviors, rule hooks and mutation replacements.
 */
void CollectRestrictionEntryIds(
    const modload::BehaviorGraph& graph,
    std::set<std::string, std::less<>>& out) {
    for (const json& node : graph.nodes) {
        if (!node.is_object()) continue;
        if (node.value("op", std::string()) != "add_restriction") continue;
        const auto args = node.find("args");
        if (args == node.end() || !args->is_object()) continue;
        const auto entry = args->find("entry_def");
        if (entry == args->end() || !entry->is_object()) continue;
        const auto id = entry->find("id");
        if (id != entry->end() && id->is_string()) {
            out.insert(id->get<std::string>());
        }
    }
}

/** @brief Parse a JSON integer as a `uint32_t`; rejects negatives/overflow. */
std::optional<uint32_t> ParseEntityNumber(const json& number) {
    if (number.is_number_unsigned()) {
        const uint64_t raw = number.get<uint64_t>();
        if (raw > std::numeric_limits<uint32_t>::max()) return std::nullopt;
        return static_cast<uint32_t>(raw);
    }
    if (!number.is_number_integer()) return std::nullopt;
    const int64_t raw = number.get<int64_t>();
    if (raw < 0
        || static_cast<uint64_t>(raw) > std::numeric_limits<uint32_t>::max()) {
        return std::nullopt;
    }
    return static_cast<uint32_t>(raw);
}

/**
 * @brief Parse a `{index, generation}` entity handle from JSON (lenient).
 *
 * A payload handle may omit `generation` or carry an unparseable one; both
 * keep the default generation (0). Catalogue variables use the strict
 * `EntityFromPayloadValue` instead.
 */
std::optional<ecs::Entity> EntityFromJson(const json& value) {
    if (value.is_number_integer()) {
        const std::optional<uint32_t> index = ParseEntityNumber(value);
        if (!index.has_value()) return std::nullopt;
        ecs::Entity entity;
        entity.index = *index;
        return entity;
    }
    if (!value.is_object()) return std::nullopt;
    const auto index = value.find("index");
    if (index == value.end()) return std::nullopt;
    const std::optional<uint32_t> parsed_index = ParseEntityNumber(*index);
    if (!parsed_index.has_value()) return std::nullopt;
    ecs::Entity entity;
    entity.index = *parsed_index;
    const auto generation = value.find("generation");
    if (generation != value.end()) {
        // INFO: a malformed generation keeps the default handle (0).
        if (const std::optional<uint32_t> parsed_generation =
                ParseEntityNumber(*generation);
            parsed_generation.has_value()) {
            entity.generation = *parsed_generation;
        }
    }
    return entity;
}

/** @brief Entity handle bound to `key` in an event payload, or nullopt. */
std::optional<ecs::Entity> PayloadEntity(const json& data,
                                         const char* key) {
    if (!data.is_object()) return std::nullopt;
    const auto it = data.find(key);
    if (it == data.end()) return std::nullopt;
    return EntityFromJson(*it);
}

/** @brief Stable `Entity` map key (index in the high 32 bits). */
uint64_t EntityKey(ecs::Entity entity) {
    return (static_cast<uint64_t>(entity.index) << 32) | entity.generation;
}

/**
 * @brief Finds the loaded mod a deck id names.
 */
const modload::LoadedMod* FindLoadedMod(
    const std::vector<modload::LoadedMod>& mods, const std::string& id) {
    for (const modload::LoadedMod& mod : mods) {
        if (mod.manifest.id == id) return &mod;
    }
    return nullptr;
}

/** @brief True when the card kind declares the (legacy numeric) `numbered`. */
bool IsNumbered(const modload::CardDef& card) {
    return std::find(card.tags.begin(), card.tags.end(), "numbered")
        != card.tags.end();
}

/**
 * @brief Order the active mods by `requires`, then by mod identifier.
 *
 * A mutation folds in the order its mod's dependency graph allows: a mod that
 * another requires runs first. Mods at the same level sort by manifest id, so
 * the fold is deterministic. A requirement naming an inactive mod is ignored
 * here (the verifier reports `manifest.requires`), and a cycle falls back to id
 * order rather than looping.
 */
std::vector<const modload::LoadedMod*> MutationFoldOrder(
    const std::vector<const modload::LoadedMod*>& active) {
    std::map<std::string, const modload::LoadedMod*, std::less<>> by_id;
    std::map<std::string, std::vector<std::string>> requirements;
    for (const modload::LoadedMod* mod : active) {
        by_id[mod->manifest.id] = mod;
        std::vector<std::string> required;
        required.reserve(mod->manifest.requirements.size());
        for (const modload::ModRequirement& entry :
             mod->manifest.requirements) {
            required.push_back(entry.mod);
        }
        requirements.emplace(mod->manifest.id, std::move(required));
    }
    std::vector<const modload::LoadedMod*> ordered;
    ordered.reserve(active.size());
    for (const std::string& id :
         modload::TopologicalModOrder(requirements)) {
        ordered.push_back(by_id.at(id));
    }
    return ordered;
}

/**
 * @brief Read a dotted path out of a JSON object, or nullptr when absent.
 */
const nlohmann::json* ReadDotted(const nlohmann::json& value,
                                 std::string_view path) {
    const nlohmann::json* current = &value;
    std::size_t start = 0;
    while (start <= path.size()) {
        const std::size_t dot = path.find('.', start);
        const std::string_view key =
            path.substr(start, dot == std::string_view::npos ? path.size() - start
                                                             : dot - start);
        if (!current->is_object()) return nullptr;
        const auto found = current->find(std::string(key));
        if (found == current->end()) return nullptr;
        current = &*found;
        if (dot == std::string_view::npos) return current;
        start = dot + 1;
    }
    return current;
}

/**
 * @brief Decode a catalogue payload handle (strict).
 *
 * A catalogue entity variable always names a live handle, so both keys are
 * required and both must parse into `uint32_t`. A present-but-unparseable
 * `generation` (`"bad"`, `3.0`, `-1`, `2^32`) must bind nothing: silently
 * falling back to generation 0 would name a live entity.
 */
std::optional<ecs::Entity> EntityFromPayloadValue(const nlohmann::json& value) {
    if (!value.is_object()) return std::nullopt;
    const auto index = value.find("index");
    const auto generation = value.find("generation");
    if (index == value.end() || generation == value.end()) {
        return std::nullopt;
    }
    const std::optional<uint32_t> parsed_index = ParseEntityNumber(*index);
    const std::optional<uint32_t> parsed_generation =
        ParseEntityNumber(*generation);
    if (!parsed_index.has_value() || !parsed_generation.has_value()) {
        return std::nullopt;
    }
    return ecs::Entity{*parsed_index, *parsed_generation};
}

/**
 * @brief Resolve the selector context an event payload implies.
 *
 * The engine extends this as more hooks learn their payload entity keys; the
 * keys used here are the payload essentials.
 */
resolver::SelectorContext ContextFromPayload(const ecs::HookPayload& payload) {
    resolver::SelectorContext context;
    context.self = PayloadEntity(payload.data, "player");
    context.target = PayloadEntity(payload.data, "target");
    context.responder = PayloadEntity(payload.data, "responder");
    context.card = PayloadEntity(payload.data, "card");
    context.in_card_context = context.card.has_value();
    context.in_window = context.responder.has_value();
    context.event = std::string(ecs::HookPhaseToken(payload.hook.phase)) + ":"
                    + payload.hook.name;
    return context;
}

/** @brief Bind the selectors a `where` condition may read before evaluation. */
void BindWhereSelectors(ecs::EntityStore& store,
                        const resolver::SelectorContext& context,
                        ops::ResolutionFrame& frame) {
    if (context.self.has_value()) {
        frame.BindSelector("@self", {*context.self});
    }
    if (context.target.has_value()) {
        frame.BindSelector("@target", {*context.target});
    }
    if (context.responder.has_value()) {
        frame.BindSelector("@responder", {*context.responder});
    }
    if (context.card.has_value()) {
        frame.BindSelector("@card", {*context.card});
    }
    if (const std::optional<ecs::Entity> match = ops::FindMatch(store);
        match.has_value()) {
        frame.BindSelector("@match", {*match});
    }
    if (const std::optional<ecs::Entity> draw =
            ops::FindPile(store, ecs::PileKind::kDraw);
        draw.has_value()) {
        frame.BindSelector("@draw_pile", {*draw});
    }
    if (const std::optional<ecs::Entity> discard =
            ops::FindPile(store, ecs::PileKind::kDiscard);
        discard.has_value()) {
        frame.BindSelector("@discard_pile", {*discard});
    }
    const std::vector<ecs::Entity> players = ops::PlayersBySeat(store);
    frame.BindSelector("@all_players", players);
    std::vector<ecs::Entity> others;
    others.reserve(players.size());
    for (ecs::Entity player : players) {
        if (!context.self.has_value() || !(player == *context.self)) {
            others.push_back(player);
        }
    }
    frame.BindSelector("@others", std::move(others));
    if (const std::optional<ecs::Entity> current =
            ops::FindCurrentPlayer(store);
        current.has_value()) {
        frame.BindSelector("@current_player", {*current});
    }
}

/** @brief Resolve a hook token (`on_play`, `after:play`, `play`) to a hook. */
std::optional<ecs::HookId> ResolveEntryHook(const modload::BehaviorEntry& e) {
    std::string token = e.hook;
    if (e.phase.has_value() && !e.phase->empty()
        && token.find(':') == std::string::npos) {
        token = *e.phase + ":" + token;
    }
    return ecs::ResolveHookId(token);
}

/** @brief Fisher-Yates the draw pile over the match RNG and renumber it. */
void ShufflePile(ecs::EntityStore& store, ecs::Entity pile, Rng& rng) {
    ecs::PileContents* contents = store.Get<ecs::PileContents>(pile);
    if (contents == nullptr) return;
    std::vector<ecs::Entity>& cards = contents->cards;
    for (std::size_t i = cards.size(); i > 1; --i) {
        const std::size_t j =
            static_cast<std::size_t>(rng.NextDraw() % i);
        std::swap(cards[i - 1], cards[j]);
    }
    for (std::size_t i = 0; i < cards.size(); ++i) {
        if (ecs::InZone* in = store.Get<ecs::InZone>(cards[i])) {
            in->zone = ecs::ZoneRef{ecs::ZoneKind::kDrawPile, ecs::Entity{}};
            in->ordinal = static_cast<uint32_t>(i);
        }
    }
}

/** @brief Draw and deal `n` cards from `draw_pile` into `player`'s hand. */
void DealCards(ecs::EntityStore& store, ecs::Entity draw_pile,
               ecs::Entity player, int n) {
    for (int i = 0; i < n; ++i) {
        const std::optional<ecs::Entity> card = ops::DrawTop(store, draw_pile);
        if (!card.has_value()) return;
        ops::MoveCardToZone(
            store, *card,
            ecs::ZoneRef{ecs::ZoneKind::kHand, player});
    }
}

/**
 * @brief Open the discard with a numeric starter and set the active type.
 *
 * Mirrors legacy `MatchInstance::Start`: take
 * the top-most numeric card from the draw pile, else the top card; the match
 * active type becomes that card's face colour.
 *
 * @return The starter card's kind id, or empty when the draw pile is empty.
 */
std::string OpenDiscard(ecs::EntityStore& store, ecs::Entity draw_pile,
                        ecs::Entity discard_pile,
                        const std::map<std::string, bool>& numbered) {
    ecs::PileContents* draw = store.Get<ecs::PileContents>(draw_pile);
    if (draw == nullptr || draw->cards.empty()) return "";

    std::optional<ecs::Entity> starter;
    for (std::size_t i = draw->cards.size(); i > 0; --i) {
        const ecs::Entity card = draw->cards[i - 1];
        const ecs::CardIdentity* identity = store.Get<ecs::CardIdentity>(card);
        if (identity == nullptr) continue;
        const auto it = numbered.find(identity->kind_id);
        if (it != numbered.end() && it->second) {
            starter = card;
            break;
        }
    }
    if (!starter.has_value()) {
        starter = ops::DrawTop(store, draw_pile);
    } else {
        // INFO: MoveCardToZone detaches from the draw pile itself, so no
        //       separate pop is needed for the chosen starter.
    }
    if (!starter.has_value()) return "";

    ops::MoveCardToZone(
        store, *starter,
        ecs::ZoneRef{ecs::ZoneKind::kDiscardPile, ecs::Entity{}});
    const ecs::CardIdentity* identity = store.Get<ecs::CardIdentity>(*starter);
    return identity == nullptr ? std::string() : identity->kind_id;
}

}  // namespace

// --- Event variables -------------------------------------------------------

void BindEventVariables(const modload::EventBinding& binding,
                        const ecs::HookPayload& payload,
                        ops::ResolutionFrame& frame) {
    using match::expr::Type;
    for (const modload::EventVariable& variable : binding.variables) {
        const nlohmann::json* value =
            ReadDotted(payload.data, variable.payload_path);
        if (value == nullptr) continue;
        if (variable.type == Type::kSeat || variable.type == Type::kCard) {
            const std::optional<ecs::Entity> entity =
                EntityFromPayloadValue(*value);
            if (!entity.has_value()) continue;
            frame.BindFact(
                variable.name,
                ops::EntityFactJson(
                    *entity, variable.type == Type::kSeat ? "seat" : "card"));
            continue;
        }
        frame.BindFact(variable.name, *value);
    }
}

// --- MatchRegistries -------------------------------------------------------

MatchRegistries::MatchRegistries()
    : content(std::make_shared<AssemblyContent>()) {}

std::optional<KindIndex> MatchRegistries::FindKind(
    const std::string& kind_id) const {
    const auto it = content->kind_index.find(kind_id);
    if (it == content->kind_index.end()) return std::nullopt;
    return it->second;
}

std::optional<ecs::CompactCardV2> MatchRegistries::CardId(
    ecs::Entity card) const {
    const auto it = card_by_entity.find(EntityKey(card));
    if (it == card_by_entity.end()) return std::nullopt;
    return card_ids[it->second];
}

std::optional<ecs::Entity> MatchRegistries::CardEntity(
    ecs::CompactCardV2 id) const {
    const auto it = entity_by_card.find(id.bits);
    if (it == entity_by_card.end()) return std::nullopt;
    return it->second;
}

void MatchRegistries::AddCard(ecs::Entity card, ecs::CompactCardV2 id) {
    card_by_entity[EntityKey(card)] = static_cast<uint32_t>(card_ids.size());
    entity_by_card[id.bits] = card;
    card_ids.push_back(id);
}

// --- MatchAssembly ---------------------------------------------------------

void MatchAssembly::RunSystem(std::size_t index, ecs::HookPayload& payload) {
    if (index >= systems.size()) return;
    const ModSystem& system = systems[index];
    if (bus.IsDisarmed(system.mod_id)) return;

    // INFO: card behaviors only run for the card they belong to; the played
    //       card rides the `card` payload key.
    if (system.card_kind.has_value()) {
        const std::optional<ecs::Entity> card =
            PayloadEntity(payload.data, "card");
        if (!card.has_value()) return;
        const ecs::CardIdentity* identity = store.Get<ecs::CardIdentity>(*card);
        if (identity == nullptr || identity->kind_id != *system.card_kind) {
            return;
        }
    }

    const resolver::SelectorContext context = ContextFromPayload(payload);

    // INFO: A `draw` dispatch carries the just-drawn card under the
    //       `card` key; bind it as `@drawn_card` so a rule graph (or its
    //       `where`) can test playability and force-play it. The engine's
    //       `play_card` effect routing is what actually plays it.
    //       The draw `cause` rides along as the `draw_cause` fact so mods can
    //       tell a voluntary draw from a penalty or draw-until-playable draw.
    std::optional<ecs::Entity> drawn_card;
    std::optional<nlohmann::json> draw_cause;
    if (payload.hook.name == "draw" || payload.hook.name == "draw_attempt") {
        drawn_card = PayloadEntity(payload.data, "card");
        draw_cause = payload.data.value("cause", std::string("effect"));
    }

    // INFO: a rule hook's `where` filter decides whether its graph runs
    // Selectors the condition may address are bound first.
    if (system.where.has_value() && !system.where->is_null()) {
        ops::ResolutionFrame where_frame;
        ops::OpContext where_ctx(bus, budget, where_frame);
        where_ctx.registries = &registries;
        BindWhereSelectors(store, context, where_frame);
        if (drawn_card.has_value()) {
            where_frame.BindSelector("@drawn_card", {*drawn_card});
        }
        if (draw_cause.has_value()) {
            where_frame.BindFact("draw_cause", *draw_cause);
        }
        if (!conditions.Evaluate(store, *system.where, where_ctx)) return;
    }

    if (resolver == nullptr) return;

    ops::ResolutionFrame frame;
    if (const modload::EventBinding* binding =
            modload::FindEventBinding(payload.hook.name);
        binding != nullptr) {
        BindEventVariables(*binding, payload, frame);
    }
    if (drawn_card.has_value()) {
        frame.BindSelector("@drawn_card", {*drawn_card});
    }
    if (draw_cause.has_value()) frame.BindFact("draw_cause", *draw_cause);
    if (system.when.has_value()) {
        // INFO: `$event` is declared always-bound; the Resolver binds it before
        //       walking a graph, so the guard frame must bind it too.
        frame.BindFact("event", context.event);
        RuleContext rule_context = BuildRuleContext(
            store, &registries, context, frame, *resolver, Deck().settings);
        const match::expr::EvalResult evaluated =
            match::expr::EvaluateCondition(*system.when, rule_context);
        if (const auto* error = std::get_if<match::expr::EvalError>(&evaluated)) {
            Logger::Warn("[MatchAssembly] rule when failed: ", error->code, ": ",
                         error->message);
            return;
        }
        const bool* matched =
            std::get_if<bool>(&std::get<match::expr::Value>(evaluated));
        if (matched == nullptr || !*matched) return;
    }
    const resolver::ResolveResult result =
        resolver->Resolve(system.graph, system.mod_id, context, frame);

    HookRun run;
    run.mod_id = system.mod_id;
    run.source_id = system.source_id;
    run.hook = system.hook;
    run.status = result.status;
    run.events = result.events;
    run.effects = result.effects;
    run.error = result.error;

    // INFO: Additive pause continuation captured for the engine.
    run.system_index = index;
    run.context = context;
    run.input_request = result.input_request;
    run.window = result.window;
    run.schedule = result.schedule;
    run.resume = result.resume;
    if (result.status != resolver::ResolveStatus::kComplete) {
        run.facts = frame.facts;
    }

    runs.push_back(std::move(run));
}

// --- MatchAssembler --------------------------------------------------------

AssemblyContentResult MatchAssembler::PrepareContent(
    const std::vector<modload::LoadedMod>& mods,
    const modload::DeckDef& deck) {
    auto fail = [](std::string check, std::string message) {
        AssemblyContentResult result;
        result.error = AssemblyError{std::move(check), std::move(message)};
        return result;
    };

    if (deck.mods.empty()) {
        return fail("assembly.no_mods", "deck declares no mods");
    }
    if (static_cast<uint32_t>(deck.mods.size()) > ecs::kMaxMods) {
        return fail("assembly.mod_count",
                    "active mod count " + std::to_string(deck.mods.size())
                        + " exceeds " + std::to_string(ecs::kMaxMods));
    }

    // INFO: freeze the mod list in the deck's declared order (priority).
    auto content = std::make_shared<AssemblyContent>();
    std::vector<const modload::LoadedMod*> active;
    active.reserve(deck.mods.size());
    std::set<std::string> seen_mods;
    for (const std::string& id : deck.mods) {
        if (!seen_mods.insert(id).second) {
            return fail("assembly.duplicate_mod",
                        "mod '" + id + "' listed more than once");
        }
        const modload::LoadedMod* found = FindLoadedMod(mods, id);
        if (found == nullptr) {
            return fail("assembly.unknown_mod", "loaded mod '" + id
                                                    + "' is not available");
        }
        active.push_back(found);
        content->mods.push_back(
            ecs::ModRef{found->manifest.id, found->manifest.version});
    }

    // INFO: per-mod kind table, sorted for a deterministic kind_index. The
    //       list covers every declared kind, deck-referenced or not.
    for (const modload::LoadedMod* mod : active) {
        std::vector<std::string> kinds;
        kinds.reserve(mod->cards.size());
        for (const modload::CardDef& card : mod->cards) {
            if (!modload::CardActive(card, deck.mods)) continue;
            kinds.push_back(card.kind_id);
        }
        std::sort(kinds.begin(), kinds.end());
        if (static_cast<uint32_t>(kinds.size()) > ecs::kMaxKindsPerMod) {
            return fail("assembly.kind_count",
                        "mod '" + mod->manifest.id + "' declares "
                            + std::to_string(kinds.size()) + " kinds, exceeds "
                            + std::to_string(ecs::kMaxKindsPerMod));
        }
        const uint32_t mod_index =
            static_cast<uint32_t>(content->kinds_by_mod.size());
        for (uint32_t ki = 0; ki < kinds.size(); ++ki) {
            content->kind_index[kinds[ki]] = KindIndex{mod_index, ki};
        }
        content->kinds_by_mod.push_back(std::move(kinds));
    }

    // INFO: Content-static facts for the lookup and the tag table.
    std::vector<modload::CardDef> active_cards;
    for (const modload::LoadedMod* mod : active) {
        for (const modload::CardDef& card : mod->cards) {
            if (!modload::CardActive(card, deck.mods)) continue;
            modload::PlayCardFacts facts;
            facts.color = card.face.color.value_or("");
            facts.value = card.face.label.value_or("");
            facts.tags = card.tags;
            content->card_facts[card.kind_id] = std::move(facts);
            content->numbered[card.kind_id] = IsNumbered(card);
            active_cards.push_back(card);
        }
    }

    // INFO: card-schema catalog data for the card-state ops. Only the active
    //       mods contribute, so an inactive mod's members never reach a match.
    for (const modload::LoadedMod* mod : active) {
        for (const cardschema::AttributeDef& attribute :
             mod->card_schema.attributes) {
            content->attribute_visibility[attribute.identifier] =
                attribute.visibility;
        }
        for (const cardschema::MemberDef& member : mod->card_schema.members) {
            content->member_attribute[member.identifier] = member.attribute;
            content->attribute_members[member.attribute].push_back(
                AttributeMember{member.identifier, member.identifier_alias,
                                cardschema::LocalNameOf(member.identifier)});
        }
        for (const cardschema::PropertyDef& property :
             mod->card_schema.properties) {
            if (property.scope == "card") {
                content->card_properties[property.identifier] = property;
            } else if (property.scope == "match"
                       && !property.member_attribute.empty()) {
                content->match_property_attributes[property.identifier] =
                    property.member_attribute;
            }
        }
        for (const modload::StatusDef& status : mod->statuses) {
            if (!status.status_id.empty()) {
                content->status_defs[status.status_id] = status;
            }
        }
    }
    for (const modload::CardDef& card : active_cards) {
        content->kind_slot_members[card.kind_id] = card.slot_members;
    }

    /* INFO: match-scoped property declarations from every active mod reach the
     *       rule schema as one table, so a rule in one mod can read a match
     *       property another active mod declares (`uni:active_color`). The
     *       hardcoded fallback row is gone: only loaded data declares it. */
    modload::ExprTypeMap match_properties;
    for (const modload::LoadedMod* mod : active) {
        for (const auto& [name, type] :
             modload::MatchPropertySchema(mod->card_schema)) {
            match_properties.insert_or_assign(name, type);
        }
    }

    // INFO: mutations are applied at assembly, not walk time.
    //       Collect them per target in the frozen mod-list order (priority).
    //       A v1 step mutation has an expression target, not a kind/rule id, so
    //       it is collected separately and filtered per rule by `$rule`.
    std::map<std::string, std::vector<const modload::MutationDef*>>
        mutations_by_target;
    for (const modload::LoadedMod* mod : active) {
        for (const modload::MutationDef& mutation : mod->mutations) {
            if (mutation.canonical) continue;
            mutations_by_target[mutation.target].push_back(&mutation);
        }
    }

    // INFO: classify targets. A target naming a card kind or a rule hook is a
    //       graph mutation and is compiled; one naming only a restriction entry
    //       is a WARN-no-op. Restriction entries are declared in
    //       card behaviors, rule hooks and mutation replacements (the same
    //       sources the validator scans); a kind/rule id always wins so a
    //       colliding target is never mis-filed as a restriction.
    std::set<std::string> kind_ids;
    std::set<std::string> rule_ids;
    std::set<std::string, std::less<>> declared_restrictions;
    for (const modload::LoadedMod* mod : active) {
        for (const modload::CardDef& card : mod->cards) {
            if (!modload::CardActive(card, deck.mods)) continue;
            kind_ids.insert(card.kind_id);
            for (const modload::BehaviorEntry& entry : card.behaviors) {
                CollectRestrictionEntryIds(entry.graph, declared_restrictions);
            }
        }
        for (const modload::RuleDef& rule : mod->rules) {
            rule_ids.insert(rule.rule_id);
            for (const modload::BehaviorEntry& entry : rule.hooks) {
                CollectRestrictionEntryIds(entry.graph, declared_restrictions);
            }
        }
        for (const modload::MutationDef& mutation : mod->mutations) {
            CollectRestrictionEntryIds(mutation.replacement,
                                       declared_restrictions);
        }
    }
    MutationCompileOptions compile_options;
    for (const std::string& entry : declared_restrictions) {
        if (kind_ids.count(entry) != 0) continue;
        if (rule_ids.count(entry) != 0) continue;
        compile_options.restriction_targets.insert(entry);
    }
    // INFO: a restriction-only target has no graph to compile, so the compiler
    //       never sees it; warn here so the mutation is not silently dropped.
    for (const modload::LoadedMod* mod : active) {
        for (const modload::MutationDef& mutation : mod->mutations) {
            if (compile_options.restriction_targets.count(mutation.target)
                == 0) {
                continue;
            }
            Logger::Warn("[MutationCompiler] mutation '", mutation.mutation_id,
                         "' targets restriction entry '", mutation.target,
                         "'; inert");
        }
    }

    /* INFO: v1 step mutations fold in load order: topological by `requires`,
     *       then by mod id. Each one is compiled per rule against that rule's
     *       schema, so its steps see the same variables and properties the
     *       target rule does. A target that is exactly a card id is rejected:
     *       a v1 target binds `$rule` and never selects a kind. */
    std::vector<const modload::MutationDef*> canonical_mutations;
    for (const modload::LoadedMod* mod : MutationFoldOrder(active)) {
        for (const modload::MutationDef& mutation : mod->mutations) {
            if (!mutation.canonical) continue;
            if (kind_ids.count(mutation.target) != 0) {
                Logger::Warn("[MutationCompiler] mutation '",
                             mutation.mutation_id, "' target '", mutation.target,
                             "' is a card id; mutation.target must bind $rule; "
                             "inert");
                continue;
            }
            canonical_mutations.push_back(&mutation);
        }
    }

    // INFO: The tag table is shared per mod set
    //       (`registries.content->card_tags`), never a process global, so
    //       concurrent matches with different content cannot clobber each
    //       other's `has_card_tag` / `draw_penalty` / `tag:` semantics.
    wiring::LoadCardTags(active_cards, content->card_tags);

    // INFO: the outcome-table registry is shared per mod set like `card_tags`.
    //       Flatten every active mod's tables so `roll_table` resolves them.
    {
        std::vector<modload::TableDef> active_tables;
        for (const modload::LoadedMod* mod : active) {
            for (const modload::TableDef& table : mod->tables) {
                active_tables.push_back(table);
            }
        }
        wiring::LoadTables(active_tables, content->tables);
    }

    // INFO: entity/presentation registries are shared per mod set like
    //       `tables`.
    //       Flatten every active mod's defs so the `defs` packet can publish
    //       them and the client entity runtime can resolve by def id.
    {
        std::vector<modload::EntityDef> active_entities;
        std::vector<modload::PresentationDef> active_presentations;
        std::vector<modload::EventDef> active_events;
        std::vector<modload::StreakDef> active_streaks;
        std::vector<modload::DerivedEventDef> active_derived;
        std::vector<modload::BindingDef> active_bindings;
        for (const modload::LoadedMod* mod : active) {
            for (const modload::EntityDef& entity : mod->entities) {
                active_entities.push_back(entity);
            }
            for (const modload::PresentationDef& presentation :
                 mod->presentations) {
                active_presentations.push_back(presentation);
            }
            for (const modload::EventDef& event : mod->events) {
                active_events.push_back(event);
            }
            for (const modload::StreakDef& streak : mod->streaks) {
                active_streaks.push_back(streak);
            }
            for (const modload::DerivedEventDef& derived :
                 mod->derived_events) {
                active_derived.push_back(derived);
            }
            for (const modload::BindingDef& binding : mod->bindings) {
                active_bindings.push_back(binding);
            }
        }
        wiring::LoadEntities(active_entities, content->entities);
        wiring::LoadPresentations(active_presentations,
                                  content->presentations);
        wiring::LoadEvents(active_events, content->events);
        wiring::LoadStreaks(active_streaks, content->streaks);
        wiring::LoadDerived(active_derived, content->derived);
        wiring::LoadBindings(active_bindings, content->bindings);
    }

    // INFO: freeze one component set per kind; assembly copies it onto every
    //       card entity, and the behavior graph JSON stays shared.
    for (const modload::CardDef& card : active_cards) {
        CardKindContent kind;
        kind.face = ToEcsFace(card.face);
        kind.behavior = ToEcsBehavior(card, mutations_by_target,
                                      compile_options);
        if (card.window.has_value()) {
            kind.window = ToEcsWindow(*card.window);
        }
        if (card.auto_trigger.has_value()) {
            kind.auto_trigger = ToEcsAutoTrigger(*card.auto_trigger);
        }
        content->kinds[card.kind_id] = std::move(kind);
    }

    // --- systems: rules then card behaviors, frozen order -------
    for (const modload::LoadedMod* mod : active) {
        uint32_t registration = 0;
        for (const modload::RuleDef& rule : mod->rules) {
            /* INFO: a rule's hooks all compile the same ordered mutation list,
             *       so a conflicting pair must be reported once for the rule,
             *       not once per hook. */
            std::shared_ptr<std::set<std::string>> reported_conflicts =
                std::make_shared<std::set<std::string>>();
            for (const modload::BehaviorEntry& entry : rule.hooks) {
                const std::optional<ecs::HookId> hook =
                    ResolveEntryHook(entry);
                if (!hook.has_value()) continue;
                ModSystem system;
                system.mod_id = mod->manifest.id;
                system.registration_index = registration++;
                system.hook = *hook;
                system.source_id = rule.rule_id;
                system.where = entry.where;
                system.when = entry.when;
                system.graph = entry.graph;
                const auto mutated = mutations_by_target.find(rule.rule_id);
                if (mutated != mutations_by_target.end()
                    || !canonical_mutations.empty()) {
                    /* INFO: compiled here so the Resolver walks the effective
                     *       graph; `call_original` never reaches it. A v1 step
                     *       mutation is filtered by `$rule`, so every rule gets
                     *       the same ordered list and only its own mutations
                     *       apply. */
                    MutationCompileOptions rule_options = compile_options;
                    rule_options.rule_id = rule.rule_id;
                    rule_options.rule_tags = rule.tags;
                    rule_options.file = rule.path;
                    rule_options.reported_conflicts = reported_conflicts;
                    std::string event_name;
                    std::string phase;
                    if (modload::ResolveHook(entry.hook, event_name, phase)) {
                        rule_options.step_schema = modload::RuleSchema(
                            event_name, modload::SettingsSchema(mod->manifest),
                            modload::CardPropertySchema(mod->card_schema),
                            modload::CardSlotSchema(mod->card_schema),
                            match_properties);
                    }
                    std::vector<const modload::MutationDef*> applicable;
                    if (mutated != mutations_by_target.end()) {
                        applicable = mutated->second;
                    }
                    applicable.insert(applicable.end(),
                                      canonical_mutations.begin(),
                                      canonical_mutations.end());
                    system.graph = CompileMutations(entry.graph, applicable,
                                                    rule_options);
                }
                content->systems.push_back(std::move(system));
            }
        }
        for (const modload::CardDef& card : mod->cards) {
            if (!modload::CardActive(card, deck.mods)) continue;
            for (const modload::BehaviorEntry& entry : card.behaviors) {
                const std::optional<ecs::HookId> hook =
                    ResolveEntryHook(entry);
                if (!hook.has_value()) continue;
                ModSystem system;
                system.mod_id = mod->manifest.id;
                system.registration_index = registration++;
                system.hook = *hook;
                system.source_id = card.kind_id;
                system.card_kind = card.kind_id;
                system.graph = entry.graph;
                if (const auto mutated = mutations_by_target.find(card.kind_id);
                    mutated != mutations_by_target.end()) {
                    // INFO: the subscribed card behavior graph is what the bus
                    //       walks; compile it exactly like the component above.
                    system.graph = CompileMutations(entry.graph, mutated->second,
                                                    compile_options);
                }
                content->systems.push_back(std::move(system));
            }
        }
    }

    return AssemblyContentResult{std::move(content), std::nullopt};
}

AssemblyResult MatchAssembler::Assemble(
    std::shared_ptr<const AssemblyContent> content,
    const modload::DeckDef& deck,
    const MatchAssemblyOptions& options) {
    auto fail = [](std::string check, std::string message) {
        AssemblyResult result;
        result.error = AssemblyError{std::move(check), std::move(message)};
        return result;
    };

    if (content == nullptr) {
        return fail("assembly.no_content", "no prepared content");
    }
    if (content->mods.size() != deck.mods.size()) {
        return fail("assembly.content_mismatch",
                    "prepared content has "
                        + std::to_string(content->mods.size())
                        + " mod(s), deck declares "
                        + std::to_string(deck.mods.size()));
    }
    for (std::size_t i = 0; i < deck.mods.size(); ++i) {
        if (content->mods[i].id == deck.mods[i]) continue;
        return fail("assembly.content_mismatch",
                    "prepared content mod '" + content->mods[i].id
                        + "' does not match deck mod '" + deck.mods[i] + "'");
    }
    if (options.players.empty()) {
        return fail("assembly.no_players", "no players seated");
    }
    if (options.starting_cards < 0) {
        return fail("assembly.starting_cards",
                    "starting_cards must be non-negative");
    }

    // INFO: validate the deck multiset against the frozen kind table and the
    //       per-kind instance bound.
    std::map<std::string, int> counts;
    for (const std::pair<std::string, int>& entry : deck.cards) {
        if (entry.second < 0) {
            return fail("assembly.copy_count",
                        "negative count for kind '" + entry.first + "'");
        }
        if (static_cast<uint32_t>(entry.second)
            > ecs::kMaxInstancesPerKind) {
            return fail("assembly.copy_count",
                        "kind '" + entry.first + "' count "
                            + std::to_string(entry.second) + " exceeds "
                            + std::to_string(ecs::kMaxInstancesPerKind));
        }
        if (content->kind_index.find(entry.first)
            == content->kind_index.end()) {
            return fail("assembly.unknown_kind",
                        "kind '" + entry.first
                            + "' is not in the active mod set");
        }
        counts[entry.first] = entry.second;
    }

    auto assembly = std::make_unique<MatchAssembly>();
    assembly->registries.content = std::move(content);
    const AssemblyContent& frozen = *assembly->registries.content;

    // INFO: retain the deck identity + settings so the view layer can build
    //       `match_start` and `match_ended` without the caller re-supplying them
    //       (resolves the former match_instance.cpp TODO).
    assembly->deck.deck_id = deck.deck_id;
    assembly->deck.name = deck.name;
    assembly->deck.settings = deck.settings;

    ecs::EntityStore& store = assembly->store;
    MatchRegistries& reg = assembly->registries;

    // --- players (seat order; seat 0 takes the first turn) -----------------
    for (std::size_t i = 0; i < options.players.size(); ++i) {
        const MatchPlayerSpec& spec = options.players[i];
        const ecs::Entity entity = store.Create();
        ecs::PlayerInfo info;
        info.username = spec.username;
        info.seat = static_cast<uint32_t>(i);
        info.connected = spec.connected;
        info.is_bot = spec.is_bot;
        info.ready = spec.ready;
        info.loadout = spec.loadout;
        store.Add(entity, std::move(info));
        store.Add(entity, ecs::Hand{});
        ecs::TurnState turn;
        turn.is_current = (i == 0);
        store.Add(entity, turn);
        reg.players.push_back(entity);
    }

    // --- piles -------------------------------------------------------------
    reg.draw_pile = store.Create();
    ecs::PileContents draw_contents;
    draw_contents.kind = ecs::PileKind::kDraw;
    store.Add(reg.draw_pile, std::move(draw_contents));

    reg.discard_pile = store.Create();
    ecs::PileContents discard_contents;
    discard_contents.kind = ecs::PileKind::kDiscard;
    store.Add(reg.discard_pile, std::move(discard_contents));

    // --- match entity ------------------------------------------------------
    reg.match = store.Create();
    ecs::MatchMeta meta;
    meta.mods = frozen.mods;
    meta.direction = ecs::Direction::kForward;
    meta.round = 0;
    // INFO: fixed once from the seated count; later leavers or bot takeovers
    //       never move it.
    const uint32_t seats = static_cast<uint32_t>(options.players.size());
    meta.race_target = seats < 2 ? 0u
                                 : std::min(options.race_target, seats - 1u);
    store.Add(reg.match, std::move(meta));
    store.Add(reg.match, ecs::Placements{});
    ecs::RngState rng_state;
    store.Add(reg.match, rng_state);
    store.Add(reg.match, ecs::PlayRestriction{});
    store.Add(reg.match, ecs::ActiveTypeReq{});
    store.Add(reg.match, ecs::PendingSchedule{});

    // --- cards (kind-sorted, per-kind instance counter) --------------------
    for (uint32_t mi = 0; mi < frozen.kinds_by_mod.size(); ++mi) {
        for (uint32_t ki = 0; ki < frozen.kinds_by_mod[mi].size(); ++ki) {
            const std::string& kind_id = frozen.kinds_by_mod[mi][ki];
            const auto count_it = counts.find(kind_id);
            const int count = count_it == counts.end() ? 0 : count_it->second;
            const auto kind_it = frozen.kinds.find(kind_id);
            for (int instance = 0; instance < count; ++instance) {
                const std::optional<ecs::CompactCardV2> compact =
                    ecs::MakeCompactCard(mi, ki,
                                         static_cast<uint32_t>(instance));
                if (!compact.has_value()) {
                    return fail("assembly.index_overflow",
                                "compact card index out of range for '"
                                    + kind_id + "'");
                }
                const ecs::Entity entity = store.Create();
                ecs::CardIdentity identity;
                identity.mod_index = mi;
                identity.kind_index = ki;
                identity.kind_id = kind_id;
                store.Add(entity, std::move(identity));

                ecs::InZone zone;
                zone.zone = ecs::ZoneRef{ecs::ZoneKind::kDrawPile,
                                         ecs::Entity{}};
                zone.ordinal = static_cast<uint32_t>(reg.cards.size());
                store.Add(entity, zone);

                if (kind_it != frozen.kinds.end()) {
                    store.Add(entity, kind_it->second.face);
                    store.Add(entity, kind_it->second.behavior);
                    if (kind_it->second.window.has_value()) {
                        store.Add(entity, *kind_it->second.window);
                    }
                    if (kind_it->second.auto_trigger.has_value()) {
                        store.Add(entity, *kind_it->second.auto_trigger);
                    }
                }

                reg.AddCard(entity, *compact);
                reg.cards.push_back(entity);

                ecs::PileContents* draw = store.Get<ecs::PileContents>(
                    reg.draw_pile);
                if (draw != nullptr) draw->cards.push_back(entity);
            }
        }
    }

    // --- seed, shuffle, deal, open discard
    const std::optional<uint64_t> seed =
        ::match::InitializeRngSeed(store, reg.match, options.seed);
    if (seed.has_value()) {
        ecs::RngState* state = store.Get<ecs::RngState>(reg.match);
        if (state != nullptr) {
            match::Rng rng(*state);
            ShufflePile(store, reg.draw_pile, rng);
        }
    }
    for (ecs::Entity player : reg.players) {
        DealCards(store, reg.draw_pile, player, options.starting_cards);
    }
    const std::string starter =
        OpenDiscard(store, reg.draw_pile, reg.discard_pile, frozen.numbered);
    if (!starter.empty()) {
        const auto facts = frozen.card_facts.find(starter);
        if (facts != frozen.card_facts.end()) {
            if (ecs::ActiveTypeReq* req =
                    store.Get<ecs::ActiveTypeReq>(reg.match);
                req != nullptr) {
                req->type = facts->second.color;
            }
        }
    }

    // --- the validator matcher and the op layer tag table
    // ------------------------------------
    const auto* facts = &frozen.card_facts;
    assembly->play_matcher = std::make_unique<modload::PlayConditionMatcher>(
        [facts](const std::string& kind_id,
                modload::PlayCardFacts& out) {
            const auto it = facts->find(kind_id);
            if (it == facts->end()) return false;
            out = it->second;
            return true;
        });

    // --- bus wiring, resolver, match_start (installs restrictions) ---------
    std::vector<std::string> mod_order;
    mod_order.reserve(frozen.mods.size());
    for (const ecs::ModRef& mod : frozen.mods) mod_order.push_back(mod.id);
    assembly->bus.SetModOrder(mod_order);

    ops::RegisterDefaultOps(assembly->runtime);
    wiring::InstallDefaultConditions(assembly->conditions);
    // INFO: A rule expression reads the deck's settings bag as
    //       `@settings.<key>`, so the resolver is constructed with the same
    //       bag the assembly retains for the wire `match_start`.
    assembly->resolver = std::make_unique<resolver::Resolver>(
        assembly->store, assembly->runtime, assembly->bus, assembly->budget,
        assembly->conditions, deck.settings, resolver::ResolverConfig::FromEnv());
    // INFO: The assembly hands its frozen card index map to the
    //       resolver, which attaches it to every op context so card-prompt
    //       ops emit wire `CompactCardV2.bits`.
    assembly->resolver->SetRegistries(&assembly->registries);

    assembly->systems = frozen.systems;
    for (std::size_t i = 0; i < assembly->systems.size(); ++i) {
        MatchAssembly* self = assembly.get();
        assembly->bus.Subscribe(
            assembly->systems[i].mod_id,
            assembly->systems[i].registration_index,
            assembly->systems[i].hook,
            [self, i](ecs::HookPayload& payload) {
                self->RunSystem(i, payload);
            });
    }

    // INFO: `match_start` fires once assembly is done. Dispatching it
    //       here is what installs the uni restriction entries shipped as
    //       `after:match_start` data; the engine does not re-dispatch it.
    const json settings = deck.settings;
    ecs::HookPayload before;
    before.hook = ecs::HookId{"match_start", ecs::HookPhase::kBefore};
    before.data = json{{"settings", settings}};
    assembly->bus.DispatchBefore(before.hook, before);
    ecs::HookPayload after;
    after.hook = ecs::HookId{"match_start", ecs::HookPhase::kAfter};
    after.data = before.data;
    assembly->bus.DispatchAfter(after.hook, after);

    // INFO: mirror the assembly-time budget into the match entity so the
    //       snapshot agrees with the resolver's ledger.
    if (ecs::MatchMeta* meta = store.Get<ecs::MatchMeta>(reg.match);
        meta != nullptr) {
        meta->budgets = assembly->budget;
    }

    AssemblyResult result;
    result.assembly = std::move(assembly);
    return result;
}

AssemblyResult MatchAssembler::Assemble(
    const std::vector<modload::LoadedMod>& mods,
    const modload::DeckDef& deck,
    const MatchAssemblyOptions& options) {
    AssemblyContentResult prepared = PrepareContent(mods, deck);
    if (!prepared.ok()) {
        AssemblyResult result;
        result.error = std::move(prepared.error);
        return result;
    }
    return Assemble(std::move(prepared.content), deck, options);
}

}  // namespace match::engine
