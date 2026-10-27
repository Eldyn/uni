#pragma once

#include <cstdint>
#include <limits>

/**
 * @file saturate.hpp
 * @brief Saturation arithmetic shared by every engine layer.
 *
 * One owner for the adds the mutation fold, the status magnitudes and the
 * status-transfer totals all need: clamping at the type limit instead of
 * wrapping. Callers must not re-implement their own copy.
 */

namespace match {

/** @brief Add two signed 64-bit values, clamping at the int64 limits. */
constexpr std::int64_t SaturatingAdd(std::int64_t a, std::int64_t b) {
    if (b > 0 && a > std::numeric_limits<std::int64_t>::max() - b) {
        return std::numeric_limits<std::int64_t>::max();
    }
    if (b < 0 && a < std::numeric_limits<std::int64_t>::min() - b) {
        return std::numeric_limits<std::int64_t>::min();
    }
    return a + b;
}

/** @brief Add two signed 32-bit values, clamping at the int32 limits. */
constexpr std::int32_t SaturatingAdd32(std::int32_t a, std::int32_t b) {
    return static_cast<std::int32_t>(SaturatingAdd(a, b));
}

}  // namespace match
