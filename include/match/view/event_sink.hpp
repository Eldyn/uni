#pragma once

#include <nlohmann/json.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

/**
 * @file event_sink.hpp
 * @brief View layer: per-match `sequence` and `all`-visibility packet shapes.
 *
 * The server-side seam between the engine event log (`MatchInstance::Events()`,
 * `{type, payload}` descriptors) and the wire envelope (
 * `{sequence, id, payload}`). The view layer owns the monotonic `sequence`, the
 * `all`-visibility public projections and the `defs` packet (see
 * `defs_builder.hpp`); the view layer adds the `window_*` / `auto_played`
 * public rows here plus per-recipient filtering in `view_builder.hpp`.
 *
 * Per-recipient filtering sits on top of `Wrap` / `ProjectPublicEvent`
 * without changing this module's contract. A filtered-out event is simply
 * never wrapped, so the stream stays gap-free and numbers are never reused.
 *
 * ADDITIVE: new `match::view` namespace; the engine is
 * untouched. Payload JSON is built directly against the table
 * because the generated `MatchEventPayload::Payload` inner object is an empty
 * placeholder.
 */

namespace match::engine {
class MatchInstance;
}  // namespace match::engine

namespace match::view {

/**
 * @brief Deterministic 64-bit FNV-1a digest rendered as lowercase hex.
 *
 * Used for `defs_digest` and the `match_ended` `final_digest`; it only has to be
 * stable within one build, not cryptographic.
 *
 * @param data Bytes to digest.
 * @return 16-character lowercase hex string.
 */
std::string StableDigest(std::string_view data);

/**
 * @class EventSink
 * @brief Per-match monotonic `sequence` and wire-envelope assembly.
 *
 * One sink per match. `Wrap` stamps the next `sequence` onto a projected payload;
 * `WrapPublic` is the convenience that extracts the descriptor body and
 * projects it when it is one of the `all`-visibility public events. An event
 * that is not projected yields `nullopt` and does NOT
 * consume a `sequence`, so filtering may drop but never renumber.
 */
class EventSink {
public:
    /**
     * @brief Stamp `type` + `payload` with the next `sequence` and advance.
     *
     * The payload is read, never taken: a caller keeps ownership of its DOM.
     * The envelope owns its own copy.
     *
     * @param type    Wire packet type (one of the `x-packet-types`).
     * @param payload Projected payload object.
     * @return The `{sequence, id, payload}` envelope.
     */
    nlohmann::json Wrap(const std::string& type, const nlohmann::json& payload);

    /** @brief `Wrap` for a temporary payload, moved into the envelope. */
    nlohmann::json Wrap(const std::string& type, nlohmann::json&& payload);

    /**
     * @brief `{action, id, payload, sequence}` as text around a serialized
     *        payload body.
     *
     * For a payload that is identical for every recipient (the shared `defs`
     * DOM), this stamps the next `sequence` without presenting the payload to
     * the sink as a DOM: no per-recipient deep copy. The members are built by
     * JSON, so their order and escaping match `dump()` of a `Wrap` packet with
     * `action` added.
     *
     * @param type         Wire packet type.
     * @param payload_json The payload body, already serialized.
     * @return The `match_event` frame, byte-identical to `Wrap` + `dump`.
     */
    std::string WrapMatchEvent(const std::string& type,
                               std::string_view payload_json);

    /**
     * @brief Wrap a projected engine event with its causal frame.
     *
     * Adds `actor` (omitted for the table), `turn`, `round` and `cause` to
     * the envelope. `cause` is the `sequence` that THIS stream gave to the
     * causing event (`causal_frame.cause_event`). When this stream never
     * received the causing event, `cause` is omitted.
     *
     * A roll event gets the public roll ordinal of this stream (1, 2, 3, ...)
     * in place of the engine counter. The engine counter also counts hidden
     * random draws (a reshuffle), so it must never reach a seat.
     *
     * @param type         Wire packet type.
     * @param payload      Projected payload object.
     * @param engine_event The engine descriptor (`event_id`, `causal_frame`).
     * @return The envelope.
     */
    nlohmann::json WrapEngineEvent(const std::string& type,
                                   nlohmann::json payload,
                                   const nlohmann::json& engine_event);

    /**
     * @brief Project and wrap an engine descriptor when it is public.
     *
     * Accepts both descriptor shapes the engine emits: the `{type, payload}`
     * form (`MakeEvent`) and the flat resolver abort form
     * (`{type, mod, node}`). Resolves the event roles from the engine body
     * (using the causal-frame actor when present) before projecting for
     * `Viewer::PublicSpectator()`, so a public hand value is not mistaken for
     * a targetless one. Returns `nullopt` for a non-public or unknown type, a
     * non-object descriptor, or an empty projection, without consuming a
     * `seq`.
     *
     * @param engine_event One `MatchInstance::Events()` descriptor.
     * @param match        The live match (for state + registries).
     * @return The wire envelope, or `nullopt` when not a public event.
     */
    std::optional<nlohmann::json> WrapPublic(
        const nlohmann::json& engine_event,
        const match::engine::MatchInstance& match);

    /** @brief The sequence the next wrapped packet will carry. */
    uint32_t NextSeq() const { return next_seq_; }

    /**
     * @brief The `cause` this stream gave the event that caused
     *        `engine_event`, or none.
     *
     * Read before `TakeSequence`, the same position where
     * `WrapEngineEvent` consults this stream's cause memory.
     *
     * @param engine_event The engine descriptor (`causal_frame`).
     */
    std::optional<uint32_t> CauseSequence(
        const nlohmann::json& engine_event) const;

    /**
     * @brief Give the next sequence to `engine_event` and remember it.
     *
     * The frame-envelope path stamps an already-serialized packet itself, so
     * it advances the stream and the cause memory here instead of building a
     * JSON tree.
     *
     * @param engine_event The engine descriptor (`event_id`).
     * @return The sequence the packet carries.
     */
    uint32_t TakeSequence(const nlohmann::json& engine_event);

    /** @brief Reset the stream to the first sequence (new match / resend). */
    void Reset() {
        next_seq_ = 0;
        roll_ordinal_ = 0;
        remembered_count_ = 0;
        remembered_next_ = 0;
    }

private:
    /** Number of engine event ids that one stream remembers for `cause`. */
    static constexpr std::size_t kCauseMemoryLimit = 512;

    /** One `(event_id, sequence)` pair of the cause memory ring. */
    struct RememberedCause {
        int64_t event_id = 0;
        uint32_t sequence = 0;
    };

    void RememberSequence(int64_t event_id, uint32_t sequence);
    std::optional<uint32_t> RememberedSequence(int64_t event_id) const;
    nlohmann::json Stamp(const std::string& type, nlohmann::json payload);

    uint32_t next_seq_ = 0;
    uint32_t roll_ordinal_ = 0;
    std::array<RememberedCause, kCauseMemoryLimit> remembered_{};
    std::size_t remembered_next_ = 0;
    std::size_t remembered_count_ = 0;
};

/**
 * @brief Project one `all`-visibility public event to its payload.
 *
 * Handles the `all`-visibility rows of the table: `card_played`,
 * `reshuffle`, `turn_advance`, `round_advance`, `placement_set`,
 * `window_opened`, `window_responded`, `window_closed`, `auto_played`,
 * `card_moved`, `card_changed`, `card_removed`, `card_created`,
 * `card_replaced`, `match_ended`, `outcome_rolled`. `match_start` is
 * content-derived and built by `DefsBuilder::BuildMatchStart`. `signal` is
 * not handled here: its audience is declared per mod manifest and resolved
 * per recipient by `ViewBuilder`. All other types return `nullopt`; the
 * per-recipient (filtered) rows are built by `ViewBuilder` in
 * `view_builder.hpp`.
 *
 * The returned body is an internal projection, not a wire body. It may carry
 * audience-redacted values (for example an `owner` value on a hand) and the
 * `_card` handle; `ProjectForViewer` and the envelope wrappers remove both.
 * `_card` is a redaction handle only and never reaches the wire.
 *
 * @param type    Engine event type token.
 * @param payload Descriptor body (or the flat descriptor minus `type`).
 * @param match   The live match (for entity -> wire conversion + end state).
 * @return The payload, or `nullopt` when `type` is not handled here.
 */
std::optional<nlohmann::json> ProjectPublicEvent(
    const std::string& type, const nlohmann::json& payload,
    const match::engine::MatchInstance& match);

}  // namespace match::view
