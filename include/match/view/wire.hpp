#pragma once

#include <glaze/glaze.hpp>

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/**
 * @file wire.hpp
 * @brief Glaze wire structs for the match emit path (perf Task 8).
 *
 * Minimal glaze-based packets for the ECS->WS fan-out. The structs serialize
 * with `glz::write_json` straight into a caller-owned scratch `std::string`
 * that the broadcast loops reserve once and reuse, so a full broadcast pays
 * one buffer instead of one allocation per recipient. `MatchOverWire` is
 * additionally byte-identical for every recipient, so `BroadcastMatchOver`
 * serializes it once into a shared frame and sends it N times (N->1 dumps).
 */

namespace match::view {

/**
 * @brief Shared terminal frame, identical for every recipient.
 *
 * Same fields as the `match_over` packet `BroadcastMatchOver` used to build
 * with nlohmann_json (`action`, `winner`, `placements`, plus the additive
 * `payouts`), so the wire shape is unchanged and existing packet parsers keep
 * working.
 */
struct MatchOverWire {
    std::string action = "match_over";
    std::string winner;
    std::vector<std::string> placements;
    /** Cash each player earned, by username (only > 0; set before send). */
    std::map<std::string, std::int64_t> payouts;
};

/**
 * @brief Serialize `p` into `scratch`, reusing its capacity.
 *
 * Clears first (glaze appends), so a reserved scratch buffer stays flat
 * across loop iterations. Returns true on success.
 */
inline bool WritePacket(const MatchOverWire& p, std::string& scratch) {
    scratch.clear();
    return !static_cast<bool>(glz::write_json(p, scratch));
}

/**
 * @brief The `match_event` envelope fields that every recipient shares.
 *
 * Each string member already holds serialized JSON, so a recipient packet is
 * one concatenation: no per-recipient copy of the projected body and no
 * re-serialization of the shared fields.
 */
struct EventPacketFrame {
    /** Dumped JSON string of the wire `id` (the type, or a mod event id). */
    std::string id_json;
    /** Dumped JSON string of the causal-frame actor. */
    std::string actor_json;
    bool has_actor = false;
    /** Dumped `context` object. */
    std::string context_json;
    bool has_context = false;
    /** Dumped causal-frame `turn`. */
    std::string turn_json;
    bool has_turn = false;
    /** Dumped causal-frame `round`. */
    std::string round_json;
    bool has_round = false;
};

/**
 * @brief Write one `match_event` packet into `out`, reusing its capacity.
 *
 * The keys follow the serialized order (`action`, `actor`, `cause`,
 * `context`, `id`, `payload`, `round`, `sequence`, `turn`), so the bytes are
 * the `dump()` of the object the same fields build.
 *
 * @param frame     Shared envelope fields of this event.
 * @param body_json The recipient's serialized `payload`.
 * @param sequence  This recipient stream's sequence for the event.
 * @param cause     The sequence this stream gave the causing event, if any.
 * @param out       Frame buffer; cleared first.
 */
inline void WriteEventPacket(const EventPacketFrame& frame,
                             std::string_view body_json, uint32_t sequence,
                             std::optional<uint32_t> cause, std::string& out) {
    out.clear();
    out += "{\"action\":\"match_event\"";
    if (frame.has_actor) {
        out += ",\"actor\":";
        out += frame.actor_json;
    }
    if (cause.has_value()) {
        out += ",\"cause\":";
        out += std::to_string(*cause);
    }
    if (frame.has_context) {
        out += ",\"context\":";
        out += frame.context_json;
    }
    out += ",\"id\":";
    out += frame.id_json;
    out += ",\"payload\":";
    out += body_json;
    if (frame.has_round) {
        out += ",\"round\":";
        out += frame.round_json;
    }
    out += ",\"sequence\":";
    out += std::to_string(sequence);
    if (frame.has_turn) {
        out += ",\"turn\":";
        out += frame.turn_json;
    }
    out += '}';
}

}  // namespace match::view
