#pragma once

#include <avatar/catalogue.hpp>
#include <avatar/loadout.hpp>
#include <database.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/**
 * @file economy_service.hpp
 * @brief The cash ledger, item ownership and the buy transaction.
 *
 * One service owns the whole economy: the append-only `cash_ledger`, the
 * cached `users.cash_balance` and the `item_ownership` rows. It is also the
 * database-backed `IOwnership` the loadout rules use, replacing
 * `StarterOwnership`. Accounts are keyed by `users.id` and looked up by
 * `username`; a guest has no `users` row, so every write fails and every read
 * is empty.
 *
 * Amounts are integers. Balance only changes in the same transaction as the
 * ledger row that caused it, and never goes below zero. Every write is
 * idempotent: `UNIQUE(user_id, source, ref)` makes earns and purchases once
 * per ref, and the ownership primary key makes a grant once per item. Time
 * always comes from the caller's `now`, never the system clock.
 */
namespace uni::economy {

/**
 * @brief The slots a user can equip a table cosmetic in. The `fx_*` slots
 * are catalogue-only in v1: never equipped and never sold.
 */
inline constexpr std::array<std::string_view, 4> kEquippableCosmeticSlots = {
    "card_face", "card_back", "playmat", "background"};

/** @brief The one list of equippable cosmetic slots, in response order. */
constexpr const std::array<std::string_view, 4>& EquippableCosmeticSlots() {
    return kEquippableCosmeticSlots;
}

/** @brief True for one of `EquippableCosmeticSlots()`. */
constexpr bool IsEquippableCosmeticSlot(std::string_view slot) {
    return std::find(kEquippableCosmeticSlots.begin(),
                     kEquippableCosmeticSlots.end(),
                     slot) != kEquippableCosmeticSlots.end();
}

/** @brief True for a catalogue-only effect slot (`fx_draw`, `fx_win`). */
constexpr bool IsFxSlot(std::string_view slot) {
    return slot.starts_with("fx_");
}

/** @brief One append-only ledger entry, as the read API returns it. */
struct LedgerRow {
    std::int64_t amount;
    std::string source;
    std::string ref;
    std::int64_t created_at;
};

/** @brief The outcome of `EconomyService::Buy`. */
enum class BuyStatus {
    kOk,
    kUnknownItem,
    kNotAvailable,
    kAlreadyOwned,
    kInsufficient,
    kNoAccount,
    kPriceChanged,
    kInternal,
};

/**
 * @brief A buy's status and the balance after it (unchanged on failure).
 *
 * `price` is the price now in force; it is set only with `kPriceChanged`.
 */
struct BuyResult {
    BuyStatus status;
    std::int64_t balance;
    int price = 0;
};

/** @brief Seconds in one UTC calendar day. */
inline constexpr std::int64_t kSecondsPerDay = 86400;

/** @brief 00:00 UTC of the day that holds `now_unix`. */
constexpr std::int64_t UtcDayStart(std::int64_t now_unix) {
    return now_unix - (now_unix % kSecondsPerDay);
}

/**
 * @brief A repeatable reward: one amount, a cooldown between claims and a cap
 *        per UTC day. `source` is the ledger source its rows are written under.
 */
struct RewardRule {
    std::string source;
    std::int64_t amount;
    std::int64_t cooldown_s;
    int daily_cap;
};

/** @brief The outcome of `EconomyService::GrantReward`. */
enum class GrantStatus {
    kOk,
    kCooldown,
    kDailyCap,
    kNoAccount,
};

/**
 * @brief A grant's status and the balance after it. `retry_at` is set on
 *        `kCooldown` and `resets_at` on `kDailyCap` (unix seconds).
 */
struct GrantResult {
    GrantStatus status;
    std::int64_t balance = 0;
    std::int64_t retry_at = 0;
    std::int64_t resets_at = 0;
};

/** @brief How far `username` is through one `RewardRule` right now. */
struct RewardState {
    int claims_today;
    std::int64_t next_at;
    std::int64_t resets_at;
};

/** @brief One row of the most-bought ranking, with its public wishlist count. */
struct PopularItem {
    std::string item_id;
    int purchases;
    int wishlists;
};

class EconomyService : public uni::avatar::IOwnership {
  public:
    EconomyService(Database& db, const uni::avatar::Catalogue& catalogue);

    /** @brief The cached balance, or `std::nullopt` when there is no account. */
    std::optional<std::int64_t> Balance(const std::string& username) const;

    /**
     * @brief Every id `username` owns, sorted and deduplicated.
     *
     * That is the `item_ownership` rows plus every starter catalogue item and
     * every starter rule set, which every account owns without a purchase row.
     */
    std::vector<std::string> Owned(const std::string& username) const;

    /** @brief The last `limit` ledger rows for `username`, newest first. */
    std::vector<LedgerRow> Recent(const std::string& username,
                                  int limit = 50) const;

    /**
     * @brief Add `amount` under `(source, ref)`.
     * @return false when the ref is already recorded or there is no account.
     */
    bool Credit(const std::string& username, std::int64_t amount,
                const std::string& source, const std::string& ref,
                std::int64_t now);

    /**
     * @brief Buy an item, a swatch or a rule set once, idempotent on
     *        `request_id`.
     *
     * One transaction checks the catalogues, ownership and balance, then writes
     * the ledger row, the ownership row and the balance together. A replay of
     * `request_id` returns the stored balance with `kOk`.
     *
     * When `expected_price` is set and differs from the price in force, the
     * buy charges nothing and returns `kPriceChanged` with the new price.
     */
    BuyResult Buy(const std::string& username, const std::string& item_id,
                  const std::string& request_id, std::int64_t now,
                  std::optional<int> expected_price = std::nullopt);

    /**
     * @brief Credit `rule.amount` once per `request_id`, within the rule's
     *        cooldown and daily cap.
     *
     * One transaction on the database worker checks, in order: the account, a
     * replay of `(rule.source, request_id)` (returns `kOk` with the stored
     * balance and no new credit), the daily cap (rows since 00:00 UTC) and the
     * cooldown (newest row of the day), then writes the ledger row and balance.
     */
    GrantResult GrantReward(const std::string& username, const RewardRule& rule,
                            const std::string& request_id, std::int64_t now);

    /**
     * @brief Claims made today and the next claim time under `rule`.
     * @return `std::nullopt` when there is no account.
     */
    std::optional<RewardState> RewardStatus(const std::string& username,
                                            const RewardRule& rule,
                                            std::int64_t now) const;

    /**
     * @brief Ownership without payment, once per item.
     * @return false when already owned or there is no account.
     */
    bool GrantItem(const std::string& username, const std::string& item_id,
                   const std::string& reason_key, std::int64_t now);

    /** @brief The catalogue ids `username` has wishlisted, oldest first. */
    std::vector<std::string> Wishlist(const std::string& username) const;

    /**
     * @brief Wishlist a catalogue item, idempotent per user and item.
     * @return false for an unknown account or an id outside the catalogue.
     */
    bool AddWishlist(const std::string& username, const std::string& item_id);

    /**
     * @brief Drop a wishlisted catalogue item, idempotent per user and item.
     * @return false for an unknown account or an id outside the catalogue.
     */
    bool RemoveWishlist(const std::string& username, const std::string& item_id);

    /**
     * @brief The most-bought items in the last `days`, wishlist counts included.
     *
     * `days` is clamped to 1..90 and `limit` to 1..50. Only `item_ownership`
     * rows with `source = 'purchase'` count, ordered by purchases descending
     * then by item id.
     */
    std::vector<PopularItem> Popular(int days, int limit) const;

    /** @brief The equipped item in `slot`, or `std::nullopt` for the default look. */
    std::optional<std::string> Cosmetic(const std::string& username,
                                        const std::string& slot) const;

    /**
     * @brief Equip an owned cosmetic item in `slot`, replacing any previous one.
     *
     * `slot` must be `card_face`, `card_back`, `playmat` or `background`, and
     * `item_id` must be a catalogue item in that same slot. The default look is
     * no row. The catalogue-only `fx_draw` and `fx_win` slots are rejected.
     * @return false for an unknown account, slot, item, or an unowned item.
     */
    bool SetCosmetic(const std::string& username, const std::string& slot,
                     const std::string& item_id);

    /**
     * @brief Take the item off `slot`, so the slot shows the default look.
     *
     * Clearing an empty slot succeeds. `slot` must be one of
     * `EquippableCosmeticSlots()`.
     * @return false for an unknown account or slot, or a database failure.
     */
    bool ClearCosmetic(const std::string& username, const std::string& slot);

    /**
     * @brief True for a starter item, a starter rule set or an owned
     *        `item_ownership` row.
     */
    bool OwnsItem(const std::string& username,
                  const std::string& item_id) const override;

    /** @brief True for a starter swatch or an owned item_ownership row. */
    bool OwnsSwatch(const std::string& username,
                    const std::string& swatch_id) const override;

  private:
    Database& db_;
    const uni::avatar::Catalogue& catalogue_;
};

}  // namespace uni::economy
