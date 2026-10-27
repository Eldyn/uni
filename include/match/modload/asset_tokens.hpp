#pragma once

#include <cstddef>
#include <set>
#include <string>

/**
 * @file asset_tokens.hpp
 * @brief The spellings a file asset variant answers to.
 *
 * An entity component references an asset slot with a token. The token may be
 * the variant's file path, its basename, or the basename without extension.
 * The semantic validator and the defs builder share this predicate so a URL is
 * published wherever validation passes.
 */

namespace match::modload {

/**
 * @brief Insert every spelling a file variant answers to.
 *
 * @param file Variant path relative to its bundle folder.
 * @param out  Set to insert the path, its basename and its stem into.
 */
inline void AddAssetFileSpellings(const std::string& file,
                                  std::set<std::string>& out) {
    out.insert(file);
    const std::size_t slash = file.find_last_of('/');
    const std::string base =
        slash == std::string::npos ? file : file.substr(slash + 1);
    out.insert(base);
    const std::size_t dot = base.find_last_of('.');
    if (dot != std::string::npos) out.insert(base.substr(0, dot));
}

/**
 * @brief True when `token` is one of the file variant's spellings.
 */
inline bool AssetFileMatchesToken(const std::string& file,
                                  const std::string& token) {
    std::set<std::string> spellings;
    AddAssetFileSpellings(file, spellings);
    return spellings.count(token) != 0;
}

}  // namespace match::modload
