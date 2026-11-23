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

private:
    std::filesystem::path root_;
    std::vector<std::uint8_t> key_;
};

}  // namespace workshop
