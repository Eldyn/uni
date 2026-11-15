#pragma once

#include "match/modload/artifacts.hpp"

#include <cstdint>
#include <optional>
#include <utility>

/**
 * @file setting_range.hpp
 * @brief The integer bounds a manifest setting declares.
 */
namespace match::modload {

/**
 * @brief The `[min, max]` bounds of an integer setting, each side optional.
 *
 * Reads both declared forms: `{"min": a, "max": b}` and `[a, b]`.
 */
struct SettingBounds {
    std::optional<std::int64_t> low;
    std::optional<std::int64_t> high;
};

inline SettingBounds BoundsOf(const SettingDecl& decl) {
    SettingBounds bounds;
    if (!decl.range.has_value() || decl.range->is_null()) return bounds;
    const nlohmann::json& range = *decl.range;
    if (range.is_object()) {
        if (range.contains("min") && range["min"].is_number_integer()) {
            bounds.low = range["min"].get<std::int64_t>();
        }
        if (range.contains("max") && range["max"].is_number_integer()) {
            bounds.high = range["max"].get<std::int64_t>();
        }
    } else if (range.is_array() && range.size() == 2 && range[0].is_number_integer()
               && range[1].is_number_integer()) {
        bounds.low = range[0].get<std::int64_t>();
        bounds.high = range[1].get<std::int64_t>();
    }
    return bounds;
}

/** @brief `value` clamped into the declared bounds. */
inline std::int64_t ClampSettingValue(const SettingDecl& decl, std::int64_t value) {
    const SettingBounds bounds = BoundsOf(decl);
    if (bounds.low.has_value() && value < *bounds.low) value = *bounds.low;
    if (bounds.high.has_value() && value > *bounds.high) value = *bounds.high;
    return value;
}

}  // namespace match::modload
