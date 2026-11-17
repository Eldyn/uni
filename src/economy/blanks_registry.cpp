#include "economy/blanks_registry.hpp"

#include <common/env.hpp>

#include <algorithm>
#include <utility>

/**
 * @file blanks_registry.cpp
 * @brief Implements the Blanks provider registry and its env configuration.
 */

namespace uni::economy {

namespace {

constexpr int kDefaultAdReward = 25;
constexpr int kDefaultAdCooldownSeconds = 300;
constexpr int kDefaultAdDailyCap = 5;

}  // namespace

std::string BlanksRegistry::SourceOf(const std::string& id) {
    return "blanks:" + id;
}

BlanksRegistry BlanksRegistry::FromEnv() {
    const std::string id = "ad";
    BlanksProviderRule ad{
        id,
        RewardRule{SourceOf(id),
                   Env::GetInt("UNI_BLANKS_AD_REWARD", kDefaultAdReward),
                   Env::GetInt("UNI_BLANKS_AD_COOLDOWN_S",
                               kDefaultAdCooldownSeconds),
                   Env::GetInt("UNI_BLANKS_AD_DAILY_CAP", kDefaultAdDailyCap)},
        Env::GetInt("UNI_BLANKS_AD_ENABLED", 0) == 1,
        std::make_shared<RejectAllVerifier>()};
    return BlanksRegistry({std::move(ad)});
}

const BlanksRegistry& BlanksRegistry::Empty() {
    static const BlanksRegistry empty({});
    return empty;
}

BlanksRegistry::BlanksRegistry(std::vector<BlanksProviderRule> providers)
    : providers_(std::move(providers)) {}

const BlanksProviderRule* BlanksRegistry::Find(const std::string& id) const {
    const auto found = std::find_if(
        providers_.begin(), providers_.end(),
        [&id](const BlanksProviderRule& rule) { return rule.id == id; });
    return found == providers_.end() ? nullptr : &*found;
}

std::vector<const BlanksProviderRule*> BlanksRegistry::Enabled() const {
    std::vector<const BlanksProviderRule*> enabled;
    for (const BlanksProviderRule& rule : providers_) {
        if (rule.enabled) enabled.push_back(&rule);
    }
    return enabled;
}

}  // namespace uni::economy
