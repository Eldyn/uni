#pragma once

#include <match/modload/artifacts.hpp>

#include <nlohmann/json.hpp>

#include <optional>
#include <string>
#include <vector>

namespace match::modload {

struct AdaptedRuleEntry {
    bool canonical = false;
    std::string event;
    std::optional<std::string> phase;
    std::optional<nlohmann::json> when;
    std::optional<nlohmann::json> where;
    nlohmann::json steps = nlohmann::json::array();
    nlohmann::json nodes = nlohmann::json::object();
};

/**
 * @brief Normalize a rule entry from the canonical or the legacy form.
 *
 * Canonical: `event` plus `when` plus `steps`. Legacy: `hooks[]` with
 * `on`, `phase`, `where` and `nodes` or `graph`. Mixing the two forms is an
 * error. This is the only place the legacy form is read; 3c deletes it.
 */
std::vector<AdaptedRuleEntry> AdaptRuleEntry(const nlohmann::json& entry,
                                             const std::string& rule_id,
                                             const std::string& path,
                                             std::vector<LoadError>& errors);

}  // namespace match::modload
