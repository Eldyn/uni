#include "avatar/rules.hpp"

#include "common/env.hpp"
#include "logger.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <regex>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

/**
 * @file rules.cpp
 * @brief Parses the `rules/` folder of the avatar catalogue and holds the
 *        result for the process lifetime.
 */

namespace uni::avatar {

namespace {

using nlohmann::json;
namespace fs = std::filesystem;

/** @brief Repo-relative avatar catalogue default; `rules/` is appended. */
constexpr const char* kDefaultPath = "avatar/catalogue";

/** @brief Reject `message` the way every parse-time failure is reported. */
[[noreturn]] void Reject(const std::string& message) {
    throw std::runtime_error("rule catalogue: " + message);
}

const std::vector<std::string>& Rarities() {
    static const std::vector<std::string> kRarities = {
        "basic", "common", "rare", "epic", "special"};
    return kRarities;
}

bool Contains(const std::vector<std::string>& values, const std::string& needle) {
    return std::find(values.begin(), values.end(), needle) != values.end();
}

/** @brief `<namespace>:<name>`, both parts non-empty (`uni:rules_party`). */
bool IsNamespacedId(const std::string& id) {
    const std::size_t colon = id.find(':');
    return colon != std::string::npos && colon > 0 && colon + 1 < id.size();
}

const json& RequireField(const json& node, const char* key,
                         const std::string& where) {
    const auto it = node.find(key);
    if (it == node.end() || it->is_null()) {
        Reject(where + " is missing '" + key + "'");
    }
    return *it;
}

std::string StringField(const json& node, const char* key,
                        const std::string& where) {
    const json& value = RequireField(node, key, where);
    if (!value.is_string()) Reject(where + " '" + key + "' must be a string");
    return value.get<std::string>();
}

bool BoolField(const json& node, const char* key, const std::string& where) {
    const auto it = node.find(key);
    if (it == node.end() || it->is_null()) return false;
    if (!it->is_boolean()) Reject(where + " '" + key + "' must be a boolean");
    return it->get<bool>();
}

/** @brief An optional integer field; `fallback` when absent or null. */
int IntField(const json& node, const char* key, const std::string& where,
             int fallback) {
    const auto it = node.find(key);
    if (it == node.end() || it->is_null()) return fallback;
    if (!it->is_number_integer()) {
        Reject(where + " '" + key + "' must be an integer");
    }
    return it->get<int>();
}

/** @brief An optional non-negative integer field; `fallback` when absent. */
int NonNegativeIntField(const json& node, const char* key,
                        const std::string& where, int fallback) {
    const int value = IntField(node, key, where, fallback);
    if (value < 0) Reject(where + " '" + key + "' must not be negative");
    return value;
}

/** @brief An optional Unix timestamp; unset when absent or null. */
std::optional<std::int64_t> TimestampField(const json& node, const char* key,
                                           const std::string& where) {
    const auto it = node.find(key);
    if (it == node.end() || it->is_null()) return std::nullopt;
    if (!it->is_number_integer()) {
        Reject(where + " '" + key + "' must be an integer");
    }
    return it->get<std::int64_t>();
}

/**
 * @brief A list of non-empty, distinct strings.
 *
 * A required list that is missing is rejected; an optional one defaults to
 * empty. `required` also rejects an empty list, which is how `mods` is
 * checked.
 */
std::vector<std::string> StringListField(const json& node, const char* key,
                                         const std::string& where,
                                         bool required) {
    const auto it = node.find(key);
    if (it == node.end() || it->is_null()) {
        if (required) Reject(where + " is missing '" + key + "'");
        return {};
    }
    if (!it->is_array()) Reject(where + " '" + key + "' must be an array");

    std::unordered_set<std::string> seen;
    std::vector<std::string> values;
    for (const json& entry : *it) {
        if (!entry.is_string() || entry.get<std::string>().empty()) {
            Reject(where + " '" + key + "' must hold non-empty strings");
        }
        const std::string value = entry.get<std::string>();
        if (!seen.insert(value).second) {
            Reject(where + " '" + key + "' lists '" + value + "' twice");
        }
        values.push_back(value);
    }
    if (required && values.empty()) {
        Reject(where + " '" + key + "' must not be empty");
    }
    return values;
}

/** @brief `min_client`: optional `major.minor.patch`; "" when absent. */
std::string ParseMinClient(const json& node, const std::string& where) {
    const auto it = node.find("min_client");
    if (it == node.end()) return std::string();
    static const std::regex kVersion(R"(\d+\.\d+\.\d+)");
    if (!it->is_string() || !std::regex_match(it->get<std::string>(), kVersion)) {
        Reject(where + " 'min_client' must be major.minor.patch");
    }
    return it->get<std::string>();
}

/** @brief `requires`: optional array of non-empty feature names. */
std::vector<std::string> ParseRequires(const json& node,
                                       const std::string& where) {
    const auto it = node.find("requires");
    if (it == node.end()) return {};
    if (!it->is_array()) Reject(where + " 'requires' must be an array");
    std::vector<std::string> features;
    for (const json& entry : *it) {
        if (!entry.is_string() || entry.get<std::string>().empty()) {
            Reject(where + " 'requires' must hold non-empty strings");
        }
        features.push_back(entry.get<std::string>());
    }
    return features;
}

/** @brief Rejects `min_client` / `requires` on entries every account owns. */
void RejectGatingOnStarter(const json& node, const std::string& where) {
    if (node.contains("min_client") || node.contains("requires")) {
        Reject(where + " is a starter and cannot set 'min_client' or 'requires'");
    }
}

json ReadFile(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input.is_open()) {
        Reject("cannot open '" + path.filename().string() + "'");
    }
    json node;
    try {
        node = json::parse(input);
    } catch (const json::exception& error) {
        Reject("'" + path.filename().string() + "': " + error.what());
    }
    if (!node.is_object()) {
        Reject("'" + path.filename().string() + "' must be a JSON object");
    }
    return node;
}

RuleSet ParseRuleSet(const json& node, const std::string& where) {
    if (!node.is_object()) Reject(where + " must be an object");

    RuleSet rule;
    rule.id = StringField(node, "id", where);
    if (!IsNamespacedId(rule.id)) {
        Reject(where + " id '" + rule.id
               + "' must be namespaced, e.g. uni:rules_party");
    }
    rule.name = StringField(node, "name", where);
    rule.mods = StringListField(node, "mods", where, true);
    rule.requires_mods = StringListField(node, "requires_mods", where, false);
    rule.rarity = StringField(node, "rarity", where);
    if (!Contains(Rarities(), rule.rarity)) {
        Reject(where + " rarity '" + rule.rarity + "' is not a rarity");
    }
    rule.price = NonNegativeIntField(node, "price", where, 0);
    rule.order = IntField(node, "order", where, 0);
    rule.starter = BoolField(node, "starter", where);
    rule.hidden = BoolField(node, "hidden", where);
    rule.unlisted = BoolField(node, "unlisted", where);
    if (rule.starter) RejectGatingOnStarter(node, where);
    rule.min_client = ParseMinClient(node, where);
    rule.requires_features = ParseRequires(node, where);
    rule.available_from = TimestampField(node, "available_from", where);
    rule.available_until = TimestampField(node, "available_until", where);
    if (rule.available_from.has_value() && rule.available_until.has_value()
        && *rule.available_until < *rule.available_from) {
        Reject("rule set '" + rule.id
               + "' available_until is before available_from");
    }
    return rule;
}

/** @brief The process-wide catalogue plus whether `LoadGlobal` filled it. */
struct GlobalStorage {
    RuleCatalogue catalogue;
    bool loaded = false;
};

GlobalStorage& Global() {
    static GlobalStorage storage;
    return storage;
}

/** @brief Absolute `*.json` files directly under `root`, sorted by name. */
std::vector<fs::path> SortedJsonFiles(const fs::path& root) {
    std::vector<fs::path> paths;
    for (const auto& entry : fs::directory_iterator(root)) {
        if (!entry.is_regular_file() || entry.path().extension() != ".json") continue;
        paths.push_back(entry.path());
    }
    std::sort(paths.begin(), paths.end());
    return paths;
}

}  // namespace

struct RuleCatalogue::Entry {
    std::string where;
    json node;
};

RuleCatalogue RuleCatalogue::Assemble(std::vector<std::string> official_mods,
                                      const std::vector<Entry>& entries) {
    RuleCatalogue catalogue;
    catalogue.official_mods_ = std::move(official_mods);
    std::map<std::string, std::string> item_ids;

    for (const Entry& entry : entries) {
        RuleSet rule = ParseRuleSet(entry.node, entry.where);
        const auto [position, inserted] = item_ids.emplace(rule.id, entry.where);
        if (!inserted) {
            Reject("duplicate rule-set id '" + rule.id + "' in "
                   + position->second + " and " + entry.where);
        }
        catalogue.sets_.push_back(std::move(rule));
    }

    std::sort(catalogue.sets_.begin(), catalogue.sets_.end(),
              [](const RuleSet& a, const RuleSet& b) {
                  return a.order != b.order ? a.order < b.order : a.id < b.id;
              });
    return catalogue;
}

RuleCatalogue RuleCatalogue::LoadDirectory(const std::string& directory) {
    const fs::path rules = fs::path(directory) / "rules";
    std::error_code error;
    if (!fs::is_directory(rules, error)) {
        Reject("'" + rules.generic_string() + "' is not a directory");
    }

    std::vector<std::string> official_mods;
    std::vector<Entry> entries;
    for (const fs::path& path : SortedJsonFiles(rules)) {
        const std::string filename = path.filename().string();
        const std::string where = "'" + filename + "'";
        json node = ReadFile(path);
        if (filename == "official.json") {
            RejectGatingOnStarter(node, where);
            official_mods = StringListField(node, "mods", where, true);
            continue;
        }
        entries.push_back(Entry{where, std::move(node)});
    }
    return Assemble(std::move(official_mods), entries);
}

RuleCatalogue RuleCatalogue::Parse(const json& doc) {
    try {
        if (!doc.is_object()) Reject("document must be an object");
        const std::string where = "rules";
        std::vector<std::string> official_mods =
            StringListField(doc, "official", where, true);
        const json& items = RequireField(doc, "items", where);
        if (!items.is_array()) Reject("'items' must be an array");

        std::vector<Entry> entries;
        for (std::size_t i = 0; i < items.size(); ++i) {
            entries.push_back(Entry{"items[" + std::to_string(i) + "]", items[i]});
        }
        return Assemble(std::move(official_mods), entries);
    } catch (const json::exception& error) {
        Reject(std::string("malformed document: ") + error.what());
    }
}

const RuleCatalogue& RuleCatalogue::Instance() {
    if (!Global().loaded) {
        throw std::runtime_error(
            "rule catalogue: Instance() called before LoadGlobal()");
    }
    return Global().catalogue;
}

void RuleCatalogue::LoadGlobal(const std::string& path) {
    const std::string base =
        path.empty() ? Env::Get("UNI_AVATAR_CATALOGUE", kDefaultPath) : path;
    const std::string resolved = (fs::path(base) / "rules").generic_string();
    try {
        Global().catalogue = LoadDirectory(base);
        Global().loaded = true;
    } catch (const std::exception& error) {
        Logger::Error(std::string("[Avatar] rule catalogue load failed: ")
                      + error.what());
        throw;
    }
    Logger::Info("[Avatar] rule catalogue loaded from '" + resolved + "'");
}

void RuleCatalogue::LoadGlobalFrom(RuleCatalogue&& catalogue) {
    Global().catalogue = std::move(catalogue);
    Global().loaded = true;
}

const RuleSet* RuleCatalogue::Find(const std::string& id) const {
    for (const RuleSet& rule : sets_) {
        if (rule.id == id) return &rule;
    }
    return nullptr;
}

const std::vector<RuleSet>& RuleCatalogue::All() const { return sets_; }

const std::vector<std::string>& RuleCatalogue::OfficialMods() const {
    return official_mods_;
}

bool RuleCatalogue::IsStarter(const std::string& id) const {
    const RuleSet* rule = Find(id);
    return rule != nullptr && rule->starter;
}

bool RuleCatalogue::IsBuyable(const std::string& id,
                              std::int64_t now_unix) const {
    const RuleSet* rule = Find(id);
    if (rule == nullptr) return false;
    if (rule->starter || rule->hidden || rule->unlisted) return false;
    if (rule->available_from.has_value() && now_unix < *rule->available_from) {
        return false;
    }
    if (rule->available_until.has_value() && now_unix > *rule->available_until) {
        return false;
    }
    return true;
}

std::optional<int> RuleCatalogue::PriceOf(const std::string& id) const {
    const RuleSet* rule = Find(id);
    if (rule == nullptr) return std::nullopt;
    return rule->price;
}

std::vector<std::string> RuleCatalogue::ModsOf(const std::string& id) const {
    const RuleSet* rule = Find(id);
    if (rule == nullptr) return {};
    return rule->mods;
}

}  // namespace uni::avatar
