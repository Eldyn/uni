#pragma once

#include <match/modload/artifacts.hpp>
#include <match/view/event_sink.hpp>
#include <match/view/wire.hpp>

#include <nlohmann/json.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

/**
 * @file view_builder.hpp
 * @brief the view layer/c per-recipient view filtering and reconnect snapshots
 *
 * Builds the payload a single viewer may see for each engine event descriptor
 * and wraps it through the `EventSink`. The `all`-visibility rows are
 * delegated to `ProjectPublicEvent`; the filtered rows are built here:
 *
 * - `play_rejected`, `prompt_opened`, `prompt_answered`: target player only.
 * - `cards_drawn`: the owner gets card identities when the descriptor carries
 *   them; every other viewer gets `count` only.
 * - `status_applied` / `status_removed`: a status whose definition is
 *   `hidden` is owner-only; public statuses go to everyone.
 * - `visibility_granted` / `visibility_revoked`: the named viewer only.
 * - `signal`: filtered by the declaring mod manifest's `signals[].audience`.
 *
 * The hidden-status table and the signal-audience table are built once from
 * the loaded mods (the assembly does not retain them); the engine never
 * populates a hidden flag on `ecs::Status`.
 *
 * ADDITIVE: new namespace `match::view`, engine
 * untouched. Payload JSON is built directly against.
 *
 * The view layer adds `BuildSnapshot` over the same builder: base
 * visibility, `VisibilityGrant` aspects, per-seat spectator
 * privacy (`Viewer::private_seats`), and the own-hand playability flag.
 */

namespace match::engine {
class MatchInstance;
}  // namespace match::engine

namespace match::view {

class EventTail;

/**
 * @struct Viewer
 * @brief The recipient a view is built for.
 *
 * A player viewer is identified by `username`. A spectator has an empty
 * username and `is_spectator == true`; the view layer does not make spectators
 * omniscient, so a spectator never matches a target-only rule. An owner-only
 * rule matches a privacy-off spectator; `strict_owner` matches only the holder.
 */
struct Viewer {
    std::string username;         /**< player username; empty for spectator. */
    bool is_spectator = false;    /**< true for a non-seated connection. */
    /**
     * Owners with Streamer/Privacy Mode on. A spectator sees card backs for
     * the seats of these owners. Empty for a player.
     */
    std::vector<std::string> private_seats;
    /** True for the public projection: no seat owner shows hidden cards. */
    bool hides_every_seat = false;
    /** True when host has Creative x-ray in prod and dev. */
    bool director = false;

    /** @brief A seated player viewer. */
    static Viewer Player(std::string username) {
        Viewer viewer;
        viewer.username = std::move(username);
        viewer.is_spectator = false;
        return viewer;
    }

    /** @brief A Creative host viewer with x-ray and seat privacy bypass. */
    static Viewer PlayerDirector(std::string username) {
        Viewer viewer = Player(std::move(username));
        viewer.director = true;
        return viewer;
    }

    /**
     * @brief An anonymous spectator viewer.
     *
     * @param private_seats Owners whose seats show card backs.
     */
    static Viewer Spectator(std::vector<std::string> private_seats = {}) {
        Viewer viewer;
        viewer.is_spectator = true;
        viewer.private_seats = std::move(private_seats);
        return viewer;
    }

    /** @brief A spectator that sees card backs for every seat. */
    static Viewer PublicSpectator() {
        Viewer viewer = Spectator();
        viewer.hides_every_seat = true;
        return viewer;
    }

    /** @brief True when this spectator sees card backs for `owner`. */
    bool SeesCardBacksOf(const std::string& owner) const {
        if (director) return false;
        if (hides_every_seat) return true;
        for (const std::string& private_owner : private_seats) {
            if (private_owner == owner) return true;
        }
        return false;
    }
};

/**
 * @struct SnapshotOptions
 * @brief Per-match snapshot inputs the engine does not own.
 *
 * A private seat (`Viewer::private_seats`) shows no hand identity, colour,
 * value or position and no hidden status to a spectator. Every other seat
 * stays visible. The draw pile never lists its cards to a spectator.
 */
struct SnapshotOptions {
    /**
     * Connected spectators watching each player's POV, keyed by the watched
     * player's username. A spectator with no explicit choice is attributed to
     * the current-turn player by the lobby before this is built.
     */
    std::unordered_map<std::string, int> spectator_counts;

    /** Total connected spectators in the lobby (all POVs). */
    int spectator_count = 0;

    /**
     * Seat -> ("bot"|"player") display-only avatar-strip overrides, owned
     * by the session (Creative director skin op). A present entry is
     * carried on the player row as `skin`; `is_bot` is untouched.
     */
    std::unordered_map<std::string, std::string> skin_overrides;

    /**
     * The retained client events for the play log. When set, the snapshot
     * gets `match_state.tail` (a warm-up snapshot for a late joiner or a
     * snapshot request). A snapshot for a live seat leaves it unset.
     */
    const EventTail* tail = nullptr;
};


/**
 * @class ViewBuilder
 * @brief Filters the engine event log per recipient and stamps `seq`.
 *
 * Construct once per match (it caches the hidden-status and signal-audience
 * tables from the loaded mods) and call `BuildPackets` per recipient, or
 * `Wrap` per event against a caller-owned `EventSink` for an incremental
 * stream. `BuildPackets` starts a fresh sink so each recipient's stream
 * begins at `seq` 0; a filtered event consumes no number (gap-free).
 */
class ViewBuilder {
public:
    /**
     * @brief Bind to a live match and its loaded mod content.
     *
     * @param match Live engine (event log, state, registries).
     * @param mods  Loaded mods, the source of hidden status defs and the
     *              manifest `signals` audience declarations.
     */
    ViewBuilder(const match::engine::MatchInstance& match,
                const std::vector<match::modload::LoadedMod>& mods);

    /**
     * @brief Every packet `viewer` may see, in engine order, `seq`-stamped.
     *
     * Iterates `match.Events()` and wraps each visible descriptor. A fresh
     * `EventSink` is used, so the returned stream starts at `seq` 0 and is
     * gap-free for the viewer.
     *
     * @param viewer Recipient to build for.
     * @return The viewer's visible envelopes.
     */
    std::vector<nlohmann::json> BuildPackets(const Viewer& viewer) const;

    /**
     * @brief Filter and wrap one engine descriptor for `viewer`.
     *
     * Accepts both descriptor shapes (`{type, payload}` and the flat resolver
     * abort form). Returns `nullopt` when the event is not visible to
     * `viewer` (the caller must then not advance `sink`).
     *
     * @param engine_event One `MatchInstance::Events()` descriptor.
     * @param viewer       Recipient to build for.
     * @param sink         Per-recipient sequence source.
     * @return The viewer's envelope, or `nullopt` when filtered out.
     */
    std::optional<nlohmann::json> Wrap(const nlohmann::json& engine_event,
                                       const Viewer& viewer,
                                       EventSink& sink) const;

    /**
     * @brief One engine descriptor with every recipient-shared part resolved.
     *
     * A tick prepares each event once: the descriptor split, the public
     * projection, the event roles and the envelope fields are the same for
     * every recipient. Only the audience-dependent body is built per recipient
     * (`BuildEventBody`), and the packet is written with that recipient's
     * `sequence` (`WriteEventPacket`). This is the split the server emit loop
     * uses; `Wrap` remains the single-recipient reference.
     */
    class PreparedEvent;

    /**
     * @brief Resolve the recipient-shared half of `engine_event`.
     *
     * @param engine_event One `MatchInstance::Events()` descriptor.
     * @return The prepared event; a descriptor no recipient can see prepares
     *         a value that `BuildEventBody` rejects for every viewer.
     */
    std::shared_ptr<const PreparedEvent> PrepareEvent(
        const nlohmann::json& engine_event) const;

    /**
     * @brief The body `viewer` may see, or `nullopt` when it sees nothing.
     *
     * Same projections and redaction as `Wrap`; a `nullopt` means the caller
     * must not consume a sequence.
     *
     * @param prepared An event from `PrepareEvent`.
     * @param viewer   Recipient to build for.
     */
    std::optional<nlohmann::json> BuildEventBody(
        const PreparedEvent& prepared, const Viewer& viewer) const;

    /** @brief The envelope fields every recipient of `prepared` shares. */
    const EventPacketFrame& EventFrame(const PreparedEvent& prepared) const;

    /**
     * @brief True when the body varies per stream even for one viewer.
     *
     * `outcome_rolled` carries this stream's `roll_ordinal`, so it must keep
     * the per-recipient `Wrap` path.
     */
    bool EventBodyIsPerStream(const PreparedEvent& prepared) const;

    /**
     * @brief The retained client events, projected for `viewer`.
     *
     * Each stored logical event goes through the same projector as a live
     * event. The result is a self-contained list: its `sequence` starts at 0
     * and counts the tail only, so it never consumes the live stream of the
     * viewer. Every envelope has `replayed: true`. `cause` points to an event
     * of the tail, or it is absent. A client feeds the tail to the play log
     * only: it starts no animation, no sound and no timer.
     *
     * @param viewer Recipient to build for.
     * @param tail   The stored logical events.
     * @return The array of envelopes, in engine order.
     */
    nlohmann::json BuildTail(const Viewer& viewer,
                             const EventTail& tail) const;

    /**
     * @brief Synthesize a `prompt_opened` for the viewer's parked op input.
     *
     * The engine has no `prompt_opened` descriptor yet (`kNeedsInput` parks the
     * pause); this is the seam that turns `PendingInput` into the
     * packet for the target player only. Returns `nullopt` for any other
     * viewer or when no input is parked.
     *
     * @param viewer Recipient to build for.
     * @param sink   Per-recipient sequence source.
     * @return The `prompt_opened` envelope, or `nullopt`.
     */
    std::optional<nlohmann::json> BuildPendingPrompt(
        const Viewer& viewer, EventSink& sink) const;

    /**
     * @brief Reconnect snapshot for `viewer`.
     *
     * The `match_state_updated` reconnect truth, built through the same view
     * builder as the event stream: match state (piles, turn/direction/active
     * type, placements/winner), window state, per-player statuses, the
     * viewer's open prompts and the `seq` watermark. Base visibility follows
     * without grants (own hand full identity, others count only, draw
     * pile count only, discard top identity + count, played/public info);
     * `VisibilityGrant` entries reveal the granted aspects of another hand or
     * a pile. A spectator is omniscient except for players opted into
     * the private seats. Own-hand entries carry a `can_play` flag.
     *
     * `card_state` lists the non-default card overrides (members and synced
     * properties) that this viewer may see, with the same redaction rules as
     * the event stream. The key is absent when no entry survives.
     *
     * `match_state.context` holds the engine-owned values (active color,
     * direction, draw debt, play-drawn hold, live timers, sequence of the last
     * client event, and an empty `streaks` map that the server streak
     * tickets fill), so a late joiner rebuilds nothing from events. It is
     * redacted for the viewer: only the owner of a hold sees its card.
     *
     * The watermark is `sink.NextSeq()`, so a caller builds the viewer's
     * packets into `sink` first and then the snapshot reconciles exactly the
     * stream it has sent.
     *
     * @param viewer Recipient to build for.
     * @param sink   The viewer's stream, read for the seq watermark.
     * @return The `match_state_updated` envelope.
     */
    nlohmann::json BuildSnapshot(const Viewer& viewer,
                                 const EventSink& sink) const;

    /**
     * @brief Reconnect snapshot with per-player spectator privacy.
     *
     * @param viewer  Recipient to build for.
     * @param sink    The viewer's stream, read for the seq watermark.
     * @param options Lobby-owned snapshot options (spectator counts).
     * @return The `match_state_updated` envelope.
     */
    nlohmann::json BuildSnapshot(const Viewer& viewer, const EventSink& sink,
                                 const SnapshotOptions& options) const;

    /**
     * @brief The seat-independent half of one tick's snapshots.
     *
     * Built once per broadcast: the match state every seat sees, the player
     * rows without hands, the piles, the window, the context and the
     * restriction pipeline. A per-seat build copies it and fills only the
     * viewer-dependent fields. Opaque by design; the implementation owns it.
     */
    class SnapshotBase;

    /**
     * @brief Build the seat-independent snapshot half for `options`.
     *
     * One base serves every recipient of a tick; pass the same `options` to
     * `BuildSnapshot(base, viewer, sink, options)`.
     *
     * @param options Lobby-owned snapshot options (counts, skins).
     * @return The shared base for this tick.
     */
    std::shared_ptr<SnapshotBase> BuildSnapshotBase(
        const SnapshotOptions& options) const;

    /**
     * @brief Fill `base` with `viewer`'s fields and return it.
     *
     * The base is filled in place, so the reference stays valid only until
     * the next call with the same base: dump it before building the next
     * seat. Everything shared is already in `base`; only the viewer's hand,
     * statuses and hidden fields are written.
     *
     * @param base    A base from `BuildSnapshotBase` for this tick.
     * @param viewer  Recipient to build for.
     * @param sink    The viewer's stream, read for the seq watermark.
     * @param options The options `base` was built with.
     * @return `base`'s document, ready to dump.
     */
    const nlohmann::json& BuildSnapshot(SnapshotBase& base,
                                        const Viewer& viewer,
                                        const EventSink& sink,
                                        const SnapshotOptions& options) const;

    /** Opaque split of one tick's shared snapshot bytes. */
    struct TemplateImpl;

    /**
     * The shared snapshot bytes of one tick, with a slot per seat value.
     *
     * Holds a pointer to the base it was built from: keep that base alive for
     * as long as the template is used.
     */
    struct SnapshotTemplate {
        std::shared_ptr<const TemplateImpl> impl;

        /** True when the bytes split exactly; false forces per-seat builds. */
        bool IsSplittable() const;
    };

    /**
     * Dump the seat-independent base once and mark every seat slot.
     *
     * Every value `FillSeat` writes per seat is replaced by a sentinel before
     * the single dump; the dumped text is split at those sentinels.
     *
     * Mutation contract: takes the base by non-const reference because it
     * marks those slots in place for the dump. A guard restores every value,
     * also when the dump throws. The base must belong to this thread and must
     * not be read by another one; callers get one base per tick.
     *
     * A base that cannot be split byte-exactly (a sentinel collision, an
     * optional key with no leading comma) yields a template that sends every
     * seat through the per-seat build, and counts each such seat write.
     */
    SnapshotTemplate BuildSnapshotTemplate(SnapshotBase& base) const;

    /**
     * Every value `FillSeat` computes for one viewer.
     *
     * Public for the split bench probe (`tests/perf/bench_match_tick.cpp`),
     * which measures the value build apart from the serialisation.
     */
    struct SeatValues {
        std::vector<std::optional<nlohmann::json>> hands;
        std::vector<nlohmann::json> statuses;
        nlohmann::json draw_pile;
        nlohmann::json discard_pile;
        nlohmann::json window;
        nlohmann::json draw_debt;
        nlohmann::json hold;
        nlohmann::json pending_play_drawn;
        nlohmann::json last_event_sequence;
        nlohmann::json prompts;
        std::optional<nlohmann::json> card_state;
        nlohmann::json seq_watermark;
        std::optional<nlohmann::json> tail;
    };

    /** Compute `viewer`'s per-seat values (the build half of `FillSeat`). */
    SeatValues ComputeSeatValues(const SnapshotBase& base, const Viewer& viewer,
                                 const EventSink& sink,
                                 const SnapshotOptions& options) const;

    /**
     * Join `values` into the template (the serialisation half).
     *
     * `WriteSeatSnapshot` is `ComputeSeatValues` plus this. Split so the
     * serialisation cost can be measured apart from the value build. The
     * `viewer`, `sink` and `options` arguments are read only by the
     * per-seat fallback.
     */
    void WriteSeatValues(const SnapshotTemplate& snapshot_template,
                         const SeatValues& values, const Viewer& viewer,
                         const EventSink& sink, const SnapshotOptions& options,
                         std::string& out) const;

    /**
     * Write `viewer`'s snapshot into `out`, byte-equal to the reference.
     *
     * Joins the shared pieces with this viewer's dumped values; a key the
     * viewer must not see (`hand`, `card_state`, `tail`) is dropped with its
     * comma. `out` is cleared first and keeps its capacity. A template that
     * cannot split falls back to one per-seat build.
     *
     * `snapshot_template` comes from `BuildSnapshotTemplate`, `sink` is the
     * viewer's stream (read for the watermark), `options` are the options the
     * base was built with, and `out` receives the dumped snapshot.
     */
    void WriteSeatSnapshot(const SnapshotTemplate& snapshot_template,
                           const Viewer& viewer, const EventSink& sink,
                           const SnapshotOptions& options,
                           std::string& out) const;

    /**
     * The raw sentinel string that marks seat slot `slot`.
     *
     * Public so the collision test can build a base that cannot split.
     */
    static std::string SpliceSentinel(std::size_t slot);

    /**
     * Seat writes that took the per-seat build since process start.
     *
     * Counts writes, not ticks: one fallback tick with 17 recipients adds 17.
     */
    static std::uint64_t SpliceFallbackSeatWrites();

    /**
     * @brief The single-viewer reference build, without a shared base.
     *
     * Kept independent of the shared path so a test can compare the two on
     * the same state; every byte the shared path emits must match this.
     */
    nlohmann::json BuildSnapshotUnshared(const Viewer& viewer,
                                         const EventSink& sink,
                                         const SnapshotOptions& options) const;

    /**
     * @brief The loaded status definition for `status_id`, or nullptr.
     *
     * The UI reads the v1 definition (visibility and display) rather than a
     * hardcoded status table; a legacy definition still answers `hidden`.
     */
    const match::modload::StatusDef* StatusDefinition(
        const std::string& status_id) const;

    /**
     * @brief Declared visibility of `status_id` (`public`, `owner`,
     *        `strict_owner` or `hidden`).
     *
     * A v1 definition supplies its `visibility`; a missing token is `public`,
     * and the legacy `hidden` flag keeps hiding a definition that predates v1.
     * An unrecognised token is `hidden`, so a future vocabulary never leaks.
     */
    std::string StatusVisibility(const std::string& status_id) const;

    /**
     * @brief True when `status_id` is declared `hidden` by any loaded mod.
     *
     * A v1 definition hides on `visibility: "hidden"`; the legacy `hidden`
     * flag keeps hiding for a definition that predates v1.
     */
    bool StatusHidden(const std::string& status_id) const;

    /**
     * @brief Audience token declared for signal `name`, or `all` when none.
     *
     * Declaration shape: `signals` is an array of
     * `{name, audience}`. Phase-1 audience vocabulary interpreted here:
     * `all` (default), `players` (seated viewers only), `spectators`
     * (spectator viewers only). Any other token is treated as `all`.
     */
    std::string SignalAudience(const std::string& name) const;

    /** @brief The bound engine. */
    const match::engine::MatchInstance& Match() const { return match_; }

private:
    /** @brief Write one viewer's fields into `document`. */
    void FillSeat(nlohmann::json& document, const SnapshotBase& base,
                  const Viewer& viewer, const EventSink& sink,
                  const SnapshotOptions& options) const;

    const match::engine::MatchInstance& match_;
    /** status_id -> loaded definition (the UI's status source of truth). */
    std::unordered_map<std::string, match::modload::StatusDef> status_defs_;
    /** signal name -> declared `audience` token. */
    std::unordered_map<std::string, std::string> signal_audience_;
};

}  // namespace match::view
