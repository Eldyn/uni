#pragma once

#include <cstdint>

#include <nlohmann/json.hpp>

namespace match::modload {

/**
 * @brief Read a randomize branch's positive integer weight.
 *
 * An unsigned JSON number above `int64_t` cannot be a weight: it would wrap
 * when converted, so it is rejected before the value is read. The compiler and
 * the resolver share this one rule, so load-time and run-time cannot drift.
 *
 * @param branch The branch object; a non-object or a missing `weight` fails.
 * @param out Receives the weight on success; untouched on failure.
 * @return True when `branch` carries a positive weight that fits `int64_t`.
 */
bool PositiveWeight(const nlohmann::json& branch, int64_t& out);

}  // namespace match::modload
