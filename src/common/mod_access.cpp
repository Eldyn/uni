#include "common/mod_access.hpp"

#include "avatar/rules.hpp"

#include <algorithm>
#include <set>
#include <string>
#include <unordered_set>
#include <vector>

/**
 * @file mod_access.cpp
 * @brief Resolves the mods a lobby may enable from the official set, the
 *        providers and the rule-set catalogue.
 */

namespace uni::lobby {

namespace {

/** @brief True when any provider names `id`. */
bool Listed(const std::vector<ModProvider>& providers, const std::string& id) {
    return std::ranges::any_of(
        providers, [&id](const ModProvider& provider) {
            return std::ranges::find(provider.mods, id) != provider.mods.end();
        });
}

}  // namespace

std::vector<std::string> AvailableMods(
    const std::vector<std::string>& loaded_mod_ids,
    const std::vector<ModProvider>& providers) {
    const std::unordered_set<std::string> loaded(loaded_mod_ids.begin(),
                                                 loaded_mod_ids.end());
    const avatar::RuleCatalogue& catalogue = avatar::RuleCatalogue::Instance();

    std::set<std::string> available;
    for (const std::string& mod : catalogue.OfficialMods()) {
        if (loaded.contains(mod)) available.insert(mod);
    }
    for (const ModProvider& provider : providers) {
        for (const std::string& mod : provider.mods) {
            if (loaded.contains(mod)) available.insert(mod);
        }
    }

    // INFO: each pass only adds mods, so the loop ends after at most one pass
    //       per loaded mod. `catalogue.All()` is ordered, so the growth order
    //       is deterministic even before the result is sorted.
    bool changed = true;
    while (changed) {
        changed = false;
        for (const avatar::RuleSet& rule : catalogue.All()) {
            if (!rule.starter && !Listed(providers, rule.id)) continue;
            const bool satisfied = std::ranges::all_of(
                rule.requires_mods, [&available](const std::string& mod) {
                    return available.contains(mod);
                });
            if (!satisfied) continue;
            for (const std::string& mod : rule.mods) {
                if (loaded.contains(mod) && available.insert(mod).second) {
                    changed = true;
                }
            }
        }
    }

    return {available.begin(), available.end()};
}

std::vector<std::string> Reconcile(const std::vector<std::string>& active,
                                   const std::vector<std::string>& available) {
    const std::unordered_set<std::string> allowed(available.begin(),
                                                  available.end());
    std::vector<std::string> result;
    result.reserve(active.size());
    for (const std::string& mod : active) {
        if (allowed.contains(mod)) result.push_back(mod);
    }
    return result;
}

}  // namespace uni::lobby
