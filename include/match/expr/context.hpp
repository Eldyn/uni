#pragma once

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include <match/expr/value.hpp>

namespace match::expr {

/**
 * @brief True when a bound outcome key satisfies an authored `outcome_is` key.
 *
 * The one resolution rule shared by the legacy `outcome_is` condition and the
 * canonical `outcome_is(key)` expression function (spec §5.9 amendment,
 * Decision D5): a full `namespace:key` must match exactly, while a bare local
 * key tail-matches the bound key's `namespace:key` tail — the same rule kind
 * refs use in card contexts.
 */
inline bool OutcomeKeyMatches(std::string_view bound, std::string_view key) {
    if (bound == key) return true;
    if (key.find(':') != std::string_view::npos) return false;
    if (bound.size() <= key.size()) return false;
    const std::size_t offset = bound.size() - key.size();
    return bound[offset - 1] == ':' && bound.substr(offset) == key;
}

// INFO: the runtime side of an expression: which entities the selectors
// resolve to, what properties and variables hold, and the seeded match RNG.
// An empty selector result means "none"; a runtime error skips the step, it
// never returns a silent default.
class EvalContext {
public:
    virtual ~EvalContext() = default;

    virtual std::vector<EntityRef> ResolveSelector(std::string_view name) const = 0;
    virtual std::optional<Value> ReadProperty(EntityRef entity, std::string_view key) const = 0;
    // INFO: a float slot receives a double. An assignment widens an int value to
    // double when the property the write targets already holds a double.
    virtual bool WriteProperty(EntityRef entity, std::string_view key, const Value& value) = 0;
    virtual std::optional<Value> GetVariable(std::string_view name) const = 0;
    virtual bool HasTag(EntityRef entity, std::string_view tag) const = 0;
    // INFO: returns a value in low..high; low..high may span the full int64
    // range, so the context must not compute high - low + 1 unchecked.
    virtual int64_t Random(int64_t low, int64_t high) = 0;
    virtual int64_t StatusMagnitude(EntityRef seat, std::string_view status) const = 0;
    // INFO: `playable(card)` (spec §5.9 amendment, Decision D5). Fail-safe
    // false for a dead card or unknown face facts; the checker rejects a
    // non-card argument, so the body always receives a card.
    virtual bool IsPlayable(EntityRef card) const = 0;
    // INFO: `next_seat(seat)` / `prev_seat(seat)`: the neighbouring seat in
    // turn order, `forward` selecting the direction. nullopt when `seat` is
    // not a live seat or has no neighbour; the evaluator reports that as an
    // empty selector.
    virtual std::optional<EntityRef> SeatStep(EntityRef seat, bool forward) const = 0;
    // INFO: the key of the frame's most recent `roll_table` outcome, as the
    // full `namespace:key` token; nullopt when no roll happened or the binding
    // is malformed. `outcome_is(key)` compares through OutcomeKeyMatches.
    virtual std::optional<std::string> OutcomeKey() const = 0;
};

}  // namespace match::expr
