#pragma once

#include <string_view>

namespace match {

/**
 * @brief The match property whose member domain has a runtime bridge.
 *
 * A bridged property accepts a string member token (an identifier, an alias or
 * a local name) in assignment position and stores the local token; a read maps
 * the stored token back to the member identifier. `uni:active_color` is the
 * only bridge until Phase 4 drives the bridge from the published attribute
 * tables.
 */
inline constexpr std::string_view kActiveColorProperty = "uni:active_color";

/** @brief True when @p property has a member-token bridge in the runtime. */
inline bool HasMemberBridge(std::string_view property) {
    return property == kActiveColorProperty;
}

}  // namespace match
