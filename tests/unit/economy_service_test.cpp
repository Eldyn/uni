#include <doctest/doctest.h>

#include <avatar/catalogue.hpp>
#include <avatar/loadout.hpp>
#include <avatar/rules.hpp>
#include <database.hpp>
#include <economy/economy_service.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <vector>

/**
 * @file economy_service_test.cpp
 * @brief The ledger service: credit idempotency, the buy transaction and the
 *        ownership reads. Every case runs against the shared in-memory DB
 *        (`test_main.cpp`) under usernames this file owns, so cases never see
 *        each other's rows.
 */

using nlohmann::json;
using uni::avatar::Catalogue;
using uni::avatar::ValidateLoadout;
using uni::economy::BuyStatus;
using uni::economy::EconomyService;
using uni::economy::GrantStatus;
using uni::economy::RewardRule;
using uni::economy::LedgerRow;
using uni::economy::PopularItem;

namespace {

/** @brief The rule-set ids the cases below buy from the shared test catalogue. */
constexpr const char* kPartyRule = "uni:rules_party";
constexpr const char* kStarterRule = "uni:rules_starter";
constexpr const char* kHiddenRule = "uni:rules_hidden";
constexpr const char* kUnlistedRule = "uni:rules_unlisted";

/** @brief Write one JSON document, creating its parent folder. */
void WriteRuleFile(const std::filesystem::path& path, const json& node) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << node.dump();
}

/**
 * @brief Load a fixed rule catalogue before any case runs.
 *
 * `EconomyService::Buy` and `OwnsItem` read `RuleCatalogue::Instance()`, so the
 * test binary needs the process-wide catalogue too. A static initializer runs
 * before `main`, which also covers the controller cases that buy avatar items.
 */
struct RuleCatalogueInit {
    RuleCatalogueInit() {
        namespace fs = std::filesystem;
        const fs::path root = fs::temp_directory_path() / "uni_economy_rules";
        std::error_code error;
        fs::remove_all(root, error);
        fs::create_directories(root / "rules", error);

        WriteRuleFile(root / "rules" / "official.json",
                      json{{"mods", json::array({"jump_in"})}});
        WriteRuleFile(root / "rules" / "party.json",
                      json{{"id", kPartyRule},
                           {"order", 10},
                           {"name", "Party Rules"},
                           {"mods", json::array({"progressive", "draw_stacking"})},
                           {"rarity", "rare"},
                           {"price", 250}});
        WriteRuleFile(root / "rules" / "starter.json",
                      json{{"id", kStarterRule},
                           {"order", 20},
                           {"name", "Starter Rules"},
                           {"mods", json::array({"force_play"})},
                           {"rarity", "basic"},
                           {"price", 0},
                           {"starter", true}});
        WriteRuleFile(root / "rules" / "hidden.json",
                      json{{"id", kHiddenRule},
                           {"order", 30},
                           {"name", "Hidden Rules"},
                           {"mods", json::array({"no_bluffing"})},
                           {"rarity", "common"},
                           {"price", 100},
                           {"hidden", true}});
        WriteRuleFile(root / "rules" / "unlisted.json",
                      json{{"id", kUnlistedRule},
                           {"order", 40},
                           {"name", "Unlisted Rules"},
                           {"mods", json::array({"seven_zero"})},
                           {"rarity", "common"},
                           {"price", 100},
                           {"unlisted", true}});

        uni::avatar::RuleCatalogue::LoadGlobal(root.string());
    }
};

const RuleCatalogueInit g_rule_catalogue_init;

/** @brief A tiny catalogue with three starters, three buyable items, one hidden. */
json ValidDoc() {
    return json::parse(R"({
        "version": 1,
        "shape_sockets": {
            "uni:round": {
                "eyes": [36, 26],
                "mouth": [42, 40],
                "head_top": [32, 4],
                "body_center": [48, 62]
            }
        },
        "palettes": [
            {
                "id": "basic",
                "name": "Basic",
                "price": 0,
                "starter": true,
                "swatches": [
                    { "id": "basic:red", "hex": "#e84a4a" },
                    { "id": "basic:blue", "hex": "#4a6ae8" }
                ]
            },
            {
                "id": "uni:neon",
                "name": "Neon",
                "price": 250,
                "swatches": [
                    {
                        "id": "uni:neon:hot",
                        "hex": "#ff2d95",
                        "price": 250,
                        "rarity": "rare"
                    },
                    {
                        "id": "uni:neon:secret",
                        "hex": "#00e5ff",
                        "price": 600,
                        "rarity": "rare",
                        "hidden": true
                    },
                    { "id": "uni:neon:plain", "hex": "#39ff14" }
                ]
            },
            {
                "id": "uni:pastel",
                "name": "Pastel",
                "price": 150,
                "swatches": [
                    { "id": "uni:pastel:mint", "hex": "#b5ead7" }
                ]
            },
            {
                "id": "uni:free",
                "name": "Free",
                "price": 0,
                "swatches": [
                    { "id": "uni:free:grey", "hex": "#999999" }
                ]
            }
        ],
        "items": [
            {
                "id": "uni:round",
                "slot": "shape",
                "name": "Round",
                "asset": { "kind": "strip", "path": "shapes/uni_round.png" },
                "regions": 1,
                "rarity": "common",
                "price": 0,
                "starter": true
            },
            {
                "id": "uni:eyes_dot",
                "slot": "eyes",
                "name": "Dot eyes",
                "asset": { "kind": "strip", "path": "eyes/uni_eyes_dot.png" },
                "regions": 1,
                "rarity": "common",
                "price": 0,
                "starter": true
            },
            {
                "id": "uni:mouth_smile",
                "slot": "mouth",
                "name": "Smile",
                "asset": { "kind": "strip", "path": "mouth/uni_mouth_smile.png" },
                "regions": 1,
                "rarity": "common",
                "price": 0,
                "starter": true
            },
            {
                "id": "uni:hat_cap",
                "slot": "head_top",
                "name": "Cap",
                "asset": { "kind": "strip", "path": "head_top/uni_hat_cap.png" },
                "regions": 1,
                "rarity": "common",
                "price": 100
            },
            {
                "id": "uni:mask_visor",
                "slot": "mask",
                "name": "Visor",
                "asset": { "kind": "strip", "path": "mask/uni_mask_visor.png" },
                "regions": 1,
                "rarity": "rare",
                "price": 250
            },
            {
                "id": "uni:body_suit",
                "slot": "bodywear",
                "name": "Suit",
                "asset": { "kind": "strip", "path": "bodywear/uni_body_suit.png" },
                "regions": 0,
                "rarity": "rare",
                "price": 600
            },
            {
                "id": "uni:card_face_midnight",
                "slot": "card_face",
                "name": "Midnight",
                "asset": {
                    "kind": "still",
                    "path": "cards/skins/midnight",
                    "bob": [[0, 0], [0, 0], [0, 0], [0, 0], [0, 0]]
                },
                "regions": 0,
                "tint": "none",
                "rarity": "rare",
                "price": 400
            },
            {
                "id": "uni:card_face_alt",
                "slot": "card_face",
                "name": "Alternate",
                "asset": {
                    "kind": "still",
                    "path": "cards/skins/midnight",
                    "bob": [[0, 0], [0, 0], [0, 0], [0, 0], [0, 0]]
                },
                "regions": 0,
                "tint": "none",
                "rarity": "rare",
                "price": 450
            },
            {
                "id": "uni:card_back_stars",
                "slot": "card_back",
                "name": "Stars",
                "asset": {
                    "kind": "still",
                    "path": "cards/backs/stars.png",
                    "bob": [[0, 0], [0, 0], [0, 0], [0, 0], [0, 0]]
                },
                "regions": 0,
                "tint": "none",
                "rarity": "rare",
                "price": 300
            },
            {
                "id": "uni:playmat_dusk",
                "slot": "playmat",
                "name": "Dusk",
                "asset": {
                    "kind": "still",
                    "path": "playmat/dusk.png",
                    "bob": [[0, 0], [0, 0], [0, 0], [0, 0], [0, 0]]
                },
                "regions": 0,
                "tint": "none",
                "rarity": "rare",
                "price": 500
            },
            {
                "id": "uni:backdrop_midnight",
                "slot": "background",
                "name": "Midnight",
                "asset": {
                    "kind": "still",
                    "path": "backdrops/midnight.png",
                    "bob": [[0, 0], [0, 0], [0, 0], [0, 0], [0, 0]]
                },
                "regions": 0,
                "tint": "none",
                "rarity": "common",
                "price": 300
            },
            {
                "id": "uni:backdrop_dusk_sky",
                "slot": "background",
                "name": "Dusk sky",
                "asset": {
                    "kind": "still",
                    "path": "backdrops/dusk_sky.png",
                    "bob": [[0, 0], [0, 0], [0, 0], [0, 0], [0, 0]]
                },
                "regions": 0,
                "tint": "none",
                "rarity": "rare",
                "price": 500
            },
            {
                "id": "uni:fx_draw_spark",
                "slot": "fx_draw",
                "name": "Spark",
                "asset": {
                    "kind": "still",
                    "path": "fx/draw_spark.png",
                    "bob": [[0, 0], [0, 0], [0, 0], [0, 0], [0, 0]]
                },
                "regions": 0,
                "tint": "none",
                "rarity": "rare",
                "price": 400
            },
            {
                "id": "uni:fx_win_burst",
                "slot": "fx_win",
                "name": "Burst",
                "asset": {
                    "kind": "still",
                    "path": "fx/win_burst.png",
                    "bob": [[0, 0], [0, 0], [0, 0], [0, 0], [0, 0]]
                },
                "regions": 0,
                "tint": "none",
                "rarity": "rare",
                "price": 400
            },
            {
                "id": "uni:hat_hidden",
                "slot": "head_top",
                "name": "Secret cap",
                "asset": { "kind": "strip", "path": "head_top/uni_hat_hidden.png" },
                "regions": 1,
                "rarity": "common",
                "price": 100,
                "hidden": true
            }
        ],
        "featured": ["uni:hat_cap"]
    })");
}

/** @brief A username this test file owns, so cleanup stays scoped. */
std::string Name(const std::string& tag) { return "economy_test_" + tag; }

/** @brief Drop every ledger, ownership and user row this file inserted. */
void CleanupRows() {
    auto ledger = Database::Get().Exec(
        "DELETE FROM cash_ledger WHERE user_id IN "
        "(SELECT id FROM users WHERE username LIKE 'economy_test_%');");
    REQUIRE(ledger.has_value());
    auto owned = Database::Get().Exec(
        "DELETE FROM item_ownership WHERE user_id IN "
        "(SELECT id FROM users WHERE username LIKE 'economy_test_%');");
    REQUIRE(owned.has_value());
    auto wishlist = Database::Get().Exec(
        "DELETE FROM wishlist WHERE user_id IN "
        "(SELECT id FROM users WHERE username LIKE 'economy_test_%');");
    REQUIRE(wishlist.has_value());
    auto cosmetics = Database::Get().Exec(
        "DELETE FROM user_cosmetics WHERE user_id IN "
        "(SELECT id FROM users WHERE username LIKE 'economy_test_%');");
    REQUIRE(cosmetics.has_value());
    auto users = Database::Get().Exec(
        "DELETE FROM users WHERE username LIKE 'economy_test_%';");
    REQUIRE(users.has_value());
}

/** @brief Register one account with no cash. */
void MakeUser(const std::string& username) {
    auto res = Database::Get().Exec(
        "INSERT INTO users (username, pass_hash, salt, email, email_verified, "
        "created_at) VALUES (?, 'hash', 'salt', ?, 1, 0);",
        {username, username + "@example.test"});
    REQUIRE(res.has_value());
}

/** @brief Migrate, clear the file's rows, and clear again on teardown. */
struct EconomyFixture {
    EconomyFixture() {
        REQUIRE(Database::Get().RunMigrations().has_value());
        CleanupRows();
    }
    ~EconomyFixture() { CleanupRows(); }
};

/** @brief The ledger sum for `username`, the value the cache must match. */
std::int64_t LedgerSum(const std::string& username) {
    auto row = Database::Get().QueryOne(
        "SELECT COALESCE(SUM(amount), 0) AS total FROM cash_ledger "
        "WHERE user_id = (SELECT id FROM users WHERE username = ?);",
        {username});
    REQUIRE(row.has_value());
    REQUIRE(row->has_value());
    return row.value()->Get<int>("total");
}

/** @brief The number of ledger rows for `username`. */
int LedgerCount(const std::string& username) {
    auto row = Database::Get().QueryOne(
        "SELECT COUNT(*) AS count FROM cash_ledger "
        "WHERE user_id = (SELECT id FROM users WHERE username = ?);",
        {username});
    REQUIRE(row.has_value());
    REQUIRE(row->has_value());
    return row.value()->Get<int>("count");
}

/** @brief The number of ownership rows for `username`. */
int OwnedCount(const std::string& username) {
    auto row = Database::Get().QueryOne(
        "SELECT COUNT(*) AS count FROM item_ownership "
        "WHERE user_id = (SELECT id FROM users WHERE username = ?);",
        {username});
    REQUIRE(row.has_value());
    REQUIRE(row->has_value());
    return row.value()->Get<int>("count");
}

/* 2026-12-01T00:00:00Z and 2026-12-08T00:00:00Z, the sale window below. */
constexpr std::int64_t kSaleFrom = 1796083200;
constexpr std::int64_t kSaleUntil = 1796688000;

/** @brief `ValidDoc` with `uni:hat_cap` changed by `mutate`. */
template <typename Mutate>
json DocWithHatCap(Mutate mutate) {
    json doc = ValidDoc();
    for (json& item : doc["items"]) {
        if (item["id"] == "uni:hat_cap") mutate(item);
    }
    return doc;
}

/** @brief `uni:hat_cap` at list price 100, on sale at 60 in the window. */
json SaleDoc() {
    return DocWithHatCap([](json& item) {
        item["sale"] = {{"price", 60},
                        {"from", "2026-12-01T00:00:00Z"},
                        {"until", "2026-12-08T00:00:00Z"}};
    });
}

/** @brief `uni:hat_cap` marked secret. */
json SecretDoc() {
    return DocWithHatCap(
        [](json& item) { item["secret"] = json{{"hint", "find me"}}; });
}

/** @brief Insert one `item_ownership` row for `username` at `acquired_at`. */
void AddOwnership(const std::string& username, const std::string& item_id,
                  const std::string& source, std::int64_t acquired_at) {
    auto res = Database::Get().Exec(
        "INSERT INTO item_ownership (user_id, item_id, source, acquired_at) "
        "VALUES ((SELECT id FROM users WHERE username = ?), ?, ?, ?);",
        {username, item_id, source, static_cast<int>(acquired_at)});
    REQUIRE(res.has_value());
}

/** @brief Insert one `wishlist` row for `username` at `created_at`. */
void AddWishlistRow(const std::string& username, const std::string& item_id,
                    std::int64_t created_at) {
    auto res = Database::Get().Exec(
        "INSERT INTO wishlist (user_id, item_id, created_at) "
        "VALUES ((SELECT id FROM users WHERE username = ?), ?, ?);",
        {username, item_id, static_cast<int>(created_at)});
    REQUIRE(res.has_value());
}

/** @brief The ranking rows whose item id starts with `prefix`. */
std::vector<PopularItem> WithPrefix(const std::vector<PopularItem>& ranking,
                                    const std::string& prefix) {
    std::vector<PopularItem> picked;
    for (const PopularItem& entry : ranking) {
        if (entry.item_id.rfind(prefix, 0) == 0) picked.push_back(entry);
    }
    return picked;
}

}  // namespace

TEST_CASE("economy: Credit adds the amount and one ledger row") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("credit");
    MakeUser(user);

    CHECK(economy.Credit(user, 20, "match_base", "match-1", 1000));
    CHECK(economy.Balance(user) == 20);
    CHECK(LedgerCount(user) == 1);

    CHECK(economy.Credit(user, 30, "match_win", "match-1", 1000));
    CHECK(economy.Balance(user) == 50);
    CHECK(LedgerCount(user) == 2);
}

TEST_CASE("economy: a repeated Credit ref returns false and leaves the balance") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("credit_repeat");
    MakeUser(user);

    CHECK(economy.Credit(user, 20, "match_base", "match-1", 1000));
    CHECK_FALSE(economy.Credit(user, 20, "match_base", "match-1", 1000));
    CHECK(economy.Balance(user) == 20);
    CHECK(LedgerCount(user) == 1);
}

TEST_CASE("economy: Credit and Balance fail for a user without a row") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);

    CHECK_FALSE(economy.Credit(Name("ghost"), 20, "match_base", "m", 1000));
    CHECK_FALSE(economy.Balance(Name("ghost")).has_value());
}

namespace {

constexpr std::int64_t kSecondsPerDay = 86400;
constexpr std::int64_t kDayStart = 1760000000 - (1760000000 % kSecondsPerDay);

/** @brief A 25-Blank reward with a 300 s cooldown and 3 claims a day. */
RewardRule TestRewardRule() { return RewardRule{"blanks:test", 25, 300, 3}; }

}  // namespace

TEST_CASE("economy: GrantReward credits the reward and writes one ledger row") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("grant");
    MakeUser(user);

    const auto result =
        economy.GrantReward(user, TestRewardRule(), "req-1", kDayStart + 100);
    CHECK(result.status == GrantStatus::kOk);
    CHECK(result.balance == 25);
    CHECK(economy.Balance(user) == 25);
    CHECK(LedgerCount(user) == 1);
    const auto rows = economy.Recent(user, 5);
    REQUIRE(rows.size() == 1);
    CHECK(rows[0].source == "blanks:test");
    CHECK(rows[0].ref == "req-1");
    CHECK(rows[0].amount == 25);
}

TEST_CASE("economy: GrantReward replays a request id without a second credit") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("grant_replay");
    MakeUser(user);

    REQUIRE(economy.GrantReward(user, TestRewardRule(), "req-1", kDayStart + 100)
                .status == GrantStatus::kOk);
    const auto replay =
        economy.GrantReward(user, TestRewardRule(), "req-1", kDayStart + 101);
    CHECK(replay.status == GrantStatus::kOk);
    CHECK(replay.balance == 25);
    CHECK(economy.Balance(user) == 25);
    CHECK(LedgerCount(user) == 1);
}

TEST_CASE("economy: GrantReward refuses inside the cooldown and allows after it") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("grant_cooldown");
    MakeUser(user);
    const std::int64_t first = kDayStart + 100;
    REQUIRE(economy.GrantReward(user, TestRewardRule(), "req-1", first).status ==
            GrantStatus::kOk);

    const auto early =
        economy.GrantReward(user, TestRewardRule(), "req-2", first + 299);
    CHECK(early.status == GrantStatus::kCooldown);
    CHECK(early.retry_at == first + 300);
    CHECK(early.balance == 25);
    CHECK(LedgerCount(user) == 1);

    const auto ready =
        economy.GrantReward(user, TestRewardRule(), "req-2", first + 300);
    CHECK(ready.status == GrantStatus::kOk);
    CHECK(ready.balance == 50);
    CHECK(LedgerCount(user) == 2);
}

TEST_CASE("economy: GrantReward stops at the daily cap and resets at UTC midnight") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("grant_cap");
    MakeUser(user);
    const RewardRule rule = TestRewardRule();
    std::int64_t now = kDayStart + 100;
    for (int claim = 0; claim < rule.daily_cap; ++claim) {
        REQUIRE(economy.GrantReward(user, rule, "req-" + std::to_string(claim), now)
                    .status == GrantStatus::kOk);
        now += rule.cooldown_s;
    }

    const auto capped = economy.GrantReward(user, rule, "req-over", now);
    CHECK(capped.status == GrantStatus::kDailyCap);
    CHECK(capped.resets_at == kDayStart + kSecondsPerDay);
    CHECK(LedgerCount(user) == rule.daily_cap);

    const auto replay = economy.GrantReward(user, rule, "req-0", now);
    CHECK(replay.status == GrantStatus::kOk);
    CHECK(LedgerCount(user) == rule.daily_cap);

    const auto next_day =
        economy.GrantReward(user, rule, "req-next", kDayStart + kSecondsPerDay);
    CHECK(next_day.status == GrantStatus::kOk);
    CHECK(LedgerCount(user) == rule.daily_cap + 1);
}

TEST_CASE("economy: GrantReward fails for a user without a row") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);

    const auto result = economy.GrantReward(Name("ghost"), TestRewardRule(),
                                            "req-1", kDayStart + 100);
    CHECK(result.status == GrantStatus::kNoAccount);
}

TEST_CASE("economy: RewardStatus reports claims today, next claim and reset") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("grant_status");
    MakeUser(user);
    const RewardRule rule = TestRewardRule();

    const auto idle = economy.RewardStatus(user, rule, kDayStart + 50);
    REQUIRE(idle.has_value());
    CHECK(idle->claims_today == 0);
    CHECK(idle->next_at == 0);
    CHECK(idle->resets_at == kDayStart + kSecondsPerDay);

    REQUIRE(economy.GrantReward(user, rule, "req-1", kDayStart + 100).status ==
            GrantStatus::kOk);
    const auto busy = economy.RewardStatus(user, rule, kDayStart + 150);
    REQUIRE(busy.has_value());
    CHECK(busy->claims_today == 1);
    CHECK(busy->next_at == kDayStart + 400);

    CHECK_FALSE(economy.RewardStatus(Name("ghost"), rule, kDayStart).has_value());
}

TEST_CASE("economy: UtcDayStart rounds down to 00:00 UTC") {
    CHECK(uni::economy::UtcDayStart(kDayStart) == kDayStart);
    CHECK(uni::economy::UtcDayStart(kDayStart + kSecondsPerDay - 1) == kDayStart);
    CHECK(uni::economy::UtcDayStart(kDayStart + kSecondsPerDay) ==
          kDayStart + kSecondsPerDay);
}

TEST_CASE("economy: Buy exactly at price leaves balance 0") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("exact");
    MakeUser(user);
    REQUIRE(economy.Credit(user, 100, "grant", "seed", 1000));

    const auto result = economy.Buy(user, "uni:hat_cap", "req-exact", 1000);
    CHECK(result.status == BuyStatus::kOk);
    CHECK(result.balance == 0);
    CHECK(economy.Balance(user) == 0);
    CHECK(economy.OwnsItem(user, "uni:hat_cap"));
}

TEST_CASE("economy: Buy one cash short returns kInsufficient and writes nothing") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("short");
    MakeUser(user);
    REQUIRE(economy.Credit(user, 99, "grant", "seed", 1000));

    const auto result = economy.Buy(user, "uni:hat_cap", "req-short", 1000);
    CHECK(result.status == BuyStatus::kInsufficient);
    CHECK(economy.Balance(user) == 99);
    CHECK(LedgerCount(user) == 1);
    CHECK(OwnedCount(user) == 0);
}

TEST_CASE("economy: the same request id buys once and replays with the balance") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("replay");
    MakeUser(user);
    REQUIRE(economy.Credit(user, 300, "grant", "seed", 1000));

    const auto first = economy.Buy(user, "uni:hat_cap", "req-1", 1000);
    CHECK(first.status == BuyStatus::kOk);
    CHECK(first.balance == 200);

    const auto second = economy.Buy(user, "uni:hat_cap", "req-1", 1000);
    CHECK(second.status == BuyStatus::kOk);
    CHECK(second.balance == 200);

    CHECK(economy.Balance(user) == 200);
    CHECK(OwnedCount(user) == 1);
    auto purchases = Database::Get().QueryOne(
        "SELECT COUNT(*) AS count FROM cash_ledger "
        "WHERE source = 'purchase' AND user_id = "
        "(SELECT id FROM users WHERE username = ?);",
        {user});
    REQUIRE(purchases.has_value());
    REQUIRE(purchases->has_value());
    CHECK(purchases.value()->Get<int>("count") == 1);
}

TEST_CASE("economy: Buy of a starter or an owned item returns kAlreadyOwned") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("owned");
    MakeUser(user);
    REQUIRE(economy.Credit(user, 500, "grant", "seed", 1000));

    const auto starter = economy.Buy(user, "uni:eyes_dot", "req-starter", 1000);
    CHECK(starter.status == BuyStatus::kAlreadyOwned);

    REQUIRE(economy.Buy(user, "uni:hat_cap", "req-first", 1000).status
            == BuyStatus::kOk);
    const auto again = economy.Buy(user, "uni:hat_cap", "req-second", 1000);
    CHECK(again.status == BuyStatus::kAlreadyOwned);
    CHECK(economy.Balance(user) == 400);
}

TEST_CASE("economy: Buy of a hidden item returns kNotAvailable") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("hidden");
    MakeUser(user);
    REQUIRE(economy.Credit(user, 500, "grant", "seed", 1000));

    const auto result = economy.Buy(user, "uni:hat_hidden", "req-hidden", 1000);
    CHECK(result.status == BuyStatus::kNotAvailable);
    CHECK(OwnedCount(user) == 0);
}

TEST_CASE("economy: Buy charges the sale price inside the window") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(SaleDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("sale_inside");
    MakeUser(user);
    REQUIRE(economy.Credit(user, 100, "grant", "seed", kSaleFrom));

    const auto result = economy.Buy(user, "uni:hat_cap", "req-sale", kSaleFrom);
    CHECK(result.status == BuyStatus::kOk);
    CHECK(result.balance == 40);
    CHECK(economy.Balance(user) == 40);
}

TEST_CASE("economy: Buy charges the list price at the sale end") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(SaleDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("sale_end");
    MakeUser(user);
    REQUIRE(economy.Credit(user, 150, "grant", "seed", kSaleUntil));

    const auto result =
        economy.Buy(user, "uni:hat_cap", "req-sale-end", kSaleUntil);
    CHECK(result.status == BuyStatus::kOk);
    CHECK(result.balance == 50);
}

TEST_CASE("economy: Buy with a stale expected price returns kPriceChanged and writes nothing") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(SaleDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("stale_price");
    MakeUser(user);
    REQUIRE(economy.Credit(user, 500, "grant", "seed", kSaleFrom));

    const auto stale =
        economy.Buy(user, "uni:hat_cap", "req-stale", kSaleFrom, 80);
    CHECK(stale.status == BuyStatus::kPriceChanged);
    CHECK(stale.price == 60);
    CHECK(economy.Balance(user) == 500);
    CHECK(LedgerCount(user) == 1);
    CHECK(OwnedCount(user) == 0);

    const auto fresh =
        economy.Buy(user, "uni:hat_cap", "req-fresh", kSaleFrom, 60);
    CHECK(fresh.status == BuyStatus::kOk);
    CHECK(fresh.balance == 440);
}

TEST_CASE("economy: Buy at the sale price works only while the sale runs") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(SaleDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("sale_only");
    MakeUser(user);
    REQUIRE(economy.Credit(user, 60, "grant", "seed", kSaleFrom));

    const auto after =
        economy.Buy(user, "uni:hat_cap", "req-sale-late", kSaleUntil);
    CHECK(after.status == BuyStatus::kInsufficient);
    CHECK(economy.Balance(user) == 60);

    const auto inside =
        economy.Buy(user, "uni:hat_cap", "req-sale-in", kSaleFrom);
    CHECK(inside.status == BuyStatus::kOk);
    CHECK(inside.balance == 0);
}

TEST_CASE("economy: Buy of a secret item returns kNotAvailable") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(SecretDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("secret");
    MakeUser(user);
    REQUIRE(economy.Credit(user, 500, "grant", "seed", 1000));

    const auto result = economy.Buy(user, "uni:hat_cap", "req-secret", 1000);
    CHECK(result.status == BuyStatus::kNotAvailable);
    CHECK(economy.Balance(user) == 500);
    CHECK(OwnedCount(user) == 0);
}

TEST_CASE("economy: Buy of an owned secret item returns kAlreadyOwned") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(SecretDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("secret_owned");
    MakeUser(user);
    REQUIRE(economy.GrantItem(user, "uni:hat_cap", "grant", 1000));

    const auto result = economy.Buy(user, "uni:hat_cap", "req-secret-2", 1000);
    CHECK(result.status == BuyStatus::kAlreadyOwned);
}

TEST_CASE("economy: Buy of an unknown id returns kUnknownItem") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("unknown");
    MakeUser(user);

    const auto result = economy.Buy(user, "uni:nope", "req-nope", 1000);
    CHECK(result.status == BuyStatus::kUnknownItem);
}

TEST_CASE("economy: Buy for a user without a row returns kNoAccount") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);

    const auto result = economy.Buy(Name("ghost"), "uni:hat_cap", "r", 1000);
    CHECK(result.status == BuyStatus::kNoAccount);
}

TEST_CASE("economy: a failed buy commit keeps the balance and writes nothing") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("commit_fail");
    MakeUser(user);
    REQUIRE(economy.Credit(user, 500, "grant", "seed", 1000));

    Database::Get().FailNextCommitForTests();
    const auto result = economy.Buy(user, "uni:hat_cap", "req-commit", 1000);
    CHECK(result.status == BuyStatus::kInternal);
    CHECK(result.balance == 500);
    CHECK(economy.Balance(user) == 500);
    CHECK(LedgerCount(user) == 1);
    CHECK(OwnedCount(user) == 0);

    // The failed commit closed its transaction: a later buy still works.
    const auto retry = economy.Buy(user, "uni:hat_cap", "req-commit-2", 1000);
    CHECK(retry.status == BuyStatus::kOk);
    CHECK(retry.balance == 400);
}

TEST_CASE("economy: GrantItem owns once with no ledger row") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("grant");
    MakeUser(user);

    CHECK(economy.GrantItem(user, "uni:hat_cap", "achievement", 1000));
    CHECK_FALSE(economy.GrantItem(user, "uni:hat_cap", "achievement", 1000));
    CHECK(economy.OwnsItem(user, "uni:hat_cap"));
    CHECK(OwnedCount(user) == 1);
    CHECK(LedgerCount(user) == 0);
}

TEST_CASE("economy: OwnsItem is true for starters and owned items only") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("owns");
    MakeUser(user);

    CHECK(economy.OwnsItem(user, "uni:eyes_dot"));
    CHECK_FALSE(economy.OwnsItem(user, "uni:hat_cap"));
    CHECK_FALSE(economy.OwnsItem(user, "uni:nope"));
    CHECK_FALSE(economy.OwnsItem(Name("ghost"), "uni:hat_cap"));

    REQUIRE(economy.GrantItem(user, "uni:hat_cap", "reason", 1000));
    CHECK(economy.OwnsItem(user, "uni:hat_cap"));
    CHECK_FALSE(economy.OwnsItem(user, "uni:mask_visor"));
}

TEST_CASE("economy: Buy of a paid swatch owns the swatch id") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("swatch_buy");
    MakeUser(user);
    REQUIRE(economy.Credit(user, 250, "grant", "seed", 1000));

    const auto result = economy.Buy(user, "uni:neon:hot", "req-swatch", 1000);
    CHECK(result.status == BuyStatus::kOk);
    CHECK(result.balance == 0);
    CHECK(economy.OwnsSwatch(user, "uni:neon:hot"));

    auto row = Database::Get().QueryOne(
        "SELECT item_id FROM item_ownership WHERE user_id = "
        "(SELECT id FROM users WHERE username = ?);",
        {user});
    REQUIRE(row.has_value());
    REQUIRE(row->has_value());
    CHECK(row.value()->Get<std::string>("item_id") == "uni:neon:hot");
}

TEST_CASE("economy: OwnsSwatch is true for starters and bought swatches") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("swatch_owns");
    MakeUser(user);

    CHECK(economy.OwnsSwatch(user, "basic:red"));
    CHECK_FALSE(economy.OwnsSwatch(user, "uni:neon:hot"));
    REQUIRE(economy.Credit(user, 250, "grant", "seed", 1000));
    REQUIRE(economy.Buy(user, "uni:neon:hot", "req-owns", 1000).status
            == BuyStatus::kOk);
    CHECK(economy.OwnsSwatch(user, "uni:neon:hot"));
}

TEST_CASE("economy: Buy of a palette owns the palette id and charges once") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("palette_buy");
    MakeUser(user);
    REQUIRE(economy.Credit(user, 500, "grant", "seed", 1000));

    const auto first = economy.Buy(user, "uni:neon", "req-palette", 1000);
    CHECK(first.status == BuyStatus::kOk);
    CHECK(first.balance == 250);

    const auto replay = economy.Buy(user, "uni:neon", "req-palette", 1000);
    CHECK(replay.status == BuyStatus::kOk);
    CHECK(economy.Balance(user) == 250);

    const auto again = economy.Buy(user, "uni:neon", "req-palette-2", 1000);
    CHECK(again.status == BuyStatus::kAlreadyOwned);
    CHECK(economy.Balance(user) == 250);

    auto row = Database::Get().QueryOne(
        "SELECT item_id FROM item_ownership WHERE user_id = "
        "(SELECT id FROM users WHERE username = ?);",
        {user});
    REQUIRE(row.has_value());
    REQUIRE(row->has_value());
    CHECK(row.value()->Get<std::string>("item_id") == "uni:neon");
}

TEST_CASE("economy: Buy of a palette one cash short writes nothing") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("palette_short");
    MakeUser(user);
    REQUIRE(economy.Credit(user, 249, "grant", "seed", 1000));

    const auto result = economy.Buy(user, "uni:neon", "req-short", 1000);
    CHECK(result.status == BuyStatus::kInsufficient);
    CHECK(economy.Balance(user) == 249);
    CHECK(economy.Recent(user, 10).size() == 1);
    const auto owned = economy.Owned(user);
    CHECK(std::find(owned.begin(), owned.end(), "uni:neon") == owned.end());
}

TEST_CASE("economy: Buy of the starter palette is kAlreadyOwned") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("palette_starter");
    MakeUser(user);
    REQUIRE(economy.Credit(user, 500, "grant", "seed", 1000));

    CHECK(economy.Buy(user, "basic", "req-basic", 1000).status
          == BuyStatus::kAlreadyOwned);
    CHECK(economy.Balance(user) == 500);
}

TEST_CASE("economy: Buy of an unknown palette returns kUnknownItem") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("palette_unknown");
    MakeUser(user);
    REQUIRE(economy.Credit(user, 500, "grant", "seed", 1000));

    CHECK(economy.Buy(user, "uni:missing", "req-missing", 1000).status
          == BuyStatus::kUnknownItem);
}

TEST_CASE("economy: an owned palette owns every swatch in it") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("palette_owns");
    MakeUser(user);
    REQUIRE(economy.Credit(user, 250, "grant", "seed", 1000));
    CHECK_FALSE(economy.OwnsSwatch(user, "uni:neon:plain"));

    REQUIRE(economy.Buy(user, "uni:neon", "req-owns-palette", 1000).status
            == BuyStatus::kOk);
    CHECK(economy.OwnsSwatch(user, "uni:neon:hot"));
    CHECK(economy.OwnsSwatch(user, "uni:neon:secret"));
    CHECK(economy.OwnsSwatch(user, "uni:neon:plain"));
    CHECK_FALSE(economy.OwnsSwatch(user, "uni:pastel:mint"));
    const auto owned = economy.Owned(user);
    CHECK(std::find(owned.begin(), owned.end(), "uni:neon") != owned.end());
}

TEST_CASE("economy: a palette purchase unlocks its swatches in a loadout") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("palette_loadout");
    MakeUser(user);
    REQUIRE(economy.Credit(user, 250, "grant", "seed", 1000));

    const json loadout =
        json{{"shape", "uni:round"}, {"skin", "uni:neon:plain"}};
    const auto before = ValidateLoadout(loadout, catalogue, economy, user);
    REQUIRE(before.has_value());
    CHECK(before->code == "swatch_not_owned");

    REQUIRE(economy.Buy(user, "uni:neon", "req-palette-loadout", 1000).status
            == BuyStatus::kOk);
    CHECK_FALSE(ValidateLoadout(loadout, catalogue, economy, user).has_value());
    const json pastel =
        json{{"shape", "uni:round"}, {"skin", "uni:pastel:mint"}};
    const auto other = ValidateLoadout(pastel, catalogue, economy, user);
    REQUIRE(other.has_value());
    CHECK(other->code == "swatch_not_owned");
}

TEST_CASE("economy: a palette is buyable after buying one of its swatches") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("palette_after_swatch");
    MakeUser(user);
    REQUIRE(economy.Credit(user, 500, "grant", "seed", 1000));

    REQUIRE(economy.Buy(user, "uni:neon:hot", "req-legacy", 1000).status
            == BuyStatus::kOk);
    CHECK(economy.Balance(user) == 250);
    const auto palette = economy.Buy(user, "uni:neon", "req-full", 1000);
    CHECK(palette.status == BuyStatus::kOk);
    CHECK(palette.balance == 0);
    CHECK(economy.OwnsSwatch(user, "uni:neon:hot"));
    auto legacy = Database::Get().QueryOne(
        "SELECT 1 AS present FROM item_ownership WHERE user_id = "
        "(SELECT id FROM users WHERE username = ?) AND item_id = ?;",
        {user, "uni:neon:hot"});
    REQUIRE(legacy.has_value());
    CHECK(legacy->has_value());
}

TEST_CASE("economy: a swatch of an owned palette is kAlreadyOwned") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("swatch_of_palette");
    MakeUser(user);
    REQUIRE(economy.Credit(user, 600, "grant", "seed", 1000));
    REQUIRE(economy.Buy(user, "uni:neon", "req-pal", 1000).status
            == BuyStatus::kOk);
    const std::size_t ledger_before = economy.Recent(user, 50).size();

    const auto result = economy.Buy(user, "uni:neon:hot", "req-sw", 1000);
    CHECK(result.status == BuyStatus::kAlreadyOwned);
    CHECK(economy.Balance(user) == 350);
    CHECK(economy.Recent(user, 50).size() == ledger_before);
    const auto owned = economy.Owned(user);
    CHECK(std::find(owned.begin(), owned.end(), "uni:neon:hot")
          == owned.end());
}

TEST_CASE("economy: Buy of a free non-starter palette is kNotAvailable") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("palette_free");
    MakeUser(user);
    REQUIRE(economy.Credit(user, 100, "grant", "seed", 1000));

    CHECK(economy.Buy(user, "uni:free", "req-free", 1000).status
          == BuyStatus::kNotAvailable);
    CHECK(economy.Balance(user) == 100);
}

TEST_CASE("economy: Buy of a hidden swatch returns kNotAvailable") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("swatch_hidden");
    MakeUser(user);
    REQUIRE(economy.Credit(user, 600, "grant", "seed", 1000));

    const auto result = economy.Buy(user, "uni:neon:secret", "req-secret", 1000);
    CHECK(result.status == BuyStatus::kNotAvailable);
    CHECK(economy.Balance(user) == 600);
}

TEST_CASE("economy: Buy of a rule set writes the ledger, balance and ownership") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("rule_buy");
    MakeUser(user);
    REQUIRE(economy.Credit(user, 300, "grant", "seed", 1000));

    const auto result = economy.Buy(user, kPartyRule, "req-rule", 1000);
    CHECK(result.status == BuyStatus::kOk);
    CHECK(result.balance == 50);
    CHECK(economy.Balance(user) == 50);
    CHECK(LedgerSum(user) == 50);
    CHECK(economy.OwnsItem(user, kPartyRule));
    CHECK(economy.Owned(user) == std::vector<std::string>{
                                      "uni:eyes_dot", "uni:mouth_smile",
                                      "uni:round", kPartyRule, kStarterRule});

    auto purchase = Database::Get().QueryOne(
        "SELECT amount, source, ref FROM cash_ledger WHERE source = 'purchase' "
        "AND user_id = (SELECT id FROM users WHERE username = ?);",
        {user});
    REQUIRE(purchase.has_value());
    REQUIRE(purchase->has_value());
    CHECK(purchase.value()->Get<int>("amount") == -250);
    CHECK(purchase.value()->Get<std::string>("ref") == "req-rule");

    const auto replay = economy.Buy(user, kPartyRule, "req-rule", 2000);
    CHECK(replay.status == BuyStatus::kOk);
    CHECK(replay.balance == 50);
    CHECK(LedgerCount(user) == 2);
    CHECK(OwnedCount(user) == 1);
}

TEST_CASE("economy: a starter rule set is owned and not buyable") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("rule_starter");
    MakeUser(user);

    CHECK(economy.OwnsItem(user, kStarterRule));
    CHECK(economy.Owned(user) ==
          std::vector<std::string>{"uni:eyes_dot", "uni:mouth_smile",
                                   "uni:round", kStarterRule});
    const auto result =
        economy.Buy(user, kStarterRule, "req-rule-starter", 1000);
    CHECK(result.status == BuyStatus::kAlreadyOwned);
    CHECK(economy.Balance(user) == 0);
    CHECK(OwnedCount(user) == 0);
}

TEST_CASE("economy: a starter with an ownership row appears once in Owned") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("starter_once");
    MakeUser(user);
    AddOwnership(user, kStarterRule, "grant", 1000);
    AddOwnership(user, "uni:round", "grant", 1000);

    const std::vector<std::string> owned = economy.Owned(user);
    CHECK(owned == std::vector<std::string>{"uni:eyes_dot", "uni:mouth_smile",
                                            "uni:round", kStarterRule});
    CHECK(std::count(owned.begin(), owned.end(), kStarterRule) == 1);
    CHECK(std::count(owned.begin(), owned.end(), std::string("uni:round")) ==
          1);
}

TEST_CASE("economy: Buy of a non-buyable rule set returns kNotAvailable") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("rule_unavailable");
    MakeUser(user);
    REQUIRE(economy.Credit(user, 500, "grant", "seed", 1000));

    const auto hidden = economy.Buy(user, kHiddenRule, "req-rule-hidden", 1000);
    CHECK(hidden.status == BuyStatus::kNotAvailable);
    CHECK_FALSE(economy.OwnsItem(user, kHiddenRule));

    const auto unlisted =
        economy.Buy(user, kUnlistedRule, "req-rule-unlisted", 1000);
    CHECK(unlisted.status == BuyStatus::kNotAvailable);
    CHECK_FALSE(economy.OwnsItem(user, kUnlistedRule));

    CHECK(economy.Balance(user) == 500);
    CHECK(OwnedCount(user) == 0);
}

TEST_CASE("economy: SetCosmetic rejects a rule-set id even when owned") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("rule_cosmetic");
    MakeUser(user);
    AddOwnership(user, kPartyRule, "purchase", 0);

    CHECK_FALSE(economy.SetCosmetic(user, "card_face", kPartyRule));
    CHECK_FALSE(economy.SetCosmetic(user, "playmat", kPartyRule));
    CHECK_FALSE(economy.Cosmetic(user, "card_face").has_value());
}

TEST_CASE("economy: a rule-set id is not an avatar loadout item") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("rule_loadout");
    MakeUser(user);
    AddOwnership(user, kPartyRule, "purchase", 0);

    const json loadout =
        json{{"shape", "uni:round"},
             {"skin", "basic:red"},
             {"slots", json{{"eyes", json{{"item", kPartyRule}}}}}};
    const auto error = ValidateLoadout(loadout, catalogue, economy, user);
    REQUIRE(error.has_value());
    CHECK(error->code == "unknown_item");
    CHECK(error->detail == kPartyRule);
}

TEST_CASE("economy: a bought swatch passes loadout validation") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("swatch_loadout");
    MakeUser(user);
    REQUIRE(economy.Credit(user, 250, "grant", "seed", 1000));

    const json loadout = json{{"shape", "uni:round"}, {"skin", "uni:neon:hot"}};
    const auto before = ValidateLoadout(loadout, catalogue, economy, user);
    REQUIRE(before.has_value());
    CHECK(before->code == "swatch_not_owned");

    REQUIRE(economy.Buy(user, "uni:neon:hot", "req-loadout", 1000).status
            == BuyStatus::kOk);
    CHECK_FALSE(ValidateLoadout(loadout, catalogue, economy, user).has_value());
}

TEST_CASE("economy: random credits and buys keep the cache equal to the ledger") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("property");
    MakeUser(user);

    const std::vector<std::string> buyable = {
        "uni:hat_cap", "uni:mask_visor", "uni:body_suit"};

    std::mt19937 rng(12345);
    std::uniform_int_distribution<int> coin(1, 250);
    std::uniform_int_distribution<int> choice(0, 3);

    for (int i = 0; i < 200; ++i) {
        const int pick = choice(rng);
        if (pick == 0) {
            economy.Credit(user, coin(rng), "grant", "g-" + std::to_string(i), 1000 + i);
        } else {
            const std::string& item = buyable[coin(rng) % buyable.size()];
            const BuyStatus expected = economy.OwnsItem(user, item)
                                           ? BuyStatus::kAlreadyOwned
                                           : (economy.Balance(user).value_or(0)
                                                          < (item == "uni:hat_cap"
                                                                 ? 100
                                                                 : (item == "uni:mask_visor"
                                                                        ? 250
                                                                        : 600))
                                                          ? BuyStatus::kInsufficient
                                                          : BuyStatus::kOk);
            const auto result =
                economy.Buy(user, item, "b-" + std::to_string(i), 1000 + i);
            CHECK(result.status == expected);
        }

        const std::int64_t balance = economy.Balance(user).value_or(-1);
        CHECK(balance >= 0);
        CHECK(balance == LedgerSum(user));
    }
}

TEST_CASE("economy: wishlist add and remove are idempotent") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("wishlist");
    MakeUser(user);

    CHECK(economy.Wishlist(user).empty());
    CHECK(economy.AddWishlist(user, "uni:hat_cap"));
    CHECK(economy.AddWishlist(user, "uni:hat_cap"));
    CHECK(economy.Wishlist(user) == std::vector<std::string>{"uni:hat_cap"});

    CHECK(economy.AddWishlist(user, "uni:mask_visor"));
    CHECK(economy.Wishlist(user)
          == std::vector<std::string>{"uni:hat_cap", "uni:mask_visor"});

    CHECK(economy.RemoveWishlist(user, "uni:hat_cap"));
    CHECK(economy.RemoveWishlist(user, "uni:hat_cap"));
    CHECK(economy.Wishlist(user) == std::vector<std::string>{"uni:mask_visor"});
}

TEST_CASE("economy: wishlist rejects unknown users and non-catalogue items") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("wishlist_bad");
    MakeUser(user);

    CHECK_FALSE(economy.AddWishlist(Name("ghost"), "uni:hat_cap"));
    CHECK_FALSE(economy.RemoveWishlist(Name("ghost"), "uni:hat_cap"));
    CHECK(economy.Wishlist(Name("ghost")).empty());

    CHECK_FALSE(economy.AddWishlist(user, "uni:nope"));
    CHECK_FALSE(economy.RemoveWishlist(user, "uni:nope"));
    CHECK(economy.Wishlist(user).empty());
}

TEST_CASE("economy: Popular ranks purchases in the window and counts wishlists") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string buyer_a = Name("popular_a");
    const std::string buyer_b = Name("popular_b");
    const std::string buyer_c = Name("popular_c");
    const std::string buyer_d = Name("popular_d");
    MakeUser(buyer_a);
    MakeUser(buyer_b);
    MakeUser(buyer_c);
    MakeUser(buyer_d);

    const std::int64_t now = std::time(nullptr);
    AddOwnership(buyer_a, "uni:popular_alpha", "purchase", now - 100);
    AddOwnership(buyer_b, "uni:popular_alpha", "purchase", now - 200);
    AddOwnership(buyer_c, "uni:popular_beta", "purchase", now - 300);
    AddOwnership(buyer_d, "uni:popular_beta", "grant", now - 100);
    AddOwnership(buyer_d, "uni:popular_gamma", "purchase", now - 2 * 86400);

    AddWishlistRow(buyer_a, "uni:popular_alpha", now - 100);
    AddWishlistRow(buyer_b, "uni:popular_alpha", now - 100);
    AddWishlistRow(buyer_c, "uni:popular_beta", now - 100);

    const std::vector<PopularItem> week =
        WithPrefix(economy.Popular(7, 50), "uni:popular_");
    REQUIRE(week.size() == 3);
    CHECK(week[0].item_id == "uni:popular_alpha");
    CHECK(week[0].purchases == 2);
    CHECK(week[0].wishlists == 2);
    CHECK(week[1].item_id == "uni:popular_beta");
    CHECK(week[1].purchases == 1);
    CHECK(week[1].wishlists == 1);
    CHECK(week[2].item_id == "uni:popular_gamma");
    CHECK(week[2].purchases == 1);
    CHECK(week[2].wishlists == 0);

    const std::vector<PopularItem> day =
        WithPrefix(economy.Popular(1, 50), "uni:popular_");
    REQUIRE(day.size() == 2);
    CHECK(day[0].item_id == "uni:popular_alpha");
    CHECK(day[1].item_id == "uni:popular_beta");
    CHECK(day[1].purchases == 1);
}

TEST_CASE("economy: Popular clamps days to 1..90 and limit to 1..50") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("popular_clamp");
    MakeUser(user);

    const std::int64_t now = std::time(nullptr);
    AddOwnership(user, "uni:clamp_old", "purchase", now - 2 * 86400);
    AddOwnership(user, "uni:clamp_recent", "purchase", now - 100);

    const std::vector<PopularItem> one_day =
        WithPrefix(economy.Popular(0, 10), "uni:clamp_");
    REQUIRE(one_day.size() == 1);
    CHECK(one_day[0].item_id == "uni:clamp_recent");

    const std::vector<PopularItem> wide =
        WithPrefix(economy.Popular(500, 100), "uni:clamp_");
    REQUIRE(wide.size() == 2);
    CHECK(wide[0].item_id == "uni:clamp_old");
    CHECK(wide[1].item_id == "uni:clamp_recent");

    CHECK(economy.Popular(7, 0).size() == 1);
}

TEST_CASE("economy: Cosmetic returns the equipped slot or nothing") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("cosmetic_read");
    MakeUser(user);

    CHECK_FALSE(economy.Cosmetic(user, "card_face").has_value());
    CHECK_FALSE(economy.Cosmetic(user, "card_back").has_value());
    CHECK_FALSE(economy.Cosmetic(Name("ghost"), "card_face").has_value());

    auto inserted = Database::Get().Exec(
        "INSERT INTO user_cosmetics (user_id, slot, item_id, updated_at) "
        "VALUES ((SELECT id FROM users WHERE username = ?), 'card_face', ?, 0);",
        {user, std::string("uni:hat_cap")});
    REQUIRE(inserted.has_value());

    const auto equipped = economy.Cosmetic(user, "card_face");
    REQUIRE(equipped.has_value());
    CHECK(*equipped == "uni:hat_cap");
    CHECK_FALSE(economy.Cosmetic(user, "card_back").has_value());
}

TEST_CASE("economy: SetCosmetic rejects bad slots, mismatched items and ghost users") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("cosmetic_set");
    MakeUser(user);

    CHECK_FALSE(economy.SetCosmetic(user, "hat", "uni:hat_cap"));
    CHECK_FALSE(economy.SetCosmetic(user, "card_face", "uni:nope"));
    CHECK_FALSE(economy.SetCosmetic(user, "card_face", "uni:hat_cap"));
    CHECK_FALSE(economy.SetCosmetic(Name("ghost"), "card_face", "uni:hat_cap"));
    CHECK_FALSE(economy.Cosmetic(user, "card_face").has_value());
}

TEST_CASE("economy: SetCosmetic equips an owned cosmetic and overwrites its slot") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("cosmetic_equip");
    MakeUser(user);
    AddOwnership(user, "uni:card_face_midnight", "purchase", 0);
    AddOwnership(user, "uni:card_face_alt", "purchase", 0);
    AddOwnership(user, "uni:playmat_dusk", "purchase", 0);

    CHECK(economy.SetCosmetic(user, "card_face", "uni:card_face_midnight"));
    const auto card_face = economy.Cosmetic(user, "card_face");
    REQUIRE(card_face.has_value());
    CHECK(*card_face == "uni:card_face_midnight");

    CHECK(economy.SetCosmetic(user, "playmat", "uni:playmat_dusk"));
    const auto playmat = economy.Cosmetic(user, "playmat");
    REQUIRE(playmat.has_value());
    CHECK(*playmat == "uni:playmat_dusk");

    CHECK(economy.SetCosmetic(user, "card_face", "uni:card_face_alt"));
    const auto overwritten = economy.Cosmetic(user, "card_face");
    REQUIRE(overwritten.has_value());
    CHECK(*overwritten == "uni:card_face_alt");

    CHECK_FALSE(economy.SetCosmetic(user, "card_back", "uni:card_back_stars"));
    CHECK_FALSE(economy.Cosmetic(user, "card_back").has_value());
}

TEST_CASE("economy: SetCosmetic rejects an item the user does not own") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("cosmetic_unowned");
    MakeUser(user);
    AddOwnership(user, "uni:card_face_midnight", "purchase", 0);

    CHECK_FALSE(economy.SetCosmetic(user, "card_face", "uni:card_face_alt"));
    CHECK_FALSE(economy.Cosmetic(user, "card_face").has_value());
    CHECK(economy.SetCosmetic(user, "card_face", "uni:card_face_midnight"));
    CHECK_FALSE(economy.SetCosmetic(user, "card_back", "uni:card_back_stars"));
    CHECK_FALSE(economy.Cosmetic(user, "card_back").has_value());
}

TEST_CASE("economy: SetCosmetic equips an owned background and rejects the rest") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("cosmetic_background");
    MakeUser(user);
    REQUIRE(economy.Credit(user, 1000, "grant", "seed-background", 1000));

    CHECK_FALSE(economy.SetCosmetic(user, "background", "uni:backdrop_midnight"));
    CHECK_FALSE(economy.Cosmetic(user, "background").has_value());

    REQUIRE(economy.Buy(user, "uni:backdrop_midnight", "req-backdrop", 1000).status
            == BuyStatus::kOk);
    CHECK(economy.SetCosmetic(user, "background", "uni:backdrop_midnight"));
    const auto backdrop = economy.Cosmetic(user, "background");
    REQUIRE(backdrop.has_value());
    CHECK(*backdrop == "uni:backdrop_midnight");

    CHECK_FALSE(economy.SetCosmetic(user, "background", "uni:backdrop_dusk_sky"));
    AddOwnership(user, "uni:playmat_dusk", "purchase", 0);
    CHECK_FALSE(economy.SetCosmetic(user, "background", "uni:playmat_dusk"));
    CHECK_FALSE(economy.SetCosmetic(user, "playmat", "uni:backdrop_midnight"));
    CHECK(*economy.Cosmetic(user, "background") == "uni:backdrop_midnight");
}

TEST_CASE("economy: ClearCosmetic restores the default look of one slot") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("cosmetic_clear");
    MakeUser(user);
    AddOwnership(user, "uni:card_face_midnight", "purchase", 0);
    AddOwnership(user, "uni:playmat_dusk", "purchase", 0);
    REQUIRE(economy.SetCosmetic(user, "card_face", "uni:card_face_midnight"));
    REQUIRE(economy.SetCosmetic(user, "playmat", "uni:playmat_dusk"));

    CHECK(economy.ClearCosmetic(user, "card_face"));
    CHECK_FALSE(economy.Cosmetic(user, "card_face").has_value());
    CHECK(*economy.Cosmetic(user, "playmat") == "uni:playmat_dusk");

    CHECK(economy.ClearCosmetic(user, "card_face"));
    CHECK(economy.ClearCosmetic(user, "background"));
    CHECK(economy.SetCosmetic(user, "card_face", "uni:card_face_midnight"));
}

TEST_CASE("economy: ClearCosmetic rejects bad slots and ghost users") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("cosmetic_clear_bad");
    MakeUser(user);

    CHECK_FALSE(economy.ClearCosmetic(user, "hat"));
    CHECK_FALSE(economy.ClearCosmetic(user, "fx_win"));
    CHECK_FALSE(economy.ClearCosmetic(Name("ghost"), "card_face"));
}

TEST_CASE("economy: SetCosmetic rejects the catalogue-only fx slots") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("cosmetic_fx");
    MakeUser(user);
    AddOwnership(user, "uni:fx_draw_spark", "purchase", 0);
    AddOwnership(user, "uni:fx_win_burst", "purchase", 0);

    CHECK_FALSE(economy.SetCosmetic(user, "fx_draw", "uni:fx_draw_spark"));
    CHECK_FALSE(economy.SetCosmetic(user, "fx_win", "uni:fx_win_burst"));
    CHECK_FALSE(economy.Cosmetic(user, "fx_draw").has_value());
    CHECK_FALSE(economy.Cosmetic(user, "fx_win").has_value());
}

TEST_CASE("economy: Buy rejects the catalogue-only fx slot items") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("buy_fx");
    MakeUser(user);
    REQUIRE(economy.Credit(user, 1000, "grant", "seed", 1000));

    CHECK(economy.Buy(user, "uni:fx_draw_spark", "req-fx-draw", 1000).status
          == BuyStatus::kNotAvailable);
    CHECK(economy.Buy(user, "uni:fx_win_burst", "req-fx-win", 1000).status
          == BuyStatus::kNotAvailable);
    CHECK(economy.Balance(user) == 1000);
    CHECK_FALSE(economy.OwnsItem(user, "uni:fx_draw_spark"));
    CHECK_FALSE(economy.OwnsItem(user, "uni:fx_win_burst"));
}

TEST_CASE("economy: one list names the equippable cosmetic slots") {
    using uni::economy::EquippableCosmeticSlots;
    using uni::economy::IsEquippableCosmeticSlot;
    const std::vector<std::string_view> slots(EquippableCosmeticSlots().begin(),
                                              EquippableCosmeticSlots().end());
    CHECK(slots == std::vector<std::string_view>{"card_face", "card_back",
                                                 "playmat", "background"});
    CHECK(IsEquippableCosmeticSlot("background"));
    CHECK_FALSE(IsEquippableCosmeticSlot("fx_draw"));
    CHECK_FALSE(IsEquippableCosmeticSlot("hat"));
}

namespace {

constexpr int kContendedCalls = 400;

/**
 * @brief Run `rolled_back_call` repeatedly while a second thread adds 1 to the
 *        bystander's balance in single autocommit statements.
 *
 * A call that rolls back also discards every statement that landed inside its
 * transaction, so a bystander write only survives when no statement can land
 * between the call's BEGIN and its ROLLBACK.
 */
template <typename Call>
void ExpectNoBystanderWriteLost(const std::string& bystander, Call rolled_back_call) {
    std::atomic<bool> finished{false};
    std::atomic<int> committed_writes{0};
    std::thread bystander_writer([&] {
        while (!finished.load()) {
            auto write = Database::Get().Exec(
                "UPDATE users SET cash_balance = cash_balance + 1 WHERE username = ?;",
                {bystander});
            if (write.has_value()) committed_writes.fetch_add(1);
        }
    });
    // INFO: a loaded machine can starve the writer, so wait for one commit
    //       before the calls start; the floor below then cannot race them.
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (committed_writes.load() == 0 && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    const int writes_before_calls = committed_writes.load();
    for (int call = 0; call < kContendedCalls; ++call) rolled_back_call();
    finished.store(true);
    bystander_writer.join();

    REQUIRE_MESSAGE(writes_before_calls > 0,
                    "bystander writer committed no write within 30 s");
    CHECK(committed_writes.load() > 0);
    const auto balance = Database::Get().QueryOne(
        "SELECT cash_balance AS balance FROM users WHERE username = ?;", {bystander});
    REQUIRE(balance.has_value());
    REQUIRE(balance->has_value());
    CHECK(balance.value()->Get<int>("balance") == committed_writes.load());
}

}  // namespace

TEST_CASE("economy: no statement lands inside a rolled back Credit") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("txn_credit");
    const std::string bystander = Name("txn_credit_bystander");
    MakeUser(user);
    MakeUser(bystander);
    REQUIRE(economy.Credit(user, 20, "match_base", "match-1", 1000));

    ExpectNoBystanderWriteLost(bystander, [&] {
        CHECK_FALSE(economy.Credit(user, 20, "match_base", "match-1", 1000));
    });
}

TEST_CASE("economy: no statement lands inside a rolled back Buy") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("txn_buy");
    const std::string bystander = Name("txn_buy_bystander");
    MakeUser(user);
    MakeUser(bystander);

    ExpectNoBystanderWriteLost(bystander, [&] {
        CHECK(economy.Buy(user, "uni:hat_cap", "req-short", 1000).status
              == BuyStatus::kInsufficient);
    });
}

namespace {

/**
 * @brief Run `call` repeatedly while a second thread credits the bystander with
 *        one single-statement transaction per iteration.
 *
 * A call whose BEGIN..COMMIT spans several worker tasks leaves a window where
 * the bystander's own BEGIN fails, so every bystander credit must succeed and
 * the balance must equal the credits that reported success.
 */
template <typename Call>
void ExpectNoBystanderCreditRefused(EconomyService& economy, const std::string& bystander,
                                    Call call) {
    std::atomic<bool> finished{false};
    std::atomic<int> credited{0};
    std::atomic<int> refused{0};
    std::thread bystander_writer([&] {
        int sequence = 0;
        while (!finished.load()) {
            const bool ok = economy.Credit(bystander, 1, "match_base",
                                           "window-" + std::to_string(sequence++), 1000);
            (ok ? credited : refused).fetch_add(1);
        }
    });
    // INFO: a loaded machine can starve the writer, so wait for one credit
    //       before the calls start; the floor below then cannot race them.
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (credited.load() == 0 && refused.load() == 0
           && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    for (int index = 0; index < kContendedCalls; ++index) call(index);
    finished.store(true);
    bystander_writer.join();

    CHECK(refused.load() == 0);
    CHECK(credited.load() > 0);
    const auto balance = economy.Balance(bystander);
    REQUIRE(balance.has_value());
    CHECK(*balance == credited.load());
}

}  // namespace

TEST_CASE("economy: a Credit never lands inside GrantItem") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("window_grant");
    const std::string bystander = Name("window_grant_bystander");
    MakeUser(user);
    MakeUser(bystander);

    ExpectNoBystanderCreditRefused(economy, bystander, [&](int index) {
        CHECK(economy.GrantItem(user, "uni:window_" + std::to_string(index), "reason", 1000));
    });
}

TEST_CASE("economy: a Credit never lands inside AddWishlist") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("window_wish");
    const std::string bystander = Name("window_wish_bystander");
    MakeUser(user);
    MakeUser(bystander);

    ExpectNoBystanderCreditRefused(economy, bystander, [&](int) {
        CHECK(economy.AddWishlist(user, "uni:hat_cap"));
    });
}

TEST_CASE("economy: a Credit never lands inside SetCosmetic") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("window_cosmetic");
    const std::string bystander = Name("window_cosmetic_bystander");
    MakeUser(user);
    MakeUser(bystander);
    AddOwnership(user, "uni:card_face_midnight", "purchase", 0);

    ExpectNoBystanderCreditRefused(economy, bystander, [&](int) {
        CHECK(economy.SetCosmetic(user, "card_face", "uni:card_face_midnight"));
    });
}

TEST_CASE("economy: a Buy never lands inside GrantItem") {
    EconomyFixture fixture;
    const Catalogue catalogue = Catalogue::Parse(ValidDoc());
    EconomyService economy(Database::Get(), catalogue);
    const std::string user = Name("window_buy");
    const std::string buyer = Name("window_buy_buyer");
    MakeUser(user);
    MakeUser(buyer);
    REQUIRE(economy.Credit(buyer, kContendedCalls, "match_base", "fund", 1000));

    std::atomic<bool> finished{false};
    std::atomic<int> bought{0};
    std::atomic<int> refused{0};
    std::thread buyer_thread([&] {
        int sequence = 0;
        while (!finished.load()) {
            const auto result = economy.Buy(buyer, "uni:nope", "buy-" + std::to_string(sequence++), 1000);
            // INFO: an unknown item rolls back with kUnknownItem; kNoAccount is
            //       what a BEGIN refused inside a foreign transaction maps to.
            (result.status == BuyStatus::kNoAccount ? refused : bought).fetch_add(1);
        }
    });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (bought.load() == 0 && refused.load() == 0
           && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    for (int index = 0; index < kContendedCalls; ++index) {
        CHECK(economy.GrantItem(user, "uni:window_buy_" + std::to_string(index), "reason", 1000));
    }
    finished.store(true);
    buyer_thread.join();

    CHECK(refused.load() == 0);
    CHECK(bought.load() > 0);
}
