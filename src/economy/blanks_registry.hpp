#pragma once

#include <economy/economy_service.hpp>

#include <memory>
#include <string>
#include <vector>

/**
 * @file blanks_registry.hpp
 * @brief The providers a player can claim free Blanks from.
 *
 * A provider is a reward rule (amount, cooldown, daily cap) plus a verifier
 * that decides whether a claim's proof is genuine. The registry only holds
 * configuration; `EconomyService::GrantReward` enforces the limits. The ad
 * provider is off by default and its verifier rejects every proof until a real
 * server-side verification exists.
 */
namespace uni::economy {

/** @brief Decides whether a claim's proof is genuine. */
class IRewardVerifier {
  public:
    virtual ~IRewardVerifier() = default;
    virtual bool Verify(const std::string& proof) const = 0;
};

/** @brief Accepts no proof, so a provider that uses it can never grant. */
class RejectAllVerifier : public IRewardVerifier {
  public:
    bool Verify(const std::string& /*proof*/) const override { return false; }
};

/** @brief One claimable source of Blanks. */
struct BlanksProviderRule {
    std::string id;
    RewardRule reward;
    bool enabled;
    std::shared_ptr<const IRewardVerifier> verifier;
};

class BlanksRegistry {
  public:
    /** @brief Ledger source of provider `id`: `blanks:<id>`. */
    static std::string SourceOf(const std::string& id);

    /**
     * @brief The default registry. The `ad` provider reads
     *        `UNI_BLANKS_AD_ENABLED` (default off), `UNI_BLANKS_AD_REWARD`
     *        (25), `UNI_BLANKS_AD_COOLDOWN_S` (300) and
     *        `UNI_BLANKS_AD_DAILY_CAP` (5).
     */
    static BlanksRegistry FromEnv();

    /** @brief A registry with no provider. */
    static const BlanksRegistry& Empty();

    explicit BlanksRegistry(std::vector<BlanksProviderRule> providers);

    /** @brief The provider with `id` (enabled or not), or `nullptr`. */
    const BlanksProviderRule* Find(const std::string& id) const;

    /** @brief The enabled providers, in registration order. */
    std::vector<const BlanksProviderRule*> Enabled() const;

  private:
    std::vector<BlanksProviderRule> providers_;
};

}  // namespace uni::economy
