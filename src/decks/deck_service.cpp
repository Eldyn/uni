#include <decks/deck_service.hpp>

#include <common/env.hpp>
#include <match/cardschema/model.hpp>
#include <match/modload/mod_loader.hpp>

#include <algorithm>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <utility>

namespace uni::decks {

namespace {

using match::modload::DeckDef;
using match::modload::LoadedMod;
using match::modload::SettingDecl;

/** @brief The base deck among the staged mods; full id first, bare id second. */
const DeckDef* FindBaseDeck(const std::vector<LoadedMod>& staged,
                            const std::string& base_deck) {
    for (const LoadedMod& mod : staged) {
        for (const DeckDef& deck : mod.decks) {
            if (deck.deck_id == base_deck || deck.id == base_deck) return &deck;
        }
    }
    return nullptr;
}

std::set<std::string> StagedModIds(const std::vector<LoadedMod>& staged) {
    std::set<std::string> ids;
    for (const LoadedMod& mod : staged) ids.insert(mod.manifest.id);
    return ids;
}

std::vector<std::string> UniqueMods(const std::vector<std::string>& mods) {
    std::set<std::string> unique(mods.begin(), mods.end());
    return {unique.begin(), unique.end()};
}

/** @brief The manifest declaration behind a `mod:setting` override key. */
const SettingDecl* FindSettingDecl(const std::vector<LoadedMod>& staged,
                                   const std::string& key) {
    const std::size_t colon = key.find(':');
    if (colon == std::string::npos) return nullptr;
    const std::string mod_id  = key.substr(0, colon);
    const std::string decl_id = key.substr(colon + 1);
    for (const LoadedMod& mod : staged) {
        if (mod.manifest.id != mod_id) continue;
        for (const SettingDecl& decl : mod.manifest.settings) {
            if (decl.id == decl_id) return &decl;
        }
    }
    return nullptr;
}

/** @brief Enforces a declared `range` object (`min`/`max`) when one exists. */
VoidResult CheckSettingRange(const std::vector<LoadedMod>& staged,
                             const std::string& key, int value) {
    const SettingDecl* decl = FindSettingDecl(staged, key);
    if (decl == nullptr || !decl->range.has_value() || !decl->range->is_object()) return {};
    const nlohmann::json& range = *decl->range;
    const auto min_it = range.find("min");
    const auto max_it = range.find("max");
    if (min_it != range.end() && min_it->is_number_integer()
        && value < min_it->get<int>()) {
        return std::unexpected(Error::InvalidInput(
            "setting '" + key + "' is below its minimum"));
    }
    if (max_it != range.end() && max_it->is_number_integer()
        && value > max_it->get<int>()) {
        return std::unexpected(Error::InvalidInput(
            "setting '" + key + "' is above its maximum"));
    }
    return {};
}

/** @brief Applies `overrides.cards` to the base deck's card multiset. */
VoidResult ApplyCardOverrides(const DeckDef& base, const nlohmann::json& overrides,
                              nlohmann::json& cards_out, int& total_out) {
    const int limit = DeckCardLimit();
    std::vector<std::pair<std::string, int>> cards = base.cards;
    std::map<std::string, std::size_t> index;
    for (std::size_t i = 0; i < cards.size(); ++i) index[cards[i].first] = i;

    const nlohmann::json& requested = overrides["cards"];
    for (auto entry = requested.begin(); entry != requested.end(); ++entry) {
        const auto found = index.find(entry.key());
        if (found == index.end()) {
            return std::unexpected(Error::InvalidInput(
                "card kind '" + entry.key() + "' is not in the base deck"));
        }
        if (!entry.value().is_number_integer()) {
            return std::unexpected(Error::InvalidInput(
                "card count for '" + entry.key() + "' must be an integer"));
        }
        const int count = entry.value().get<int>();
        // INFO: one kind can never exceed the whole-deck limit, so the same
        //       limit names the bound here and in the total check below.
        if (count < 0 || count > limit) {
            return std::unexpected(Error::InvalidInput(
                "card count for '" + entry.key() + "' is out of range; the limit is "
                + std::to_string(limit)));
        }
        cards[found->second].second = count;
    }

    int total = 0;
    nlohmann::json applied = nlohmann::json::object();
    for (const auto& [kind, count] : cards) {
        if (count == 0) continue;
        applied[kind] = count;
        total += count;
    }
    if (total > limit) {
        return std::unexpected(Error::InvalidInput(
            "deck has " + std::to_string(total) + " cards; the limit is "
            + std::to_string(limit)));
    }
    cards_out = std::move(applied);
    total_out = total;
    return {};
}

/** @brief Applies `overrides.settings` to the base deck's settings bag. */
VoidResult ApplySettingOverrides(const std::vector<LoadedMod>& staged,
                                 nlohmann::json& settings,
                                 const nlohmann::json& overrides) {
    const nlohmann::json& requested = overrides["settings"];
    for (auto entry = requested.begin(); entry != requested.end(); ++entry) {
        if (!settings.contains(entry.key())) {
            return std::unexpected(Error::InvalidInput(
                "setting '" + entry.key() + "' is not declared by the base deck"));
        }
        if (!entry.value().is_number_integer()) {
            return std::unexpected(Error::InvalidInput(
                "setting '" + entry.key() + "' must be an integer"));
        }
        const int value = entry.value().get<int>();
        if (VoidResult checked = CheckSettingRange(staged, entry.key(), value); !checked) {
            return std::unexpected(checked.error());
        }
        settings[entry.key()] = value;
    }
    return {};
}

}  // namespace

int DeckCardLimit() {
    const int configured = Env::GetInt("UNI_DECK_CARD_LIMIT", kDefaultDeckCardLimit);
    if (configured <= 0) return kDefaultDeckCardLimit;
    return std::min(configured, match::cardschema::kMaximumDeckCards);
}

Result<ResolvedDeck> Resolve(const DeckRow& deck,
                             const std::vector<LoadedMod>& staged_mods) {
    const DeckDef* base = FindBaseDeck(staged_mods, deck.base_deck);
    if (base == nullptr) {
        return std::unexpected(
            Error::NotFound("base deck '" + deck.base_deck + "' is not available"));
    }

    const std::vector<std::string> mods = UniqueMods(deck.mods);
    if (mods.empty()) {
        return std::unexpected(Error::InvalidInput("a deck must name at least one mod"));
    }
    const std::set<std::string> staged = StagedModIds(staged_mods);
    for (const std::string& mod : mods) {
        if (!staged.contains(mod)) {
            return std::unexpected(
                Error::InvalidInput("mod '" + mod + "' is not staged"));
        }
    }
    if (!staged.contains(base->namespace_id)) {
        return std::unexpected(Error::InvalidInput(
            "mod '" + base->namespace_id + "' is not staged"));
    }
    if (std::find(mods.begin(), mods.end(), base->namespace_id) == mods.end()) {
        return std::unexpected(Error::InvalidInput(
            "deck mods must include the base deck's mod '" + base->namespace_id + "'"));
    }

    if (!deck.overrides.is_object()) {
        return std::unexpected(Error::InvalidInput("overrides must be a JSON object"));
    }
    nlohmann::json overrides = deck.overrides;
    if (!overrides.contains("cards") || !overrides["cards"].is_object()) {
        overrides["cards"] = nlohmann::json::object();
    }
    if (!overrides.contains("settings") || !overrides["settings"].is_object()) {
        overrides["settings"] = nlohmann::json::object();
    }
    for (auto entry = overrides.begin(); entry != overrides.end(); ++entry) {
        if (entry.key() != "cards" && entry.key() != "settings") {
            return std::unexpected(Error::InvalidInput(
                "unknown overrides key '" + entry.key() + "'"));
        }
    }

    nlohmann::json settings = base->settings.is_object() ? base->settings
                                                         : nlohmann::json::object();
    if (VoidResult applied = ApplySettingOverrides(staged_mods, settings, overrides);
        !applied) {
        return std::unexpected(applied.error());
    }

    // INFO: a setting can drive a card's `copies`, so a settings override
    //       must rebuild the base deck before the card overrides are layered
    //       on. Without this, raising `count_numbered` would change the
    //       snapshot's settings but keep the counts expanded at load time.
    //       The deal keeps its `@settings...` expressions; the assembler
    //       resolves them against the snapshot bag.
    const DeckDef* expanded = base;
    DeckDef rebuilt;
    if (!overrides["settings"].empty()) {
        std::map<std::string, std::int64_t> values;
        for (auto entry = settings.begin(); entry != settings.end(); ++entry) {
            if (entry.value().is_number_integer()) {
                values[entry.key()] = entry.value().get<std::int64_t>();
            }
        }
        std::string error;
        rebuilt = match::modload::ExpandDeckDef(staged_mods, base->deck_id,
                                                base->mods, values, error);
        // INFO: a mod that ships no card schema (a synthetic test fixture)
        //       cannot re-expand; the already-loaded base stays authoritative.
        if (error.empty()) expanded = &rebuilt;
    }

    ResolvedDeck resolved;
    nlohmann::json cards;
    if (VoidResult applied = ApplyCardOverrides(*expanded, overrides, cards,
                                                resolved.total_cards);
        !applied) {
        return std::unexpected(applied.error());
    }

    resolved.active_mods                  = mods;
    resolved.snapshot["id"]               = base->id;
    resolved.snapshot["name"]             = base->name;
    resolved.snapshot["namespace"]        = base->namespace_id;
    resolved.snapshot["mods"]             = mods;
    resolved.snapshot["cards"]            = std::move(cards);
    resolved.snapshot["settings"]         = std::move(settings);
    if (!expanded->deal.is_null()) resolved.snapshot["deal"] = expanded->deal;
    return resolved;
}

Result<DeckRow> FromSnapshot(
    const nlohmann::json& snapshot,
    const std::vector<std::string>& active_mods,
    const std::vector<LoadedMod>& staged_mods) {
    if (!snapshot.is_object()) {
        return std::unexpected(Error::InvalidInput("the lobby has no deck"));
    }
    const auto cards = snapshot.find("cards");
    if (cards == snapshot.end() || !cards->is_object() || cards->empty()) {
        return std::unexpected(Error::InvalidInput("the lobby has no deck"));
    }

    const std::string local = snapshot.value("id", "");
    const std::string ns    = snapshot.value("namespace", "");
    if (local.empty()) {
        return std::unexpected(Error::InvalidInput("the lobby deck has no id"));
    }
    const std::string base_id = ns.empty() ? local : ns + ":" + local;
    const DeckDef* base = FindBaseDeck(staged_mods, base_id);
    if (base == nullptr) {
        return std::unexpected(
            Error::NotFound("base deck '" + base_id + "' is not available"));
    }

    DeckRow row;
    row.base_deck = base_id;
    row.mods      = UniqueMods(base->mods);
    const auto snapshot_mods = snapshot.find("mods");
    if (snapshot_mods != snapshot.end() && snapshot_mods->is_array()) {
        for (const auto& mod : *snapshot_mods) {
            if (mod.is_string()) row.mods.push_back(mod.get<std::string>());
        }
    }
    row.mods.insert(row.mods.end(), active_mods.begin(), active_mods.end());
    if (std::find(row.mods.begin(), row.mods.end(), base->namespace_id)
        == row.mods.end()) {
        row.mods.push_back(base->namespace_id);
    }
    row.mods = UniqueMods(row.mods);

    std::map<std::string, int> base_cards;
    for (const auto& [kind, count] : base->cards) base_cards[kind] = count;

    nlohmann::json card_overrides = nlohmann::json::object();
    std::set<std::string> seen;
    for (auto entry = cards->begin(); entry != cards->end(); ++entry) {
        const auto found = base_cards.find(entry.key());
        if (found == base_cards.end()) {
            return std::unexpected(Error::InvalidInput(
                "card kind '" + entry.key() + "' is not in the base deck"));
        }
        if (!entry.value().is_number_integer()) {
            return std::unexpected(Error::InvalidInput(
                "card count for '" + entry.key() + "' must be an integer"));
        }
        seen.insert(entry.key());
        const int count = entry.value().get<int>();
        if (count != found->second) card_overrides[entry.key()] = count;
    }
    for (const auto& [kind, count] : base_cards) {
        if (!seen.contains(kind)) card_overrides[kind] = 0;
    }

    nlohmann::json base_settings = base->settings.is_object()
                                       ? base->settings
                                       : nlohmann::json::object();
    nlohmann::json setting_overrides = nlohmann::json::object();
    const auto snapshot_settings = snapshot.find("settings");
    if (snapshot_settings != snapshot.end() && snapshot_settings->is_object()) {
        for (auto entry = snapshot_settings->begin();
             entry != snapshot_settings->end(); ++entry) {
            if (!base_settings.contains(entry.key())) {
                return std::unexpected(Error::InvalidInput(
                    "setting '" + entry.key()
                    + "' is not declared by the base deck"));
            }
            if (entry.value() != base_settings[entry.key()]) {
                setting_overrides[entry.key()] = entry.value();
            }
        }
    }

    row.overrides = {{"cards", std::move(card_overrides)},
                     {"settings", std::move(setting_overrides)}};
    return row;
}

DeckAvailability Availability(const DeckRow& deck,
                              const std::vector<std::string>& available_mod_ids) {
    const std::set<std::string> available(available_mod_ids.begin(),
                                          available_mod_ids.end());
    DeckAvailability result;
    for (const std::string& mod : UniqueMods(deck.mods)) {
        if (!available.contains(mod)) result.missing_mods.push_back(mod);
    }
    result.ok = result.missing_mods.empty();
    return result;
}

DeckAvailability UnionAvailability(
    const DeckRow& deck,
    const std::vector<std::vector<std::string>>& member_mod_ids) {
    std::vector<std::string> union_ids;
    for (const std::vector<std::string>& member : member_mod_ids) {
        union_ids.insert(union_ids.end(), member.begin(), member.end());
    }
    return Availability(deck, union_ids);
}

}  // namespace uni::decks
