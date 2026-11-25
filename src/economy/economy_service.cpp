#include "economy/economy_service.hpp"

#include <avatar/rules.hpp>

#include <algorithm>
#include <ctime>
#include <optional>
#include <string>
#include <utility>
#include <vector>

/**
 * @file economy_service.cpp
 * @brief Implements the ledger service: writes run in one transaction and each
 *        is idempotent through the ledger and ownership keys.
 */

namespace uni::economy {

namespace {

using uni::avatar::Item;

/** @brief One account's primary key and cached balance. */
struct UserRow {
    int id = 0;
    std::int64_t balance = 0;
};

/** @brief Look `username` up; `std::nullopt` when there is no account row. */
std::optional<UserRow> FindUser(Database& db, const std::string& username) {
    auto row = db.QueryOne(
        "SELECT id, cash_balance FROM users WHERE username = ?;", {username});
    if (!row.has_value() || !row->has_value()) return std::nullopt;
    return UserRow{row.value()->Get<int>("id"),
                   row.value()->Get<int>("cash_balance")};
}

/** @brief True when `username` already has an `item_ownership` row. */
bool HasOwnershipRow(Database& db, int user_id, const std::string& item_id) {
    auto row = db.QueryOne(
        "SELECT 1 AS present FROM item_ownership WHERE user_id = ? AND "
        "item_id = ?;",
        {user_id, item_id});
    return row.has_value() && row->has_value();
}

/** @brief True when the ledger already holds `(user_id, source, ref)`. */
bool HasLedgerRow(Database& db, int user_id, const std::string& source,
                  const std::string& ref) {
    auto row = db.QueryOne(
        "SELECT 1 AS present FROM cash_ledger WHERE user_id = ? AND source = ? "
        "AND ref = ?;",
        {user_id, source, ref});
    return row.has_value() && row->has_value();
}

/** @brief Claims since `day_start` and the newest claim time, or 0 if none. */
struct RewardClaims {
    int count = 0;
    std::int64_t last_at = 0;
};

RewardClaims ClaimsSince(Database& db, int user_id, const std::string& source,
                         std::int64_t day_start) {
    auto row = db.QueryOne(
        "SELECT COUNT(*) AS claims, COALESCE(MAX(created_at), 0) AS last_at "
        "FROM cash_ledger WHERE user_id = ? AND source = ? AND created_at >= ?;",
        {user_id, source, static_cast<int>(day_start)});
    if (!row.has_value() || !row->has_value()) return {};
    return RewardClaims{row.value()->Get<int>("claims"),
                        row.value()->Get<int>("last_at")};
}

}  // namespace

EconomyService::EconomyService(Database& db,
                               const uni::avatar::Catalogue& catalogue)
    : db_(db), catalogue_(catalogue) {}

std::optional<std::int64_t> EconomyService::Balance(
    const std::string& username) const {
    const std::optional<UserRow> user = FindUser(db_, username);
    if (!user.has_value()) return std::nullopt;
    return user->balance;
}

std::vector<std::string> EconomyService::Owned(
    const std::string& username) const {
    std::vector<std::string> ids;
    auto rows = db_.Query(
        "SELECT item_id FROM item_ownership WHERE user_id = "
        "(SELECT id FROM users WHERE username = ?) "
        "ORDER BY acquired_at, item_id;",
        {username});
    if (rows.has_value()) {
        for (const DbRow& row : *rows) {
            ids.push_back(row.Get<std::string>("item_id"));
        }
    }
    for (const std::string& id : catalogue_.StarterItemIds()) {
        ids.push_back(id);
    }
    for (const uni::avatar::RuleSet& rule :
         uni::avatar::RuleCatalogue::Instance().All()) {
        if (rule.starter) ids.push_back(rule.id);
    }
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    return ids;
}

std::vector<LedgerRow> EconomyService::Recent(const std::string& username,
                                              int limit) const {
    std::vector<LedgerRow> entries;
    auto rows = db_.Query(
        "SELECT amount, source, ref, created_at FROM cash_ledger WHERE user_id = "
        "(SELECT id FROM users WHERE username = ?) ORDER BY id DESC LIMIT ?;",
        {username, limit});
    if (!rows.has_value()) return entries;
    for (const DbRow& row : *rows) {
        entries.push_back(LedgerRow{row.Get<int>("amount"),
                                    row.Get<std::string>("source"),
                                    row.Get<std::string>("ref"),
                                    row.Get<int>("created_at")});
    }
    return entries;
}

bool EconomyService::Credit(const std::string& username, std::int64_t amount,
                            const std::string& source, const std::string& ref,
                            std::int64_t now) {
    // INFO: RunInTxn runs BEGIN..COMMIT wholly on the single DB worker, so no
    //       other statement lands between the ledger insert and the balance.
    auto outcome = db_.RunInTxn([&](Database& db) -> VoidResult {
        const std::optional<UserRow> user = FindUser(db, username);
        if (!user.has_value()) {
            return std::unexpected(Error::NotFound("no account"));
        }

        // A repeated ref fails the unique key and rolls the transaction back.
        auto insert = db.Exec(
            "INSERT INTO cash_ledger (user_id, amount, source, ref, created_at) "
            "VALUES (?, ?, ?, ?, ?);",
            {user->id, static_cast<int>(amount), source, ref,
             static_cast<int>(now)});
        if (!insert.has_value()) return insert;

        return db.Exec(
            "UPDATE users SET cash_balance = cash_balance + ? WHERE id = ?;",
            {static_cast<int>(amount), user->id});
    }).get();
    return outcome.has_value();
}

GrantResult EconomyService::GrantReward(const std::string& username,
                                        const RewardRule& rule,
                                        const std::string& request_id,
                                        std::int64_t now) {
    // INFO: RunInTxn runs BEGIN..COMMIT wholly on the single DB worker, so no
    //       other thread can interleave between the checks and the writes.
    auto outcome = db_.RunInTxn([&](Database& db) -> Result<GrantResult> {
        const std::optional<UserRow> user = FindUser(db, username);
        if (!user.has_value()) return GrantResult{GrantStatus::kNoAccount};

        if (HasLedgerRow(db, user->id, rule.source, request_id)) {
            return GrantResult{GrantStatus::kOk, user->balance};
        }

        const std::int64_t day_start = UtcDayStart(now);
        const RewardClaims claims =
            ClaimsSince(db, user->id, rule.source, day_start);
        if (claims.count >= rule.daily_cap) {
            return GrantResult{GrantStatus::kDailyCap, user->balance, 0,
                               day_start + kSecondsPerDay};
        }
        if (claims.count > 0 && now < claims.last_at + rule.cooldown_s) {
            return GrantResult{GrantStatus::kCooldown, user->balance,
                               claims.last_at + rule.cooldown_s};
        }

        auto insert = db.Exec(
            "INSERT INTO cash_ledger (user_id, amount, source, ref, created_at) "
            "VALUES (?, ?, ?, ?, ?);",
            {user->id, static_cast<int>(rule.amount), rule.source, request_id,
             static_cast<int>(now)});
        if (!insert.has_value()) return std::unexpected(insert.error());
        auto update = db.Exec(
            "UPDATE users SET cash_balance = cash_balance + ? WHERE id = ?;",
            {static_cast<int>(rule.amount), user->id});
        if (!update.has_value()) return std::unexpected(update.error());
        return GrantResult{GrantStatus::kOk, user->balance + rule.amount};
    }).get();

    if (!outcome.has_value()) return GrantResult{GrantStatus::kNoAccount};
    return *outcome;
}

std::optional<RewardState> EconomyService::RewardStatus(
    const std::string& username, const RewardRule& rule,
    std::int64_t now) const {
    const std::optional<UserRow> user = FindUser(db_, username);
    if (!user.has_value()) return std::nullopt;

    const std::int64_t day_start = UtcDayStart(now);
    const RewardClaims claims = ClaimsSince(db_, user->id, rule.source, day_start);
    const std::int64_t next_at =
        claims.count > 0 ? claims.last_at + rule.cooldown_s : 0;
    return RewardState{claims.count, next_at, day_start + kSecondsPerDay};
}

BuyResult EconomyService::Buy(const std::string& username,
                              const std::string& item_id,
                              const std::string& request_id, std::int64_t now,
                              std::optional<int> expected_price) {
    // INFO: RunInTxn runs BEGIN..COMMIT wholly on the single DB worker, so no
    //       other statement lands between the checks and the three writes. A
    //       falsy return rolls back; `rolled_back` carries the status to report.
    std::optional<BuyResult> rolled_back;
    // INFO: Commit and BEGIN failures never enter the closure, so the balance
    //       a failed transaction reports is the one its first read saw.
    std::int64_t balance_before = 0;
    const auto RollBack = [&rolled_back](const BuyResult& result) {
        rolled_back = result;
        return Result<BuyResult>(
            std::unexpected(Error::Internal("purchase rolled back")));
    };
    auto outcome = db_.RunInTxn([&](Database& db) -> Result<BuyResult> {
        const std::optional<UserRow> user = FindUser(db, username);
        if (!user.has_value()) return RollBack(BuyResult{BuyStatus::kNoAccount, 0});
        balance_before = user->balance;

        /* A replay of a completed request is not a second purchase: return the
         * stored balance before ownership would report `kAlreadyOwned`. */
        if (HasLedgerRow(db, user->id, "purchase", request_id)) {
            return RollBack(BuyResult{BuyStatus::kOk, user->balance});
        }

        const uni::avatar::RuleCatalogue& rules =
            uni::avatar::RuleCatalogue::Instance();
        const Item* item = catalogue_.FindItem(item_id);
        const uni::avatar::RuleSet* rule = nullptr;
        const uni::avatar::Palette* palette = catalogue_.FindPalette(item_id);
        if (item == nullptr && palette == nullptr
            && !catalogue_.HasSwatch(item_id)) {
            rule = rules.Find(item_id);
            if (rule == nullptr) {
                return RollBack(BuyResult{BuyStatus::kUnknownItem, user->balance});
            }
        }

        const bool starter = (item != nullptr && item->starter)
                             || (rule != nullptr && rule->starter)
                             || (item == nullptr && rule == nullptr
                                 && (palette != nullptr
                                         ? palette->starter
                                         : catalogue_.IsStarterSwatch(item_id)));
        if (starter || HasOwnershipRow(db, user->id, item_id)) {
            return RollBack(BuyResult{BuyStatus::kAlreadyOwned, user->balance});
        }
        if (item == nullptr && palette == nullptr && rule == nullptr) {
            const uni::avatar::Palette* parent =
                catalogue_.PaletteOfSwatch(item_id);
            if (parent != nullptr && HasOwnershipRow(db, user->id, parent->id)) {
                return RollBack(BuyResult{BuyStatus::kAlreadyOwned, user->balance});
            }
        }
        // INFO: an fx item is listed in the catalogue but cannot be used in v1,
        //       so it is never sold.
        const bool fx_item = item != nullptr && IsFxSlot(item->slot);
        const bool buyable = !fx_item && (rule != nullptr
                                              ? rules.IsBuyable(item_id, now)
                                              : catalogue_.IsBuyable(item_id, now));
        if (!buyable) {
            return RollBack(BuyResult{BuyStatus::kNotAvailable, user->balance});
        }

        const std::optional<int> price = rule != nullptr
                                             ? rules.PriceOf(item_id)
                                             : catalogue_.PriceAt(item_id, now);
        if (!price.has_value()) {
            return RollBack(BuyResult{BuyStatus::kNotAvailable, user->balance});
        }
        if (expected_price.has_value() && *expected_price != *price) {
            return RollBack(BuyResult{BuyStatus::kPriceChanged, user->balance, *price});
        }
        if (user->balance < *price) {
            return RollBack(BuyResult{BuyStatus::kInsufficient, user->balance});
        }

        auto ledger = db.Exec(
            "INSERT INTO cash_ledger (user_id, amount, source, ref, created_at) "
            "VALUES (?, ?, 'purchase', ?, ?);",
            {user->id, static_cast<int>(-*price), request_id,
             static_cast<int>(now)});
        if (!ledger.has_value()) {
            /* A concurrent replay won the race; the stored balance stands. */
            const std::optional<UserRow> fresh = FindUser(db, username);
            return RollBack(BuyResult{
                BuyStatus::kOk,
                fresh.has_value() ? fresh->balance : user->balance});
        }

        auto owned = db.Exec(
            "INSERT INTO item_ownership (user_id, item_id, source, acquired_at) "
            "VALUES (?, ?, 'purchase', ?);",
            {user->id, item_id, static_cast<int>(now)});
        if (!owned.has_value()) {
            return RollBack(BuyResult{BuyStatus::kAlreadyOwned, user->balance});
        }

        auto update = db.Exec(
            "UPDATE users SET cash_balance = cash_balance - ? WHERE id = ?;",
            {static_cast<int>(*price), user->id});
        if (!update.has_value()) {
            return RollBack(BuyResult{BuyStatus::kInternal, user->balance});
        }

        return BuyResult{BuyStatus::kOk, user->balance - *price};
    }).get();

    if (outcome.has_value()) return *outcome;
    if (rolled_back.has_value()) return *rolled_back;
    return BuyResult{BuyStatus::kInternal, balance_before};
}

bool EconomyService::GrantItem(const std::string& username,
                               const std::string& item_id,
                               const std::string& /*reason_key*/,
                               std::int64_t now) {
    // INFO: RunInTxn runs BEGIN..COMMIT wholly on the single DB worker, so no
    //       other transaction can begin between the account lookup and the insert.
    auto outcome = db_.RunInTxn([&](Database& db) -> VoidResult {
        const std::optional<UserRow> user = FindUser(db, username);
        if (!user.has_value()) return std::unexpected(Error::NotFound("no account"));

        // An existing ownership row fails the unique key and rolls back.
        return db.Exec(
            "INSERT INTO item_ownership (user_id, item_id, source, acquired_at) "
            "VALUES (?, ?, 'grant', ?);",
            {user->id, item_id, static_cast<int>(now)});
    }).get();
    return outcome.has_value();
}

std::vector<std::string> EconomyService::Wishlist(
    const std::string& username) const {
    std::vector<std::string> ids;
    auto rows = db_.Query(
        "SELECT item_id FROM wishlist WHERE user_id = "
        "(SELECT id FROM users WHERE username = ?) "
        "ORDER BY created_at, item_id;",
        {username});
    if (!rows.has_value()) return ids;
    for (const DbRow& row : *rows) ids.push_back(row.Get<std::string>("item_id"));
    return ids;
}

bool EconomyService::AddWishlist(const std::string& username,
                                 const std::string& item_id) {
    // INFO: RunInTxn runs BEGIN..COMMIT wholly on the single DB worker.
    auto outcome = db_.RunInTxn([&](Database& db) -> VoidResult {
        const std::optional<UserRow> user = FindUser(db, username);
        if (!user.has_value()) return std::unexpected(Error::NotFound("no account"));
        if (catalogue_.FindItem(item_id) == nullptr) {
            return std::unexpected(Error::NotFound("unknown item"));
        }

        return db.Exec(
            "INSERT OR IGNORE INTO wishlist (user_id, item_id, created_at) "
            "VALUES (?, ?, ?);",
            {user->id, item_id, static_cast<int>(std::time(nullptr))});
    }).get();
    return outcome.has_value();
}

bool EconomyService::RemoveWishlist(const std::string& username,
                                    const std::string& item_id) {
    const std::optional<UserRow> user = FindUser(db_, username);
    if (!user.has_value()) return false;
    if (catalogue_.FindItem(item_id) == nullptr) return false;

    auto remove = db_.Exec(
        "DELETE FROM wishlist WHERE user_id = ? AND item_id = ?;",
        {user->id, item_id});
    return remove.has_value();
}

std::vector<PopularItem> EconomyService::Popular(int days, int limit) const {
    std::vector<PopularItem> items;
    days = std::clamp(days, 1, 90);
    limit = std::clamp(limit, 1, 50);
    const std::int64_t cutoff = static_cast<std::int64_t>(std::time(nullptr))
                                - static_cast<std::int64_t>(days) * 86400;

    auto rows = db_.Query(
        "SELECT o.item_id, COUNT(*) AS purchases, "
        "(SELECT COUNT(*) FROM wishlist w WHERE w.item_id = o.item_id) "
        "AS wishlists "
        "FROM item_ownership o "
        "WHERE o.source = 'purchase' AND o.acquired_at >= ? "
        "GROUP BY o.item_id "
        "ORDER BY purchases DESC, o.item_id ASC "
        "LIMIT ?;",
        {static_cast<int>(cutoff), limit});
    if (!rows.has_value()) return items;
    for (const DbRow& row : *rows) {
        items.push_back(PopularItem{row.Get<std::string>("item_id"),
                                    row.Get<int>("purchases"),
                                    row.Get<int>("wishlists")});
    }
    return items;
}

std::optional<std::string> EconomyService::Cosmetic(
    const std::string& username, const std::string& slot) const {
    auto row = db_.QueryOne(
        "SELECT item_id FROM user_cosmetics WHERE user_id = "
        "(SELECT id FROM users WHERE username = ?) AND slot = ?;",
        {username, slot});
    if (!row.has_value() || !row->has_value()) return std::nullopt;
    return row.value()->Get<std::string>("item_id");
}

bool EconomyService::SetCosmetic(const std::string& username,
                                 const std::string& slot,
                                 const std::string& item_id) {
    if (!IsEquippableCosmeticSlot(slot)) return false;

    // INFO: RunInTxn runs BEGIN..COMMIT wholly on the single DB worker; the
    //       OwnsItem read runs inline there, inside the same transaction.
    auto outcome = db_.RunInTxn([&](Database& db) -> VoidResult {
        const std::optional<UserRow> user = FindUser(db, username);
        if (!user.has_value()) return std::unexpected(Error::NotFound("no account"));

        const Item* item = catalogue_.FindItem(item_id);
        if (item == nullptr || item->slot != slot) {
            return std::unexpected(Error::NotFound("no such cosmetic"));
        }
        if (!OwnsItem(username, item_id)) {
            return std::unexpected(Error::NotFound("not owned"));
        }

        return db.Exec(
            "INSERT INTO user_cosmetics (user_id, slot, item_id, updated_at) "
            "VALUES (?, ?, ?, ?) "
            "ON CONFLICT(user_id, slot) DO UPDATE SET "
            "item_id = excluded.item_id, updated_at = excluded.updated_at;",
            {user->id, slot, item_id, static_cast<int>(std::time(nullptr))});
    }).get();
    return outcome.has_value();
}

bool EconomyService::ClearCosmetic(const std::string& username,
                                   const std::string& slot) {
    if (!IsEquippableCosmeticSlot(slot)) return false;

    const std::optional<UserRow> user = FindUser(db_, username);
    if (!user.has_value()) return false;

    return db_
        .Exec("DELETE FROM user_cosmetics WHERE user_id = ? AND slot = ?;",
              {user->id, slot})
        .has_value();
}

bool EconomyService::OwnsItem(const std::string& username,
                              const std::string& item_id) const {
    if (catalogue_.IsStarter(item_id)) return true;
    if (uni::avatar::RuleCatalogue::Instance().IsStarter(item_id)) return true;
    auto row = db_.QueryOne(
        "SELECT 1 AS present FROM item_ownership WHERE user_id = "
        "(SELECT id FROM users WHERE username = ?) AND item_id = ?;",
        {username, item_id});
    return row.has_value() && row->has_value();
}

bool EconomyService::OwnsSwatch(const std::string& username,
                                const std::string& swatch_id) const {
    if (catalogue_.IsStarterSwatch(swatch_id)) return true;
    const uni::avatar::Palette* palette =
        catalogue_.PaletteOfSwatch(swatch_id);
    auto row = db_.QueryOne(
        "SELECT 1 AS present FROM item_ownership WHERE user_id = "
        "(SELECT id FROM users WHERE username = ?) "
        "AND (item_id = ? OR item_id = ?);",
        {username, swatch_id, palette != nullptr ? palette->id : swatch_id});
    return row.has_value() && row->has_value();
}

}  // namespace uni::economy
