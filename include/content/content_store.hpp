#pragma once

#include <content/content_validate.hpp>

#include <nlohmann/json_fwd.hpp>

#include <cstdint>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

/**
 * @file content_store.hpp
 * @brief The on-disk store of published live content.
 *
 * Layout under the root (`UNI_CONTENT_DIR`):
 *   versions/<N>/bundle.json    the bundle exactly as validated
 *   versions/<N>/manifest.json  version, bundle sha256, size, time, assets
 *   assets/<sha256>.png         content-addressed art
 *   active, last_good, previous one version number each, replaced by
 *                              write-then-rename
 *
 * Every write is validated first, so a failure leaves the store unchanged.
 */

namespace uni::content {

/** @brief Largest bundle the store accepts, in bytes. */
inline constexpr std::size_t kMaxBundleBytes = 2 * 1024 * 1024;

/** @brief Largest asset the store accepts, in bytes. */
inline constexpr std::size_t kMaxAssetBytes = 4 * 1024 * 1024;

/** @brief One stored version and the pointers that name it. */
struct VersionInfo {
    std::int64_t version = 0;
    bool active = false;
    bool last_good = false;
};

class ContentStore {
  public:
    explicit ContentStore(std::filesystem::path root);

    /**
     * @brief Validate `bundle` and store it as the next version.
     *
     * The server assigns `content_version`; a client value that differs from
     * the next number is rejected.
     * @return the new version number.
     * @throws std::runtime_error when the bundle is invalid or too large.
     */
    std::int64_t Stage(nlohmann::json bundle);

    /**
     * @brief Point `active` at `version` after validating it again.
     * @throws std::runtime_error when the version is missing or invalid.
     */
    void Activate(std::int64_t version);

    /**
     * @brief Swap `active` back to the version that was active before.
     * @return the version that is active now.
     * @throws std::runtime_error when there is nothing to roll back to.
     */
    std::int64_t Rollback();

    /** @brief Every stored version, ascending. */
    std::vector<VersionInfo> List() const;

    std::optional<std::int64_t> Active() const;
    std::optional<std::int64_t> LastGood() const;

    /** @brief Record `version` as the last one that booted cleanly. */
    void MarkLastGood(std::int64_t version);

    /** @brief Read and fully validate one stored version. */
    ValidatedBundle LoadValidated(std::int64_t version) const;

    /** @brief The stored bundle text of `version`. */
    std::string ReadBundleText(std::int64_t version) const;

    /**
     * @brief Store a PNG under its sha256; storing it twice is a no-op.
     * @return the lowercase hex sha256.
     * @throws std::runtime_error on a non-PNG or an oversized body.
     */
    std::string PutAsset(const std::string& bytes);

    bool HasAsset(const std::string& sha256) const;

    /** @brief Path of the asset file; the sha256 must pass `IsSha256Hex`. */
    std::filesystem::path AssetPath(const std::string& sha256) const;

    const std::filesystem::path& root() const { return root_; }

  private:
    std::filesystem::path VersionDir(std::int64_t version) const;
    std::optional<std::int64_t> ReadPointer(const char* name) const;
    void WritePointer(const char* name, std::int64_t version);
    std::vector<std::int64_t> Versions() const;
    ValidatedBundle Validate(const nlohmann::json& bundle) const;

    std::filesystem::path root_;
    mutable std::mutex mutex_;
};

/**
 * @brief Dry-run a bundle file against the store at `store_root`.
 * @return an empty string when valid, else the failure message.
 */
std::string ValidateBundleFile(const std::filesystem::path& bundle_file,
                               const std::filesystem::path& store_root);

}  // namespace uni::content
