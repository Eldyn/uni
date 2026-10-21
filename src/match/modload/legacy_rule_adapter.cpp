#include <match/modload/legacy_rule_adapter.hpp>

#include <match/modload/vocabulary.hpp>

#include <utility>

namespace match::modload {
namespace {

LoadError Error(const std::string& check, const std::string& path,
                std::string message) {
    return LoadError{check, "rules", path, std::move(message)};
}

}  // namespace

std::vector<AdaptedRuleEntry> AdaptRuleEntry(const nlohmann::json& entry,
                                             const std::string& rule_id,
                                             const std::string& path,
                                             std::vector<LoadError>& errors) {
    const bool canonical = entry.contains("event");
    const bool legacy = entry.contains("hooks");
    if (canonical && legacy) {
        errors.push_back(Error("rules.shape", path,
                               "rule '" + rule_id
                                   + "' must use either 'event' or 'hooks', not both"));
        return {};
    }
    if (canonical) {
        AdaptedRuleEntry adapted;
        adapted.canonical = true;
        if (!entry["event"].is_string()) {
            errors.push_back(Error("hook.name", path,
                                   "rule '" + rule_id + "' event must be a string"));
            return {};
        }
        adapted.event = entry["event"].get<std::string>();
        if (adapted.event.rfind("before:", 0) != 0
            && adapted.event.rfind("after:", 0) != 0) {
            errors.push_back(Error(
                "hook.name", path,
                "rule event '" + adapted.event
                    + "' must be 'before:<hook>' or 'after:<hook>'"));
            return {};
        }
        std::string name;
        std::string phase;
        if (!ResolveHook(adapted.event, name, phase) || phase.empty()) {
            errors.push_back(Error(
                "hook.name", path,
                "rule event '" + adapted.event
                    + "' must be 'before:<hook>' or 'after:<hook>'"));
            return {};
        }
        /* INFO: the canonical form owns its guard and its graph; a stray legacy
         *       key would otherwise be dropped silently, which is exactly how a
         *       legacy `where` guard goes missing. */
        bool stray = false;
        for (const char* key : {"where", "nodes", "graph"}) {
            if (!entry.contains(key)) continue;
            stray = true;
            errors.push_back(Error(
                "rules.shape", path,
                "canonical rule '" + rule_id + "' must not carry legacy '" + key
                    + "'; use 'when' and 'steps'"));
        }
        if (stray) return {};
        if (entry.contains("when")) adapted.when = entry["when"];
        if (!entry.contains("steps") || !entry["steps"].is_array()) {
            errors.push_back(Error("rules.steps", path,
                                   "rule '" + rule_id + "' requires a 'steps' array"));
            return {};
        }
        adapted.steps = entry["steps"];
        return {std::move(adapted)};
    }
    if (!legacy) return {};
    if (!entry["hooks"].is_array()) {
        errors.push_back(Error("rules.hook", path,
                               "rule '" + rule_id + "' hooks must be an array"));
        return {};
    }
    std::vector<AdaptedRuleEntry> out;
    for (const nlohmann::json& hook : entry["hooks"]) {
        if (!hook.is_object()) {
            errors.push_back(Error("rules.hook", path,
                                   "rule '" + rule_id
                                       + "' has a non-object hook entry"));
            continue;
        }
        if (!hook.contains("on") || !hook["on"].is_string()) {
            errors.push_back(Error("rules.hook", path,
                                   "rule '" + rule_id
                                       + "' hook requires a string 'on'"));
            continue;
        }
        AdaptedRuleEntry adapted;
        adapted.event = hook["on"].get<std::string>();
        if (hook.contains("phase") && hook["phase"].is_string()) {
            adapted.phase = hook["phase"].get<std::string>();
        }
        if (hook.contains("where")) adapted.where = hook["where"];
        if (hook.contains("nodes")) {
            adapted.nodes = hook;
        } else if (hook.contains("graph")) {
            adapted.nodes = hook["graph"];
        } else {
            adapted.nodes = nlohmann::json{{"nodes", nlohmann::json::array()}};
        }
        out.push_back(std::move(adapted));
    }
    return out;
}

}  // namespace match::modload
