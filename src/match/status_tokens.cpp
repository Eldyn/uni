#include <match/status.hpp>

#include <cstdint>
#include <limits>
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
    if (token == "independent") {
        spec.policy = ecs::StackPolicy::kIndependent;
        return spec;
    }
    constexpr std::string_view kCapPrefix = "cap:";
    if (token.substr(0, kCapPrefix.size()) != kCapPrefix) {
        return std::nullopt;
    }
    const std::string_view digits = token.substr(kCapPrefix.size());
    if (digits.empty()) return std::nullopt;
    uint64_t value = 0;
    for (char c : digits) {
        if (c < '0' || c > '9') return std::nullopt;
        if (value > std::numeric_limits<uint32_t>::max() / 10u) {
            value = std::numeric_limits<uint32_t>::max();
            break;
        }
        value = value * 10u + static_cast<uint64_t>(c - '0');
    }
    if (value > std::numeric_limits<uint32_t>::max()) {
        value = std::numeric_limits<uint32_t>::max();
    }
    spec.policy = ecs::StackPolicy::kCap;
    spec.cap = static_cast<uint32_t>(value);
    return spec;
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
