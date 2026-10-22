#include <match/engine/window_options.hpp>

#include <match/ecs/components.hpp>

namespace match::engine {

bool WindowRequestDeflects(const resolver::WindowRequest& request) {
    return request.deflect;
}

std::optional<int64_t> WindowRequestHoldMs(const resolver::WindowRequest& request,
                                           int64_t default_ms) {
    if (request.hold_turn) {
        return request.duration_ms.value_or(default_ms);
    }
    if (request.kind == ecs::kJumpInWindowKind) {
        return request.duration_ms.value_or(default_ms);
    }
    return std::nullopt;
}

}  // namespace match::engine
