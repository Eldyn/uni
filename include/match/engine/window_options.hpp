#pragma once

#include <match/resolver.hpp>

#include <cstdint>
#include <optional>

namespace match::engine {

/** @brief True when the window declared `deflect`. */
bool WindowRequestDeflects(const resolver::WindowRequest& request);

/**
 * @brief The hold length a window member requests, or nullopt.
 *
 * `hold_turn` uses the member's `duration_ms` (falling back to the configured
 * window length). The legacy `jump_in` kind keeps its old meaning.
 */
std::optional<int64_t> WindowRequestHoldMs(const resolver::WindowRequest& request,
                                           int64_t default_ms);

}  // namespace match::engine
