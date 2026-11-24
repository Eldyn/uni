#pragma once

#include <database.hpp>
#include <nlohmann/json.hpp>
#include <result.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

/**
 * @file deck_store.hpp
 * @brief Persistence for player decks: rows, slots, visibility and share codes.
 *
 * A deck is a reference to a mod deck plus overrides, never a frozen snapshot
 * (design D1). The store owns storage and input validation; resolving the base
 * deck against staged mods is `decks::Resolve`.
 *
 * Visibility is enforced here, not by the caller: a deck the viewer cannot see
 * is reported exactly like a missing one (`kNotFound`), never as a distinct
 * "forbidden" answer (design D13).
 */

namespace uni::decks {

inline constexpr int kDefaultDeckSlots = 3;
inline constexpr int kMaxDeckSlots = 5;
inline constexpr int kMaxDeckNameLength = 64;
inline constexpr int kMaxDeckDescriptionLength = 500;
inline constexpr std::size_t kMaxRequestIdLength = 128;

/**
 * @brief Price in Blanks of the slot after `unlocked_slots`.
 *
 * Slot 4 costs 100 Blanks and slot 5 costs 200 (design D3). Zero means there
 * is no slot left to buy. The server owns this number: the client never sends
 * a price and the store never trusts one.
 */
constexpr int NextSlotPrice(int unlocked_slots) {
    if (unlocked_slots == kDefaultDeckSlots) return 100;
    if (unlocked_slots == kDefaultDeckSlots + 1) return 200;
    return 0;
}

/**
 * @brief How an unlock ended.
 *
 * `kInsufficient` and `kMaxSlots` are ordinary outcomes, not failures: the
 * route answers them with the balance and price the caller needs.
 */
enum class SlotUnlockStatus {
    kOk,
    kInsufficient,
    kMaxSlots,
    kNoAccount,
};

/**
 * @struct SlotUnlockResult
 * @brief The slot state after an unlock attempt and what it charged.
 *
 * `price` is the list price of the next slot, `charged` is what this call took
 * (0 on a replay) and `balance` is the balance after it.
 */
struct SlotUnlockResult {
    SlotUnlockStatus status   = SlotUnlockStatus::kOk;
    int              slots    = 0;
    int              price    = 0;
    int              charged  = 0;
    std::int64_t     balance  = 0;
    bool             replayed = false;
};

/** @brief True for the closed set `private`, `friends`, `public`. */
bool IsValidDeckVisibility(const std::string& visibility);

/**
 * @struct DeckRow
 * @brief One `user_decks` row.
 *
 * `mods` and `overrides` are the parsed JSON columns, so callers never handle
 * storage text. `created_s` and `updated_s` are UTC unix seconds.
 */
struct DeckRow {
    int                        id            = 0;
    int                        owner_user_id = 0;
    std::string                name;
    std::string                description;
    std::string                visibility = "private";
    std::string                base_deck;   /**< Full `namespace:id`. */
    std::vector<std::string>   mods;        /**< Sorted, unique local ids. */
    nlohmann::json             overrides = {{"cards", nlohmann::json::object()},
                                            {"settings", nlohmann::json::object()}};
    std::optional<int>         copy_of;     /**< Source deck id, if copied. */
    std::optional<std::string> share_code;  /**< 8 chars, only via MintShareCode. */
    int                        created_s = 0;
    int                        updated_s = 0;
    /** Filled by `ListFor` only; empty on every other read. */
    std::string                owner_username;
};

/** @brief Filters and page of `DeckStore::ListFor` and `CountFor`. */
struct DeckFilter {
    /** Case-insensitive substring of the name or the description. */
    std::string                query;
    /** `own`, `friends` or `public`: the browse tab the page belongs to. */
    std::optional<std::string> scope;
    /** Only decks of this visibility. */
    std::optional<std::string> visibility;
    /** Only decks owned by this user id. */
    std::optional<int>         owner;
    /** Page size, 1 to 100. */
    int                        limit  = 50;
    int                        offset = 0;
};

/**
 * @class DeckStore
 * @brief CRUD, slot accounting, visibility and share codes over SQLite.
 *
 * Every write runs inside `Database::RunInTxn`, so a slot check and the insert
 * it guards cannot interleave with another writer.
 */
class DeckStore {
public:
    explicit DeckStore(Database& db = Database::Get());

    /**
     * @brief Inserts a deck for `owner_user_id`, enforcing the slot count.
     *
     * `created_s`, `updated_s` and `share_code` are set by the store:
     * `MintShareCode` is the only writer of a share code.
     * @return The new deck id, or `kConflict` when every slot is used.
     */
    Result<int> Create(int owner_user_id, const DeckRow& deck);

    /**
     * @brief Replaces the editable fields of an owned deck.
     *
     * `copy_of`, `share_code` and `created_s` are immutable here; use the
     * dedicated share methods for the code.
     */
    VoidResult Update(int owner_user_id, int deck_id, const DeckRow& deck);

    /** @brief Deletes an owned deck; the slot unlock is kept. */
    VoidResult Delete(int owner_user_id, int deck_id);

    /**
     * @brief Reads a deck the viewer may see.
     * @return `kNotFound` for missing, deleted and invisible decks alike.
     */
    Result<DeckRow> Get(int deck_id, int viewer_user_id) const;

    /**
     * @brief Reads a deck without a visibility check.
     *
     * Internal helper: a route must never call it before `Get`. A share-code
     * lookup is the one intended bypass (design D11).
     */
    std::optional<DeckRow> Find(int deck_id) const;

    /**
     * @brief One page of own, friends' and public decks, after every filter.
     * @return `kInvalidInput` for a limit outside 1..100, a negative offset or
     *         an unknown scope or visibility.
     */
    Result<std::vector<DeckRow>> ListFor(int viewer_user_id,
                                         const DeckFilter& filter = {}) const;

    /** @brief Rows matching every filter, ignoring `limit` and `offset`. */
    Result<int> CountFor(int viewer_user_id, const DeckFilter& filter = {}) const;

    /** @brief Sets the visibility of an owned deck. */
    VoidResult SetVisibility(int owner_user_id, int deck_id,
                             const std::string& visibility);

    /** @brief Unlocked slots of a user (3 when the user never unlocked one). */
    Result<int> Slots(int user_id) const;

    /** @brief Decks the user owns, which is the used slot count. */
    Result<int> Used(int user_id) const;

    /**
     * @brief Unlocks the next slot with Blanks, in one transaction.
     *
     * The price comes from `NextSlotPrice`, never from the caller. The charge
     * is a `cash_ledger` row under source `deck_slot` with `request_id` as its
     * ref, so the ledger's `UNIQUE(user_id, source, ref)` makes a retry a
     * replay: it returns the stored state and charges nothing. The balance
     * change and the slot increment commit with that row or not at all.
     *
     * @return The slot state after the attempt, or an error for a database
     *         failure or an invalid request id.
     */
    Result<SlotUnlockResult> UnlockSlot(int user_id,
                                        const std::string& request_id);

    /**
     * @brief Returns the deck's share code, minting one when absent.
     *
     * 8 characters from an unambiguous alphabet, unique across decks, and
     * stable across calls until revoked.
     */
    Result<std::string> MintShareCode(int owner_user_id, int deck_id);

    /** @brief Clears the share code; the old code stops resolving at once. */
    VoidResult RevokeShareCode(int owner_user_id, int deck_id);

    /**
     * @brief Resolves a share code, bypassing visibility (design D11).
     * @return The deck, or nullopt for an unknown or revoked code.
     */
    std::optional<DeckRow> FindByShareCode(const std::string& code) const;

private:
    Database& db_;
};

}  // namespace uni::decks
