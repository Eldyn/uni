#include <match/modload/event_catalogue.hpp>

#include <match/modload/vocabulary.hpp>

#include <utility>

namespace match::modload {

const std::vector<EventBinding>& EventCatalogue() {
    using match::expr::Type;
    static const std::vector<EventBinding> kBindings = [] {
        auto v = [](std::string name, std::string path, Type type,
                    bool optional = false) {
            EventVariable variable;
            variable.name = std::move(name);
            variable.payload_path = std::move(path);
            variable.type = type;
            variable.optional = optional;
            return variable;
        };
        return std::vector<EventBinding>{
            {"match_start", {}},
            {"match_end", {}},
            {"round_start", {v("round", "round", Type::kInt)}},
            {"round_end", {v("round", "round", Type::kInt)}},
            {"turn_start", {v("player", "player", Type::kSeat)}},
            {"turn_end", {v("player", "player", Type::kSeat)}},
            {"play",
             {v("played", "card", Type::kCard), v("player", "player", Type::kSeat),
              v("from", "from.kind", Type::kString)}},
            {"draw_attempt",
             {v("player", "player", Type::kSeat), v("source", "source", Type::kString),
              v("cause", "cause", Type::kString)}},
            {"draw",
             {v("card", "card", Type::kCard), v("player", "player", Type::kSeat),
              v("cause", "cause", Type::kString)}},
            {"shuffle",
             {v("draw_size", "draw_size", Type::kInt),
              v("discard_size", "discard_size", Type::kInt)}},
            {"pile_empty", {v("pile", "pile", Type::kString)}},
            {"hand_empty", {v("player", "player", Type::kSeat)}},
            {"win_check", {v("player", "player", Type::kSeat, true)}},
            {"status_applied",
             {v("target", "target", Type::kSeat), v("status", "status_kind", Type::kString),
              v("magnitude", "magnitude", Type::kInt)}},
            {"status_removed",
             {v("target", "target", Type::kSeat), v("status", "status_kind", Type::kString),
              v("instance", "instance", Type::kInt)}},
            {"window_open", {v("window", "window.id", Type::kInt)}},
            {"window_close", {v("window", "window.id", Type::kInt)}},
            {"effect_applied", {v("op", "op", Type::kString)}},
            {"card_entered_zone",
             {v("card", "card", Type::kCard), v("from", "from.kind", Type::kString, true),
              v("to", "to.kind", Type::kString)}},
            {"card_left_zone",
             {v("card", "card", Type::kCard), v("from", "from.kind", Type::kString, true),
              v("to", "to.kind", Type::kString)}},
            {"roll", {v("sides", "spec.sides", Type::kInt)}},
            {"visibility_granted",
             {v("viewer", "viewer", Type::kSeat), v("target", "target", Type::kSeat),
              v("aspects", "aspects", Type::kMemberSet)}},
            {"visibility_revoked",
             {v("viewer", "viewer", Type::kSeat), v("target", "target", Type::kSeat),
              v("aspects", "aspects", Type::kMemberSet)}},
        };
    }();
    return kBindings;
}

const EventBinding* FindEventBinding(std::string_view hook) {
    for (const EventBinding& binding : EventCatalogue()) {
        if (binding.hook == hook) return &binding;
    }
    return nullptr;
}

}  // namespace match::modload
