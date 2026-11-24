#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include <result.hpp>

/**
 * @file object_store.hpp
 * @brief Local encrypted object store for Workshop bundles.
 *
 * The object key is derived from the owner, mod id and plaintext hash. The
 * plaintext is AES-256-GCM encrypted with the caller's key; the AAD binds the
 * owner, mod id, version and hash. A missing or wrong key fails closed.
 */

namespace workshop {

struct StoredBundle {
    std::string hash;
    std::size_t bytes = 0;
    std::string storage_key;
};

class WorkshopObjectStore {
public:
    WorkshopObjectStore(std::filesystem::path root,
                        std::vector<std::uint8_t> key);

    /** @brief Encrypt and write `body`; returns its hash and storage key. */
    Result<StoredBundle> Put(std::string_view mod_id, std::int64_t owner_id,
                             std::string_view version, std::string_view body);

    /** @brief Read and decrypt a stored bundle, verifying its plaintext hash. */
    Result<std::string> Fetch(const std::string& mod_id, std::int64_t owner_id,
                              const std::string& version,
                              const std::string& hash) const;

    /** @brief Delete one stored object. A missing object is not an error. */
    VoidResult Remove(const std::string& storage_key);

    /**
     * @brief Delete every stored version of one mod (all versions, all hashes).
     *
     * Used when the owner deletes the mod: the registry rows go away, so the
     * encrypted objects must too, or the account keeps consuming disk it no
     * longer accounts for.
     */
    VoidResult RemoveModObjects(const std::string& mod_id, std::int64_t owner_id);

    /**
     * @brief Delete every object in one version directory except `keep_hash`.
     *
     * Re-uploading the same version with new bytes writes a new object (the
     * hash is in the path) and the old one keeps no registry row, so nothing
     * could ever reclaim it.
     */
    VoidResult RemoveStaleForVersion(const std::string& mod_id, std::int64_t owner_id,
                                     const std::string& version,
                                     const std::string& keep_hash);

private:
    std::filesystem::path root_;
    std::vector<std::uint8_t> key_;
};

}  // namespace workshop
