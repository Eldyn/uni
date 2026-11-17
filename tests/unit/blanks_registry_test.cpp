#include <doctest/doctest.h>

#include <economy/blanks_registry.hpp>

#include <cstdlib>
#include <memory>
#include <string>

/**
 * @file blanks_registry_test.cpp
 * @brief The Blanks provider registry: env defaults, the off-by-default ad
 *        flag, the reject-all verifier and lookup order.
 */

using uni::economy::BlanksProviderRule;
using uni::economy::BlanksRegistry;
using uni::economy::RejectAllVerifier;
using uni::economy::RewardRule;

namespace {

constexpr const char* kAdEnvNames[] = {
    "UNI_BLANKS_AD_ENABLED", "UNI_BLANKS_AD_REWARD", "UNI_BLANKS_AD_COOLDOWN_S",
    "UNI_BLANKS_AD_DAILY_CAP"};

/** @brief Clears the ad env on entry and exit so cases never leak into others. */
struct CleanAdEnv {
    CleanAdEnv() { Clear(); }
    ~CleanAdEnv() { Clear(); }
    static void Clear() {
        for (const char* name : kAdEnvNames) unsetenv(name);
    }
};

BlanksProviderRule Rule(const std::string& id, bool enabled) {
    return BlanksProviderRule{id,
                              RewardRule{BlanksRegistry::SourceOf(id), 10, 60, 2},
                              enabled, std::make_shared<RejectAllVerifier>()};
}

}  // namespace

TEST_CASE("blanks registry: the default ad provider exists and is disabled") {
    CleanAdEnv env;
    const BlanksRegistry registry = BlanksRegistry::FromEnv();

    const BlanksProviderRule* ad = registry.Find("ad");
    REQUIRE(ad != nullptr);
    CHECK_FALSE(ad->enabled);
    CHECK(ad->reward.source == "blanks:ad");
    CHECK(ad->reward.amount == 25);
    CHECK(ad->reward.cooldown_s == 300);
    CHECK(ad->reward.daily_cap == 5);
    CHECK(registry.Enabled().empty());
}

TEST_CASE("blanks registry: the env flag and numbers configure the ad provider") {
    CleanAdEnv env;
    setenv("UNI_BLANKS_AD_ENABLED", "1", 1);
    setenv("UNI_BLANKS_AD_REWARD", "40", 1);
    setenv("UNI_BLANKS_AD_COOLDOWN_S", "120", 1);
    setenv("UNI_BLANKS_AD_DAILY_CAP", "3", 1);
    const BlanksRegistry registry = BlanksRegistry::FromEnv();

    const BlanksProviderRule* ad = registry.Find("ad");
    REQUIRE(ad != nullptr);
    CHECK(ad->enabled);
    CHECK(ad->reward.amount == 40);
    CHECK(ad->reward.cooldown_s == 120);
    CHECK(ad->reward.daily_cap == 3);
    CHECK(registry.Enabled().size() == 1);
}

TEST_CASE("blanks registry: any other flag value keeps the ad provider off") {
    CleanAdEnv env;
    setenv("UNI_BLANKS_AD_ENABLED", "yes", 1);
    CHECK_FALSE(BlanksRegistry::FromEnv().Find("ad")->enabled);
}

TEST_CASE("blanks registry: the ad verifier rejects every proof") {
    CleanAdEnv env;
    setenv("UNI_BLANKS_AD_ENABLED", "1", 1);
    const BlanksRegistry registry = BlanksRegistry::FromEnv();

    const BlanksProviderRule* ad = registry.Find("ad");
    REQUIRE(ad != nullptr);
    REQUIRE(ad->verifier != nullptr);
    CHECK_FALSE(ad->verifier->Verify(""));
    CHECK_FALSE(ad->verifier->Verify("valid-looking-proof"));
}

TEST_CASE("blanks registry: Enabled omits disabled providers and keeps order") {
    const BlanksRegistry registry(
        {Rule("first", true), Rule("off", false), Rule("last", true)});

    const auto enabled = registry.Enabled();
    REQUIRE(enabled.size() == 2);
    CHECK(enabled[0]->id == "first");
    CHECK(enabled[1]->id == "last");
    CHECK(registry.Find("off") != nullptr);
}

TEST_CASE("blanks registry: an unknown id is nullptr and Empty has no provider") {
    const BlanksRegistry registry({Rule("first", true)});
    CHECK(registry.Find("missing") == nullptr);
    CHECK(BlanksRegistry::Empty().Find("ad") == nullptr);
    CHECK(BlanksRegistry::Empty().Enabled().empty());
}
