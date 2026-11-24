#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include <result.hpp>

/**
 * @file bundle.hpp
 * @brief Workshop bundle format: one JSON document with base64 files.
 *
 * The document carries no archive parser and no symlinks. Every path is
 * validated before it reaches the filesystem, and every size is capped before
 * a byte is decoded.
 */

namespace workshop {

inline constexpr std::size_t kMaxBundleBodyBytes = 12 * 1024 * 1024;
inline constexpr std::size_t kMaxBundleDecodedBytes = 8 * 1024 * 1024;
inline constexpr std::size_t kMaxBundleFiles = 512;
inline constexpr std::size_t kMaxBundleFileBytes = 1024 * 1024;
inline constexpr std::size_t kMaxBundlePathBytes = 256;
inline constexpr std::size_t kMaxBundlePathSegments = 8;

struct BundleFile {
    std::string path;
    std::string bytes;
};

struct Bundle {
    std::string mod_id;
    std::string version;
    std::vector<BundleFile> files;
};

/** @brief Lowercase hex SHA-256 of the exact uploaded body. */
std::string BundleHash(std::string_view body);

/** @brief Parse and validate one bundle document. Fails closed. */
Result<Bundle> ParseBundle(std::string_view body);

/** @brief Write the bundle files under `root`. Rejects a path that escapes. */
VoidResult ExtractBundle(const Bundle& bundle,
                         const std::filesystem::path& root);

}  // namespace workshop
