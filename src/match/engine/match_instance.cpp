#include "match/engine/match_instance.hpp"

#include "match/engine/rule_context.hpp"
#include "match/engine/window_options.hpp"
#include "match/expr/evaluator.hpp"
#include "match/modload/play_conditions.hpp"
#include "match/modload/restriction.hpp"
#include "match/ops/op_helpers.hpp"
#include "match/rng.hpp"
#include "match/status.hpp"
#include "match/view/event_audience.hpp"
#include "match/view/streak_view.hpp"

#include <logger.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

/**
 * @file match_instance.cpp
 * @brief Engine `MatchInstance` implementation.
 *
 * The engine implemented the engine default play / draw / turn advance / win
 * directly. The engine wraps every step in the EventBus hook dispatch,
 * drains the played card's behavior graphs through the Resolver (op events
 * into the ordered per-match log, `kNeedsInput` pauses resumed by
 * `SubmitInput`), bridges op events to their observation hooks and runs the
 *  must-apply auto cards. Windows and the full prompt UX stay the engine.
 */

namespace match::engine {
namespace {

using nlohmann::json;

/** @brief Entity handle as a JSON object. */
json EntityJson(ecs::Entity entity) {
    return json{{"index", entity.index}, {"generation", entity.generation}};
}

/** @brief A `ZoneRef` as the zone descriptor. */
json ZoneJson(const ecs::ZoneRef& zone) {
    json out = json::object();
    switch (zone.kind) {
        case ecs::ZoneKind::kHand:
            out["kind"] = "hand";
            out["owner"] = EntityJson(zone.owner);
            break;
        case ecs::ZoneKind::kDrawPile:
            out["kind"] = "draw_pile";
            break;
        case ecs::ZoneKind::kDiscardPile:
            out["kind"] = "discard_pile";
            break;
        case ecs::ZoneKind::kLimbo:
            out["kind"] = "limbo";
            break;
    }
    return out;
}

/** @brief Username of a player entity, or empty when not a live player. */
std::string PlayerUsername(const ecs::EntityStore& store,
                           ecs::Entity player) {
    const ecs::PlayerInfo* info = store.Get<ecs::PlayerInfo>(player);
    return info == nullptr ? std::string() : info->username;
}

/** @brief An optional entity as `{index, generation}` or JSON null. */
json EntityOrNull(const std::optional<ecs::Entity>& entity) {
    return entity.has_value() ? EntityJson(*entity) : json(nullptr);
}

/** @brief Parse a `{index, generation}` entity handle from JSON. */
std::optional<ecs::Entity> EntityFromJson(const json& value) {
    if (value.is_number_unsigned()) {
        ecs::Entity entity;
        entity.index = value.get<uint32_t>();
        return entity;
    }
    if (!value.is_object()) return std::nullopt;
    const auto index = value.find("index");
    if (index == value.end() || !index->is_number_unsigned()) {
        return std::nullopt;
    }
    ecs::Entity entity;
    entity.index = index->get<uint32_t>();
    const auto generation = value.find("generation");
    if (generation != value.end() && generation->is_number_unsigned()) {
        entity.generation = generation->get<uint32_t>();
    }
    return entity;
}

/** @brief Read an optional entity field from a schedule envelope. */
std::optional<ecs::Entity> EnvelopeEntity(const json& envelope,
                                          const char* key) {
    const auto it = envelope.find(key);
    if (it == envelope.end()) return std::nullopt;
    return EntityFromJson(*it);
}

/** @brief Read the optional `cause_event` field from a schedule envelope. */
std::optional<int64_t> EnvelopeCause(const json& envelope) {
    const auto it = envelope.find("cause_event");
    if (it == envelope.end() || !it->is_number_integer()) return std::nullopt;
    return it->get<int64_t>();
}

/**
 * @brief Set the match's causal frame for one entry point.
 *
 * The previous frame returns when the scope ends, so a nested entry point
 * (a forced play inside a window route) restores its caller's frame.
 */
class CausalScope {
public:
    CausalScope(ops::CausalFrame& slot, std::optional<ecs::Entity> actor,
                std::string_view cause)
        : slot_(slot), saved_(slot) {
        slot_.actor = actor;
        slot_.cause = std::string(cause);
        slot_.cause_event.reset();
    }
    CausalScope(const CausalScope&) = delete;
    CausalScope& operator=(const CausalScope&) = delete;
    ~CausalScope() { slot_ = std::move(saved_); }

private:
    ops::CausalFrame& slot_;
    ops::CausalFrame saved_;
};

/**
 * @brief Set only the causal frame's `cause_event` for one resumed graph.
 *
 * A resume that starts from a pause a play chain parked (a window route, an
 * armed schedule) must run inside that chain, so the graph's events and any
 * prompt it parks name the play that started it. The previous value returns
 * when the scope ends, so the enclosing entry point keeps its own cause.
 */
class ResumeCauseScope {
public:
    ResumeCauseScope(ops::CausalFrame& slot, std::optional<int64_t> cause)
        : slot_(slot), saved_(slot.cause_event) {
        slot_.cause_event = cause;
    }
    ResumeCauseScope(const ResumeCauseScope&) = delete;
    ResumeCauseScope& operator=(const ResumeCauseScope&) = delete;
    ~ResumeCauseScope() { slot_.cause_event = std::move(saved_); }

private:
    ops::CausalFrame& slot_;
    std::optional<int64_t> saved_;
};

}  // namespace

// --- construction / start --------------------------------------------------

MatchInstance::MatchInstance(std::unique_ptr<MatchAssembly> assembly)
    : MatchInstance(std::move(assembly), match::WindowConfig::FromEnv(),
                    match::DefaultNowMs()) {}

MatchInstance::MatchInstance(std::unique_ptr<MatchAssembly> assembly,
                             match::NowMs clock)
    : MatchInstance(std::move(assembly), match::WindowConfig::FromEnv(),
                    std::move(clock)) {}

MatchInstance::MatchInstance(std::unique_ptr<MatchAssembly> assembly,
                             match::WindowConfig window_config,
                             match::NowMs clock)
    : assembly_(std::move(assembly)),
      scheduler_(clock),
      timers_(window_config, std::move(clock)) {
    if (assembly_ == nullptr) {
        // ERROR: a null assembly cannot run; treat it as a finished match so
        //        every input is refused rather than dereferencing null.
        finished_ = true;
        return;
    }
    if (assembly_->resolver != nullptr) {
        assembly_->resolver->SetCausalSource(&causal_frame_);
    }
    streaks_.SetDefinitions(assembly_->registries.content->streaks);
    derived_.SetDefinitions(assembly_->registries.content->derived);
    Start();
}

void MatchInstance::Start() {
    if (started_ || assembly_ == nullptr) return;
    started_ = true;

    ecs::EntityStore& store = assembly_->store;
    MatchRegistries& registries = assembly_->registries;

    // INFO: assembly seats player 0 as current; re-assert it only when no
    //       current player survived, so Start is safe to call twice.
    if (!CurrentPlayer().has_value() && !registries.players.empty()) {
        if (ecs::TurnState* turn =
                store.Get<ecs::TurnState>(registries.players.front())) {
            turn->is_current = true;
        }
    }

    const std::optional<ecs::Entity> current = CurrentPlayer();
    if (!current.has_value()) return;

    // INFO: round 0 opens at match start; `match_start` itself was dispatched
    //       by assembly and must not be re-fired.
    json round = json{{"round", 0}};
    Before("round_start", round);
    After("round_start", round);

    json turn = json{{"player", EntityJson(*current)}};
    Before("turn_start", turn);
    After("turn_start", turn);
}

bool MatchInstance::ArmCurrentTurnDeadline(int64_t duration_ms) {
    if (!started_ || finished_ || assembly_ == nullptr) return false;
    const std::optional<ecs::Entity> current = CurrentPlayer();
    if (!current.has_value()) return false;

    ecs::EntityStore& store = assembly_->store;
    ecs::TurnState* turn = store.Get<ecs::TurnState>(*current);
    if (turn == nullptr) {
        turn = store.Add<ecs::TurnState>(*current, ecs::TurnState{});
        if (turn == nullptr) return false;
    }
    return timers_.Turn().Arm(*turn, duration_ms);
}

void MatchInstance::SyncClocks(int64_t duration_ms) {
    if (!started_ || finished_ || assembly_ == nullptr) return;
    clock_duration_ms_ = duration_ms;
    const std::optional<ecs::Entity> current = CurrentPlayer();
    if (!current.has_value()) return;

    ecs::EntityStore& store = assembly_->store;
    ecs::TurnState* turn = store.Get<ecs::TurnState>(*current);
    if (turn == nullptr) {
        turn = store.Add<ecs::TurnState>(*current, ecs::TurnState{});
        if (turn == nullptr) return;
    }

    match::TurnTimer& clock = timers_.Turn();
    const bool new_owner =
        !turn_clock_owner_.has_value() || !(*turn_clock_owner_ == *current);
    const bool unarmed = turn->turn_deadline_ms == 0 && !clock.Suspended();
    if (new_owner || unarmed) {
        clock.Reset();
        clock.Arm(*turn, duration_ms);
        turn_clock_owner_ = *current;
    }

    const bool paused = !pending_inputs_.empty() || WindowOpen();
    if (paused && !clock.Suspended()) {
        clock.Suspend(*turn);
    } else if (!paused && clock.Suspended()) {
        clock.Resume(*turn);
    }

    if (!pending_inputs_.empty() && pending_inputs_.front().deadline_ms == 0) {
        pending_inputs_.front().deadline_ms = clock.Now() + duration_ms;
        pending_inputs_.front().duration_ms = duration_ms;
    }
}

int64_t MatchInstance::CurrentTurnDeadlineMs() const {
    if (!started_ || assembly_ == nullptr) return 0;
    const std::optional<ecs::Entity> current = CurrentPlayer();
    if (!current.has_value()) return 0;
    const ecs::TurnState* turn =
        assembly_->store.Get<ecs::TurnState>(*current);
    return turn == nullptr ? 0 : turn->turn_deadline_ms;
}

// --- input flow ------------------------------------------------------------

bool MatchInstance::PlayCard(const std::string& username, ecs::Entity card) {
    if (!started_ || finished_ || assembly_ == nullptr) return false;
    // INFO: while a window is open, a play attempt is a window response; a
    //       pending op input takes precedence and refuses ordinary plays.
    if (!pending_inputs_.empty()) return false;
    if (pending_window_.has_value()) return RespondWindow(username, card);

    ecs::EntityStore& store = assembly_->store;
    MatchRegistries& registries = assembly_->registries;

    const std::optional<ecs::Entity> player = FindPlayer(username);
    if (!player.has_value()) return false;
    const CausalScope causal_scope(causal_frame_, player, ops::kCausePlay);

    // INFO:  - while a playable voluntary draw holds the turn, only the
    //       holder may act and only by playing the held card. Clearing the
    //       state before the play pipeline runs lets a wild open its
    //       colour prompt (a pending prompt refuses further plays).
    if (awaiting_play_drawn_.has_value()) {
        if (!(awaiting_play_drawn_->player == *player)) return false;
        if (!(awaiting_play_drawn_->card == card)) return false;
        awaiting_play_drawn_.reset();
    }

    if (!store.IsAlive(card) || !store.Has<ecs::CardIdentity>(card)) {
        return false;
    }

    const ecs::Hand* hand = store.Get<ecs::Hand>(*player);
    if (hand == nullptr) return false;

    int hand_index = -1;
    for (std::size_t i = 0; i < hand->cards.size(); ++i) {
        if (hand->cards[i] == card) {
            hand_index = static_cast<int>(i);
            break;
        }
    }

    const std::optional<ecs::Entity> current = CurrentPlayer();
    const bool in_turn = current.has_value() && (*current == *player);

    // -- restriction pipeline over true engine state -------------
    const modload::PlayAttempt attempt =
        BuildPlayAttempt(*player, card, in_turn);
    const modload::PlayDecision decision = CheckPlayRestrictions(attempt);
    if (!decision.allowed) {
        Emit("play_rejected",
             json{{"player", username}, {"reason_id", decision.reason_id}});
        return false;
    }
    if (hand_index < 0) {
        // INFO: the pipeline allowed but the card is not in the actor's hand;
        //       only reachable once `must_own_card` is removed. Refuse rather
        //       than move a card the player does not hold.
        return false;
    }

    // --: before:play -> engine default -> after:play -------------
    const std::string kind_id = attempt.card_kind;
    const json from_zone =
        ZoneJson(ecs::ZoneRef{ecs::ZoneKind::kHand, *player});
    const json to_zone =
        ZoneJson(ecs::ZoneRef{ecs::ZoneKind::kDiscardPile, ecs::Entity{}});

    json play_data = json{{"card", EntityJson(card)},
                          {"player", EntityJson(*player)},
                          {"from", from_zone}};

    // INFO: a `before:play` veto cancels the engine default entirely; the
    //       mod graph owns the outcome, so neither the move nor `after:play`
    //       runs (which would otherwise re-run the card's behavior).
    if (Before("play", play_data)) return true;

    json zone_data = json{{"card", EntityJson(card)},
                          {"from", from_zone},
                          {"to", to_zone}};
    Before("card_left_zone", zone_data);
    Before("card_entered_zone", zone_data);
    ops::MoveCardToZone(store, card,
                        ecs::ZoneRef{ecs::ZoneKind::kDiscardPile,
                                     ecs::Entity{}});
    After("card_left_zone", zone_data);
    After("card_entered_zone", zone_data);

    Emit("card_left_zone", json{{"card", EntityJson(card)},
                                {"from", from_zone},
                                {"to", to_zone}});
    Emit("card_entered_zone", json{{"card", EntityJson(card)},
                                   {"from", from_zone},
                                   {"to", to_zone}});
    Emit("card_played", json{{"player", username},
                             {"card", EntityJson(card)},
                             {"kind", kind_id},
                             {"from_ordinal", hand_index}});

    last_play_ = LastPlay{*player, card, static_cast<uint32_t>(hand_index)};

    // INFO: a wild carries no colour of its own until its prompt answers.
    //       Adopting its placeholder white would show a colour no card can
    //       match; the previous colour stands until the answer.
    if (!ops::CardHasTag(&assembly_->registries, kind_id, "wild")) {
        AdoptPlayedColor(card, kind_id);
    }

    // INFO: `after:play` is the resolver drain point for the played card's
    //       behavior graph. A pause stops the flow for SubmitInput.
    After("play", play_data);

    // INFO: `cards_played` legs advance on every `after:play`.
    ExecuteScheduled(scheduler_.OnCardPlayed(store, registries.match));

    if (Paused()) {
        MarkSettleOnPause(*player);
        return true;
    }

    // INFO: Must-apply auto cards fire before a window would open.
    RunMustApply("play");
    if (Paused()) {
        MarkSettleOnPause(*player);
        return true;
    }

    SettleAfterPlay(*player);
    return true;
}

bool MatchInstance::DrawCard(const std::string& username) {
    if (!started_ || finished_ || assembly_ == nullptr) return false;
    if (Paused()) return false;

    ecs::EntityStore& store = assembly_->store;
    MatchRegistries& registries = assembly_->registries;

    const std::optional<ecs::Entity> player = FindPlayer(username);
    if (!player.has_value()) return false;
    const std::optional<ecs::Entity> current = CurrentPlayer();
    if (!current.has_value() || !(*current == *player)) return false;
    const CausalScope causal_scope(causal_frame_, player, ops::kCauseDraw);

    // INFO:  - a held playable draw owns the turn until it is played, kept
    //       or the turn clock expires; the holder cannot draw again.
    if (awaiting_play_drawn_.has_value()) return false;

    // --- draw_attempt: a before-veto skips this draw ----------------------
    json attempt = json{{"player", EntityJson(*player)},
                        {"source", "draw_pile"},
                        {"cause", "action"}};
    const bool skip = Before("draw_attempt", attempt);
    After("draw_attempt", attempt);
    if (skip || Paused()) {
        if (!Paused()) AdvanceTurn();
        return true;
    }

    const ecs::PileContents* draw =
        store.Get<ecs::PileContents>(registries.draw_pile);
    if (draw == nullptr) return false;
    if (draw->cards.empty() && !ReshuffleDiscardIntoDraw()) return false;

    std::optional<ecs::Entity> card =
        ops::DrawTop(store, registries.draw_pile);
    if (!card.has_value()) {
        if (!ReshuffleDiscardIntoDraw()) return false;
        card = ops::DrawTop(store, registries.draw_pile);
        if (!card.has_value()) return false;
    }

    // --- draw: the before-veto is an undo, so it fires before the move ----
    json draw_data = json{{"card", EntityJson(*card)},
                          {"player", EntityJson(*player)},
                          {"cause", "action"}};
    const bool undo = Before("draw", draw_data);
    if (undo) {
        ops::MoveCardToZone(store, *card,
                            ecs::ZoneRef{ecs::ZoneKind::kDrawPile,
                                         ecs::Entity{}});
        After("draw", draw_data);
        if (!Paused()) AdvanceTurn();
        return true;
    }
    if (!ops::MoveCardToZone(
            store, *card,
            ecs::ZoneRef{ecs::ZoneKind::kHand, *player})) {
        return false;
    }
    // INFO: the event of this draw goes out before the `after:draw` hooks run:
    //       the card left the pile first, so every client sees the draws in the
    //       order they happened (progressive's extra draws follow it). `held`
    //       is settled below, once the hooks have run.
    const std::size_t events_before_hooks = events_.size();
    Emit("cards_drawn", json{{"player", username},
                             {"count", 1},
                             {"source", "draw_pile"},
                             {"held", false},
                             {"hand_size_after", ops::HandSizeOf(store, *player)},
                             {"from_debt", false},
                             {"cards", json::array({EntityJson(*card)})}});
    After("draw", draw_data);

    // INFO: a playable voluntary draw is held for a play/keep choice. A mod
    //       that keeps drawing (progressive) hands the choice to the card it
    //       stopped on, so the held card is the last one drawn for the player.
    //       `held` is flagged on the public event of that card, so every
    //       client can park it for the choice even when a bot resolves it
    //       within the same step.
    const ecs::Entity held_candidate =
        LastCardDrawnSince(events_before_hooks, *player).value_or(*card);
    const bool holds_turn =
        !Paused() && DrawnCardPlayable(*player, held_candidate);

    // INFO: An `after:draw` graph may request a forced play of the
    //       drawn card (legacy force_play); route it through the normal play
    //       pipeline instead of passing the turn.
    if (!Paused() && ExecuteForcedPlays()) return true;
    // INFO:  - a draw that paused the flow (input/window) is resolved by its
    //       own continuation, not here.
    if (Paused()) return true;
    // INFO:  - a playable voluntary draw holds the turn: the player chooses to
    //       play it or keep it, or the turn clock expires.
    if (holds_turn) {
        MarkHeldDraw(held_candidate);
        awaiting_play_drawn_ = PendingPlayDrawn{*player, held_candidate};
        return true;
    }
    AdvanceTurn();
    return true;
}

void MatchInstance::EmitDrawnCardKept(const PendingPlayDrawn& pending) {
    Emit("drawn_card_kept",
         json{{"player", PlayerUsername(assembly_->store, pending.player)},
              {"card", EntityJson(pending.card)}});
}

void MatchInstance::MarkHeldDraw(ecs::Entity card) {
    const json wanted = EntityJson(card);
    for (auto event = events_.rbegin(); event != events_.rend(); ++event) {
        if ((*event).value("type", std::string()) != "cards_drawn") continue;
        json& payload = (*event)["payload"];
        if (!payload.is_object() || !payload.contains("cards")
            || !payload["cards"].is_array()) {
            continue;
        }
        for (const json& drawn : payload["cards"]) {
            if (drawn == wanted) {
                payload["held"] = true;
                return;
            }
        }
    }
}

std::optional<ecs::Entity> MatchInstance::LastCardDrawnSince(
    std::size_t first_event, ecs::Entity player) const {
    const std::string username = PlayerUsername(assembly_->store, player);
    std::optional<ecs::Entity> last;
    for (std::size_t i = first_event; i < events_.size(); ++i) {
        const json& event = events_[i];
        if (event.value("type", std::string()) != "cards_drawn") continue;
        const json payload =
            event.contains("payload") && event["payload"].is_object()
                ? event["payload"]
                : json::object();
        const json& who = payload.contains("player") ? payload["player"] : json();
        if (EntityFromJson(who) != std::optional<ecs::Entity>(player)) {
            continue;
        }
        if (!payload.contains("cards") || !payload["cards"].is_array()
            || payload["cards"].empty()) {
            continue;
        }
        const std::optional<ecs::Entity> card =
            EntityFromJson(payload["cards"].back());
        if (card.has_value() && assembly_->store.IsAlive(*card)) last = card;
    }
    return last;
}

bool MatchInstance::KeepDrawn(const std::string& username) {
    if (!started_ || finished_ || assembly_ == nullptr) return false;
    if (!awaiting_play_drawn_.has_value()) return false;

    const std::optional<ecs::Entity> player = FindPlayer(username);
    if (!player.has_value() || !(awaiting_play_drawn_->player == *player)) {
        return false;
    }

    const CausalScope causal_scope(causal_frame_, player,
                                   ops::kCauseKeepDrawn);
    EmitDrawnCardKept(*awaiting_play_drawn_);
    awaiting_play_drawn_.reset();
    AdvanceTurn();
    return true;
}

bool MatchInstance::SubmitInput(const std::string& username,
                                const nlohmann::json& value) {
    if (!started_ || finished_ || assembly_ == nullptr) return false;
    if (pending_inputs_.empty()) return false;
    const CausalScope causal_scope(causal_frame_, FindPlayer(username),
                                   ops::kCausePromptAnswer);

    // INFO: Defence in depth - a card prompt must be answered with a
    //       `CompactCardV2.bits` integer that maps to a live card. Validate it
    //       BEFORE extracting the pause so a malformed answer leaves the parked
    //       prompt untouched and still answerable with a valid integer; an
    //       overridden prompt schema can never soft-lock the chooser.

    //       S-4: the answer must ALSO be one of the bits the prompt offered.
    //       Mapping against the whole frozen index map is not enough - a player
    //       could name an opponent's card, a discard card or a face-down card
    //       and have the consuming mod graph move/destroy/reveal it, defeating
    //       the revealed-subset/visibility model. The offered set is parked in
    //       the prompt payload's `options`.
    std::optional<ecs::Entity> prompt_card;
    if (pending_inputs_.front().kind == "choose_card") {
        if (!value.is_number_integer()) return false;
        const int64_t raw = value.get<int64_t>();
        if (raw < 0 || raw > 0xFFFFFFFFLL) return false;
        ecs::CompactCardV2 id;
        id.bits = static_cast<uint32_t>(raw);
        prompt_card = assembly_->registries.CardEntity(id);
        if (!prompt_card.has_value()) return false;
        if (!OfferedChoice(raw)) return false;
    }

    // INFO: `@choose_player` sugar defence in depth - the answer is a
    //       username and must name a live seat, so a spoofed or stale answer
    //       can never bind a phantom player into a graph's selector.
    if (pending_inputs_.front().kind == "choose_player") {
        if (!value.is_string()) return false;
        bool known = false;
        for (ecs::Entity entity :
             assembly_->store.EntitiesWith<ecs::PlayerInfo>()) {
            const ecs::PlayerInfo* info =
                assembly_->store.Get<ecs::PlayerInfo>(entity);
            if (info != nullptr
                && info->username == value.get<std::string>()) {
                // INFO: a race finisher left the table, it cannot be chosen.
                known = !ops::FinishedRace(assembly_->store, entity);
                break;
            }
        }
        if (!known) return false;
    }

    InputPause pending = std::move(pending_inputs_.front());
    pending_inputs_.pop_front();

    // INFO: when the op asked a specific player, only that player may answer.
    if (pending.has_target) {
        const ecs::PlayerInfo* info =
            assembly_->store.Get<ecs::PlayerInfo>(pending.target);
        if (info != nullptr && !info->username.empty()
            && info->username != username) {
            pending_inputs_.push_front(std::move(pending));
            return false;
        }
    }

    if (pending.system_index >= assembly_->systems.size()) {
        // INFO: an auto-trigger graph pause has no subscribed system to
        //       resume from here; the engine owns the window/prompt
        //       continuation.
        return false;
    }
    const modload::BehaviorGraph& graph =
        assembly_->systems[pending.system_index].graph;

    // INFO: The wire speaks `CompactCardV2.bits`; map the validated
    //       answer back to its entity handle before the graph's `from_prompt`
    //       binding consumes it. The `kind` rides along so the answer is a
    //       decodable rule-context fact, not a bare `{index, generation}`.
    json answer = value;
    if (prompt_card.has_value()) {
        answer = ops::EntityFactJson(*prompt_card, "card");
    }

    ops::ResolutionFrame frame = pending.frame;
    frame.causal.cause_event = pending.cause_event;
    const resolver::ResolveResult result = assembly_->resolver->ResumeInput(
        graph, pending.mod_id, pending.context, frame, pending.pause,
        std::move(answer));

    AppendResult(result, pending.system_index, pending.mod_id,
                 pending.context, frame, pending.settle_play,
                 pending.actor);
    return true;
}

// --- tick / round boundary -------------------------------------------------

void MatchInstance::Tick() {
    if (!started_ || finished_ || assembly_ == nullptr) return;

    ecs::EntityStore& store = assembly_->store;
    MatchRegistries& registries = assembly_->registries;

    // INFO: a round is one cycle of the seats still at the table, so race
    //       finishers stop counting toward it.
    const std::size_t seat_count = ops::ActivePlayersBySeat(store).size();
    if (seat_count == 0) return;
    ecs::MatchMeta* meta = store.Get<ecs::MatchMeta>(registries.match);
    if (meta == nullptr) return;

    if (turns_elapsed_ >= seat_count) {
        turns_elapsed_ -= seat_count;
        const uint32_t round = meta->round + 1;
        json end_data = json{{"round", meta->round}};
        Before("round_end", end_data);
        After("round_end", end_data);

        // INFO: `rounds` legs advance once per completed round.
        ExecuteScheduled(scheduler_.OnRoundEnd(store, registries.match));

        meta->round = round;

        json start_data = json{{"round", round}};
        Before("round_start", start_data);
        After("round_start", start_data);
        Emit("round_advance", json{{"round", round}});
    }

    // INFO: Timers at the Tick point. While a window is open only
    //       the window clock runs; timeout routes the default, early
    //       close routes the collected winner (or default). Otherwise the turn
    //       deadline is checked.
    const std::optional<ecs::Entity> current = CurrentPlayer();
    if (!current.has_value()) return;
    // INFO: a held group with a recorded winner closes at the hold end; the
    //       first response already decided the outcome, so waiting longer
    //       would be a hidden stall.
    if (WindowWinnerReady()) {
        const CausalScope causal_scope(causal_frame_, WindowWinnerActor(),
                                       ops::kCauseWindowResponse);
        CloseWindowRoute("response");
        ExecuteScheduled(scheduler_.Tick(store, registries.match, Now()));
        return;
    }
    const match::MatchTimerTick tick =
        timers_.Tick(store, registries.match, *current);
    if (tick.window_timeout) {
        const CausalScope causal_scope(causal_frame_, std::nullopt,
                                       ops::kCauseWindowTimeout);
        CloseWindowRoute("timeout");
    } else if (tick.window_early_closed) {
        const CausalScope causal_scope(causal_frame_, WindowWinnerActor(),
                                       ops::kCauseWindowResponse);
        CloseWindowRoute(pending_window_.has_value()
                                 && pending_window_->has_winner
                             ? "response"
                             : "all_pass");
    } else if (tick.turn_expired) {
        // INFO: engine default for a lapsed turn clock; the engine may refine
        //       the AFK/bot takeover policy. A parked play/keep choice is
        //       dropped with the turn it belonged to.
        const CausalScope causal_scope(causal_frame_, current,
                                       ops::kCauseTurnTimerExpired);
        if (awaiting_play_drawn_.has_value()) {
            EmitDrawnCardKept(*awaiting_play_drawn_);
        }
        awaiting_play_drawn_.reset();
        AdvanceTurn();
    }

    // INFO: Scheduled graphs whose duration elapsed run here,
    //       through the same fresh-chain path the event drivers use.
    ExecuteScheduled(scheduler_.Tick(store, registries.match, Now()));
}

// --- turn advance ----------------------------------------------------------

void MatchInstance::AdvanceTurn() {
    if (EndRaceIfTargetReached()) return;

    const std::optional<ecs::Entity> before = CurrentPlayer();

    // INFO: A `before:turn_end` veto grants an extra turn, so the
    //       advance op is skipped and the same player stays current.
    if (before.has_value()) {
        json end_data = json{{"player", EntityJson(*before)}};
        // INFO: a race finisher has left the table, so a veto cannot hand
        //       them another turn.
        const bool vetoed = Before("turn_end", end_data);
        if (vetoed && !ops::FinishedRace(assembly_->store, *before)) return;
        if (Paused()) return;
    }

    // INFO: Reuse the `advance_turn` op so the direction / extra-turn /
    //       one-shot-skip bookkeeping exists in exactly one place.
    ops::ResolutionFrame frame;
    frame.causal = causal_frame_;
    ops::OpContext context(assembly_->bus, assembly_->budget, frame);
    ops::OpArgs args("advance_turn");
    ops::OpResult result = assembly_->runtime.Invoke(
        "advance_turn", assembly_->store, args, context);
    for (json& event : result.events) {
        PushEvent(std::move(event));
    }

    if (before.has_value()) {
        json end_data = json{{"player", EntityJson(*before)}};
        After("turn_end", end_data);

        // INFO: `turns` legs advance once per ended turn, after
        //       the `after:turn_end` dispatch (the turn-end point).
        ExecuteScheduled(scheduler_.OnTurnEnd(
            assembly_->store, assembly_->registries.match, *before));
    }

    // INFO: only a real seat change counts toward a round; an extra turn
    //       replays the same player (the op's `from == to`) and does not.
    const std::optional<ecs::Entity> after = CurrentPlayer();
    if (before.has_value() && after.has_value()
        && !(*before == *after)) {
        ++turns_elapsed_;
    }
    if (after.has_value()) {
        json start_data = json{{"player", EntityJson(*after)}};
        Before("turn_start", start_data);
        After("turn_start", start_data);
    }
}

// --- reshuffle -------------------------------------------------------------

bool MatchInstance::ReshuffleDiscardIntoDraw() {
    ecs::EntityStore& store = assembly_->store;
    MatchRegistries& registries = assembly_->registries;

    const ecs::PileContents* discard =
        store.Get<ecs::PileContents>(registries.discard_pile);
    if (discard == nullptr || discard->cards.size() <= 1) return false;

    // INFO: `pile_empty` fires when the draw pile is exhausted; a
    //       before-veto blocks the reshuffle (e.g. a stalemate rule).
    json empty_data = json{{"pile", "draw_pile"}};
    const bool blocked = Before("pile_empty", empty_data);
    After("pile_empty", empty_data);
    if (blocked) return false;

    const ecs::Entity top = discard->cards.back();
    std::vector<ecs::Entity> moved(discard->cards.begin(),
                                   discard->cards.end() - 1);

    json shuffle_before = json{{"draw_size", 0},
                               {"discard_size", discard->cards.size()}};
    Before("shuffle", shuffle_before);

    for (ecs::Entity card : moved) {
        ops::MoveCardToZone(
            store, card,
            ecs::ZoneRef{ecs::ZoneKind::kDrawPile, ecs::Entity{}});
    }
    ShuffleDrawPile();

    const ecs::PileContents* draw =
        store.Get<ecs::PileContents>(registries.draw_pile);
    const std::size_t draw_size =
        draw == nullptr ? 0 : draw->cards.size();
    json shuffle_after = json{{"draw_size", draw_size},
                              {"discard_size", 1}};
    After("shuffle", shuffle_after);

    Emit("reshuffle",
         json{{"draw_size", draw_size},
              {"discard_size", discard->cards.size()}});
    return true;
}

void MatchInstance::ShuffleDrawPile() {
    ecs::EntityStore& store = assembly_->store;
    MatchRegistries& registries = assembly_->registries;

    ecs::PileContents* draw =
        store.Get<ecs::PileContents>(registries.draw_pile);
    if (draw == nullptr) return;

    if (std::optional<Rng> rng = RngFor(store, registries.match);
        rng.has_value()) {
        std::vector<ecs::Entity>& cards = draw->cards;
        for (std::size_t i = cards.size(); i > 1; --i) {
            const std::size_t j =
                static_cast<std::size_t>(rng->NextDraw() % i);
            std::swap(cards[i - 1], cards[j]);
        }
    }

    for (std::size_t i = 0; i < draw->cards.size(); ++i) {
        if (ecs::InZone* in = store.Get<ecs::InZone>(draw->cards[i])) {
            in->zone =
                ecs::ZoneRef{ecs::ZoneKind::kDrawPile, ecs::Entity{}};
            in->ordinal = static_cast<uint32_t>(i);
        }
    }
}

// --- win / placement -------------------------------------------------------

std::optional<ecs::Entity> MatchInstance::FindEmptyHandSeat(
    ecs::Entity actor) {
    ecs::EntityStore& store = assembly_->store;
    const auto is_empty = [&store](ecs::Entity seat) {
        const ecs::Hand* hand = store.Get<ecs::Hand>(seat);
        return hand != nullptr && hand->cards.empty();
    };
    if (is_empty(actor)) return actor;
    for (const ecs::Entity seat : ops::ActivePlayersBySeat(store)) {
        if (is_empty(seat)) return seat;
    }
    return std::nullopt;
}

void MatchInstance::MarkSettleOnPause(ecs::Entity actor) {
    for (InputPause& prompt : pending_inputs_) {
        prompt.settle_play = true;
        prompt.actor = actor;
    }
    if (pending_window_.has_value()) {
        pending_window_->settle_play = true;
        pending_window_->actor = actor;
    }
}

void MatchInstance::SettleAfterPlay(ecs::Entity player) {
    ecs::EntityStore& store = assembly_->store;

    // INFO: effects resolve before the win check, so a hand-moving card
    //       (7, 0) played as the last card hands the empty hand to another
    //       seat, and that seat finishes. The actor is tried first.
    const std::optional<ecs::Entity> finisher = FindEmptyHandSeat(player);
    if (!finisher.has_value()) {
        AdvanceTurn();
        return;
    }
    player = *finisher;

    // INFO: `hand_empty` before-veto blocks the default win.
    json hand_data = json{{"player", EntityJson(player)}};
    const bool block_hand = Before("hand_empty", hand_data);
    After("hand_empty", hand_data);
    if (Paused()) {
        MarkSettleOnPause(player);
        return;
    }
    if (block_hand) {
        AdvanceTurn();
        return;
    }

    // INFO: `win_check` before-veto blocks the default; a non-null rewrite of
    //       `data.player` declares a different finisher, null blocks it.
    json win_data = json{{"player", EntityJson(player)}};
    const bool block_win = Before("win_check", win_data);
    After("win_check", win_data);
    if (Paused()) {
        MarkSettleOnPause(player);
        return;
    }

    std::optional<ecs::Entity> winner = player;
    if (win_data.is_object()) {
        const auto it = win_data.find("player");
        if (it != win_data.end()) {
            if (it->is_null()) {
                winner = std::nullopt;
            } else if (const std::optional<ecs::Entity> rewritten =
                           EntityFromJson(*it);
                       rewritten.has_value()) {
                winner = rewritten;
            }
            // WARN: a malformed non-null rewrite keeps the default candidate.
        }
    }

    if (block_win || !winner.has_value() || !store.IsAlive(*winner)
        || !store.Has<ecs::PlayerInfo>(*winner)) {
        AdvanceTurn();
        return;
    }
    DeclareHandEmptyWin(*winner);
}

void MatchInstance::DeclareHandEmptyWin(ecs::Entity player) {
    ecs::EntityStore& store = assembly_->store;
    MatchRegistries& registries = assembly_->registries;

    ecs::Placements* placements =
        store.Get<ecs::Placements>(registries.match);
    const uint32_t race_target = ops::RaceTarget(store);
    if (race_target > 0 && placements != nullptr) {
        DeclareRaceFinish(player, *placements, race_target);
        return;
    }
    const uint32_t place =
        placements == nullptr
            ? 1u
            : static_cast<uint32_t>(placements->order.size()) + 1u;
    if (placements != nullptr) placements->order.push_back(player);

    winner_ = player;
    finished_ = true;
    Emit("placement_set",
         json{{"player", PlayerUsername(store, player)}, {"place", place}});
    EmitMatchEnd();
}

void MatchInstance::DeclareRaceFinish(ecs::Entity player,
                                      ecs::Placements& placements,
                                      uint32_t race_target) {
    ecs::EntityStore& store = assembly_->store;

    // INFO: a finisher already placed (a mod rewrite naming them again) is
    //       not re-ranked; play simply moves on.
    if (std::find(placements.order.begin(), placements.order.end(), player)
        == placements.order.end()) {
        placements.order.push_back(player);
        Emit("placement_set",
             json{{"player", PlayerUsername(store, player)},
                  {"place", placements.order.size()}});
    }

    // INFO: `winner` stays empty until the race ends; mid-match finishers are
    //       read from the placements.
    if (placements.order.size() < race_target) {
        AdvanceTurn();
        return;
    }
    EndRace(placements);
}

bool MatchInstance::EndRaceIfTargetReached() {
    if (finished_ || assembly_ == nullptr) return false;
    ecs::EntityStore& store = assembly_->store;
    const uint32_t race_target = ops::RaceTarget(store);
    if (race_target == 0) return false;
    ecs::Placements* placements =
        store.Get<ecs::Placements>(assembly_->registries.match);
    if (placements == nullptr || placements->order.size() < race_target) {
        return false;
    }
    EndRace(*placements);
    return true;
}

void MatchInstance::EndRace(ecs::Placements& placements) {
    ecs::EntityStore& store = assembly_->store;

    // INFO: everyone still holding cards lost; they rank below the finishers
    //       by fewest cards left, seat order breaking ties.
    std::vector<ecs::Entity> remaining;
    for (ecs::Entity seat : ops::PlayersBySeat(store)) {
        if (std::find(placements.order.begin(), placements.order.end(), seat)
            == placements.order.end()) {
            remaining.push_back(seat);
        }
    }
    std::stable_sort(remaining.begin(), remaining.end(),
                     [&store](ecs::Entity a, ecs::Entity b) {
                         return ops::HandOf(store, a).size()
                                < ops::HandOf(store, b).size();
                     });
    placements.order.insert(placements.order.end(), remaining.begin(),
                            remaining.end());

    winner_ = placements.order.front();
    finished_ = true;
    EmitMatchEnd();
}

void MatchInstance::EmitMatchEnd() {
    // INFO: `match_ended` closes the match. The settings snapshot is the
    //       deck settings retained at assembly (the session; was an empty
    //       object until the assembly carried it).
    json end_data = json{{"settings", assembly_->Deck().settings}};
    Before("match_end", end_data);
    After("match_end", end_data);
    Emit("match_ended", end_data);
}

// --- the engine response-window path
// -------------------------------------------

modload::PlayAttempt MatchInstance::BuildPlayAttempt(ecs::Entity player,
                                                     ecs::Entity card,
                                                     bool in_turn) const {
    ecs::EntityStore& store = assembly_->store;
    const MatchRegistries& registries = assembly_->registries;

    modload::PlayAttempt attempt;
    attempt.player = PlayerUsername(store, player);
    const ecs::CardIdentity* identity = store.Get<ecs::CardIdentity>(card);
    attempt.card_kind = identity == nullptr ? std::string() : identity->kind_id;
    attempt.in_turn = in_turn;

    json context = json::object();
    if (const std::optional<ecs::Entity> top = TopDiscard();
        top.has_value()) {
        if (const ecs::CardIdentity* top_id =
                store.Get<ecs::CardIdentity>(*top)) {
            context["top_kind"] = top_id->kind_id;
        }
    }
    if (const ecs::ActiveTypeReq* active =
            store.Get<ecs::ActiveTypeReq>(registries.match)) {
        context["active_type"] =
            active->type.has_value() ? *active->type : std::string();
    } else {
        context["active_type"] = std::string();
    }
    json hand_kinds = json::array();
    if (const ecs::Hand* hand = store.Get<ecs::Hand>(player)) {
        for (ecs::Entity held : hand->cards) {
            if (const ecs::CardIdentity* held_id =
                    store.Get<ecs::CardIdentity>(held)) {
                hand_kinds.push_back(held_id->kind_id);
            }
        }
    }
    context["hand"] = std::move(hand_kinds);
    attempt.context = std::move(context);
    return attempt;
}

modload::PlayDecision MatchInstance::CheckPlayRestrictions(
    const modload::PlayAttempt& attempt) const {
    return MakePlayEvaluator().Check(attempt);
}

bool MatchInstance::DrawnCardPlayable(ecs::Entity player,
                                      ecs::Entity card) const {
    // INFO: `CheckPlayRestrictions` is a pure probe (it only evaluates the
    //       ordered pipeline; it never emits `play_rejected` or mutates the
    //       store), so it is safe to ask mid-draw.
    // INFO: accepted divergence - the hold gates on the full restriction
    //       pipeline (`CheckPlayRestrictions`), whereas `force_play` and
    //       `progressive` gate on `EvalDrawnCardPlayable`
    //       (`condition_eval.cpp`). The two predicates are intentionally not
    //       converged.
    return CheckPlayRestrictions(BuildPlayAttempt(player, card, true)).allowed;
}

PlayEvaluator MatchInstance::MakePlayEvaluator() const {
    return PlayEvaluator(*this);
}

bool MatchInstance::ResponseEligible(
    const nlohmann::json& respond_with,
    const modload::PlayAttempt& attempt) const {
    return MakePlayEvaluator().IsEligible(respond_with, attempt);
}

bool MatchInstance::WindowAccepts(
    const match::expr::Node& expression, ecs::Entity responder,
    ecs::Entity response,
    const std::map<std::string, nlohmann::json, std::less<>>& facts,
    const resolver::SelectorContext& context) const {
    resolver::SelectorContext responder_context = context;
    responder_context.responder = responder;
    responder_context.response = response;
    responder_context.in_window = true;
    ops::ResolutionFrame accepts_frame;
    for (const auto& [name, value] : facts) {
        accepts_frame.BindFact(name, value);
    }
    accepts_frame.BindFact("responder",
                           ops::EntityFactJson(responder, "seat"));
    accepts_frame.BindFact("response", ops::EntityFactJson(response, "card"));

    RuleContext rule_context =
        BuildRuleContext(assembly_->store, &assembly_->registries,
                         responder_context, accepts_frame,
                         *assembly_->resolver);
    rule_context.SetSettings(assembly_->Deck().settings);
    const match::expr::EvalResult evaluated =
        match::expr::Evaluate(expression, rule_context);
    if (const auto* error = std::get_if<match::expr::EvalError>(&evaluated)) {
        Logger::Warn("[Match] window accepts failed: ", error->code, ": ",
                     error->message, "; rejecting the response");
        return false;
    }
    const auto* allowed = std::get_if<bool>(
        &std::get<match::expr::Value>(evaluated));
    if (allowed == nullptr) {
        Logger::Warn("[Match] window accepts did not yield a bool; rejecting "
                     "the response");
        return false;
    }
    return *allowed;
}

std::string MatchInstance::ResponseDigest(
    const resolver::WindowRequest& request, ecs::Entity card) const {
    if (!request.filter_digest.empty()) return request.filter_digest;

    const json& filter = request.respond_with;
    if (filter.is_object()) {
        const auto condition = filter.find("condition");
        if (condition != filter.end() && condition->is_object()
            && condition->size() == 1) {
            return condition->begin().key();
        }
        if (filter.size() == 1
            && modload::IsPlayConditionKeyword(filter.begin().key())) {
            return filter.begin().key();
        }
        const auto any_tag = filter.find("any_tag");
        if (any_tag != filter.end()) {
            const auto facts = assembly_->CardFacts().find(
                ops::CardKindId(assembly_->store, card));
            if (facts != assembly_->CardFacts().end()) {
                if (any_tag->is_string()) {
                    return any_tag->get<std::string>();
                }
                if (any_tag->is_array()) {
                    for (const json& tag : *any_tag) {
                        if (!tag.is_string()) continue;
                        const std::string wanted = tag.get<std::string>();
                        if (std::find(facts->second.tags.begin(),
                                      facts->second.tags.end(), wanted)
                            != facts->second.tags.end()) {
                            return wanted;
                        }
                    }
                }
            }
        }
        const auto tag = filter.find("tag");
        if (tag != filter.end() && tag->is_string()) {
            return tag->get<std::string>();
        }
    }
    if (request.on_response.size() == 1) {
        return request.on_response.begin()->first;
    }
    return std::string();
}

std::string MatchInstance::WinningRoute(const resolver::WindowRequest& request,
                                        ecs::Entity card) const {
    const std::string digest = ResponseDigest(request, card);
    if (!digest.empty()) {
        const auto it = request.on_response.find(digest);
        // INFO: an explicitly present route wins even when empty: the empty
        //       route stops the chain instead of running the nobody branch.
        if (it != request.on_response.end()) return it->second;
    }
    return request.default_route;
}

void MatchInstance::OpenWindow(WindowPause pause, bool fresh_situation) {
    ecs::EntityStore& store = assembly_->store;
    const ecs::Entity match = assembly_->registries.match;

    ecs::WindowState* window = store.Get<ecs::WindowState>(match);
    if (window == nullptr) {
        store.Add(match, ecs::WindowState{});
        window = store.Get<ecs::WindowState>(match);
    }
    if (window == nullptr) return;

    window->window_id = ++next_window_id_;
    window->responders = pause.request.responders;
    // INFO: the group's responders are the union of its members'.
    for (const WindowPause& follower : pause.followers) {
        for (ecs::Entity responder : follower.request.responders) {
            if (std::find(window->responders.begin(),
                          window->responders.end(), responder)
                == window->responders.end()) {
                window->responders.push_back(responder);
            }
        }
    }
    window->default_route = pause.request.default_route;
    window->filter_digest = pause.request.filter_digest;
    window->kind = pause.request.kind;

    // INFO: Opening suspends the turn clock and arms the window
    //       duration; the turn remainder is restored on close.
    const std::optional<ecs::Entity> current = CurrentPlayer();
    // INFO: a merged group lasts as long as its longest member, and holds for
    //       its shortest `jump_in`/`hold_turn` member request.
    const int64_t default_window_ms = timers_.Window().Config().window_ms;
    std::optional<int64_t> duration_override = pause.request.duration_ms;
    int64_t longest = 0;
    std::optional<int64_t> hold;
    for (std::size_t member = 0; member < pause.MemberCount(); ++member) {
        const resolver::WindowRequest& request = pause.Member(member).request;
        const int64_t member_ms =
            request.duration_ms.value_or(default_window_ms);
        longest = std::max(longest, member_ms);
        if (const std::optional<int64_t> requested =
                WindowRequestHoldMs(request, default_window_ms);
            requested.has_value()) {
            hold = hold.has_value() ? std::min(*hold, *requested) : *requested;
        }
    }
    if (!pause.followers.empty()) duration_override = longest;
    const match::WindowDuration duration = timers_.OpenWindow(
        store, match, current.value_or(ecs::Entity{}), duration_override);
    window->opened_ms = Now();
    window->hold_ms = std::min(hold.value_or(0), duration.duration_ms);
    window->duration_ms = duration.duration_ms;

    json responders = json::array();
    for (ecs::Entity responder : window->responders) {
        responders.push_back(PlayerUsername(store, responder));
    }
    json kinds = json::array();
    for (std::size_t member = 0; member < pause.MemberCount(); ++member) {
        kinds.push_back(pause.Member(member).request.kind);
    }
    json body = json{{"id", window->window_id},
                     {"node", pause.request.node_id},
                     {"responders", std::move(responders)},
                     {"respond_with", pause.request.respond_with},
                     {"default_route", window->default_route},
                     {"filter_digest", window->filter_digest},
                     {"deadline_ms", window->deadline_ms},
                     {"duration_ms", duration.duration_ms},
                     {"kind", window->kind},
                     {"kinds", std::move(kinds)}};
    if (window->hold_ms > 0) body["hold_ms"] = window->hold_ms;
    // INFO: park before dispatching `window_open` so a hook that pauses cannot
    //       recursively open a second window from the same pause.
    pending_window_ = std::move(pause);

    // INFO: A stacking window opened by a draw-penalty play
    //       records that play's N as debt; a re-opened window counts its
    //       response instead (CommitWinningPlay), so it passes false. The
    //       flag keeps a second window over the same play (e.g. a jump-in
    //       window deferring this one) from recording it twice.
    if (fresh_situation && last_play_.has_value()
        && !last_play_->penalty_recorded
        && GroupStacksPenalty(*pending_window_, last_play_->card)) {
        last_play_->penalty_recorded = true;
        RecordDrawPenalty(last_play_->card, last_play_->player);
    }

    json hook_data = json{{"window", body}};
    Before("window_open", hook_data);
    After("window_open", hook_data);
    Emit("window_opened", body);
}

void MatchInstance::OpenWindowGroup(std::vector<WindowPause> windows) {
    if (windows.empty()) return;
    WindowPause group = std::move(windows.front());
    for (std::size_t index = 1; index < windows.size(); ++index) {
        group.followers.push_back(std::move(windows[index]));
    }
    OpenWindow(std::move(group));
}

void MatchInstance::AdoptPlayedColor(ecs::Entity card,
                                     const std::string& kind_id) {
    ecs::EntityStore& store = assembly_->store;
    ecs::ActiveTypeReq* req =
        store.Get<ecs::ActiveTypeReq>(assembly_->registries.match);
    if (req == nullptr) return;
    const ecs::FaceSpec* face = store.Get<ecs::FaceSpec>(card);
    if (face != nullptr && !face->color.empty()) {
        req->type = face->color;
        return;
    }
    const auto facts = assembly_->CardFacts().find(kind_id);
    // INFO: a wild carries no colour of its own until its prompt answers.
    //       Adopting an empty colour would strand the table on no active
    //       colour - which is what a stacked +4 response does, because the
    //       winning response's graph is not drained - so the previous
    //       colour stands until a prompt sets a new one.
    if (facts != assembly_->CardFacts().end() && !facts->second.color.empty()) {
        req->type = facts->second.color;
    }
}

void MatchInstance::CommitWinningPlay(ecs::Entity player, ecs::Entity card,
                                      bool stacks_penalty, bool deflects_penalty) {
    ecs::EntityStore& store = assembly_->store;
    if (!store.IsAlive(card)) return;

    const std::optional<ecs::ZoneRef> from = ops::FindCardZone(store, card);
    const std::optional<uint32_t> ordinal = ops::CardOrdinal(store, card);
    const json from_zone = from.has_value() ? ZoneJson(*from) : json(nullptr);
    const json to_zone =
        ZoneJson(ecs::ZoneRef{ecs::ZoneKind::kDiscardPile, ecs::Entity{}});

    json zone_data = json{{"card", EntityJson(card)},
                          {"from", from_zone},
                          {"to", to_zone}};
    Before("card_left_zone", zone_data);
    Before("card_entered_zone", zone_data);
    ops::MoveCardToZone(
        store, card,
        ecs::ZoneRef{ecs::ZoneKind::kDiscardPile, ecs::Entity{}});
    After("card_left_zone", zone_data);
    After("card_entered_zone", zone_data);

    Emit("card_left_zone", json{{"card", EntityJson(card)},
                                {"from", from_zone},
                                {"to", to_zone}});
    Emit("card_entered_zone", json{{"card", EntityJson(card)},
                                   {"from", from_zone},
                                   {"to", to_zone}});

    const ecs::CardIdentity* identity = store.Get<ecs::CardIdentity>(card);
    const std::string kind =
        identity == nullptr ? std::string() : identity->kind_id;
    Emit("card_played",
         json{{"player", PlayerUsername(store, player)},
              {"card", EntityJson(card)},
              {"kind", kind},
              {"from_ordinal", ordinal.value_or(0)}});
    const std::optional<ecs::Entity> previous_attacker =
        last_play_.has_value() ? std::optional<ecs::Entity>(last_play_->player)
                               : std::nullopt;
    last_play_ =
        LastPlay{player, card, static_cast<uint32_t>(ordinal.value_or(0))};
    // INFO: a wild response never drains its own prompt here (see below), so
    //       adopting its placeholder white would leave the table on a colour
    //       no card can match. Neither path adopts a wild; a prompt answers
    //       the colour and writes it through the member bridge.
    if (!ops::CardHasTag(&assembly_->registries, kind, "wild")) {
        AdoptPlayedColor(card, kind);
    }

    // INFO: Each response appends its own N to the debt, which
    //       passes on to the seat after the responder.
    if (stacks_penalty) {
        last_play_->penalty_recorded = true;
        RecordDrawPenalty(card, player);
    } else if (deflects_penalty) {
        last_play_->penalty_recorded = true;
        RecordDeflectedDrawDebt(card, player, previous_attacker);
    }
    // INFO: the winning response's own behavior graph is not re-drained; the
    //       window's `on_response` route is the resolution continuation.
}

bool MatchInstance::WindowReopens(
    const resolver::WindowRequest& request) const {
    if (!request.raw.is_object()) return false;
    // INFO: the compiler rejects a non-boolean `reopen`, but a hand-built graph
    //       can carry anything; a bad value must not throw mid-close.
    const auto read = [](const json& container) -> std::optional<bool> {
        const auto found = container.find("reopen");
        if (found == container.end()) return std::nullopt;
        if (!found->is_boolean()) {
            Logger::Warn("[MatchInstance] window reopen ", found->dump(),
                         " is not a boolean; ignoring it");
            return false;
        }
        return found->get<bool>();
    };
    if (const std::optional<bool> value = read(request.raw);
        value.has_value()) {
        return *value;
    }
    const auto window = request.raw.find("window");
    if (window != request.raw.end() && window->is_object()) {
        if (const std::optional<bool> value = read(*window);
            value.has_value()) {
            return *value;
        }
    }
    return false;
}

bool MatchInstance::GroupStacksPenalty(const WindowPause& group,
                                       ecs::Entity card) const {
    for (std::size_t member = 0; member < group.MemberCount(); ++member) {
        if (WindowStacksPenalty(group.Member(member).request, card)) {
            return true;
        }
    }
    return false;
}

std::optional<std::size_t> MatchInstance::StackingMember(
    const WindowPause& group, ecs::Entity card) const {
    for (std::size_t member = 0; member < group.MemberCount(); ++member) {
        if (WindowStacksPenalty(group.Member(member).request, card)
            && WindowReopens(group.Member(member).request)) {
            return member;
        }
    }
    return std::nullopt;
}

bool MatchInstance::WindowStacksPenalty(
    const resolver::WindowRequest& request, ecs::Entity card) const {
    if (WindowDeflectsPenalty(request, card)) return false;
    const std::string kind = ops::CardKindId(assembly_->store, card);
    if (kind.empty() || !request.respond_with.is_object()) return false;
    const auto tags = request.respond_with.find("any_tag");
    if (tags == request.respond_with.end() || !tags->is_array()) return false;
    for (const json& tag : *tags) {
        if (tag.is_string()
            && ops::CardHasTag(&assembly_->registries, kind,
                               tag.get<std::string>())) {
            return true;
        }
    }
    return false;
}

bool MatchInstance::WindowDeflectsPenalty(
    const resolver::WindowRequest& request, ecs::Entity card) const {
    const std::string kind = ops::CardKindId(assembly_->store, card);
    if (kind.empty()) return false;
    const bool is_reverse = ops::CardHasTag(&assembly_->registries, kind, "reverse")
        || ops::CardHasTag(&assembly_->registries, kind, "uni:reverse");
    // INFO: a `deflect` window only deflects a reverse card; a non-reverse
    //       response short-circuits here and never reads as a deflection.
    if (!is_reverse) return false;
    if (WindowRequestDeflects(request)) return true;
    if (request.kind == "reverse_deflection") return true;
    if (request.on_response.contains("plays_reverse_response")) return true;
    return false;
}

bool MatchInstance::GroupDeflectsPenalty(const WindowPause& group,
                                         ecs::Entity card) const {
    for (std::size_t member = 0; member < group.MemberCount(); ++member) {
        if (WindowDeflectsPenalty(group.Member(member).request, card)) {
            return true;
        }
    }
    return false;
}

std::optional<std::size_t> MatchInstance::DeflectingMember(
    const WindowPause& group, ecs::Entity card) const {
    for (std::size_t member = 0; member < group.MemberCount(); ++member) {
        if (WindowDeflectsPenalty(group.Member(member).request, card)
            && WindowReopens(group.Member(member).request)) {
            return member;
        }
    }
    return std::nullopt;
}

int32_t MatchInstance::DrawPenaltyMagnitude(ecs::Entity card) const {
    ecs::EntityStore& store = assembly_->store;
    if (!store.IsAlive(card)) return 0;

    constexpr const char* kPropertyId = "uni:draw_penalty";

    // INFO: a mutated CardState wins over any kind/property default.
    if (const ecs::CardState* state = store.Get<ecs::CardState>(card)) {
        const auto stored = state->properties.find(kPropertyId);
        if (stored != state->properties.end()) {
            if (stored->second.is_number_integer()) {
                return static_cast<int32_t>(stored->second.get<std::int64_t>());
            }
            if (stored->second.is_number()) {
                return static_cast<int32_t>(stored->second.get<double>());
            }
        }
    }

    // INFO: per-kind defaults come from the kind template's `properties`.
    if (assembly_->registries.content != nullptr) {
        const ecs::CardIdentity* identity = store.Get<ecs::CardIdentity>(card);
        if (identity != nullptr) {
            const auto kind_it =
                assembly_->registries.content->kind_properties.find(identity->kind_id);
            if (kind_it != assembly_->registries.content->kind_properties.end()) {
                const auto value_it = kind_it->second.find(kPropertyId);
                if (value_it != kind_it->second.end()) {
                    const nlohmann::json& raw = *value_it;
                    if (raw.is_number_integer()) {
                        return static_cast<int32_t>(raw.get<std::int64_t>());
                    }
                    if (raw.is_number()) {
                        return static_cast<int32_t>(raw.get<double>());
                    }
                }
            }
        }

        const auto property_it =
            assembly_->registries.content->card_properties.find(kPropertyId);
        if (property_it != assembly_->registries.content->card_properties.end()) {
            const nlohmann::json& raw = property_it->second.default_value;
            if (raw.is_number_integer()) {
                return static_cast<int32_t>(raw.get<std::int64_t>());
            }
            if (raw.is_number()) {
                return static_cast<int32_t>(raw.get<double>());
            }
        }
    }

    return 0;
}

int32_t MatchInstance::RemoveDrawDebt(std::optional<ecs::Entity> keep) {
    ecs::EntityStore& store = assembly_->store;
    int32_t removed_total = 0;
    for (ecs::Entity holder : store.EntitiesWith<ecs::PlayerInfo>()) {
        if (keep.has_value() && holder == *keep) continue;
        for (const ecs::Status& removed :
             status::Remove(store, holder, ops::DrawDebtStatusId(&assembly_->registries))) {
            removed_total += removed.magnitude;
            json payload = json{{"target", EntityJson(holder)},
                                {"status_kind", removed.status_id},
                                {"instance", removed.instance_id}};
            PushEvent(ops::MakeEvent("status_removed", payload));
            BridgeRunEvent(events_.back());
        }
    }
    return removed_total;
}

void MatchInstance::RecordDrawPenalty(ecs::Entity card, ecs::Entity player) {
    ecs::EntityStore& store = assembly_->store;
    if (!store.IsAlive(card) || assembly_->resolver == nullptr) return;
    const std::optional<ecs::Entity> victim =
        assembly_->resolver->NextInTurnOrder(player);
    if (!victim.has_value()) return;
    const ecs::Entity target = *victim;

    const std::string kind = ops::CardKindId(store, card);
    if (kind.empty()
        || !ops::CardHasTag(&assembly_->registries, kind, "draw_penalty")) {
        return;
    }

    const int32_t magnitude = DrawPenaltyMagnitude(card);
    if (magnitude <= 0) return;

    const int32_t carried = RemoveDrawDebt(target);

    status::ApplyRequest request;
    request.status_id = std::string(ops::DrawDebtStatusId(&assembly_->registries));
    request.magnitude = magnitude + carried;
    request.has_stack_policy = true;
    request.stack_policy = ecs::StackPolicy::kAccumulate;
    const status::ApplyResult applied =
        status::Apply(store, target, request);
    if (!applied.applied) return;

    json payload = json{{"target", EntityJson(target)},
                        {"status_kind", applied.status_id},
                        {"magnitude", applied.magnitude},
                        {"instance", applied.instance_id}};
    PushEvent(ops::MakeEvent("status_applied", payload));
    BridgeRunEvent(events_.back());
}

void MatchInstance::RecordDeflectedDrawDebt(ecs::Entity card, ecs::Entity player,
                                            std::optional<ecs::Entity> attacker) {
    ecs::EntityStore& store = assembly_->store;
    if (!store.IsAlive(card) || assembly_->resolver == nullptr) return;

    ecs::Entity target{};
    if (attacker.has_value() && store.IsAlive(*attacker)) {
        target = *attacker;
    } else {
        const std::optional<ecs::Entity> prev =
            assembly_->resolver->PreviousInTurnOrder(player);
        if (!prev.has_value()) return;
        target = *prev;
    }

    const int32_t carried = RemoveDrawDebt(target);
    if (carried <= 0) return;

    status::ApplyRequest request;
    request.status_id = std::string(ops::DrawDebtStatusId(&assembly_->registries));
    request.magnitude = carried;
    request.has_stack_policy = true;
    request.stack_policy = ecs::StackPolicy::kAccumulate;
    const status::ApplyResult applied =
        status::Apply(store, target, request);
    if (!applied.applied) return;

    json payload = json{{"target", EntityJson(target)},
                        {"status_kind", applied.status_id},
                        {"magnitude", applied.magnitude},
                        {"instance", applied.instance_id}};
    PushEvent(ops::MakeEvent("status_applied", payload));
    BridgeRunEvent(events_.back());
}

void MatchInstance::CloseWindowRoute(const std::string& outcome) {
    if (!pending_window_.has_value() || assembly_ == nullptr) return;
    WindowPause group = std::move(*pending_window_);
    pending_window_.reset();

    ecs::EntityStore& store = assembly_->store;
    const ecs::Entity match = assembly_->registries.match;
    ecs::WindowState* window = store.Get<ecs::WindowState>(match);
    const uint32_t window_id = window == nullptr ? 0 : window->window_id;

    // INFO: a response on a debt-carrying play is resolved as
    //       a stack response by the responder, whichever member accepted it
    //       (a jump-in included): the stacking member owns the route, so the
    //       carried debt accumulates, the turn is redirected and the window
    //       re-opens. Any other winner supersedes the play instead.
    std::size_t route_member = group.winner_member;
    bool stacks = false;
    bool deflects = false;
    if (group.has_winner && store.IsAlive(group.winner_card)) {
        const bool debt_pending =
            last_play_.has_value() && last_play_->penalty_recorded;
        const std::optional<std::size_t> stacker =
            StackingMember(group, group.winner_card);
        const std::optional<std::size_t> deflector =
            DeflectingMember(group, group.winner_card);
        if (debt_pending && stacker.has_value()) {
            route_member = *stacker;
        } else if (debt_pending && deflector.has_value()) {
            route_member = *deflector;
        }
        stacks = WindowStacksPenalty(group.Member(route_member).request,
                                     group.winner_card);
        deflects = WindowDeflectsPenalty(group.Member(route_member).request,
                                         group.winner_card);
        // INFO: a non-stacking, non-deflecting win supersedes the play, so the debt the group
        //       recorded for it is stale and must not linger. With the shipped
        //       mods no jump-in on a debt-carrying play reaches this: it
        //       stacks above.
        if (!stacks && !deflects && debt_pending) RemoveDrawDebt(std::nullopt);
        CommitWinningPlay(group.winner, group.winner_card, stacks, deflects);
    }

    // INFO: a winning response supersedes the play: only its owning member
    //       routes (`on_response`). Without a winner every member runs its
    //       `default_route` in member order (the debt victim draws).
    std::vector<QueuedRoute> routes;
    const auto queue_member = [&](std::size_t index, const std::string& route) {
        QueuedRoute queued{group.Member(index), route};
        queued.member.followers.clear();
        for (std::size_t i = 0; i < group.MemberCount(); ++i) {
            if (i != index) {
                queued.member.followers.push_back(group.Member(i));
            }
        }
        queued.member.settle_play = group.settle_play;
        queued.member.actor = group.actor;
        queued.member.has_winner = group.has_winner;
        queued.member.winner = group.winner;
        queued.member.winner_card = group.winner_card;
        routes.push_back(std::move(queued));
    };
    if (group.has_winner) {
        const WindowPause& owner = group.Member(route_member);
        queue_member(route_member,
                     WinningRoute(owner.request, group.winner_card));
    } else {
        for (std::size_t index = 0; index < group.MemberCount(); ++index) {
            queue_member(index, group.Member(index).request.default_route);
        }
    }
    const std::string closing_route = routes.front().route;

    // INFO: `Tick` already closes and resumes on timeout/early close; an
    //       explicit all-pass/response close does both here.
    if (window != nullptr && window->open) {
        const std::optional<ecs::Entity> current = CurrentPlayer();
        timers_.CloseWindow(store, match, current.value_or(ecs::Entity{}));
    }

    json body = json{
        {"id", window_id},
        {"outcome", outcome},
        {"winner", group.has_winner
                       ? json(PlayerUsername(store, group.winner))
                       : json(nullptr)},
        {"route", closing_route}};
    if (group.has_winner && store.IsAlive(group.winner_card)) {
        body["card"] = EntityJson(group.winner_card);
    }
    json hook_data = json{{"window", body}};
    Before("window_close", hook_data);
    After("window_close", hook_data);
    Emit("window_closed", body);

    // INFO: routes queued by an enclosing group wait behind this window's.
    group_routes_.insert(group_routes_.begin(),
                         std::make_move_iterator(routes.begin()),
                         std::make_move_iterator(routes.end()));
    RunGroupRoutes(group.settle_play, group.actor);
}

void MatchInstance::RunGroupRoutes(bool settle_play, ecs::Entity actor) {
    ecs::EntityStore& store = assembly_->store;
    while (!group_routes_.empty()) {
        QueuedRoute queued = std::move(group_routes_.front());
        group_routes_.erase(group_routes_.begin());
        const bool last = group_routes_.empty();
        const WindowPause& pause = queued.member;
        if (pause.system_index >= assembly_->systems.size()) continue;

        const modload::BehaviorGraph& graph =
            assembly_->systems[pause.system_index].graph;
        resolver::SelectorContext context = pause.context;
        if (pause.has_winner) context.responder = pause.winner;
        if (pause.has_winner && store.IsAlive(pause.winner_card)) {
            context.response = pause.winner_card;
        }
        context.in_window = true;
        // INFO: the route graph runs inside the play that opened the window,
        //       so its events and any prompt it parks keep that play's cause.
        const ResumeCauseScope resume_cause(causal_frame_, pause.cause_event);
        ops::ResolutionFrame frame;
        frame.facts = pause.facts;
        const resolver::ResolveResult result =
            assembly_->resolver->ResumeWindow(graph, pause.mod_id, context,
                                              frame, pause.pause,
                                              queued.route);

        if (!last) {
            const bool parked =
                result.status == resolver::ResolveStatus::kNeedsInput
                || result.status == resolver::ResolveStatus::kWindow
                || result.status == resolver::ResolveStatus::kSchedule;
            if (parked) {
                // INFO: the remaining routes resume once the pause resolves.
                AppendResult(result, pause.system_index, pause.mod_id,
                             context, frame, settle_play, actor);
                return;
            }
            AppendEvents(result);
            if (finished_) {
                group_routes_.clear();
                return;
            }
            continue;
        }

        // INFO: Window chaining. A window that declares `reopen` and
        //       collected a winning response re-opens after that response's
        //       route drains, so the next responder may stack. The re-open
        //       resumes through `ResumeWindow`, so the chain keeps one budget
        //       ledger.
        if (pause.has_winner && WindowReopens(pause.request)
            && result.status == resolver::ResolveStatus::kComplete
            && !result.aborted && !result.disarmed) {
            AppendEvents(result);
            if (!Paused() && !finished_) {
                resolver::SelectorContext reopen_context = pause.context;
                reopen_context.responder = pause.winner;
                if (store.IsAlive(pause.winner_card)) {
                    reopen_context.response = pause.winner_card;
                }
                reopen_context.self = pause.winner;
                reopen_context.target = pause.winner;
                reopen_context.in_window = true;

                for (ecs::Entity holder : store.EntitiesWith<ecs::PlayerInfo>()) {
                    if (status::Find(store, holder, ops::DrawDebtStatusId(&assembly_->registries)) != nullptr) {
                        reopen_context.target = holder;
                        break;
                    }
                }

                ops::ResolutionFrame reopen_frame;
                reopen_frame.facts = pause.facts;
                const resolver::ResolveResult reopened =
                    assembly_->resolver->ResumeWindow(
                        graph, pause.mod_id, reopen_context, reopen_frame,
                        pause.pause, pause.request.node_id);
                if (reopened.status == resolver::ResolveStatus::kWindow
                    && reopened.window.has_value()) {
                    WindowPause next;
                    next.request = *reopened.window;
                    next.pause = reopened;
                    next.context = reopen_context;
                    next.system_index = pause.system_index;
                    next.mod_id = pause.mod_id;
                    next.settle_play = pause.settle_play;
                    next.actor = pause.actor;
                    next.facts = reopen_frame.facts;
                    next.cause_event = pause.cause_event;

                    if (reopen_context.target.has_value()
                        && *reopen_context.target != pause.winner) {
                        next.request.responders = {*reopen_context.target};
                    }

                    for (const WindowPause& follower : pause.followers) {
                        if (WindowReopens(follower.request)
                            && follower.system_index < assembly_->systems.size()) {
                            const modload::BehaviorGraph& f_graph =
                                assembly_->systems[follower.system_index].graph;
                            ops::ResolutionFrame f_frame;
                            f_frame.facts = follower.facts;
                            resolver::SelectorContext f_ctx = reopen_context;
                            f_ctx.responder = pause.winner;
                            f_ctx.self = pause.winner;
                            f_ctx.target = reopen_context.target;
                            f_ctx.in_window = true;
                            const resolver::ResolveResult f_reopened =
                                assembly_->resolver->ResumeWindow(
                                    f_graph, follower.mod_id, f_ctx, f_frame,
                                    follower.pause, follower.request.node_id);
                            if (f_reopened.status == resolver::ResolveStatus::kWindow
                                && f_reopened.window.has_value()) {
                                WindowPause f_next;
                                f_next.request = *f_reopened.window;
                                f_next.pause = f_reopened;
                                f_next.context = f_ctx;
                                f_next.system_index = follower.system_index;
                                f_next.mod_id = follower.mod_id;
                                f_next.settle_play = follower.settle_play;
                                f_next.actor = follower.actor;
                                f_next.facts = f_frame.facts;
                                f_next.cause_event = follower.cause_event;
                                if (reopen_context.target.has_value()
                                    && *reopen_context.target != pause.winner) {
                                    f_next.request.responders = {*reopen_context.target};
                                }
                                next.followers.push_back(std::move(f_next));
                            }
                        }
                    }

                    OpenWindow(std::move(next), /*fresh_situation=*/false);
                    return;
                }
                AppendResult(reopened, pause.system_index, pause.mod_id,
                             reopen_context, reopen_frame, pause.settle_play,
                             pause.actor);
                return;
            }
            return;
        }

        AppendResult(result, pause.system_index, pause.mod_id, context, frame,
                     settle_play, actor);
    }
}

bool MatchInstance::CanRespondWindow(ecs::Entity player,
                                     ecs::Entity card) const {
    if (!started_ || finished_ || assembly_ == nullptr) return false;
    if (!pending_window_.has_value()) return false;

    const ecs::EntityStore& store = assembly_->store;
    const ecs::WindowState* window =
        store.Get<ecs::WindowState>(assembly_->registries.match);
    if (window == nullptr || !window->open) return false;

    const auto filters = WindowFilters();
    const PlayEvaluator::WindowView view{window->responders,
                                         window->responses, filters};
    return MakePlayEvaluator().CanRespond(view, player, card);
}

bool MatchInstance::RespondWindow(const std::string& username,
                                  ecs::Entity card) {
    if (!started_ || finished_ || assembly_ == nullptr) return false;
    if (!pending_window_.has_value()) return false;

    ecs::EntityStore& store = assembly_->store;
    ecs::WindowState* window =
        store.Get<ecs::WindowState>(assembly_->registries.match);
    if (window == nullptr || !window->open) return false;

    const std::optional<ecs::Entity> player = FindPlayer(username);
    if (!player.has_value()) return false;
    const CausalScope causal_scope(causal_frame_, player,
                                   ops::kCauseWindowResponse);
    if (std::find(window->responders.begin(), window->responders.end(),
                  *player)
        == window->responders.end()) {
        return false;
    }
    for (const ecs::WindowResponse& existing : window->responses) {
        if (existing.responder == *player) return false;
    }
    if (!store.IsAlive(card) || !store.Has<ecs::CardIdentity>(card)) {
        return false;
    }
    const ecs::Hand* hand = store.Get<ecs::Hand>(*player);
    if (hand == nullptr
        || std::find(hand->cards.begin(), hand->cards.end(), card)
               == hand->cards.end()) {
        return false;
    }

    const std::optional<ecs::Entity> current = CurrentPlayer();
    const bool in_turn = current.has_value() && (*current == *player);
    modload::PlayAttempt attempt = BuildPlayAttempt(*player, card, in_turn);
    attempt.responding = true;

    const PlayEvaluator evaluator = MakePlayEvaluator();
    const modload::PlayDecision decision = evaluator.Check(attempt);
    if (!decision.allowed) {
        Emit("play_rejected",
             json{{"player", username}, {"reason_id", decision.reason_id}});
        return false;
    }
    // INFO: the first member (mod load order) whose filter accepts the card
    //       owns the response and supplies its `on_response` route.
    std::optional<std::size_t> owner;
    const std::vector<PlayEvaluator::WindowView::Member> filters =
        WindowFilters();
    for (std::size_t member = 0; member < pending_window_->MemberCount();
         ++member) {
        const resolver::WindowRequest& request =
            pending_window_->Member(member).request;
        if (std::find(request.responders.begin(), request.responders.end(),
                      *player)
                != request.responders.end()
            && evaluator.IsEligible(filters[member], *player, card,
                                    attempt)) {
            owner = member;
            break;
        }
    }
    if (!owner.has_value()) return false;

    json play_data =
        json{{"card", EntityJson(card)},
             {"player", EntityJson(*player)},
             {"from", ZoneJson(
                          ecs::ZoneRef{ecs::ZoneKind::kHand, *player})}};
    if (Before("play", play_data)) return false;

    const bool winning = !pending_window_->has_winner;
    ecs::WindowResponse response;
    response.responder = *player;
    response.card = card;
    response.pass = false;
    response.arrival_seq = pending_window_->next_arrival++;
    window->responses.push_back(response);
    if (winning) {
        pending_window_->has_winner = true;
        pending_window_->winner = *player;
        pending_window_->winner_card = card;
        pending_window_->winner_member = *owner;
    }

    // INFO: `window_kind` is public; a lost response must not reveal the
    //       member kind of its hidden card, so it shows the group leader.
    //       A winning stack answers as the stacking member (the route half
    //       reroutes to it while the play's draw debt is pending), so the
    //       wire reports that member's kind; any other win reports the
    //       owning member kind.
    const std::string& window_kind_for_loser = window->kind;
    const bool debt_pending =
        last_play_.has_value() && last_play_->penalty_recorded;
    std::optional<std::size_t> stacker;
    if (winning && debt_pending) {
        stacker = StackingMember(*pending_window_, card);
    }
    const std::string& window_kind_for_winner =
        stacker.has_value()
            ? pending_window_->Member(*stacker).request.kind
            : pending_window_->Member(*owner).request.kind;
    const ecs::CardIdentity* identity = store.Get<ecs::CardIdentity>(card);
    Emit("window_responded",
         json{{"window", window->window_id},
              {"player", username},
              {"card", EntityJson(card)},
              {"kind", identity == nullptr ? std::string()
                                           : identity->kind_id},
              {"window_kind", winning ? window_kind_for_winner
                                   : window_kind_for_loser},
              {"pass", false},
              {"outcome", winning ? "winning" : "lost"}});

    if (timers_.Window().AllResponded(*window) || WindowWinnerReady()) {
        CloseWindowRoute("response");
    }
    return true;
}

std::optional<ecs::Entity> MatchInstance::WindowWinnerActor() const {
    if (!pending_window_.has_value() || !pending_window_->has_winner) {
        return std::nullopt;
    }
    return pending_window_->winner;
}

bool MatchInstance::PassWindow(const std::string& username) {
    if (!started_ || finished_ || assembly_ == nullptr) return false;
    if (!pending_window_.has_value()) return false;

    ecs::EntityStore& store = assembly_->store;
    ecs::WindowState* window =
        store.Get<ecs::WindowState>(assembly_->registries.match);
    if (window == nullptr || !window->open) return false;

    const std::optional<ecs::Entity> player = FindPlayer(username);
    if (!player.has_value()) return false;
    const CausalScope causal_scope(causal_frame_, player,
                                   ops::kCauseWindowResponse);
    if (std::find(window->responders.begin(), window->responders.end(),
                  *player)
        == window->responders.end()) {
        return false;
    }
    for (const ecs::WindowResponse& existing : window->responses) {
        if (existing.responder == *player) return false;
    }

    // INFO: a held group (it has a jump_in member) is passable only by the
    //       debt victim and only once the hold has elapsed; the rule keys on
    //       the hold and the victim, never on the group kind. The pass closes
    //       the group at once, so the default routes draw the recorded debt
    //       exactly as a timeout would.
    const bool held = window->hold_ms > 0;
    if (held && (!HoldsDrawDebt(*player) || !WindowHoldElapsed())) {
        return false;
    }

    ecs::WindowResponse response;
    response.responder = *player;
    response.pass = true;
    response.arrival_seq = pending_window_->next_arrival++;
    window->responses.push_back(response);
    Emit("window_responded", json{{"window", window->window_id},
                                 {"player", username},
                                 {"pass", true},
                                 {"window_kind", window->kind},
                                 {"outcome", "pass"}});

    if (held || timers_.Window().AllResponded(*window)) {
        CloseWindowRoute(pending_window_->has_winner ? "response"
                         : held                      ? "pass"
                                                     : "all_pass");
    }
    return true;
}

void MatchInstance::ForceTurn() {
    if (!started_ || finished_ || assembly_ == nullptr) return;
    // INFO: an open window closes through its normal timeout route so the
    //       default debt resolution still runs; the prompt is simply dropped.
    if (pending_window_.has_value()) {
        const CausalScope causal_scope(causal_frame_, std::nullopt,
                                       ops::kCauseWindowTimeout);
        CloseWindowRoute("timeout");
    }
    pending_inputs_.clear();
}

bool MatchInstance::WindowWinnerReady() const {
    return WindowOpen() && pending_window_->has_winner
           && WindowHoldMs() > 0 && WindowHoldElapsed();
}

bool MatchInstance::HoldsDrawDebt(ecs::Entity player) const {
    const ecs::Status* debt =
        status::Find(assembly_->store, player, ops::DrawDebtStatusId(&assembly_->registries));
    return debt != nullptr && debt->magnitude > 0;
}

int64_t MatchInstance::WindowHoldMs() const {
    if (!WindowOpen()) return 0;
    return assembly_->store.Get<ecs::WindowState>(assembly_->registries.match)
        ->hold_ms;
}

bool MatchInstance::WindowHoldElapsed() const {
    const int64_t hold_ms = WindowHoldMs();
    if (hold_ms == 0) return true;
    const ecs::WindowState* window =
        assembly_->store.Get<ecs::WindowState>(assembly_->registries.match);
    return Now() - window->opened_ms >= hold_ms;
}

bool MatchInstance::WindowOpen() const {
    if (!pending_window_.has_value() || assembly_ == nullptr) return false;
    const ecs::WindowState* window =
        assembly_->store.Get<ecs::WindowState>(assembly_->registries.match);
    return window != nullptr && window->open;
}

nlohmann::json MatchInstance::ExportWindow() const {
    if (assembly_ == nullptr || !pending_window_.has_value()) {
        return json::object();
    }
    const ecs::EntityStore& store = assembly_->store;
    const ecs::WindowState* window =
        store.Get<ecs::WindowState>(assembly_->registries.match);
    if (window == nullptr) return json::object();

    json responders = json::array();
    for (ecs::Entity responder : window->responders) {
        responders.push_back(PlayerUsername(store, responder));
    }
    json responses = json::array();
    bool winner_seen = false;
    for (const ecs::WindowResponse& response : window->responses) {
        json entry =
            json{{"player", PlayerUsername(store, response.responder)},
                 {"pass", response.pass},
                 {"arrival_seq", response.arrival_seq}};
        if (response.pass) {
            entry["outcome"] = "pass";
        } else if (!winner_seen) {
            winner_seen = true;
            entry["outcome"] = "winning";
        } else {
            entry["outcome"] = "lost";
        }
        if (!response.pass && store.IsAlive(response.card)) {
            entry["card"] = EntityJson(response.card);
            const ecs::CardIdentity* identity =
                store.Get<ecs::CardIdentity>(response.card);
            entry["kind"] = identity == nullptr ? std::string()
                                                : identity->kind_id;
        }
        responses.push_back(std::move(entry));
    }

    json kinds = json::array();
    for (std::size_t member = 0; member < pending_window_->MemberCount();
         ++member) {
        kinds.push_back(pending_window_->Member(member).request.kind);
    }
    json exported = json{{"open", window->open},
                         {"id", window->window_id},
                         {"responders", std::move(responders)},
                         {"default_route", window->default_route},
                         {"filter_digest", window->filter_digest},
                         {"kind", window->kind},
                         {"kinds", std::move(kinds)},
                         {"deadline_ms", window->deadline_ms},
                         {"duration_ms", window->duration_ms},
                         {"respond_with",
                          pending_window_->request.respond_with},
                         {"responses", std::move(responses)}};
    if (window->hold_ms > 0) exported["hold_ms"] = window->hold_ms;
    return exported;
}

// --- the engine hook / resolver path
// -------------------------------------------

bool MatchInstance::Paused() const {
    return !pending_inputs_.empty() || pending_window_.has_value();
}

bool MatchInstance::Before(const char* name, nlohmann::json& data) {
    if (assembly_ == nullptr) return false;
    ecs::HookPayload payload;
    payload.hook = ecs::HookId{name, ecs::HookPhase::kBefore};
    payload.data = std::move(data);
    const ecs::HookDispatchResult result =
        assembly_->bus.DispatchBefore(payload.hook, payload);
    data = std::move(payload.data);
    CollectRuns();
    return result.vetoed;
}

void MatchInstance::After(const char* name, const nlohmann::json& data) {
    if (assembly_ == nullptr) return;
    ecs::HookPayload payload;
    payload.hook = ecs::HookId{name, ecs::HookPhase::kAfter};
    payload.data = data;
    assembly_->bus.DispatchAfter(payload.hook, payload);
    CollectRuns();
}

void MatchInstance::CollectRuns() {
    if (assembly_ == nullptr || collecting_runs_) return;
    collecting_runs_ = true;

    std::vector<WindowPause> forming_windows;
    while (collected_runs_ < assembly_->runs.size()) {
        const HookRun run = assembly_->runs[collected_runs_++];

        for (const json& event : run.events) {
            PushEvent(event);
            BridgeRunEvent(event);
        }

        if (run.status == resolver::ResolveStatus::kNeedsInput
            && run.input_request.has_value()) {
            InputPause pending;
            pending.target =
                run.input_request->target.value_or(ecs::Entity{});
            pending.has_target = run.input_request->target.has_value();
            pending.kind = run.input_request->kind;
            pending.payload = run.input_request->payload;
            pending.pause.status = run.status;
            pending.pause.input_request = run.input_request;
            pending.pause.resume = run.resume;
            pending.context = run.context;
            pending.frame.facts = run.facts;
            pending.system_index = run.system_index;
            pending.mod_id = run.mod_id;
            pending.cause_event = causal_frame_.cause_event;
            pending_inputs_.push_back(std::move(pending));
        } else if (run.status == resolver::ResolveStatus::kWindow
                   && run.window.has_value()) {
            // INFO: Must-apply auto cards fire before a window
            //       opens; the engine then opens and times the window.
            if (forming_windows.empty()) RunMustApply("window");
            WindowPause window;
            window.request = *run.window;
            window.pause.status = run.status;
            window.pause.resume = run.resume;
            window.context = run.context;
            window.system_index = run.system_index;
            window.mod_id = run.mod_id;
            window.facts = run.facts;
            window.cause_event = causal_frame_.cause_event;
            if (!pending_window_.has_value()
                && pending_inputs_.empty()) {
                // INFO: windows resolved by the same dispatch merge into one
                //       group, opened when its last member is collected.
                forming_windows.push_back(std::move(window));
                const bool more_windows =
                    collected_runs_ < assembly_->runs.size()
                    && assembly_->runs[collected_runs_].status
                           == resolver::ResolveStatus::kWindow
                    && assembly_->runs[collected_runs_].window.has_value();
                if (!more_windows) {
                    OpenWindowGroup(std::move(forming_windows));
                    forming_windows.clear();
                }
            } else {
                // INFO: Two-pause fix - a window resolving in the same
                //       dispatch as a parked op input is queued, not dropped;
                //       AppendResult opens it once the input resolves.
                deferred_windows_.push_back(std::move(window));
            }
        } else if (run.status == resolver::ResolveStatus::kSchedule
                   && run.schedule.has_value()) {
            // INFO: A schedule node defers its `next` subgraph;
            //       The timer layer arms it and Tick / the event drivers run it
            //       once the duration elapses.
            ArmSchedule(*run.schedule, run.system_index, run.mod_id,
                        run.context, run.facts);
        }

        // INFO: A `play_card` op emits its play request as an effect
        //       descriptor; queue it for the flow-safe point that executes it.
        QueueForcedPlays(run.effects);

        // INFO: `effect_applied` observes a resolved op graph. The engine
        //       reports the run's source as the op summary; per-op node
        //       granularity would need the Resolver to surface it.
        if (run.hook.name != "effect_applied") {
            json effect = json{{"op", run.source_id},
                               {"mod", run.mod_id},
                               {"hook", run.hook.name},
                               {"args", json::object()},
                               {"targets", json::array()}};
            After("effect_applied", effect);
        }
    }

    for (WindowPause& window : forming_windows) {
        deferred_windows_.push_back(std::move(window));
    }
    collecting_runs_ = false;
}

void MatchInstance::BridgeRunEvent(const nlohmann::json& event) {
    if (!event.is_object()) return;
    const std::string type = event.value("type", std::string());
    const json payload =
        event.contains("payload") ? event["payload"] : json::object();

    // INFO: op-emitted events map onto their observation hooks so mod
    //       systems can react without the ops re-implementing dispatch.
    if (type == "status_applied" || type == "status_removed"
        || type == "visibility_granted" || type == "visibility_revoked") {
        json data = payload;
        Before(type.c_str(), data);
        After(type.c_str(), data);
        return;
    }
    // INFO: only a dice roll (`outcomes`) is a `roll`; a table pick is not.
    if (type == "outcome_rolled" && payload.contains("outcomes")) {
        json data = json{{"spec", payload.contains("spec")
                                      ? payload["spec"]
                                      : json::object()},
                         {"outcome", payload.contains("outcomes")
                                         ? payload["outcomes"]
                                         : json()}};
        Before("roll", data);
        After("roll", data);
    }
}

void MatchInstance::RunMustApply(const char* trigger) {
    (void)trigger;
    if (assembly_ == nullptr || must_apply_active_ || Paused()) return;
    must_apply_active_ = true;

    const uint32_t cap = assembly_->resolver->Config().must_apply_cap;
    std::vector<ecs::Entity> played;
    for (uint32_t depth = 0; depth < cap; ++depth) {
        const std::optional<ecs::Entity> card = FindMustApplyCard(played);
        if (!card.has_value()) break;
        played.push_back(*card);
        if (!AutoPlayCard(*card, trigger)) break;
        if (Paused()) break;
    }

    must_apply_active_ = false;
}

std::optional<ecs::Entity> MatchInstance::FindMustApplyCard(
    const std::vector<ecs::Entity>& played) {
    ecs::EntityStore& store = assembly_->store;
    for (ecs::Entity card : store.EntitiesWith<ecs::AutoTrigger>()) {
        if (!store.IsAlive(card)) continue;
        // INFO: A must-apply card plays itself out of a hand. A
        //       card in any other zone is not a candidate; this also stops a
        //       discarded card with a still-true condition from re-firing on
        //       later trigger passes (the `played` vector is per-pass only).
        const ecs::InZone* zone = store.Get<ecs::InZone>(card);
        if (zone == nullptr || zone->zone.kind != ecs::ZoneKind::kHand) {
            continue;
        }
        if (std::find(played.begin(), played.end(), card) != played.end()) {
            continue;
        }
        if (AutoConditionMatches(card)) return card;
    }
    return std::nullopt;
}

bool MatchInstance::AutoConditionMatches(ecs::Entity card) {
    ecs::EntityStore& store = assembly_->store;
    const ecs::AutoTrigger* trigger = store.Get<ecs::AutoTrigger>(card);
    if (trigger == nullptr || !trigger->must_apply) return false;
    if (trigger->condition.is_null()) return false;

    resolver::SelectorContext context;
    context.card = card;
    context.in_card_context = true;
    if (const ecs::InZone* zone = store.Get<ecs::InZone>(card);
        zone != nullptr && zone->zone.kind == ecs::ZoneKind::kHand) {
        context.self = zone->zone.owner;
    } else {
        context.self = CurrentPlayer();
    }

    ops::ResolutionFrame frame;
    BindConditionSelectors(context, frame);
    ops::OpContext ctx(assembly_->bus, assembly_->budget, frame);
    ctx.registries = &assembly_->registries;
    return assembly_->conditions.Evaluate(store, trigger->condition, ctx);
}

bool MatchInstance::AutoPlayCard(ecs::Entity card, const char* trigger) {
    ecs::EntityStore& store = assembly_->store;
    const ecs::AutoTrigger* auto_trigger = store.Get<ecs::AutoTrigger>(card);
    if (auto_trigger == nullptr) return false;

    std::optional<ecs::Entity> owner;
    const std::optional<ecs::ZoneRef> zone = ops::FindCardZone(store, card);
    if (zone.has_value() && zone->kind == ecs::ZoneKind::kHand) {
        owner = zone->owner;
    } else {
        owner = CurrentPlayer();
    }

    const json from_zone = zone.has_value() ? ZoneJson(*zone)
                                            : json(nullptr);
    const json to_zone =
        ZoneJson(ecs::ZoneRef{ecs::ZoneKind::kDiscardPile, ecs::Entity{}});
    const json player_json =
        owner.has_value() ? EntityJson(*owner) : json(nullptr);

    // INFO: an auto play is its own causal chain, like a manual play: the
    //       events of its graph and any prompt it parks are attributed to the
    //       card's own `card_played` and not to the enclosing play.
    const CausalScope causal_scope(causal_frame_, owner, ops::kCausePlay);

    json zone_data = json{{"card", EntityJson(card)},
                          {"from", from_zone},
                          {"to", to_zone}};
    Before("card_left_zone", zone_data);
    Before("card_entered_zone", zone_data);
    ops::MoveCardToZone(store, card,
                        ecs::ZoneRef{ecs::ZoneKind::kDiscardPile,
                                     ecs::Entity{}});
    After("card_left_zone", zone_data);
    After("card_entered_zone", zone_data);

    // INFO: the play events lead the graph so a client binding that reads the
    //       cause of a graph event sees this card's `card_played`.
    Emit("card_played", json{{"player", player_json},
                             {"card", EntityJson(card)}});
    Emit("auto_played", json{{"player", player_json},
                             {"card", EntityJson(card)},
                             {"trigger", trigger}});

    // INFO: run the auto-trigger graph with must-apply semantics so the
    //       Resolver's `must_apply` depth cap bounds re-triggering.
    modload::BehaviorGraph graph;
    graph.raw = auto_trigger->graph;
    if (auto_trigger->graph.is_object()
        && auto_trigger->graph.contains("nodes")) {
        graph.nodes = auto_trigger->graph["nodes"];
    }

    resolver::SelectorContext context;
    context.self = owner;
    context.card = card;
    context.in_card_context = true;
    ops::ResolutionFrame frame;
    const resolver::ResolveResult result = assembly_->resolver->Resolve(
        graph, std::string(), context, frame, std::string(), true);
    for (const json& event : result.events) {
        PushEvent(event);
        BridgeRunEvent(event);
    }

    if (result.status == resolver::ResolveStatus::kNeedsInput
        && result.input_request.has_value()) {
        InputPause pending;
        pending.target = result.input_request->target.value_or(ecs::Entity{});
        pending.has_target = result.input_request->target.has_value();
        pending.kind = result.input_request->kind;
        pending.payload = result.input_request->payload;
        pending.pause = result;
        pending.context = context;
        pending.frame = frame;
        pending.system_index = assembly_->systems.size();
        pending.cause_event = causal_frame_.cause_event;
        pending_inputs_.push_back(std::move(pending));
    }

    CollectRuns();
    return true;
}

void MatchInstance::AppendEvents(const resolver::ResolveResult& result) {
    for (const json& event : result.events) {
        PushEvent(event);
        BridgeRunEvent(event);
    }
    CollectRuns();
}

void MatchInstance::AppendResult(const resolver::ResolveResult& result,
                                 std::size_t system_index,
                                 const std::string& mod_id,
                                 const resolver::SelectorContext& context,
                                 const ops::ResolutionFrame& frame,
                                 bool settle_play, ecs::Entity actor) {
    AppendEvents(result);

    if (result.status == resolver::ResolveStatus::kNeedsInput
        && result.input_request.has_value()) {
        InputPause next;
        next.target = result.input_request->target.value_or(ecs::Entity{});
        next.has_target = result.input_request->target.has_value();
        next.kind = result.input_request->kind;
        next.payload = result.input_request->payload;
        next.pause = result;
        next.context = context;
        next.frame = frame;
        next.system_index = system_index;
        next.mod_id = mod_id;
        next.settle_play = settle_play;
        next.actor = actor;
        next.cause_event = frame.causal.cause_event;
        pending_inputs_.push_back(std::move(next));
        return;
    }
    if (result.status == resolver::ResolveStatus::kWindow
        && result.window.has_value()) {
        WindowPause next;
        next.request = *result.window;
        next.pause = result;
        next.context = context;
        next.system_index = system_index;
        next.mod_id = mod_id;
        next.settle_play = settle_play;
        next.actor = actor;
        next.cause_event = frame.causal.cause_event;
        next.facts = frame.facts;
        OpenWindow(std::move(next), /*fresh_situation=*/false);
        return;
    }
    if (result.status == resolver::ResolveStatus::kSchedule
        && result.schedule.has_value()) {
        // INFO: a resumed graph that hits another schedule arms it rather than
        //       dropping the continuation.
        ArmSchedule(*result.schedule, system_index, mod_id, context,
                    frame.facts);
        if (!Paused() && !group_routes_.empty()) {
            RunGroupRoutes(settle_play, actor);
        }
        return;
    }

    // INFO: a deferred window owns the flow from here; do not settle past it.
    if (Paused()) return;
    // INFO: member routes of a closed window group resume before the play
    //       settles.
    if (!group_routes_.empty()) {
        RunGroupRoutes(settle_play, actor);
        return;
    }
    if (OpenDeferredWindow(settle_play, actor)) return;
    if (settle_play) SettleAfterPlay(actor);

    // INFO: the parked pause is resolved by now; run any elapsed schedule that
    //       was deferred behind it so it is never lost.
    if (!Paused()) DrainDeferredScheduled();
}

bool MatchInstance::OpenDeferredWindow(bool settle_play, ecs::Entity actor) {
    if (Paused() || finished_ || deferred_windows_.empty()) return false;
    // INFO: windows deferred behind one parked input belong to one play and
    //       open as a single merged group.
    std::vector<WindowPause> windows = std::move(deferred_windows_);
    deferred_windows_.clear();
    WindowPause group = std::move(windows.front());
    for (std::size_t index = 1; index < windows.size(); ++index) {
        group.followers.push_back(std::move(windows[index]));
    }
    group.settle_play = settle_play;
    group.actor = actor;
    OpenWindow(std::move(group), /*fresh_situation=*/true);
    return true;
}

// --- the engine scheduled graphs
// -------------------------------------------------

void MatchInstance::ArmSchedule(const resolver::ScheduleRequest& schedule,
                                std::size_t system_index,
                                const std::string& mod_id,
                                const resolver::SelectorContext& context,
                                const std::map<std::string, nlohmann::json,
                                               std::less<>>& facts) {
    if (assembly_ == nullptr) return;

    const std::optional<match::Duration> duration =
        match::ParseDuration(schedule.duration);
    if (!duration.has_value()) {
        // INFO: fail-safe - a malformed duration must never crash or silently
        //       leave a dangling continuation.
        Logger::Warn("[MatchInstance] schedule node '", schedule.node_id,
                     "' has an unparsable duration; not armed");
        return;
    }

    // INFO: the envelope is the JSON the Scheduler stores and returns on
    //       expiry; it carries everything a fresh Resolve chain needs.
    json envelope =
        json{{"system_index", system_index},
             {"mod_id", mod_id},
             {"resume_node", schedule.resume_node},
             {"pending", schedule.pending},
             {"self", EntityOrNull(context.self)},
             {"target", EntityOrNull(context.target)},
             {"responder", EntityOrNull(context.responder)},
             {"response", EntityOrNull(context.response)},
             {"card", EntityOrNull(context.card)},
             {"event", context.event},
             {"in_window", context.in_window},
             {"in_card_context", context.in_card_context},
             {"facts", facts}};

    // INFO: JSON holds no empty optional, so the cause is stamped only when the
    //       arm ran inside a play chain; a missing key means "no cause".
    if (causal_frame_.cause_event.has_value()) {
        envelope["cause_event"] = *causal_frame_.cause_event;
    }

    const std::optional<uint32_t> id = scheduler_.Arm(
        assembly_->store, assembly_->registries.match, envelope, *duration);
    if (!id.has_value()) {
        Logger::Warn("[MatchInstance] schedule node '", schedule.node_id,
                     "' could not be armed");
    }
}

void MatchInstance::ExecuteScheduled(
    const std::vector<nlohmann::json>& envelopes) {
    if (assembly_ == nullptr || envelopes.empty()) return;

    // INFO: an elapsed schedule must never be dropped. If a pause is already
    //       parked, queue the envelopes and run them once it resolves
    //       (mirrors `deferred_windows_`); otherwise run them now.
    if (Paused()) {
        deferred_scheduled_.insert(deferred_scheduled_.end(),
                                   envelopes.begin(), envelopes.end());
        return;
    }
    RunScheduled(envelopes);
}

void MatchInstance::RunScheduled(
    const std::vector<nlohmann::json>& envelopes) {
    for (std::size_t i = 0; i < envelopes.size(); ++i) {
        if (Paused()) {
            // INFO: a parked pause owns the flow; keep the remaining
            //       envelopes in arm order and run them after it resolves.
            deferred_scheduled_.insert(deferred_scheduled_.end(),
                                       envelopes.begin() + i, envelopes.end());
            return;
        }
        RunScheduledEnvelope(envelopes[i]);
    }
    // INFO: A scheduled subgraph may emit `play_card`; run the queue
    //       from a flow-safe point, exactly like the `after:draw` driver.
    if (!Paused()) ExecuteForcedPlays();
}

void MatchInstance::RunScheduledEnvelope(const nlohmann::json& envelope) {
    if (!envelope.is_object()) return;
    const std::size_t system_index =
        envelope.value("system_index", std::size_t{0});
    if (system_index >= assembly_->systems.size()) {
        Logger::Warn("[MatchInstance] scheduled graph for unknown system ",
                     system_index, "; dropped");
        return;
    }
    const ModSystem& system = assembly_->systems[system_index];
    const std::string mod_id = envelope.value("mod_id", system.mod_id);
    const std::string resume_node =
        envelope.value("resume_node", std::string());

    std::vector<std::string> pending;
    if (const auto it = envelope.find("pending");
        it != envelope.end() && it->is_array()) {
        pending = it->get<std::vector<std::string>>();
    }

    resolver::SelectorContext context;
    context.self = EnvelopeEntity(envelope, "self");
    context.target = EnvelopeEntity(envelope, "target");
    context.responder = EnvelopeEntity(envelope, "responder");
    context.response = EnvelopeEntity(envelope, "response");
    context.card = EnvelopeEntity(envelope, "card");
    context.event = envelope.value("event", std::string());
    context.in_window = envelope.value("in_window", false);
    context.in_card_context = envelope.value("in_card_context", false);

    // INFO: a schedule resumes as a FRESH chain (ResumeToken doc), so no
    //       chain budget is reused; the result feeds the same pause path.
    // INFO: the leg was armed inside a play chain, so the subgraph resumes as
    //       part of that chain and its events keep the play's cause.
    const ResumeCauseScope resume_cause(causal_frame_, EnvelopeCause(envelope));
    ops::ResolutionFrame frame;
    if (const auto facts = envelope.find("facts");
        facts != envelope.end() && facts->is_object()) {
        for (auto fact = facts->begin(); fact != facts->end(); ++fact) {
            frame.BindFact(fact.key(), fact.value());
        }
    }
    const resolver::ResolveResult result = assembly_->resolver->Resolve(
        system.graph, mod_id, context, frame, resume_node,
        /*must_apply=*/false, pending);
    AppendResult(result, system_index, mod_id, context, frame,
                 /*settle_play=*/false, ecs::Entity{});

    // INFO: `AppendResult`/`AppendEvents` only carry `result.events`; queue
    //       the effects here so a scheduled `play_card` is not lost.
    QueueForcedPlays(result.effects);
}

void MatchInstance::DrainDeferredScheduled() {
    if (Paused() || deferred_scheduled_.empty()) return;
    std::vector<nlohmann::json> queued = std::move(deferred_scheduled_);
    deferred_scheduled_.clear();
    RunScheduled(queued);
}

int64_t MatchInstance::Now() const { return timers_.Turn().Now(); }

void MatchInstance::BindConditionSelectors(
    const resolver::SelectorContext& context, ops::ResolutionFrame& frame) {
    ecs::EntityStore& store = assembly_->store;
    if (context.self.has_value()) frame.BindSelector("@self", {*context.self});
    if (context.target.has_value()) {
        frame.BindSelector("@target", {*context.target});
    }
    if (context.card.has_value()) frame.BindSelector("@card", {*context.card});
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
    const std::vector<ecs::Entity> players = ops::ActivePlayersBySeat(store);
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

// --- the engine forced-play routing
// ----------------------------------------------

void MatchInstance::QueueForcedPlays(const std::vector<json>& effects) {
    for (const json& effect : effects) {
        if (!effect.is_object()) continue;
        if (effect.value("type", std::string()) != "play_card") continue;
        const json payload =
            effect.contains("payload") && effect["payload"].is_object()
                ? effect["payload"]
                : json::object();
        const std::optional<ecs::Entity> player =
            EntityFromJson(payload.contains("player") ? payload["player"]
                                                      : json());
        const std::optional<ecs::Entity> card =
            EntityFromJson(payload.contains("card") ? payload["card"]
                                                    : json());
        if (!player.has_value() || !card.has_value()) continue;
        forced_plays_.push_back(ForcedPlay{*player, *card});
    }
}

bool MatchInstance::ExecuteForcedPlays() {
    bool executed = false;
    // INFO: a forced play's own graphs may queue further requests; drain in
    //       bounded passes so a mis-authored loop cannot hang the engine.
    constexpr int kForcedPlayCap = 16;
    for (int pass = 0; pass < kForcedPlayCap && !forced_plays_.empty();
         ++pass) {
        std::vector<ForcedPlay> queued = std::move(forced_plays_);
        forced_plays_.clear();
        for (const ForcedPlay& play : queued) {
            if (finished_ || assembly_ == nullptr || Paused()) break;
            const std::string username =
                PlayerUsername(assembly_->store, play.player);
            if (username.empty()) continue;
            if (PlayCard(username, play.card)) executed = true;
        }
        if (finished_ || Paused()) break;
    }
    return executed;
}

// --- read-only accessors ---------------------------------------------------

bool MatchInstance::IsMatchOver() const { return finished_; }

std::string MatchInstance::GetWinner() const {
    if (!winner_.has_value()) return std::string();
    const ecs::EntityStore& store = assembly_->store;
    return PlayerUsername(store, *winner_);
}

std::vector<std::string> MatchInstance::GetPlacements() const {
    std::vector<std::string> names;
    if (assembly_ == nullptr) return names;
    const ecs::EntityStore& store = assembly_->store;
    const MatchRegistries& registries = assembly_->registries;
    const ecs::Placements* placements =
        store.Get<ecs::Placements>(registries.match);
    if (placements == nullptr) return names;
    names.reserve(placements->order.size());
    for (ecs::Entity player : placements->order) {
        names.push_back(PlayerUsername(store, player));
    }
    return names;
}

std::string MatchInstance::GetMode() const {
    return GetRaceTarget() > 0 ? "race" : "standard";
}

uint32_t MatchInstance::GetRaceTarget() const {
    if (assembly_ == nullptr) return 0;
    const ecs::MatchMeta* meta =
        assembly_->store.Get<ecs::MatchMeta>(assembly_->registries.match);
    return meta == nullptr ? 0 : meta->race_target;
}

std::optional<ecs::Entity> MatchInstance::GetCurrentPlayer() const {
    return CurrentPlayer();
}

std::string MatchInstance::GetCurrentPlayerUsername() const {
    const std::optional<ecs::Entity> current = CurrentPlayer();
    if (!current.has_value()) return std::string();
    const ecs::EntityStore& store = assembly_->store;
    return PlayerUsername(store, *current);
}

std::optional<ecs::Entity> MatchInstance::FindPlayer(
    const std::string& username) const {
    if (assembly_ == nullptr) return std::nullopt;
    const ecs::EntityStore& store = assembly_->store;
    const MatchRegistries& registries = assembly_->registries;
    for (ecs::Entity player : registries.players) {
        if (PlayerUsername(store, player) == username) return player;
    }
    return std::nullopt;
}

std::optional<ecs::Entity> MatchInstance::CurrentPlayer() const {
    if (assembly_ == nullptr) return std::nullopt;
    const ecs::EntityStore& store = assembly_->store;
    const MatchRegistries& registries = assembly_->registries;
    for (ecs::Entity player : registries.players) {
        const ecs::TurnState* turn = store.Get<ecs::TurnState>(player);
        if (turn != nullptr && turn->is_current) return player;
    }
    return std::nullopt;
}

std::optional<ecs::Entity> MatchInstance::TopDiscard() const {
    if (assembly_ == nullptr) return std::nullopt;
    const ecs::EntityStore& store = assembly_->store;
    const MatchRegistries& registries = assembly_->registries;
    const ecs::PileContents* discard =
        store.Get<ecs::PileContents>(registries.discard_pile);
    if (discard == nullptr || discard->cards.empty()) return std::nullopt;
    return discard->cards.back();
}

void MatchInstance::EmitServerEvent(std::string_view type,
                                    nlohmann::json payload) {
    Emit(type, std::move(payload));
}

std::optional<uint32_t> MatchInstance::RegisterStackedCard(
    ecs::Entity card, const std::string& kind_id) {
    MatchRegistries& registries = assembly_->registries;
    const auto pos = registries.content->kind_index.find(kind_id);
    if (pos == registries.content->kind_index.end()) return std::nullopt;
    uint32_t instance = 0;
    for (const ecs::CompactCardV2& id : registries.card_ids) {
        if (id.ModIndex() == pos->second.mod_index &&
            id.KindIndex() == pos->second.kind_index) {
            instance = std::max(instance, id.InstanceId() + 1);
        }
    }
    const std::optional<ecs::CompactCardV2> compact =
        ecs::MakeCompactCard(pos->second.mod_index, pos->second.kind_index,
                             instance);
    if (!compact.has_value()) return std::nullopt;
    registries.AddCard(card, *compact);
    registries.cards.push_back(card);
    return compact->bits;
}

json MatchInstance::ExportState() const {
    if (assembly_ == nullptr) {
        return json{{"status", "finished"}, {"started", false}};
    }

    const ecs::EntityStore& store = assembly_->store;
    const MatchRegistries& registries = assembly_->registries;

    json out = json::object();
    out["status"] = finished_ ? "finished" : "playing";
    out["started"] = started_;

    const ecs::MatchMeta* meta =
        store.Get<ecs::MatchMeta>(registries.match);
    out["round"] = meta == nullptr ? 0u : meta->round;
    out["direction"] =
        meta == nullptr ? 1 : static_cast<int>(meta->direction);

    const ecs::ActiveTypeReq* active =
        store.Get<ecs::ActiveTypeReq>(registries.match);
    out["active_type"] = (active != nullptr && active->type.has_value())
                             ? json(*active->type)
                             : json(nullptr);

    out["current_player"] = GetCurrentPlayerUsername();
    out["winner"] = GetWinner();
    out["placements"] = GetPlacements();
    out["mode"] = GetMode();
    out["race_target"] = GetRaceTarget();

    const ecs::PileContents* draw =
        store.Get<ecs::PileContents>(registries.draw_pile);
    const ecs::PileContents* discard =
        store.Get<ecs::PileContents>(registries.discard_pile);
    out["draw_pile_size"] = draw == nullptr ? 0 : draw->cards.size();
    out["discard_pile_size"] =
        discard == nullptr ? 0 : discard->cards.size();

    if (const std::optional<ecs::Entity> top = TopDiscard();
        top.has_value()) {
        const ecs::CardIdentity* identity =
            store.Get<ecs::CardIdentity>(*top);
        const std::string kind =
            identity == nullptr ? std::string() : identity->kind_id;
        json top_json = json{{"kind", kind}};
        const auto facts = assembly_->CardFacts().find(kind);
        if (facts != assembly_->CardFacts().end()) {
            top_json["color"] = facts->second.color;
            top_json["value"] = facts->second.value;
        }
        out["top_card"] = std::move(top_json);
    } else {
        out["top_card"] = nullptr;
    }

    if (last_play_.has_value()) {
        const ecs::CardIdentity* identity =
            store.Get<ecs::CardIdentity>(last_play_->card);
        out["last_play"] = json{
            {"player", PlayerUsername(store, last_play_->player)},
            {"card", identity == nullptr ? std::string()
                                         : identity->kind_id},
            {"hand_ordinal", last_play_->hand_ordinal}};
    } else {
        out["last_play"] = nullptr;
    }

    json players = json::array();
    for (ecs::Entity player : registries.players) {
        const ecs::PlayerInfo* info =
            store.Get<ecs::PlayerInfo>(player);
        const ecs::Hand* hand = store.Get<ecs::Hand>(player);
        const ecs::TurnState* turn =
            store.Get<ecs::TurnState>(player);
        players.push_back(
            json{{"username", info == nullptr ? std::string()
                                              : info->username},
                 {"seat", info == nullptr ? 0u : info->seat},
                 {"is_bot", info != nullptr && info->is_bot},
                 {"card_count", hand == nullptr ? 0 : hand->cards.size()},
                 {"is_current", turn != nullptr && turn->is_current}});
    }
    out["players"] = std::move(players);
    return out;
}

bool MatchInstance::OfferedChoice(int64_t bits) const {
    if (pending_inputs_.empty()) return false;
    const json& payload = pending_inputs_.front().payload;
    if (!payload.is_object()) return false;
    const auto it = payload.find("options");
    if (it == payload.end() || !it->is_array()) return false;
    for (const json& option : *it) {
        if (option.is_number_integer() && option.get<int64_t>() == bits) {
            return true;
        }
    }
    return false;
}

std::optional<nlohmann::json> MatchInstance::PendingInput() const {
    if (pending_inputs_.empty()) return std::nullopt;
    return json{{"kind", pending_inputs_.front().kind},
                {"target", EntityJson(pending_inputs_.front().target)},
                {"payload", pending_inputs_.front().payload},
                {"deadline_ms", pending_inputs_.front().deadline_ms},
                {"duration_ms", pending_inputs_.front().duration_ms > 0
                                    ? pending_inputs_.front().duration_ms
                                    : clock_duration_ms_}};
}

std::optional<resolver::WindowRequest> MatchInstance::PendingWindow() const {
    return pending_window_.has_value()
               ? std::optional<resolver::WindowRequest>(
                     pending_window_->request)
               : std::nullopt;
}

const std::optional<PendingPlayDrawn>&
MatchInstance::PendingPlayDrawnState() const {
    return awaiting_play_drawn_;
}

std::vector<PlayEvaluator::WindowView::Member> MatchInstance::WindowFilters()
    const {
    std::vector<PlayEvaluator::WindowView::Member> filters;
    if (!pending_window_.has_value()) return filters;
    for (std::size_t member = 0; member < pending_window_->MemberCount();
         ++member) {
        const WindowPause& pause = pending_window_->Member(member);
        const resolver::WindowRequest& request = pause.request;
        filters.push_back({request.responders, request.respond_with,
                           request.accepts, &pause.facts, &pause.context});
    }
    return filters;
}

std::vector<nlohmann::json> MatchInstance::TakeEvents() {
    std::vector<nlohmann::json> drained = std::move(events_);
    events_.clear();
    return drained;
}

// --- private helpers -------------------------------------------------------

void MatchInstance::Emit(std::string_view type, nlohmann::json payload) {
    PushEvent(ops::MakeEvent(type, std::move(payload)));
}

std::optional<uint32_t> MatchInstance::AdmitModEvent(nlohmann::json& event) {
    const nlohmann::json& body = event["payload"];
    const std::string event_ref =
        body.is_object() ? body.value("id", std::string()) : std::string();
    const std::string mod_id = event_ref.substr(0, event_ref.find(':'));
    const nlohmann::json& frame = event["causal_frame"];
    const uint32_t turn = frame.value("turn", 0u);
    ecs::ModEventLedger& ledger = assembly_->budget.mod_events;

    uint32_t chain_length = 1;
    if (causal_frame_.mod_cause_event.has_value()) {
        const auto parent = mod_event_chain_lengths_.find(
            *causal_frame_.mod_cause_event);
        if (parent != mod_event_chain_lengths_.end()) {
            chain_length = parent->second + 1;
            event["causal_frame"]["cause_event"] =
                *causal_frame_.mod_cause_event;
        }
    }

    if (assembly_->bus.IsDisarmed(mod_id)) return std::nullopt;
    std::optional<ecs::ModEventBudget> broken;
    if (chain_length > ledger.Limits().cause_chain_max) {
        broken = ecs::ModEventBudget::kCauseChain;
    } else if (!ledger.CountEvent(mod_id, turn)) {
        broken = ecs::ModEventBudget::kPerTurn;
    }
    if (!broken.has_value()) return chain_length;

    if (ledger.NoteDrop(mod_id, event_ref, *broken, turn)) {
        DisarmOffender(mod_id);
    }
    return std::nullopt;
}

std::vector<match::streak::Derivation> MatchInstance::ObserveStreaks(
    nlohmann::json& event) {
    if (streaks_.Empty() && derived_.Empty()) return {};
    const std::optional<match::streak::ClientEventView> view =
        match::view::BuildStreakEventView(*this, event);
    if (!view.has_value()) return {};
    streaks_.Observe(*view);

    std::vector<std::string> requested;
    if (event.value("type", std::string()) == "mod_event") {
        const auto definition = assembly_->registries.content->events.find(view->id);
        if (definition != assembly_->registries.content->events.end()) {
            requested = definition->second.context;
        }
    } else {
        requested = match::view::CoreContextNames(view->id);
    }
    nlohmann::json context = streaks_.ContextFor(requested);
    if (!context.is_null()) event["context"] = std::move(context);

    return derived_.Evaluate(
        *view, [this](int64_t turn, const std::string&) {
            return streaks_.TryCharge(turn);
        });
}

void MatchInstance::PushDerivedEvents(
    int64_t base_event_id, const nlohmann::json& base_frame,
    const std::vector<match::streak::Derivation>& derivations) {
    for (const match::streak::Derivation& derivation : derivations) {
        nlohmann::json event = ops::MakeEvent(
            derivation.event_id, nlohmann::json{{"target", derivation.seat}});
        nlohmann::json frame = base_frame;
        frame["cause_event"] = base_event_id;
        frame["actor"] = derivation.actor.empty()
                             ? nlohmann::json(nullptr)
                             : nlohmann::json(derivation.actor);
        event["causal_frame"] = std::move(frame);
        event["derived"] = true;
        event["event_id"] = next_event_id_++;
        events_.push_back(std::move(event));
    }
}

void MatchInstance::DisarmOffender(const std::string& mod_id) {
    if (!assembly_->bus.Disarm(mod_id)) return;
    Logger::Error("[ModEventBudget] mod '", mod_id,
                  "' disarmed: it broke a mod event budget in ",
                  assembly_->budget.mod_events.Limits().violation_turns,
                  " distinct turns");
    Emit("mod_disarmed", json{{"mod", mod_id}});
}

void MatchInstance::PushEvent(nlohmann::json event) {
    ops::StampCausalFrame(assembly_->store, causal_frame_, event);
    std::optional<uint32_t> chain_length;
    if (event.value("type", std::string()) == "mod_event") {
        chain_length = AdmitModEvent(event);
        if (!chain_length.has_value()) return;
    }
    const int64_t event_id = next_event_id_++;
    if (chain_length.has_value()) {
        mod_event_chain_lengths_[event_id] = *chain_length;
        causal_frame_.mod_cause_event = event_id;
    }
    event["event_id"] = event_id;
    const std::vector<match::streak::Derivation> derivations =
        ObserveStreaks(event);
    const bool starts_play_chain =
        event.value("type", std::string()) == "card_played";
    if (starts_play_chain && !causal_frame_.cause_event.has_value()) {
        causal_frame_.cause_event = event_id;
    }
    const nlohmann::json base_frame = event["causal_frame"];
    events_.push_back(std::move(event));
    PushDerivedEvents(event_id, base_frame, derivations);
}

}  // namespace match::engine
