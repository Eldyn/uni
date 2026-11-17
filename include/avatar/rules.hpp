#pragma once

#include <nlohmann/json_fwd.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

/**
 * @file rules.hpp
 * @brief The rule-set catalogue: the sellable mod bundles in
 *        `avatar/catalogue/rules/`.
 *
 * The catalogue is the folder `rules/` under the avatar catalogue path,
 * overridable with `UNI_AVATAR_CATALOGUE` (default `avatar/catalogue`). It
 * holds `official.json`, the mods every lobby may use, plus one file per
 * sellable item. The server keeps the parsed form in memory for the whole
 * process (`LoadGlobal`) and answers ownership and price questions from it.
 *
 * A rule set is not an avatar item: it carries no art and never enters the
 * wardrobe or the loadout.
 */

namespace uni::avatar {

/**
 * @brief One sellable rule set, restricted to the fields the server uses.
 *
 * `mods` is never empty. `requires_mods` is empty when the item grants its own
 * mods unconditionally. `available_from` / `available_until` are Unix seconds
 * and are unset when the entry has no window.
 */
struct RuleSet {
    std::string id;
    std::string name;
    std::vector<std::string> mods;
    std::vector<std::string> requires_mods;
    std::string rarity;
    int price = 0;
    int order = 0;
    bool starter = false;
    bool hidden = false;
    bool unlisted = false;
    std::optional<std::int64_t> available_from;
    std::optional<std::int64_t> available_until;
    std::string min_client;
    std::vector<std::string> requires_features;
};

/**
 * @brief The parsed rule-set catalogue, with the lookups the server needs.
 *
 * Parse-time failures throw `std::runtime_error` with a message naming the
 * offending node. Lookups never throw: an unknown id yields `nullptr`,
 * `false`, `std::nullopt` or an empty list, so a removed entry cannot break a
 * shop or a lobby.
 */
class RuleCatalogue {
  public:
    /**
     * @brief Read and validate the catalogue in `<directory>/rules/`.
     * @throws std::runtime_error when any rule fails.
     */
    static RuleCatalogue LoadDirectory(const std::string& directory);

    /**
     * @brief Validate `{ "official": [mod ids], "items": [rule sets] }`, the
     *        form a published content bundle carries.
     * @throws std::runtime_error when any rule fails.
     */
    static RuleCatalogue Parse(const nlohmann::json& doc);

    /** @brief The process-wide catalogue; only valid after `LoadGlobal`. */
    static const RuleCatalogue& Instance();

    /**
     * @brief Load the process-wide catalogue, aborting start-up on failure.
     *
     * An empty `path` reads `UNI_AVATAR_CATALOGUE` (default
     * `avatar/catalogue`) and appends `rules/`. The error is logged before it
     * is rethrown, so the caller lets it abort the boot with a clear message.
     */
    static void LoadGlobal(const std::string& path = "");

    /** @brief Install an already validated catalogue as the process-wide one. */
    static void LoadGlobalFrom(RuleCatalogue&& catalogue);

    /** @brief The rule set with `id`, or `nullptr` when it is not listed. */
    const RuleSet* Find(const std::string& id) const;

    /** @brief Every sellable item, in `order` then id order. */
    const std::vector<RuleSet>& All() const;

    /** @brief The mods in `official.json`, in file order. */
    const std::vector<std::string>& OfficialMods() const;

    /** @brief True when `id` exists and is owned by every account. */
    bool IsStarter(const std::string& id) const;

    /**
     * @brief True when `id` can be bought at `now_unix`.
     *
     * False for starters, hidden or unlisted items, items outside their
     * `available_from` / `available_until` window, and unknown ids.
     */
    bool IsBuyable(const std::string& id, std::int64_t now_unix) const;

    /** @brief The price of `id`, or `std::nullopt` when it is not listed. */
    std::optional<int> PriceOf(const std::string& id) const;

    /** @brief Every mod `id` grants, or an empty list when it is unknown. */
    std::vector<std::string> ModsOf(const std::string& id) const;

  private:
    /** @brief One rule-set entry and the name its errors carry. */
    struct Entry;

    /** @brief Sort, de-duplicate and store the parsed entries. */
    static RuleCatalogue Assemble(std::vector<std::string> official_mods,
                                  const std::vector<Entry>& entries);

    std::vector<RuleSet> sets_;
    std::vector<std::string> official_mods_;
};

}  // namespace uni::avatar
