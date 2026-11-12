#include "content/content_validate.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace uni::content {

namespace {

using nlohmann::json;

[[noreturn]] void Reject(const std::string& message) {
    throw std::runtime_error("content bundle: " + message);
}

const json& RequireObject(const json& parent, const char* key,
                          const std::string& where) {
    const auto it = parent.find(key);
    if (it == parent.end() || !it->is_object()) {
        Reject(where + " needs an object '" + key + "'");
    }
    return *it;
}

const json& RequireArray(const json& parent, const char* key,
                         const std::string& where) {
    const auto it = parent.find(key);
    if (it == parent.end() || !it->is_array()) {
        Reject(where + " needs an array '" + key + "'");
    }
    return *it;
}

std::vector<std::string> StringArray(const json& array, const std::string& where) {
    std::vector<std::string> values;
    for (std::size_t i = 0; i < array.size(); ++i) {
        if (!array[i].is_string()) {
            Reject(where + "[" + std::to_string(i) + "] must be a string");
        }
        values.push_back(array[i].get<std::string>());
    }
    return values;
}

/** @brief Checks one asset path; a `content:` reference must be in the store. */
void CheckAssetPath(const json& path, const std::string& where,
                    const AssetLookup& has_asset) {
    if (!path.is_string()) Reject(where + " must be a string");
    const std::string text = path.get<std::string>();
    const std::string prefix = kContentAssetPrefix;
    if (!text.starts_with(prefix)) return;
    const std::string sha256 = text.substr(prefix.size());
    if (!IsSha256Hex(sha256)) {
        Reject(where + " '" + text + "' is not content:<64 hex>");
    }
    if (!has_asset(sha256)) {
        Reject(where + " references missing asset " + sha256);
    }
}

void CheckAssets(const json& catalogue, const AssetLookup& has_asset) {
    const json& items = RequireArray(catalogue, "items", "catalogue");
    for (std::size_t i = 0; i < items.size(); ++i) {
        const std::string where = "items[" + std::to_string(i) + "].asset";
        if (!items[i].is_object() || !items[i].contains("asset")
            || !items[i]["asset"].is_object()) {
            continue;  // the catalogue parser reports the shape error
        }
        const json& asset = items[i]["asset"];
        if (asset.contains("path")) {
            CheckAssetPath(asset["path"], where + ".path", has_asset);
        }
        if (asset.contains("masks") && asset["masks"].is_array()) {
            for (std::size_t m = 0; m < asset["masks"].size(); ++m) {
                CheckAssetPath(asset["masks"][m],
                               where + ".masks[" + std::to_string(m) + "]",
                               has_asset);
            }
        }
        if (asset.contains("faces") && asset["faces"].is_object()) {
            for (const auto& [face, path] : asset["faces"].items()) {
                CheckAssetPath(path, where + ".faces." + face, has_asset);
            }
        }
    }
}

/** @brief Checks `curation` rows and returns the hero ids. */
std::vector<std::string> CheckCuration(const json& catalogue) {
    const json& curation = RequireObject(catalogue, "curation", "catalogue");
    std::unordered_set<std::string> item_ids;
    for (const json& item : RequireArray(catalogue, "items", "catalogue")) {
        if (item.is_object() && item.contains("id") && item["id"].is_string()) {
            item_ids.insert(item["id"].get<std::string>());
        }
    }
    const json& rows = RequireArray(curation, "rows", "curation");
    for (std::size_t r = 0; r < rows.size(); ++r) {
        const std::string where = "curation.rows[" + std::to_string(r) + "]";
        if (!rows[r].is_object()) Reject(where + " must be an object");
        const json& item_id_list = RequireArray(rows[r], "itemIds", where);
        for (const std::string& id : StringArray(item_id_list, where + ".itemIds")) {
            if (!item_ids.contains(id)) {
                Reject(where + " id '" + id + "' is not an item");
            }
        }
    }
    return StringArray(RequireArray(curation, "hero", "curation"), "curation.hero");
}

}  // namespace

bool IsSha256Hex(const std::string& sha256) {
    if (sha256.size() != 64) return false;
    for (const char c : sha256) {
        const bool digit = c >= '0' && c <= '9';
        const bool lower = c >= 'a' && c <= 'f';
        if (!digit && !lower) return false;
    }
    return true;
}

ValidatedBundle ValidateBundle(const json& bundle, const AssetLookup& has_asset) {
    if (!bundle.is_object()) Reject("must be an object");
    const auto version = bundle.find("content_version");
    if (version == bundle.end() || !version->is_number_integer()
        || version->get<std::int64_t>() < 1) {
        Reject("'content_version' must be a positive integer");
    }
    const json& catalogue_doc = RequireObject(bundle, "catalogue", "bundle");
    const json& rules_doc = RequireObject(bundle, "rules", "bundle");

    try {
        ValidatedBundle result;
        result.content_version = version->get<std::int64_t>();
        result.rules = avatar::RuleCatalogue::Parse(rules_doc);

        CheckAssets(catalogue_doc, has_asset);
        const std::vector<std::string> hero = CheckCuration(catalogue_doc);

        std::unordered_set<std::string> rule_set_ids;
        for (const avatar::RuleSet& rule : result.rules.All()) {
            rule_set_ids.insert(rule.id);
        }
        json adapted = catalogue_doc;
        adapted["featured"] = hero;
        result.catalogue = avatar::Catalogue::Parse(adapted, rule_set_ids);
        return result;
    } catch (const nlohmann::json::exception& error) {
        Reject(std::string("malformed document: ") + error.what());
    }
}

json ReadJsonFile(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input.is_open()) Reject("cannot open '" + path.string() + "'");
    const json node = json::parse(input, nullptr, false);
    if (node.is_discarded() || !node.is_object()) {
        Reject("'" + path.string() + "' is not a JSON object");
    }
    return node;
}

json BuildBundleFromDirectory(const std::string& directory,
                              std::int64_t content_version) {
    namespace fs = std::filesystem;
    json catalogue = avatar::Catalogue::MergeDirectory(directory);
    json curation = json{{"hero", json::array()}, {"rows", json::array()}};
    const fs::path featured = fs::path(directory) / "featured.json";
    if (fs::exists(featured)) {
        const json node = ReadJsonFile(featured);
        if (node.contains("hero")) curation["hero"] = node["hero"];
        if (node.contains("rows")) curation["rows"] = node["rows"];
    }
    catalogue.erase("featured");
    catalogue["curation"] = std::move(curation);

    json rules = json{{"official", json::array()}, {"items", json::array()}};
    std::vector<fs::path> files;
    for (const auto& entry : fs::directory_iterator(fs::path(directory) / "rules")) {
        if (entry.is_regular_file() && entry.path().extension() == ".json") {
            files.push_back(entry.path());
        }
    }
    std::sort(files.begin(), files.end());
    for (const fs::path& file : files) {
        json node = ReadJsonFile(file);
        if (file.filename() == "official.json") {
            rules["official"] = node.value("mods", json::array());
        } else {
            rules["items"].push_back(std::move(node));
        }
    }
    return json{{"content_version", content_version},
                {"catalogue", std::move(catalogue)},
                {"rules", std::move(rules)}};
}

}  // namespace uni::content
