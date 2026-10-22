#pragma once

#include <match/expr/types.hpp>

#include <string>
#include <string_view>
#include <vector>

namespace match::modload {

struct EventVariable {
    std::string name;          // rule variable name, without `$`
    std::string payload_path;  // dotted path into HookPayload::data
    match::expr::Type type = match::expr::Type::kString;
    bool optional = false;
};

struct EventBinding {
    std::string hook;  // bare catalogue name
    std::vector<EventVariable> variables;
};

const std::vector<EventBinding>& EventCatalogue();
const EventBinding* FindEventBinding(std::string_view hook);

}  // namespace match::modload
