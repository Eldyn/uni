#include <match/view/view_builder.hpp>

#include <algorithm>
#include <atomic>
#include <charconv>

#include <match/ecs/compact_card.hpp>
#include <match/ecs/components.hpp>
#include <match/engine/match_instance.hpp>
#include <match/engine/play_evaluator.hpp>
#include <match/view/event_projector.hpp>
#include <match/view/event_tail.hpp>
#include <match/modload/artifacts.hpp>
#include <match/modload/play_conditions.hpp>
#include <match/modload/restriction.hpp>
#include <match/ops/op_helpers.hpp>
#include <match/status.hpp>
#include <match/view/view_util.hpp>

#include <logger.hpp>

#include <nlohmann/json.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

/**
 * @file view_builder.cpp
 * @brief the view layer/c per-recipient filtering + snapshot.
 */

namespace match::view {

namespace {

using nlohmann::json;

/** @brief True when `viewer` is the player named `username`. */
bool ViewerIs(const Viewer& viewer, const std::string& username) {
    return !viewer.is_spectator && !username.empty()
           && viewer.username == username;
}

/**
 * @brief Wire `target` for a grant packet: username for a player, else the
 *        entity handle verbatim.
 */
json TargetRef(const match::engine::MatchInstance& match, const json& value) {
    if (value.is_string()) return value;
    const std::string username = UsernameFor(match, value);
    if (!username.empty()) return username;
    if (value.is_object()) return value;
    return std::string();
}

/** @brief Normalize a `cards` array to packed ids (entities -> bits). */
json NormalizeCards(const match::engine::MatchInstance& match,
                    const json& cards) {
    json out = json::array();
    if (!cards.is_array()) return out;
    for (const json& entry : cards) {
        if (entry.is_number()) {
            out.push_back(entry);
            continue;
        }
        out.push_back(CardBitsFor(match, entry));
    }
    return out;
}

/** @brief Split a `{type, payload}` / flat abort descriptor. */
bool DescriptorBody(const json& engine_event, std::string& type,
                    json& payload) {
    if (!engine_event.is_object()) return false;
    type = engine_event.value("type", std::string());
    if (type.empty()) return false;
    if (engine_event.contains("payload")) {
        payload = engine_event["payload"];
    } else {
        payload = engine_event;
        payload.erase("type");
    }
    return true;
}

/** @brief Types handled by the per-recipient filter (not `all`). */
bool IsFilteredType(const std::string& type) {
    return type == "play_rejected" || type == "cards_drawn"
           || type == "drawn_card_kept"
           || type == "status_applied" || type == "status_removed"
           || type == "status_modified"
           || type == "prompt_opened" || type == "prompt_answered"
           || type == "visibility_granted"
           || type == "visibility_revoked" || type == "signal";
}

std::optional<json> ProjectPlayRejected(
    const match::engine::MatchInstance& match, const json& payload,
    const Viewer& viewer) {
    const std::string player =
        ResolvePlayer(match, payload.value("player", json()));
    if (!ViewerIs(viewer, player)) return std::nullopt;
    return json{{"target", player},
                {"reason_id", payload.value("reason_id", std::string())}};
}

std::optional<json> ProjectCardsDrawn(
    const match::engine::MatchInstance& match, const json& payload,
    const Viewer& viewer) {
    const std::string owner =
        ResolvePlayer(match, payload.value("player", json()));
    json out = json::object();
    out["target"] = owner;
    out["count"] = payload.value("count", 0);
    out["hand_size_after"] = payload.value("hand_size_after", 0);
    out["from_debt"] = payload.value("from_debt", false);
    // INFO: the engine descriptor key is `source`; the packet key is
    //       `source_pile`.
    if (payload.contains("source")) {
        out["source_pile"] = payload["source"];
    } else {
        out["source_pile"] = payload.value("source_pile", std::string());
    }
    if (payload.contains("held")) out["held"] = payload["held"];
    // INFO: owner identities. The engine descriptor carries `cards` as
    //       entities; this turns them into packed bits and gives them to the
    //       owner and to the spectators of a seat with privacy mode off. The
    //       `cards` rule in the audience table filters again as the last
    //       gate, so a card that is hidden from a viewer never leaves.
    const bool spectator_sees_owner =
        viewer.is_spectator && !viewer.SeesCardBacksOf(owner);
    if ((ViewerIs(viewer, owner) || spectator_sees_owner)
        && payload.contains("cards")) {
        out["cards"] = NormalizeCards(match, payload["cards"]);
    }
    return out;
}

std::optional<json> ProjectDrawnCardKept(
    const match::engine::MatchInstance& match, const json& payload) {
    json out = json::object();
    out["target"] = ResolvePlayer(match, payload.value("player", json()));
    if (payload.contains("card")) {
        out["card"] = CardBitsFor(match, payload["card"]);
    }
    return out;
}

/**
 * @brief True when `viewer` may see a status of `visibility` on `owner`.
 *
 * The contract's visibility table, shared by the snapshot and the event
 * projection: `public` reaches everyone, `owner` the holder and a privacy-off
 * spectator, `strict_owner` only the holder and `hidden` nobody. An
 * unrecognised token is `hidden`.
 */
bool StatusVisibleTo(const std::string& visibility, const std::string& owner,
                     const Viewer& viewer) {
    if (visibility == "public") return true;
    if (visibility == "owner") {
        SeatRoles roles;
        roles.owner = owner;
        return AudienceAllows(Audience::kOwner, roles, viewer);
    }
    if (visibility == "strict_owner") return ViewerIs(viewer, owner);
    return false;
}

/** @brief The visibility an engine descriptor claims, defensively hidden. */
std::string StatusEventVisibility(const ViewBuilder& builder,
                                  const std::string& kind,
                                  const json& payload) {
    if (payload.value("hidden", false)) return "hidden";
    return builder.StatusVisibility(kind);
}

std::optional<json> ProjectStatusApplied(
    const ViewBuilder& builder, const match::engine::MatchInstance& match,
    const json& payload, const Viewer& viewer) {
    const std::string kind = payload.value("status_kind", std::string());
    const std::string target =
        ResolvePlayer(match, payload.value("target", json()));
    if (!StatusVisibleTo(StatusEventVisibility(builder, kind, payload), target,
                         viewer)) {
        return std::nullopt;
    }
    json out = json::object();
    out["target"] = target;
    out["status_kind"] = kind;
    out["magnitude"] = payload.value("magnitude", 0);
    out["duration_unit"] = payload.value("duration_unit", std::string());
    out["instance_id"] = payload.value("instance", 0);
    return out;
}

std::optional<json> ProjectStatusModified(
    const ViewBuilder& builder, const match::engine::MatchInstance& match,
    const json& payload, const Viewer& viewer) {
    const std::string kind = payload.value("status_kind", std::string());
    const std::string target =
        ResolvePlayer(match, payload.value("target", json()));
    if (!StatusVisibleTo(StatusEventVisibility(builder, kind, payload), target,
                         viewer)) {
        return std::nullopt;
    }
    json out = json::object();
    out["target"] = target;
    out["status_kind"] = kind;
    out["magnitude"] = payload.value("magnitude", 0);
    out["delta"] = payload.value("delta", 0);
    out["instance_id"] = payload.value("instance", 0);
    return out;
}

std::optional<json> ProjectStatusRemoved(
    const ViewBuilder& builder, const match::engine::MatchInstance& match,
    const json& payload, const Viewer& viewer) {
    const std::string kind = payload.value("status_kind", std::string());
    const std::string target =
        ResolvePlayer(match, payload.value("target", json()));
    if (!StatusVisibleTo(StatusEventVisibility(builder, kind, payload), target,
                         viewer)) {
        return std::nullopt;
    }
    json out = json::object();
    out["target"] = target;
    out["status_kind"] = kind;
    out["instance_id"] = payload.value("instance", 0);
    return out;
}

std::optional<json> ProjectPromptOpen(
    const match::engine::MatchInstance& match, const json& payload,
    const Viewer& viewer) {
    const std::string target =
        ResolvePlayer(match, payload.value("target", json()));
    if (!ViewerIs(viewer, target)) return std::nullopt;
    json out = json::object();
    out["prompt_id"] = payload.value("prompt_id", std::string());
    out["kind"] = payload.value("kind", std::string());
    out["payload"] =
        payload.contains("payload") ? payload["payload"] : json::object();
    out["response_schema"] = payload.contains("response_schema")
                                 ? payload["response_schema"]
                                 : json::object();
    out["deadline_ms"] =
        payload.value("deadline_ms", payload.value("timeout_ms", 0));
    return out;
}

std::optional<json> ProjectPromptClose(
    const match::engine::MatchInstance& match, const json& payload,
    const Viewer& viewer) {
    const std::string target =
        ResolvePlayer(match, payload.value("target", json()));
    if (!ViewerIs(viewer, target)) return std::nullopt;
    return json{{"prompt_id", payload.value("prompt_id", std::string())},
                {"outcome", payload.value("outcome", std::string())}};
}

std::optional<json> ProjectVisibility(
    const match::engine::MatchInstance& match, const json& payload,
    const Viewer& viewer) {
    // INFO: - the grant/revoke packet is delivered to the named viewer
    //       only. The engine key for that recipient is `viewer`.
    const std::string recipient =
        ResolvePlayer(match, payload.value("viewer", json()));
    if (!ViewerIs(viewer, recipient)) return std::nullopt;
    json out = json::object();
    out["target"] = payload.contains("target")
                        ? TargetRef(match, payload["target"])
                        : json("");
    out["aspects"] =
        payload.contains("aspects") ? payload["aspects"] : json::array();
    return out;
}

std::optional<json> ProjectSignal(const ViewBuilder& builder,
                                  const json& payload,
                                  const Viewer& viewer) {
    const std::string name = payload.value("name", std::string());
    const std::string audience = builder.SignalAudience(name);
    if (audience == "players" && viewer.is_spectator) return std::nullopt;
    if (audience == "spectators" && !viewer.is_spectator) return std::nullopt;
    json out = json::object();
    out["name"] = name;
    out["payload"] =
        payload.contains("payload") ? payload["payload"] : json::object();
    return out;
}

std::optional<json> ProjectFiltered(const ViewBuilder& builder,
                                    const std::string& type,
                                    const json& payload,
                                    const Viewer& viewer) {
    const match::engine::MatchInstance& match = builder.Match();
    const json body = payload.is_object() ? payload : json::object();
    if (type == "play_rejected") {
        return ProjectPlayRejected(match, body, viewer);
    }
    if (type == "cards_drawn") return ProjectCardsDrawn(match, body, viewer);
    if (type == "drawn_card_kept") return ProjectDrawnCardKept(match, body);
    if (type == "status_applied") {
        return ProjectStatusApplied(builder, match, body, viewer);
    }
    if (type == "status_removed") {
        return ProjectStatusRemoved(builder, match, body, viewer);
    }
    if (type == "status_modified") {
        return ProjectStatusModified(builder, match, body, viewer);
    }
    if (type == "prompt_opened") return ProjectPromptOpen(match, body, viewer);
    if (type == "prompt_answered") return ProjectPromptClose(match, body, viewer);
    if (type == "visibility_granted" || type == "visibility_revoked") {
        return ProjectVisibility(match, body, viewer);
    }
    if (type == "signal") return ProjectSignal(builder, body, viewer);
    return std::nullopt;
}

// --- the view layer snapshot visibility helpers ---------------

/** @brief Aspect bits from the frozen `ecs::Aspect` enum. */
constexpr uint32_t kAspectCount = static_cast<uint32_t>(ecs::Aspect::kCount);
constexpr uint32_t kAspectColor = static_cast<uint32_t>(ecs::Aspect::kColor);
constexpr uint32_t kAspectValue = static_cast<uint32_t>(ecs::Aspect::kValue);
constexpr uint32_t kAspectIdentity =
    static_cast<uint32_t>(ecs::Aspect::kIdentity);
constexpr uint32_t kAspectPosition =
    static_cast<uint32_t>(ecs::Aspect::kPosition);
/** Every aspect a grant can expose. */
constexpr uint32_t kAllAspects =
    kAspectCount | kAspectColor | kAspectValue | kAspectIdentity
    | kAspectPosition;
/** Aspects that turn a count-only view into an entry list. */
constexpr uint32_t kCardAspects =
    kAspectColor | kAspectValue | kAspectIdentity | kAspectPosition;

/** @brief True when any bit of `bits` is set in `mask`. */
bool HasAspect(uint32_t mask, uint32_t bits) {
    return (mask & bits) != 0u;
}

/** @brief duration unit token for a status instance. */
const char* DurationUnitToken(ecs::DurationUnit unit) {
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

/** @brief The viewer's player entity, or nullopt for a spectator. */
std::optional<ecs::Entity> ViewerPlayer(
    const match::engine::MatchInstance& match, const Viewer& viewer) {
    if (viewer.is_spectator || viewer.username.empty()) return std::nullopt;
    return match.FindPlayer(viewer.username);
}

/**
 * @brief OR of every `visibility_grant` aspect `viewer` holds on `target`.
 *
 * INFO: `expires_ms` is not read: no body in the engine interprets it yet
 *  and the view builder has no clock, so
 *       every recorded grant is treated as live. Recorded as a concern.
 */
uint32_t GrantMask(const match::engine::MatchInstance& match,
                   ecs::Entity target, ecs::Entity viewer) {
    const ecs::VisibilityGrant* grant =
        match.Store().Get<ecs::VisibilityGrant>(target);
    if (grant == nullptr) return 0u;
    uint32_t mask = 0u;
    for (const ecs::VisibilityGrant::Entry& entry : grant->entries) {
        if (entry.viewer == viewer) mask |= entry.aspect_mask;
    }
    return mask;
}

/**
 * @brief True when any entity carries a grant for this viewer.
 *
 * A snapshot that finds no grant can skip the per-card and per-pile grant
 * lookups: `GrantMask` can only return 0 when nothing grants the viewer.
 */
bool ViewerHoldsGrant(const match::engine::MatchInstance& match,
                      std::optional<ecs::Entity> viewer_entity) {
    if (!viewer_entity.has_value()) return false;
    for (ecs::Entity target :
         match.Store().EntitiesWith<ecs::VisibilityGrant>()) {
        const ecs::VisibilityGrant* grant =
            match.Store().Get<ecs::VisibilityGrant>(target);
        if (grant == nullptr) continue;
        for (const ecs::VisibilityGrant::Entry& entry : grant->entries) {
            if (entry.viewer == *viewer_entity) return true;
        }
    }
    return false;
}

/**
 * @brief One card entry carrying exactly the aspects `mask` exposes.
 *
 * `identity` adds the compact wire id and the frozen kind id; `color` /
 * `value` add the content facts; `position` adds the in-zone ordinal.
 * `can_play` is only ever set for the viewer's own hand.
 */
json CardEntry(const match::engine::MatchInstance& match, ecs::Entity card,
               uint32_t mask, bool can_play, bool with_playable) {
    const ecs::EntityStore& store = match.Store();
    json out = json::object();
    if (HasAspect(mask, kAspectPosition)) {
        const ecs::InZone* zone = store.Get<ecs::InZone>(card);
        out["slot"] = zone == nullptr ? 0u : zone->ordinal;
    }
    const ecs::CardIdentity* identity = store.Get<ecs::CardIdentity>(card);
    const std::string kind =
        identity == nullptr ? std::string() : identity->kind_id;
    if (HasAspect(mask, kAspectIdentity)) {
        const std::optional<ecs::CompactCardV2> id =
            match.Registries().CardId(card);
        if (id.has_value()) out["card"] = id->bits;
        if (identity != nullptr) out["kind"] = kind;
    }
    if (HasAspect(mask, kAspectColor) || HasAspect(mask, kAspectValue)) {
        const auto facts = match.Assembly().CardFacts().find(kind);
        if (facts != match.Assembly().CardFacts().end()) {
            if (HasAspect(mask, kAspectColor)) {
                out["color"] = facts->second.color;
            }
            if (HasAspect(mask, kAspectValue)) {
                out["value"] = facts->second.value;
            }
        }
    }
    if (with_playable) out["can_play"] = can_play;
    return out;
}

/**
 * @brief One card's `can_play` verdict from the snapshot's PlayEvaluator.
 *
 * The single legality authority owns the decision: while a
 * window is open the evaluator answers through `CanRespond`, otherwise
 * through `CanPlayInTurn`. `window` is the live window state (null when no
 * window is open) and `filters` are its members' `respond_with` filters.
 */
bool EvaluatorCanPlay(const match::engine::PlayEvaluator& evaluator,
                      ecs::Entity player, ecs::Entity card,
                      const ecs::WindowState* window,
                      const std::vector<
                          match::engine::PlayEvaluator::WindowView::Member>&
                          filters) {
    if (window == nullptr || filters.empty()) {
        return evaluator.CanPlayInTurn(player, card);
    }
    return evaluator.CanRespond(
        match::engine::PlayEvaluator::WindowView{
            window->responders, window->responses, filters},
        player, card);
}

/**
 * @brief Visible hand entries, or nullopt when only the count is visible.
 *
 * A spectator sees every aspect unless the owner opted into
 * privacy mode; a player sees their own hand in full and any
 * other hand through `VisibilityGrant` aspects (the hand entity's grants OR
 * each card's own grants, so a `choose_card` reveal survives the snapshot).
 */
std::optional<json> BuildHand(const match::engine::MatchInstance& match,
                              const match::engine::PlayEvaluator& evaluator,
                              const Viewer& viewer,
                              const SnapshotOptions& options,
                              ecs::Entity player,
                              std::optional<ecs::Entity> viewer_entity,
                              bool viewer_holds_grant) {
    const ecs::Hand* hand = match.Store().Get<ecs::Hand>(player);
    if (hand == nullptr) return std::nullopt;

    const bool own =
        viewer_entity.has_value() && *viewer_entity == player;
    uint32_t hand_mask = 0u;
    if (viewer.director) {
        hand_mask = kAllAspects;
    } else if (viewer.is_spectator) {
        const ecs::PlayerInfo* info =
            match.Store().Get<ecs::PlayerInfo>(player);
        hand_mask = viewer.SeesCardBacksOf(
                        info == nullptr ? std::string() : info->username)
                        ? 0u
                        : kAllAspects;
    } else if (own) {
        hand_mask = kAllAspects;
    } else if (viewer_holds_grant) {
        hand_mask = GrantMask(match, player, *viewer_entity);
    }

    // INFO: `can_play` is own-hand only. While a window is open the
    //       window state is resolved once for the whole hand, not per card.
    const ecs::WindowState* window = nullptr;
    std::vector<match::engine::PlayEvaluator::WindowView::Member> filters;
    if (own && match.WindowOpen()) {
        window = match.Store().Get<ecs::WindowState>(match.Registries().match);
        filters = match.WindowFilters();
    }

    json out = json::array();
    for (ecs::Entity card : hand->cards) {
        uint32_t mask = hand_mask;
        if (!viewer.director && !viewer.is_spectator && viewer_holds_grant
            && !own) {
            mask |= GrantMask(match, card, *viewer_entity);
        }
        if (!HasAspect(mask, kCardAspects)) continue;
        const bool playable =
            own
            && EvaluatorCanPlay(evaluator, player, card, window, filters);
        out.push_back(CardEntry(match, card, mask, playable, own));
    }
    if (own || !out.empty()) return out;
    return std::nullopt;
}

/** @brief Statuses on `player` visible to `viewer`. */
json BuildStatuses(const ViewBuilder& builder,
                   const match::engine::MatchInstance& match,
                   const Viewer& viewer, const SnapshotOptions& options,
                   ecs::Entity player,
                   std::optional<ecs::Entity> viewer_entity) {
    const ecs::PlayerInfo* info = match.Store().Get<ecs::PlayerInfo>(player);
    const std::string owner =
        info == nullptr ? std::string() : info->username;

    json out = json::array();
    for (const ecs::Status& status :
         match::status::List(match.Store(), player)) {
        // INFO: the definition's visibility owns who sees the badge; an
        //       instance-level hidden flag keeps the legacy meaning.
        const std::string visibility =
            status.hidden ? "hidden"
                          : builder.StatusVisibility(status.status_id);
        if (!StatusVisibleTo(visibility, owner, viewer)) continue;
        json entry =
            json{{"status_kind", status.status_id},
                 {"magnitude", status.magnitude},
                 {"duration_unit", DurationUnitToken(status.duration.unit)},
                 {"instance_id", status.instance_id}};
        // INFO: the client renders the badge from the loaded definition
        //       (`icon`/`label`/`badge`), not a hardcoded status table.
        if (const match::modload::StatusDef* definition =
                builder.StatusDefinition(status.status_id);
            definition != nullptr && definition->display.is_object()
            && !definition->display.empty()) {
            entry["display"] = definition->display;
        }
        out.push_back(std::move(entry));
    }
    return out;
}

/** @brief The viewer-independent head of one player row. */
json BuildPlayerHeader(const match::engine::MatchInstance& match,
                       const SnapshotOptions& options, ecs::Entity player) {
    const ecs::PlayerInfo* info = match.Store().Get<ecs::PlayerInfo>(player);
    const ecs::Hand* hand = match.Store().Get<ecs::Hand>(player);
    const ecs::TurnState* turn = match.Store().Get<ecs::TurnState>(player);

    static const std::string kNoUsername;
    const std::string& username =
        info == nullptr ? kNoUsername : info->username;
    json entry = json::object();
    entry["username"] = username;
    entry["seat"] = info == nullptr ? 0u : info->seat;
    entry["is_bot"] = info != nullptr && info->is_bot;
    // INFO: the public avatar loadout (spec 1D), frozen at match start. Null
    //       for bots and for seats assembled without one.
    entry["loadout"] = info == nullptr ? json(nullptr) : info->loadout;
    // INFO: display-only avatar-strip override (Creative skin op); turn
    //       logic keeps reading `is_bot`, never this.
    const auto skin = options.skin_overrides.find(username);
    if (skin != options.skin_overrides.end()) entry["skin"] = skin->second;
    entry["is_current"] = turn != nullptr && turn->is_current;
    entry["card_count"] = hand == nullptr ? 0 : hand->cards.size();
    // INFO: how many connected spectators watch THIS player's POV. Lobby-owned
    //       (SnapshotOptions); absent means nobody is watching this seat.
    const auto watchers = options.spectator_counts.find(username);
    entry["spectator_count"] = watchers == options.spectator_counts.end() ? 0 : watchers->second;
    return entry;
}

/** @brief One player row: identity, public counters, hand + statuses. */
json BuildPlayer(const ViewBuilder& builder,
                 const match::engine::MatchInstance& match,
                 const match::engine::PlayEvaluator& evaluator,
                 const Viewer& viewer, const SnapshotOptions& options,
                 ecs::Entity player,
                 std::optional<ecs::Entity> viewer_entity,
                 bool viewer_holds_grant) {
    json entry = BuildPlayerHeader(match, options, player);
    const std::optional<json> hand_json = BuildHand(
        match, evaluator, viewer, options, player, viewer_entity,
        viewer_holds_grant);
    if (hand_json.has_value()) entry["hand"] = *hand_json;
    entry["statuses"] =
        BuildStatuses(builder, match, viewer, options, player, viewer_entity);
    return entry;
}

/**
 * @brief One pile: count always, top for discard, cards when granted.
 *
 * Base visibility: draw pile count only, discard top identity + count.
 * A `VisibilityGrant` on the pile entity (or a spectator on the discard
 * pile) exposes
 * the listed cards with the granted aspects.
 */
json BuildPile(const match::engine::MatchInstance& match, const Viewer& viewer,
               ecs::Entity pile, std::optional<ecs::Entity> viewer_entity,
               bool is_discard, bool viewer_holds_grant) {
    // INFO: the draw pile has no owner, so a spectator never gets its order.
    const ecs::PileContents* contents =
        match.Store().Get<ecs::PileContents>(pile);
    json out = json::object();
    const std::size_t count =
        contents == nullptr ? 0 : contents->cards.size();
    out["count"] = count;

    if (is_discard && contents != nullptr && !contents->cards.empty()) {
        out["top"] = CardEntry(match, contents->cards.back(),
                               kAspectIdentity | kAspectColor | kAspectValue,
                               false, false);
    }

    uint32_t mask = 0u;
    if (viewer.is_spectator) {
        mask = is_discard ? kAllAspects : 0u;
    } else if (viewer_holds_grant) {
        mask = GrantMask(match, pile, *viewer_entity);
    }
    if (HasAspect(mask, kCardAspects) && contents != nullptr) {
        json cards = json::array();
        for (ecs::Entity card : contents->cards) {
            cards.push_back(CardEntry(match, card, mask, false, false));
        }
        out["cards"] = std::move(cards);
    }
    return out;
}

/**
 * @brief The open response window in its uniform wire shape, or null.
 *
 * Every offer keeps the card of a losing response: redaction is per viewer.
 */
json BuildWindowShell(const match::engine::MatchInstance& match) {
    if (!match.WindowOpen()) return json(nullptr);
    const json window = match.ExportWindow();
    if (!window.is_object()) return json(nullptr);

    json responses = json::array();
    if (window.contains("responses") && window["responses"].is_array()) {
        for (const json& response : window["responses"]) {
            json entry = json::object();
            // INFO: `player` is dual-shape, same as the event projection.
            entry["player"] =
                ResolvePlayer(match, response.value("player", json()));
            if (response.value("pass", false)) {
                entry["passed"] = true;
            } else if (response.contains("card")) {
                // INFO: a losing offer stays in its owner's hand, so only the
                //       owner may see which card it was.
                entry["card"] = CardBitsFor(match, response["card"]);
            }
            entry["outcome"] = response.value("outcome", std::string());
            responses.push_back(std::move(entry));
        }
    }
    json out =
        json{{"window_id", std::to_string(window.value("id", 0))},
             {"deadline_ms", window.value("deadline_ms", 0)},
             {"duration_ms", window.value("duration_ms", 0)},
             {"targets", window.value("responders", json::array())},
             {"eligible_filter_digest",
              window.value("filter_digest", std::string())},
             {"kind", window.value("kind", std::string("generic"))},
             {"kinds", window.value("kinds", json::array({"generic"}))},
             {"responses", std::move(responses)}};
    if (window.value("hold_ms", int64_t{0}) > 0) {
        out["hold_ms"] = window["hold_ms"];
    }
    return out;
}

/** @brief Drop a losing offer's card unless `viewer` made that offer. */
void RedactLostOfferCards(json& window, const Viewer& viewer) {
    if (!window.is_object() || !window.contains("responses")
        || !window["responses"].is_array()) {
        return;
    }
    for (json& entry : window["responses"]) {
        if (!entry.contains("card")) continue;
        if (entry.value("outcome", std::string()) != "lost") continue;
        if (!ViewerIs(viewer, entry.value("player", std::string()))) {
            entry.erase("card");
        }
    }
}

/** @brief The open response window as `viewer` may see it, or null. */
json BuildWindow(const match::engine::MatchInstance& match,
                 const Viewer& viewer) {
    json window = BuildWindowShell(match);
    RedactLostOfferCards(window, viewer);
    return window;
}

/**
 * @brief The draw debt a viewer may see.
 *
 * Follows the rule of `status_applied`: a hidden debt counts for the seat
 * that owns it only. Another seat and a spectator get the visible debt.
 */
int64_t VisibleDrawDebt(const ViewBuilder& builder,
                        const match::engine::MatchInstance& match,
                        std::optional<ecs::Entity> viewer_entity) {
    int64_t total = 0;
    const std::string debt_id =
        match::ops::DrawDebtStatusId(&match.Registries());
    for (ecs::Entity player : match.Registries().players) {
        for (const ecs::Status& status :
             match::status::List(match.Store(), player)) {
            if (status.status_id != debt_id) continue;
            const bool hidden =
                builder.StatusHidden(status.status_id) || status.hidden;
            const bool owner =
                viewer_entity.has_value() && *viewer_entity == player;
            if (!hidden || owner) total += status.magnitude;
        }
    }
    return total;
}

/**
 * @brief The engine-owned values a late joiner reads instead of rebuilding.
 *
 * Every value comes from the engine, and the viewer sees only what the
 * snapshot already shows it: `hold` carries the card for its owner only, and
 * the timers and the debt are public table state.
 *
 * INFO: `streaks` holds the current value of every `uni` streak, not only the
 *       requested ones. `near_win` holds the derived event windows, keyed by
 *       the event id (`near_win_entered`): `{target, open}`. The windows are
 *       engine-owned state, not streak values, because closing a window
 *       compares an event with the seat of the window; a matcher cannot.
 *       `blocked` has no state of its own: it reads the window.
 */
json BuildContext(const match::engine::MatchInstance& match,
                  const json& state, int64_t draw_debt, json hold,
                  const EventSink& sink) {
    const int64_t now_ms = match.Timers().Turn().Now();
    const auto remaining_until = [now_ms](int64_t deadline_ms) {
        return deadline_ms > now_ms ? deadline_ms - now_ms : int64_t{0};
    };

    const int64_t turn_deadline_ms = state["turn_deadline_ms"].get<int64_t>();
    // INFO: an open window suspends the turn clock (deadline 0); the engine
    //       then holds the time that is left for the turn.
    // INFO: the saved remainder is negative when the deadline had passed
    //       before the window opened.
    const int64_t turn_remaining_ms =
        turn_deadline_ms > 0
            ? remaining_until(turn_deadline_ms)
            : std::max<int64_t>(match.Timers().Turn().RemainingMs(), 0);
    int64_t window_deadline_ms = 0;
    if (state["window"].is_object()) {
        window_deadline_ms = state["window"].value("deadline_ms", int64_t{0});
    }

    json context = json::object();
    context["active_color"] = state["active_type"];
    context["direction"] = state["direction"];
    context["draw_debt"] = draw_debt;
    context["hold"] = std::move(hold);
    context["timers"] =
        json{{"turn_deadline_ms", turn_deadline_ms},
             {"turn_remaining_ms", turn_remaining_ms},
             {"window_deadline_ms", window_deadline_ms},
             {"window_remaining_ms", remaining_until(window_deadline_ms)}};
    context["last_event_sequence"] =
        sink.NextSeq() == 0 ? json(nullptr) : json(sink.NextSeq() - 1);
    context["streaks"] = match.Streaks().AllValues();
    const json windows = match.Derived().WindowsContext();
    if (!windows.is_null()) context["near_win"] = windows;
    return context;
}

/** @brief The viewer's own open op-input prompt, if any (target only). */
json BuildPrompts(const match::engine::MatchInstance& match,
                  const Viewer& viewer) {
    json out = json::array();
    const std::optional<json> pending = match.PendingInput();
    if (!pending.has_value() || !pending->is_object()) return out;
    const std::string target =
        ResolvePlayer(match, pending->value("target", json()));
    if (!ViewerIs(viewer, target)) return out;

    const json body = pending->value("payload", json::object());
    json prompt = json::object();
    prompt["prompt_id"] = pending->value("kind", std::string("prompt"));
    prompt["kind"] = pending->value("kind", std::string());
    prompt["payload"] = body.is_object() ? body : json::object();
    prompt["response_schema"] =
        body.is_object() && body.contains("response_schema")
            ? body["response_schema"]
            : json::object();
    prompt["deadline_ms"] = pending->value("deadline_ms", int64_t{0});
    prompt["duration_ms"] = pending->value("duration_ms", int64_t{0});
    out.push_back(std::move(prompt));
    return out;
}

/**
 * @brief The pending prompt's clock, visible to every viewer.
 *
 * Only the timer (same absolute convention as `prompts[]`), never the payload
 * or the target, so observers can see a wait they cannot answer. Null when no
 * prompt is pending.
 */
json BuildPromptWait(const match::engine::MatchInstance& match) {
    const std::optional<json> pending = match.PendingInput();
    if (!pending.has_value() || !pending->is_object()) return json();
    return json{{"deadline_ms", pending->value("deadline_ms", int64_t{0})},
                {"duration_ms", pending->value("duration_ms", int64_t{0})}};
}

/**
 * @brief The non-default card overrides `viewer` may see, in registry order.
 *
 * Each entry is `{card, members, properties}` redacted per viewer. The array
 * is empty when no entry survives, which is the caller's signal to omit the
 * `card_state` key.
 */
json BuildCardState(const match::engine::MatchInstance& match,
                    const Viewer& viewer) {
    const match::engine::MatchRegistries& registries = match.Registries();
    const ecs::EntityStore& store = match.Store();
    json card_state = json::array();
    // INFO: a card state is rare; with none present the per-card lookups are
    //       skipped, and the array order still follows `registries.cards`.
    const bool any_card_state =
        !store.EntitiesWith<ecs::CardState>().empty();
    for (ecs::Entity card : registries.cards) {
        if (!any_card_state) break;
        const ecs::CardState* component = store.Get<ecs::CardState>(card);
        if (component == nullptr) continue;
        const ecs::InZone* in_zone = store.Get<ecs::InZone>(card);
        // INFO: a limbo card has no public snapshot identity. A draw-pile
        //       card may carry one only through a per-viewer identity grant;
        //       `IsCardHiddenFrom` below enforces that.
        if (in_zone == nullptr
            || !CardStateIdentityAllowed(in_zone->zone.kind)) {
            continue;
        }
        // INFO: a seated director sees another player's hand through x-ray,
        //       so show the public state for that hand as well. Owner and
        //       strict_owner values still follow the holder rule below.
        const bool director_hand =
            viewer.director && in_zone->zone.kind == ecs::ZoneKind::kHand;
        if (IsCardHiddenFrom(match, card, viewer) && !director_hand) continue;
        const std::optional<ecs::CompactCardV2> identity =
            registries.CardId(card);
        if (!identity.has_value()) continue;

        std::string holder;
        if (in_zone->zone.kind == ecs::ZoneKind::kHand) {
            const ecs::PlayerInfo* info =
                store.Get<ecs::PlayerInfo>(in_zone->zone.owner);
            if (info != nullptr) holder = info->username;
        }
        // INFO: `owner` reaches the holder and a privacy-off spectator (the
        //       Task 8 semantics); `strict_owner` reaches the holder seat
        //       only and never a spectator; a missing visibility is `hidden`.
        const auto visible_to = [&](const std::string& visibility) {
            if (visibility == "public") return true;
            if (visibility == "owner") {
                SeatRoles roles;
                roles.owner = holder;
                return AudienceAllows(Audience::kOwner, roles, viewer);
            }
            if (visibility == "strict_owner") {
                return ViewerIs(viewer, holder);
            }
            return false;
        };

        std::string kind_id;
        if (const ecs::CardIdentity* card_identity =
                store.Get<ecs::CardIdentity>(card)) {
            kind_id = card_identity->kind_id;
        }
        json members = json::object();
        for (const auto& [slot, member] : component->member_overrides) {
            const auto dealt_kind =
                registries.content->kind_slot_members.find(kind_id);
            if (dealt_kind != registries.content->kind_slot_members.end()) {
                const auto dealt = dealt_kind->second.find(slot);
                if (dealt != dealt_kind->second.end()
                    && dealt->second == member) {
                    continue;
                }
            }
            const auto attribute = registries.content->member_attribute.find(member);
            if (attribute == registries.content->member_attribute.end()) continue;
            const auto visibility =
                registries.content->attribute_visibility.find(attribute->second);
            if (visibility == registries.content->attribute_visibility.end()) continue;
            if (!visible_to(visibility->second)) continue;
            members[slot] = member;
        }

        json properties = json::object();
        for (const auto& [property_id, value] : component->properties) {
            const auto property = registries.content->card_properties.find(property_id);
            if (property == registries.content->card_properties.end()) continue;
            if (value == property->second.default_value) continue;
            // INFO: a non-synced property never reaches the wire, even when
            //       its visibility is public.
            if (!property->second.sync_to_clients) continue;
            if (!visible_to(property->second.visibility)) continue;
            properties[property_id] = value;
        }

        if (members.empty() && properties.empty()) continue;
        card_state.push_back(json{{"card", identity->bits},
                                  {"members", std::move(members)},
                                  {"properties", std::move(properties)}});
    }
    return card_state;
}

/** @brief The causal-frame actor of an engine descriptor, or empty. */
std::string FrameActor(const json& engine_event) {
    const json frame = engine_event.value("causal_frame", json::object());
    return frame.contains("actor") && frame["actor"].is_string()
               ? frame["actor"].get<std::string>()
               : std::string();
}

}  // namespace

/**
 * @brief One engine descriptor with every recipient-shared part resolved.
 *
 * `type`, `payload`, `roles`, `public_body` and `frame` are the same for every
 * recipient; `BuildEventBody` adds only the audience-dependent half.
 */
class ViewBuilder::PreparedEvent {
public:
    /** False when no recipient can see the descriptor at all. */
    bool valid = false;
    /** True for a mod event, whose wire `id` is the mod event id. */
    bool mod_event = false;
    /** True for a per-recipient projection (`IsFilteredType` or a mod event). */
    bool filtered = false;
    /** True when the body carries a per-stream value (`roll_ordinal`). */
    bool per_stream = false;
    /** Engine type token. */
    std::string type;
    /** Wire `id` of a mod event. */
    std::string mod_id;
    /** Causal-frame actor; empty for the table. */
    std::string actor;
    /** Descriptor body, before projection. */
    nlohmann::json payload;
    /** The seats this event fills. */
    SeatRoles roles;
    /** The `all`-visibility projection; absent for a filtered event. */
    std::optional<nlohmann::json> public_body;
    /** Envelope fields every recipient shares. */
    EventPacketFrame frame;
};

std::shared_ptr<const ViewBuilder::PreparedEvent> ViewBuilder::PrepareEvent(
    const nlohmann::json& engine_event) const {
    auto prepared = std::make_shared<PreparedEvent>();
    std::string type;
    json payload;
    if (!DescriptorBody(engine_event, type, payload)) return prepared;
    prepared->valid = true;
    prepared->type = type;
    prepared->payload = std::move(payload);
    prepared->actor = FrameActor(engine_event);
    // INFO: the per-stream roll ordinal lives in the body, not the envelope.
    prepared->per_stream = type == "outcome_rolled";

    EventPacketFrame& frame = prepared->frame;
    if (type == "mod_event") {
        prepared->mod_event = true;
        prepared->filtered = true;
        prepared->mod_id = prepared->payload.value("id", std::string());
        frame.id_json = json(prepared->mod_id).dump();
    } else {
        frame.id_json = json(type).dump();
    }

    const json causal = engine_event.value("causal_frame", json::object());
    if (causal.contains("actor") && causal["actor"].is_string()) {
        frame.has_actor = true;
        frame.actor_json = causal["actor"].dump();
    }
    if (engine_event.contains("context")
        && engine_event["context"].is_object()) {
        frame.has_context = true;
        frame.context_json = engine_event["context"].dump();
    }
    if (causal.contains("turn")) {
        frame.has_turn = true;
        frame.turn_json = causal["turn"].dump();
    }
    if (causal.contains("round")) {
        frame.has_round = true;
        frame.round_json = causal["round"].dump();
    }

    if (!prepared->mod_event) {
        prepared->roles = ResolveSeatRoles(match_, type, prepared->payload,
                                           prepared->actor);
        if (IsFilteredType(type)) {
            prepared->filtered = true;
        } else {
            prepared->public_body =
                ProjectPublicEvent(type, prepared->payload, match_);
            prepared->valid = prepared->public_body.has_value();
        }
    }
    return prepared;
}

std::optional<nlohmann::json> ViewBuilder::BuildEventBody(
    const PreparedEvent& prepared, const Viewer& viewer) const {
    if (!prepared.valid) return std::nullopt;
    if (prepared.mod_event) {
        return ProjectModEventForViewer(match_, prepared.payload,
                                        prepared.actor, viewer);
    }
    if (prepared.filtered) {
        const std::optional<json> projected =
            ProjectFiltered(*this, prepared.type, prepared.payload, viewer);
        if (!projected.has_value()) return std::nullopt;
        json body = ProjectForViewer(match_, prepared.type, *projected,
                                     prepared.roles, viewer);
        if (body.empty()) return std::nullopt;
        return body;
    }
    // INFO: an empty projection means no field may reach this viewer; drop
    //       the event and do not let it consume a sequence.
    json body = ProjectForViewer(match_, prepared.type, *prepared.public_body,
                                 prepared.roles, viewer);
    if (body.empty()) return std::nullopt;
    return body;
}

const EventPacketFrame& ViewBuilder::EventFrame(
    const PreparedEvent& prepared) const {
    return prepared.frame;
}

bool ViewBuilder::EventBodyIsPerStream(const PreparedEvent& prepared) const {
    return prepared.per_stream;
}

ViewBuilder::ViewBuilder(
    const match::engine::MatchInstance& match,
    const std::vector<match::modload::LoadedMod>& mods)
    : match_(match) {
    for (const match::modload::LoadedMod& mod : mods) {
        for (const match::modload::StatusDef& status : mod.statuses) {
            status_defs_[status.status_id] = status;
        }
        if (!mod.manifest.signals.is_array()) continue;
        for (const json& signal : mod.manifest.signals) {
            if (!signal.is_object()) continue;
            const std::string name = signal.value("name", std::string());
            if (name.empty()) continue;
            std::string audience = "all";
            if (signal.contains("audience") && signal["audience"].is_string()) {
                audience = signal["audience"].get<std::string>();
            }
            signal_audience_[name] = audience;
        }
    }
}

std::vector<nlohmann::json> ViewBuilder::BuildPackets(
    const Viewer& viewer) const {
    EventSink sink;
    std::vector<json> packets;
    for (const json& event : match_.Events()) {
        const std::optional<json> wrapped = Wrap(event, viewer, sink);
        if (wrapped.has_value()) packets.push_back(*wrapped);
    }
    return packets;
}

std::optional<nlohmann::json> ViewBuilder::Wrap(
    const nlohmann::json& engine_event, const Viewer& viewer,
    EventSink& sink) const {
    const std::shared_ptr<const PreparedEvent> prepared =
        PrepareEvent(engine_event);
    std::optional<json> body = BuildEventBody(*prepared, viewer);
    if (!body.has_value()) return std::nullopt;
    json envelope =
        sink.WrapEngineEvent(prepared->type, std::move(*body), engine_event);
    // INFO: the `id` of a mod event names the mod event, not the engine type.
    if (prepared->mod_event) envelope["id"] = prepared->mod_id;
    return envelope;
}

nlohmann::json ViewBuilder::BuildTail(const Viewer& viewer,
                                      const EventTail& tail) const {
    EventSink replay_sink;
    json envelopes = json::array();
    for (const TailEntry& entry : tail.Entries()) {
        std::optional<json> wrapped =
            Wrap(entry.Event(), viewer, replay_sink);
        if (!wrapped.has_value()) continue;
        (*wrapped)["replayed"] = true;
        envelopes.push_back(std::move(*wrapped));
    }
    return envelopes;
}

std::optional<nlohmann::json> ViewBuilder::BuildPendingPrompt(
    const Viewer& viewer, EventSink& sink) const {
    const std::optional<json> pending = match_.PendingInput();
    if (!pending.has_value() || !pending->is_object()) return std::nullopt;
    const std::string target =
        ResolvePlayer(match_, pending->value("target", json()));
    if (!ViewerIs(viewer, target)) return std::nullopt;
    const std::string kind = pending->value("kind", std::string());
    const json body = pending->value("payload", json::object());
    json out = json::object();
    out["prompt_id"] = kind.empty() ? std::string("prompt") : kind;
    out["kind"] = kind;
    out["payload"] = body.is_object() ? body : json::object();
    out["response_schema"] =
        body.is_object() && body.contains("response_schema")
            ? body["response_schema"]
            : json::object();
    out["deadline_ms"] =
        body.is_object() ? body.value("timeout_ms", 0) : 0;
    // INFO: the prompt clock the server enforces, known even though the
    //       packet leaves before the deadline is armed.
    out["duration_ms"] = pending->value("duration_ms", int64_t{0});
    return sink.Wrap("prompt_opened", out);
}

nlohmann::json ViewBuilder::BuildSnapshot(const Viewer& viewer,
                                          const EventSink& sink) const {
    return BuildSnapshot(viewer, sink, SnapshotOptions{});
}

namespace {

/** @brief Drop a hold/choice `card` unless `viewer` made that choice. */
void RedactOwnedChoice(json& choice, const Viewer& viewer) {
    if (!choice.is_object() || !choice.contains("card")) return;
    if (ViewerIs(viewer, choice.value("player", std::string()))) return;
    choice.erase("card");
}

}  // namespace

class ViewBuilder::SnapshotBase {
public:
    explicit SnapshotBase(const match::engine::MatchInstance& match)
        : evaluator(match) {}

    /**
     * The shared envelope; `FillSeat` writes one viewer's fields into it.
     * `BuildSnapshotTemplate` marks the seat slots in place for one dump and
     * restores every value before it returns, which is why it takes the base
     * by non-const reference.
     */
    nlohmann::json document;
    /** The tick's legality authority, shared by every seat. */
    match::engine::PlayEvaluator evaluator;
    /** The open window with every offer's card; redacted per seat. */
    nlohmann::json window;
    /** The parked play/keep choice with its card; redacted per seat. */
    nlohmann::json hold;
    /** The unredacted `pending_play_drawn` row. */
    nlohmann::json pending_play_drawn;
};

nlohmann::json ViewBuilder::BuildSnapshot(
    const Viewer& viewer, const EventSink& sink,
    const SnapshotOptions& options) const {
    const std::shared_ptr<SnapshotBase> base = BuildSnapshotBase(options);
    FillSeat(base->document, *base, viewer, sink, options);
    return std::move(base->document);
}

const nlohmann::json& ViewBuilder::BuildSnapshot(
    SnapshotBase& base, const Viewer& viewer, const EventSink& sink,
    const SnapshotOptions& options) const {
    FillSeat(base.document, base, viewer, sink, options);
    return base.document;
}

std::shared_ptr<ViewBuilder::SnapshotBase> ViewBuilder::BuildSnapshotBase(
    const SnapshotOptions& options) const {
    const match::engine::MatchInstance& match = match_;
    const match::engine::MatchRegistries& registries = match.Registries();
    const ecs::EntityStore& store = match.Store();

    json state = json::object();
    state["status"] = match.IsMatchOver() ? "finished" : "playing";
    if (const ecs::MatchMeta* meta =
            store.Get<ecs::MatchMeta>(registries.match)) {
        state["round"] = meta->round;
        state["direction"] = static_cast<int>(meta->direction);
    } else {
        state["round"] = 0u;
        state["direction"] = 1;
    }
    if (const ecs::ActiveTypeReq* active =
            store.Get<ecs::ActiveTypeReq>(registries.match);
        active != nullptr && active->type.has_value()) {
        state["active_type"] = *active->type;
    } else {
        state["active_type"] = nullptr;
    }
    state["current_player"] = match.GetCurrentPlayerUsername();
    state["winner"] = match.GetWinner();
    state["placements"] = match.GetPlacements();
    state["mode"] = match.GetMode();
    state["race_target"] = match.GetRaceTarget();

    int64_t turn_deadline_ms = 0;
    if (const std::optional<ecs::Entity> current = match.GetCurrentPlayer();
        current.has_value()) {
        if (const ecs::TurnState* turn = store.Get<ecs::TurnState>(*current)) {
            turn_deadline_ms = turn->turn_deadline_ms;
        }
    }
    state["turn_deadline_ms"] = turn_deadline_ms;
    state["server_now_ms"] = match.Timers().Turn().Now();

    const std::string debt_id = match::ops::DrawDebtStatusId(&registries);
    int64_t pending_draws = 0;
    for (ecs::Entity player : registries.players) {
        if (const ecs::Status* debt =
                match::status::Find(store, player, debt_id)) {
            pending_draws += debt->magnitude;
        }
    }
    state["pending_draws"] = pending_draws;

    // INFO: a playable voluntary draw parks a play/keep choice. The base
    //       carries the card; a per-seat build drops it for every other seat.
    json hold = nullptr;
    json pending_play = nullptr;
    if (const std::optional<match::engine::PendingPlayDrawn>& pending =
            match.PendingPlayDrawnState();
        pending.has_value()) {
        json choice = json::object();
        const ecs::PlayerInfo* info =
            store.Get<ecs::PlayerInfo>(pending->player);
        choice["player"] = info == nullptr ? std::string() : info->username;
        if (const std::optional<ecs::CompactCardV2> id =
                registries.CardId(pending->card);
            id.has_value()) {
            choice["card"] = id->bits;
        }
        hold = choice;
        hold["held"] = true;
        pending_play = std::move(choice);
    }
    state["pending_play_drawn"] = pending_play;

    json players = json::array();
    for (ecs::Entity player : registries.players) {
        players.push_back(BuildPlayerHeader(match, options, player));
    }
    state["players"] = std::move(players);
    const json window = BuildWindowShell(match);
    state["window"] = window;
    // INFO: the sequence of the last client event is per recipient; the base
    //       writes the empty-stream value and every seat overwrites it.
    EventSink watermark;
    state["context"] = BuildContext(match, state, 0, hold, watermark);
    if (json prompt_wait = BuildPromptWait(match); !prompt_wait.is_null()) {
        state["prompt_wait"] = std::move(prompt_wait);
    }
    state["spectator_count"] = options.spectator_count;

    auto base = std::make_shared<SnapshotBase>(match);
    base->window = window;
    base->hold = std::move(hold);
    base->pending_play_drawn = std::move(pending_play);
    base->document = json{{"action", "match_state_updated"},
                          {"match_state", std::move(state)}};
    return base;
}

ViewBuilder::SeatValues ViewBuilder::ComputeSeatValues(
    const SnapshotBase& base, const Viewer& viewer, const EventSink& sink,
    const SnapshotOptions& options) const {
    const match::engine::MatchInstance& match = match_;
    const match::engine::MatchRegistries& registries = match.Registries();
    const std::optional<ecs::Entity> viewer_entity =
        ViewerPlayer(match, viewer);
    const bool viewer_holds_grant = ViewerHoldsGrant(match, viewer_entity);

    SeatValues values;
    const std::vector<ecs::Entity>& seats = registries.players;
    for (std::size_t index = 0; index < seats.size(); ++index) {
        values.hands.push_back(
            BuildHand(match, base.evaluator, viewer, options, seats.at(index),
                      viewer_entity, viewer_holds_grant));
        values.statuses.push_back(BuildStatuses(
            *this, match, viewer, options, seats.at(index), viewer_entity));
    }
    values.draw_pile = BuildPile(match, viewer, registries.draw_pile,
                                 viewer_entity, false, viewer_holds_grant);
    values.discard_pile = BuildPile(match, viewer, registries.discard_pile,
                                    viewer_entity, true, viewer_holds_grant);
    values.window = base.window;
    RedactLostOfferCards(values.window, viewer);
    values.draw_debt = VisibleDrawDebt(*this, match, viewer_entity);
    values.hold = base.hold;
    RedactOwnedChoice(values.hold, viewer);
    values.pending_play_drawn = base.pending_play_drawn;
    RedactOwnedChoice(values.pending_play_drawn, viewer);
    values.last_event_sequence =
        sink.NextSeq() == 0 ? json(nullptr) : json(sink.NextSeq() - 1);
    values.prompts = BuildPrompts(match, viewer);
    json card_state = BuildCardState(match, viewer);
    if (!card_state.empty()) values.card_state = std::move(card_state);
    values.seq_watermark = sink.NextSeq();
    if (options.tail != nullptr) values.tail = BuildTail(viewer, *options.tail);
    return values;
}

void ViewBuilder::FillSeat(nlohmann::json& document, const SnapshotBase& base,
                           const Viewer& viewer, const EventSink& sink,
                           const SnapshotOptions& options) const {
    SeatValues values = ComputeSeatValues(base, viewer, sink, options);
    json& state = document["match_state"];
    json& players = state["players"];
    for (std::size_t index = 0; index < values.hands.size(); ++index) {
        json& row = players.at(index);
        if (values.hands[index].has_value()) {
            row["hand"] = std::move(*values.hands[index]);
        } else {
            row.erase("hand");
        }
        row["statuses"] = std::move(values.statuses[index]);
    }
    state["draw_pile"] = std::move(values.draw_pile);
    state["discard_pile"] = std::move(values.discard_pile);
    state["window"] = std::move(values.window);
    json& context = state["context"];
    context["draw_debt"] = std::move(values.draw_debt);
    context["hold"] = std::move(values.hold);
    state["pending_play_drawn"] = std::move(values.pending_play_drawn);
    context["last_event_sequence"] = std::move(values.last_event_sequence);
    state["prompts"] = std::move(values.prompts);
    if (values.card_state.has_value()) {
        state["card_state"] = std::move(*values.card_state);
    } else {
        state.erase("card_state");
    }
    state["seq_watermark"] = std::move(values.seq_watermark);
    if (values.tail.has_value()) {
        state["tail"] = std::move(*values.tail);
    } else {
        state.erase("tail");
    }
}

namespace {

std::atomic<std::uint64_t> g_splice_fallbacks{0};

/**
 * @brief Appends values to a string exactly as `json::dump()` writes them.
 *
 * One serializer serves every slot of a seat: building one per value costs
 * more than the short values it writes.
 */
class DumpAppender {
public:
    explicit DumpAppender(std::string& out)
        : out_(out),
          serializer_(nlohmann::detail::output_adapter<char>(out), ' ',
                      json::error_handler_t::strict) {}

    void Append(const json& value) {
        // INFO: the values that dominate a seat (null, empty containers,
        //       small counters) skip the serializer; its output for them is
        //       fixed text.
        switch (value.type()) {
            case json::value_t::null: out_ += "null"; return;
            case json::value_t::array:
                if (value.empty()) {
                    out_ += "[]";
                    return;
                }
                break;
            case json::value_t::object:
                if (value.empty()) {
                    out_ += "{}";
                    return;
                }
                break;
            case json::value_t::number_unsigned:
            case json::value_t::number_integer: {
                char digits[24];
                const auto result =
                    value.type() == json::value_t::number_unsigned
                        ? std::to_chars(digits, digits + sizeof(digits),
                                        value.get<std::uint64_t>())
                        : std::to_chars(digits, digits + sizeof(digits),
                                        value.get<std::int64_t>());
                out_.append(digits, result.ptr);
                return;
            }
            default: break;
        }
        serializer_.dump(value, false, false, 0);
    }

private:
    std::string& out_;
    nlohmann::detail::serializer<json> serializer_;
};

enum class SlotKind {
    kHand,
    kStatuses,
    kDrawPile,
    kDiscardPile,
    kWindow,
    kDrawDebt,
    kHold,
    kPendingPlayDrawn,
    kLastEventSequence,
    kPrompts,
    kCardState,
    kSeqWatermark,
    kTail,
};

struct SlotPath {
    SlotKind kind;
    std::size_t seat;
    /** True when some viewers lack the key (dropped with its comma). */
    bool optional;
    const char* key;
};

}  // namespace

struct ViewBuilder::TemplateImpl {
    struct Slot {
        std::size_t begin = 0;
        std::size_t end = 0;
        SlotKind kind = SlotKind::kHand;
        std::size_t seat = 0;
        bool optional = false;
        /** `,"key":` for an optional slot, written before a present value. */
        std::string prefix;
    };
    const SnapshotBase* base = nullptr;
    bool splittable = false;
    std::string text;
    std::vector<Slot> slots;
};

std::string ViewBuilder::SpliceSentinel(std::size_t slot) {
    return std::string("\x01uni-slot:") + std::to_string(slot) + "\x02";
}

namespace {

/** `json(ViewBuilder::SpliceSentinel(slot)).dump()` without the DOM. */
std::string DumpedSentinel(std::size_t slot) {
    return std::string("\"\\u0001uni-slot:") + std::to_string(slot) +
           "\\u0002\"";
}

}  // namespace

ViewBuilder::SnapshotTemplate ViewBuilder::BuildSnapshotTemplate(
    SnapshotBase& base) const {
    auto impl = std::make_shared<TemplateImpl>();
    impl->base = &base;

    std::vector<SlotPath> paths;
    // INFO: a slot that already holds a value keeps it aside; a slot the base
    //       lacks is erased again. The base is exactly as it was on return.
    struct Saved {
        json* target;
        const char* key;
        /** The slot's value inside `target`; set when the base held one. */
        json* value;
        std::optional<json> original;
    };
    std::vector<Saved> saved;
    struct Restore {
        std::vector<Saved>& saved;
        ~Restore() {
            for (auto it = saved.rbegin(); it != saved.rend(); ++it) {
                if (it->original.has_value()) {
                    *it->value = std::move(*it->original);
                } else {
                    it->target->erase(it->key);
                }
            }
        }
    } restore{saved};
    json& document = base.document;
    json& state = document["match_state"];
    const std::size_t seats = state["players"].size();
    paths.reserve(2 * seats + 12);
    saved.reserve(2 * seats + 12);
    const auto mark = [&](json& target, const char* key, SlotKind kind,
                          std::size_t seat, bool optional) {
        auto [slot, inserted] =
            target.emplace(key, SpliceSentinel(paths.size()));
        if (inserted) {
            saved.push_back({&target, key, nullptr, std::nullopt});
        } else {
            saved.push_back({&target, key, &*slot, std::move(*slot)});
            *slot = SpliceSentinel(paths.size());
        }
        paths.push_back({kind, seat, optional, key});
    };
    for (std::size_t seat = 0; seat < seats; ++seat) {
        json& row = state["players"].at(seat);
        mark(row, "hand", SlotKind::kHand, seat, true);
        mark(row, "statuses", SlotKind::kStatuses, seat, false);
    }
    mark(state, "draw_pile", SlotKind::kDrawPile, 0, false);
    mark(state, "discard_pile", SlotKind::kDiscardPile, 0, false);
    mark(state, "window", SlotKind::kWindow, 0, false);
    mark(state, "pending_play_drawn", SlotKind::kPendingPlayDrawn, 0, false);
    mark(state, "prompts", SlotKind::kPrompts, 0, false);
    mark(state, "card_state", SlotKind::kCardState, 0, true);
    mark(state, "seq_watermark", SlotKind::kSeqWatermark, 0, false);
    mark(state, "tail", SlotKind::kTail, 0, true);
    json& context = state["context"];
    mark(context, "draw_debt", SlotKind::kDrawDebt, 0, false);
    mark(context, "hold", SlotKind::kHold, 0, false);
    mark(context, "last_event_sequence", SlotKind::kLastEventSequence, 0,
         false);

    impl->text = document.dump();
    // INFO: one scan for the dumped sentinel prefix. Each slot must appear
    //       exactly once; a second hit (user text that carries a whole
    //       sentinel) or an unknown index makes the split ambiguous.
    static const std::string marker = [] {
        const std::string dumped = DumpedSentinel(0);
        return dumped.substr(0, dumped.find(':') + 1);
    }();
    std::vector<std::size_t> found_at(paths.size(), std::string::npos);
    bool ok = true;
    std::size_t hits = 0;
    for (std::size_t at = impl->text.find(marker); at != std::string::npos;
         at = impl->text.find(marker, at + 1)) {
        ++hits;
        std::size_t cursor = at + marker.size();
        std::size_t index = 0;
        std::size_t digits = 0;
        while (cursor < impl->text.size() && impl->text[cursor] >= '0' &&
               impl->text[cursor] <= '9') {
            index = index * 10 +
                    static_cast<std::size_t>(impl->text[cursor] - '0');
            ++cursor;
            ++digits;
        }
        if (digits == 0 || index >= paths.size() ||
            found_at[index] != std::string::npos) {
            ok = false;
            break;
        }
        found_at[index] = at;
    }
    if (hits != paths.size()) ok = false;
    for (std::size_t index = 0; index < paths.size() && ok; ++index) {
        const std::string needle = DumpedSentinel(index);
        const std::size_t found = found_at[index];
        if (impl->text.compare(found, needle.size(), needle) != 0) {
            ok = false;
            break;
        }
        TemplateImpl::Slot slot;
        slot.begin = found;
        slot.end = found + needle.size();
        slot.kind = paths[index].kind;
        slot.seat = paths[index].seat;
        slot.optional = paths[index].optional;
        if (slot.optional) {
            slot.prefix = std::string(",\"") + paths[index].key + "\":";
            if (found < slot.prefix.size() ||
                impl->text.compare(found - slot.prefix.size(),
                                   slot.prefix.size(), slot.prefix) != 0) {
                // INFO: an optional key that sorts first has no leading
                //       comma, so the slot cannot be dropped with its key.
                static std::atomic<bool> warned{false};
                if (!warned.exchange(true, std::memory_order_relaxed)) {
                    Logger::Warn(std::string("[view] optional slot '") +
                                 paths[index].key +
                                 "' has no leading comma; the whole base "
                                 "falls back to the per-seat build");
                }
                ok = false;
                break;
            }
            slot.begin = found - slot.prefix.size();
        }
        impl->slots.push_back(std::move(slot));
    }
    if (ok) {
        std::sort(impl->slots.begin(), impl->slots.end(),
                  [](const auto& left, const auto& right) {
                      return left.begin < right.begin;
                  });
        for (std::size_t index = 1; index < impl->slots.size(); ++index) {
            if (impl->slots[index].begin < impl->slots[index - 1].end) {
                ok = false;
            }
        }
    }
    impl->splittable = ok;
    return SnapshotTemplate{std::move(impl)};
}

bool ViewBuilder::SnapshotTemplate::IsSplittable() const {
    return impl->splittable;
}

void ViewBuilder::WriteSeatSnapshot(const SnapshotTemplate& snapshot_template,
                                    const Viewer& viewer, const EventSink& sink,
                                    const SnapshotOptions& options,
                                    std::string& out) const {
    const TemplateImpl& impl = *snapshot_template.impl;
    if (!impl.splittable) {
        out.clear();
        g_splice_fallbacks.fetch_add(1, std::memory_order_relaxed);
        json document = impl.base->document;
        FillSeat(document, *impl.base, viewer, sink, options);
        out = document.dump();
        return;
    }
    const SeatValues values =
        ComputeSeatValues(*impl.base, viewer, sink, options);
    WriteSeatValues(snapshot_template, values, viewer, sink, options, out);
}

void ViewBuilder::WriteSeatValues(
    const SnapshotTemplate& snapshot_template, const SeatValues& values,
    const Viewer& viewer, const EventSink& sink, const SnapshotOptions& options,
    std::string& out) const {
    const TemplateImpl& impl = *snapshot_template.impl;
    out.clear();
    if (!impl.splittable) {
        g_splice_fallbacks.fetch_add(1, std::memory_order_relaxed);
        json document = impl.base->document;
        FillSeat(document, *impl.base, viewer, sink, options);
        out = document.dump();
        return;
    }
    DumpAppender appender(out);
    std::size_t cursor = 0;
    for (const TemplateImpl::Slot& slot : impl.slots) {
        out.append(impl.text, cursor, slot.begin - cursor);
        cursor = slot.end;
        const json* value = nullptr;
        switch (slot.kind) {
            case SlotKind::kHand:
                if (values.hands[slot.seat].has_value()) {
                    value = &*values.hands[slot.seat];
                }
                break;
            case SlotKind::kStatuses:
                value = &values.statuses[slot.seat];
                break;
            case SlotKind::kDrawPile: value = &values.draw_pile; break;
            case SlotKind::kDiscardPile: value = &values.discard_pile; break;
            case SlotKind::kWindow: value = &values.window; break;
            case SlotKind::kDrawDebt: value = &values.draw_debt; break;
            case SlotKind::kHold: value = &values.hold; break;
            case SlotKind::kPendingPlayDrawn:
                value = &values.pending_play_drawn;
                break;
            case SlotKind::kLastEventSequence:
                value = &values.last_event_sequence;
                break;
            case SlotKind::kPrompts: value = &values.prompts; break;
            case SlotKind::kCardState:
                if (values.card_state.has_value()) value = &*values.card_state;
                break;
            case SlotKind::kSeqWatermark: value = &values.seq_watermark; break;
            case SlotKind::kTail:
                if (values.tail.has_value()) value = &*values.tail;
                break;
        }
        if (value == nullptr) continue;
        if (slot.optional) out += slot.prefix;
        appender.Append(*value);
    }
    out.append(impl.text, cursor, std::string::npos);
}

std::uint64_t ViewBuilder::SpliceFallbackSeatWrites() {
    return g_splice_fallbacks.load(std::memory_order_relaxed);
}

nlohmann::json ViewBuilder::BuildSnapshotUnshared(
    const Viewer& viewer, const EventSink& sink,
    const SnapshotOptions& options) const {
    const match::engine::MatchInstance& match = match_;
    const match::engine::MatchRegistries& registries = match.Registries();
    const ecs::EntityStore& store = match.Store();
    const std::optional<ecs::Entity> viewer_entity =
        ViewerPlayer(match, viewer);

    json state = json::object();
    state["status"] = match.IsMatchOver() ? "finished" : "playing";
    if (const ecs::MatchMeta* meta =
            store.Get<ecs::MatchMeta>(registries.match)) {
        state["round"] = meta->round;
        state["direction"] = static_cast<int>(meta->direction);
    } else {
        state["round"] = 0u;
        state["direction"] = 1;
    }
    if (const ecs::ActiveTypeReq* active =
            store.Get<ecs::ActiveTypeReq>(registries.match);
        active != nullptr && active->type.has_value()) {
        state["active_type"] = *active->type;
    } else {
        state["active_type"] = nullptr;
    }
    state["current_player"] = match.GetCurrentPlayerUsername();
    state["winner"] = match.GetWinner();
    state["placements"] = match.GetPlacements();
    // INFO: `placements` is best-first; in a race it grows as seats finish,
    //       so the client derives finished seats from it mid-match.
    state["mode"] = match.GetMode();
    state["race_target"] = match.GetRaceTarget();

    // INFO: absolute epoch-ms turn deadline for the current player (0 = none);
    //       the reconnect-safe source for the client turn countdown.
    int64_t turn_deadline_ms = 0;
    if (const std::optional<ecs::Entity> current = match.GetCurrentPlayer();
        current.has_value()) {
        if (const ecs::TurnState* turn = store.Get<ecs::TurnState>(*current)) {
            turn_deadline_ms = turn->turn_deadline_ms;
        }
    }
    state["turn_deadline_ms"] = turn_deadline_ms;
    // INFO: the engine clock the absolute deadlines are measured on, so a
    //       client can correct its own clock skew.
    state["server_now_ms"] = match.Timers().Turn().Now();

    // INFO: The outstanding draw-stacking debt; one seat holds it
    //       at a time, the client renders it as the "+N" stack indicator.
    const std::string debt_id = match::ops::DrawDebtStatusId(&registries);
    int64_t pending_draws = 0;
    for (ecs::Entity player : registries.players) {
        if (const ecs::Status* debt = match::status::Find(
                store, player, debt_id)) {
            pending_draws += debt->magnitude;
        }
    }
    state["pending_draws"] = pending_draws;
    const int64_t visible_draw_debt =
        VisibleDrawDebt(*this, match, viewer_entity);

    json hold = nullptr;
    // INFO: a playable voluntary draw parks a play/keep choice. Every viewer
    //       sees whose choice it is; only the owner sees which card was drawn,
    //       matching the hand's owner-only identity rule.
    if (const std::optional<match::engine::PendingPlayDrawn>& pending =
            match.PendingPlayDrawnState();
        pending.has_value()) {
        json choice = json::object();
        const ecs::PlayerInfo* info =
            store.Get<ecs::PlayerInfo>(pending->player);
        choice["player"] = info == nullptr ? std::string() : info->username;
        if (viewer_entity.has_value() && *viewer_entity == pending->player) {
            const std::optional<ecs::CompactCardV2> id =
                registries.CardId(pending->card);
            if (id.has_value()) choice["card"] = id->bits;
        }
        hold = choice;
        hold["held"] = true;
        state["pending_play_drawn"] = std::move(choice);
    } else {
        state["pending_play_drawn"] = nullptr;
    }

    // INFO: one legality authority per snapshot; `can_play` is derived from it
    // replacing the deleted view-local copy.
    const match::engine::PlayEvaluator evaluator = match.MakePlayEvaluator();

    const bool viewer_holds_grant = ViewerHoldsGrant(match, viewer_entity);
    json players = json::array();
    for (ecs::Entity player : registries.players) {
        players.push_back(BuildPlayer(*this, match, evaluator, viewer, options,
                                      player, viewer_entity,
                                      viewer_holds_grant));
    }
    state["players"] = std::move(players);
    state["draw_pile"] = BuildPile(match, viewer, registries.draw_pile,
                                   viewer_entity, false, viewer_holds_grant);
    state["discard_pile"] = BuildPile(match, viewer, registries.discard_pile,
                                      viewer_entity, true,
                                      viewer_holds_grant);
    state["window"] = BuildWindow(match, viewer);
    state["context"] = BuildContext(match, state, visible_draw_debt,
                                       std::move(hold), sink);
    state["prompts"] = BuildPrompts(match, viewer);
    if (json prompt_wait = BuildPromptWait(match); !prompt_wait.is_null()) {
        state["prompt_wait"] = std::move(prompt_wait);
    }
    // INFO: non-default card state, redacted per viewer. The key is absent
    //       when no entry survives, so the tail golden and every default
    //       snapshot stay byte-equal.
    json card_state = BuildCardState(match, viewer);
    if (!card_state.empty()) state["card_state"] = std::move(card_state);

    // INFO: lobby-owned total; the client HUD reads the per-player counts off
    //       `players[]` for the POV-aware eye count.
    state["spectator_count"] = options.spectator_count;
    state["seq_watermark"] = sink.NextSeq();
    if (options.tail != nullptr) {
        state["tail"] = BuildTail(viewer, *options.tail);
    }

    return json{{"action", "match_state_updated"},
                {"match_state", std::move(state)}};
}

const match::modload::StatusDef* ViewBuilder::StatusDefinition(
    const std::string& status_id) const {
    const auto it = status_defs_.find(status_id);
    return it == status_defs_.end() ? nullptr : &it->second;
}

std::string ViewBuilder::StatusVisibility(const std::string& status_id) const {
    const match::modload::StatusDef* definition =
        StatusDefinition(status_id);
    if (definition == nullptr) return "public";
    // INFO: the legacy flag hides a definition that predates v1; an empty
    //       visibility is `public`, and a token outside the closed set fails
    //       closed so a typo never makes a status public.
    if (definition->hidden) return "hidden";
    const std::string& visibility = definition->visibility;
    if (visibility.empty()) return "public";
    if (visibility == "public" || visibility == "owner"
        || visibility == "strict_owner" || visibility == "hidden") {
        return visibility;
    }
    return "hidden";
}

bool ViewBuilder::StatusHidden(const std::string& status_id) const {
    return StatusVisibility(status_id) == "hidden";
}

std::string ViewBuilder::SignalAudience(const std::string& name) const {
    const auto it = signal_audience_.find(name);
    return it == signal_audience_.end() ? std::string("all") : it->second;
}

}  // namespace match::view
