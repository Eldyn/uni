#pragma once

#include <avatar/catalogue.hpp>
#include <avatar/rules.hpp>

#include <nlohmann/json_fwd.hpp>

#include <cstdint>
#include <functional>
#include <string>

/**
 * @file content_validate.hpp
 * @brief Full C++ validation of a live-content bundle
 *        `{ content_version, catalogue, rules }`.
 *
 * `catalogue` uses the client document shape (`curation` with `hero` and
 * `rows`), `rules` is `{ official, items }`. The check runs the same parsers
 * the server uses at boot, plus the cross-document rules: a hero id names an
 * item or a rule set, a row id names an item, and every `content:<sha256>`
 * asset reference exists in the content store.
 */

namespace uni::content {

/** @brief Asset reference prefix; the rest is a 64 character lowercase hex. */
inline constexpr const char* kContentAssetPrefix = "content:";

/** @brief True when `sha256` is exactly 64 lowercase hex characters. */
bool IsSha256Hex(const std::string& sha256);

/** @brief Answers whether the asset with this sha256 is in the store. */
using AssetLookup = std::function<bool(const std::string& sha256)>;

/** @brief A bundle that passed every check, in its parsed form. */
struct ValidatedBundle {
    std::int64_t content_version = 0;
    avatar::Catalogue catalogue;
    avatar::RuleCatalogue rules;
};

/**
 * @brief Validate `bundle`.
 * @throws std::runtime_error naming the first rule that fails.
 */
ValidatedBundle ValidateBundle(const nlohmann::json& bundle,
                               const AssetLookup& has_asset);

/**
 * @brief Assemble the bundle for the repo catalogue tree at `directory`
 *        (`avatar/catalogue`), stamped with `content_version`.
 * @throws std::runtime_error when the tree cannot be read or merged.
 */
nlohmann::json BuildBundleFromDirectory(const std::string& directory,
                                        std::int64_t content_version);

}  // namespace uni::content
