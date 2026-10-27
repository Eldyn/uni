#include <match/status.hpp>

#include <optional>
#include <string_view>

/**
 * @file status_tokens.cpp
 * @brief The pure status token parsers.
 *
 * Split from `status.cpp` so a loader-only target (the mod tool) can read a
 * status definition without linking the ECS storage bodies.
 */

namespace match::status {

std::optional<StackSpec> ParseStackToken(std::string_view token) {
    StackSpec spec;
    if (token == "replace") {
        spec.policy = ecs::StackPolicy::kReplace;
        return spec;
    }
    if (token == "accumulate") {
        spec.policy = ecs::StackPolicy::kAccumulate;
        return spec;
    }
    if (token == "refresh") {
        spec.policy = ecs::StackPolicy::kRefresh;
        return spec;
    }
    if (token == "ignore") {
        spec.policy = ecs::StackPolicy::kIgnore;
        return spec;
    }
    return std::nullopt;
}

std::optional<ecs::DurationSpec> ParseStatusDuration(std::string_view token) {
    if (token != "until_removed") return std::nullopt;
    // INFO: the definition declares permanence, which is the engine's
    //       non-positive leg; the status system treats it as "no duration".
    return ecs::DurationSpec{ecs::DurationUnit::kTurns, 0};
}

bool IsStatusScopeSupported(std::string_view token) {
    return token == "seat";
}

}  // namespace match::status
