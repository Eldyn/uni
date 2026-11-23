#pragma once

#include <database.hpp>
#include <nlohmann/json.hpp>
#include <result.hpp>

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
};

/** @brief Filters of `DeckStore::ListFor`; every field is optional. */
struct DeckFilter {
    /** Case-insensitive substring of the name or the description. */
    std::string                query;
    /** Only decks of this visibility. */
    std::optional<std::string> visibility;
    /** Only decks owned by this user id. */
    std::optional<int>         owner;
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

    /** @brief Own, friends' and public decks, after every filter. */
    Result<std::vector<DeckRow>> ListFor(int viewer_user_id,
                                         const DeckFilter& filter = {}) const;

    /** @brief Sets the visibility of an owned deck. */
    VoidResult SetVisibility(int owner_user_id, int deck_id,
                             const std::string& visibility);

    /** @brief Unlocked slots of a user (3 when the user never unlocked one). */
    Result<int> Slots(int user_id) const;

    /** @brief Decks the user owns, which is the used slot count. */
    Result<int> Used(int user_id) const;

    /**
     * @brief Unlocks the next slot and records the price paid.
     *
     * Idempotent by `request_id`: a repeated call with the same id reports
     * success without unlocking or charging again. The economy ledger is wired
     * in a later task; this store records the unlock and its price so a retry
     * can be recognised in the meantime.
     */
    VoidResult UnlockSlot(int user_id, int price, const std::string& request_id);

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
