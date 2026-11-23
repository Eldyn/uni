#include <decks/deck_service.hpp>

#include <common/env.hpp>
#include <match/cardschema/model.hpp>

#include <algorithm>
#include <map>
#include <set>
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
        if (count < 0 || count > match::cardschema::kMaximumDeckCards) {
            return std::unexpected(Error::InvalidInput(
                "card count for '" + entry.key() + "' is out of range"));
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
    const int limit = DeckCardLimit();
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

    ResolvedDeck resolved;
    nlohmann::json cards;
    if (VoidResult applied = ApplyCardOverrides(*base, overrides, cards,
                                                resolved.total_cards);
        !applied) {
        return std::unexpected(applied.error());
    }

    nlohmann::json settings = base->settings.is_object() ? base->settings
                                                         : nlohmann::json::object();
    if (VoidResult applied = ApplySettingOverrides(staged_mods, settings, overrides);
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
    if (!base->deal.is_null()) resolved.snapshot["deal"] = base->deal;
    return resolved;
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
