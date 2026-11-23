#pragma once

#include <decks/deck_store.hpp>
#include <match/modload/artifacts.hpp>
#include <nlohmann/json.hpp>
#include <result.hpp>

#include <string>
#include <vector>

/**
 * @file deck_service.hpp
 * @brief Resolves a saved deck against staged mods and checks availability.
 *
 * The service is the only place that turns a `DeckRow` reference plus overrides
 * into the `settings.deck` snapshot the lobby already consumes. It never drops
 * an override silently: an unknown base deck, mod, card kind or setting key is
 * an error.
 */

namespace uni::decks {

inline constexpr int kDefaultDeckCardLimit = 1024;

/** @brief A resolved deck: the lobby snapshot plus the mods it activates. */
struct ResolvedDeck {
    /**
     * @brief `settings.deck` in the shape `ApplyDeckSnapshot` produces:
     *        `id`, `name`, `namespace`, `mods`, `cards`, `settings`, and `deal`
     *        when the base deck declares one.
     */
    nlohmann::json           snapshot = nlohmann::json::object();
    std::vector<std::string> active_mods;  /**< Sorted, unique mod ids. */
    int                      total_cards = 0;
};

/** @brief Missing mods of a deck; `ok` is true when the list is empty. */
struct DeckAvailability {
    bool                     ok = true;
    std::vector<std::string> missing_mods;
};

/**
 * @brief The total card limit of a resolved deck.
 *
 * Reads `UNI_DECK_CARD_LIMIT` (default 1024); a missing, invalid or non-positive
 * value falls back to the default and the result never exceeds the cardschema
 * deck limit.
 */
int DeckCardLimit();

/**
 * @brief Resolves `deck.base_deck` from `staged_mods` and applies the overrides.
 *
 * Errors: `kNotFound` when the base deck is not staged; `kInvalidInput` when a
 * required mod is not staged, the mods omit the base deck's own mod, a card kind
 * or setting key is unknown, a value is out of range, or the total exceeds
 * `DeckCardLimit()`.
 */
Result<ResolvedDeck> Resolve(const DeckRow& deck,
                             const std::vector<match::modload::LoadedMod>& staged_mods);

/**
 * @brief The mods of `deck` that `available_mod_ids` does not contain.
 *
 * `OwnAvailability` in the design: one player's mods gate a save or a copy
 * (D7). Base-deck resolution is not checked here because it needs staged mods.
 */
DeckAvailability Availability(const DeckRow& deck,
                              const std::vector<std::string>& available_mod_ids);

/**
 * @brief Rebuilds a reference-plus-overrides row from a lobby snapshot.
 *
 * A lobby holds the resolved snapshot, not the row that produced it. Saving
 * the lobby as a deck reverses the resolution: `base_deck` names the base
 * deck, `mods` is the snapshot's mod list plus `active_mods`, and each
 * `overrides` entry is only a card count or setting that differs from the
 * base deck.
 *
 * Errors: `kNotFound` when the base deck is not staged; `kInvalidInput` when
 * the snapshot names a card kind or setting the base deck does not declare.
 */
Result<DeckRow> FromSnapshot(
    const nlohmann::json& snapshot,
    const std::vector<std::string>& active_mods,
    const std::vector<match::modload::LoadedMod>& staged_mods);

/**
 * @brief The mods no lobby member can supply.
 *
 * The union of every member's mods gates lobby selection (D6): one member with
 * the mod is enough. An empty `member_mod_ids` reports every required mod.
 */
DeckAvailability UnionAvailability(
    const DeckRow& deck,
    const std::vector<std::vector<std::string>>& member_mod_ids);

}  // namespace uni::decks
