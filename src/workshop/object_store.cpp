#include "workshop/object_store.hpp"

#include <atomic>
#include <fstream>
#include <system_error>

#include <nlohmann/json.hpp>

#include <common/crypto.hpp>
#include <workshop/bundle.hpp>

namespace workshop {
namespace {

using json = nlohmann::json;

bool IsSha256Hex(std::string_view value) {
    if (value.size() != 64) return false;
    for (char c : value) {
        const bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
        if (!ok) return false;
    }
    return true;
}

std::string StorageKey(std::string_view mod_id, std::int64_t owner_id,
                       std::string_view version, std::string_view hash) {
    // INFO: the version is part of the path because the AAD binds it. The same
    //       bytes under two versions are two objects, not one.
    return "workshop/" + std::string(mod_id) + "/" + std::to_string(owner_id) +
           "/" + std::string(version) + "/" + std::string(hash) +
           ".bundle.enc";
}

std::string Aad(std::string_view mod_id, std::int64_t owner_id,
                std::string_view version, std::string_view hash) {
    return std::string(mod_id) + "|" + std::to_string(owner_id) + "|" +
           std::string(version) + "|" + std::string(hash);
}

}  // namespace

WorkshopObjectStore::WorkshopObjectStore(std::filesystem::path root,
                                         std::vector<std::uint8_t> key)
    : root_(std::move(root)), key_(std::move(key)) {}

Result<StoredBundle> WorkshopObjectStore::Put(std::string_view mod_id,
                                               std::int64_t owner_id,
                                               std::string_view version,
                                               std::string_view body) {
    if (key_.size() != Crypto::kKeyBytes) {
        return std::unexpected(Error::Internal("workshop key is not 32 bytes"));
    }
    if (body.empty() || body.size() > kMaxBundleBodyBytes) {
        return std::unexpected(Error::BadRequest("bundle body is empty or too large"));
    }
    const std::string hash = BundleHash(body);
    if (!IsSha256Hex(hash)) {
        return std::unexpected(Error::Internal("bundle hash failed"));
    }
    const auto encrypted =
        Crypto::Encrypt(std::string(body), key_, Aad(mod_id, owner_id, version, hash));
    if (!encrypted) return std::unexpected(encrypted.error());

    const std::string storage_key = StorageKey(mod_id, owner_id, version, hash);
    const std::filesystem::path target = root_ / storage_key;
    std::error_code error;
    std::filesystem::create_directories(target.parent_path(), error);
    if (error) {
        return std::unexpected(Error::Internal("cannot create the workshop directory"));
    }
    std::filesystem::permissions(target.parent_path(), std::filesystem::perms::owner_all,
                                 std::filesystem::perm_options::replace, error);

    static std::atomic<std::uint64_t> counter{0};
    const std::filesystem::path temporary =
        target.string() + ".tmp" + std::to_string(++counter);
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        if (!out) {
            return std::unexpected(Error::Internal("cannot write the workshop object"));
        }
        const json blob = {{"nonce", encrypted->nonce_b64},
                           {"ciphertext", encrypted->ciphertext_b64}};
        const std::string text = blob.dump();
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        out.close();
        if (!out) {
            std::filesystem::remove(temporary, error);
            return std::unexpected(Error::Internal("cannot finish the workshop object"));
        }
    }
    std::filesystem::permissions(temporary,
                                 std::filesystem::perms::owner_read |
                                     std::filesystem::perms::owner_write,
                                 std::filesystem::perm_options::replace, error);
    std::filesystem::rename(temporary, target, error);
    if (error) {
        std::filesystem::remove(temporary, error);
        return std::unexpected(Error::Internal("cannot publish the workshop object"));
    }

    return StoredBundle{hash, body.size(), storage_key};
}

VoidResult WorkshopObjectStore::Remove(const std::string& storage_key) {
    if (!storage_key.starts_with("workshop/") ||
        storage_key.find("..") != std::string::npos) {
        return std::unexpected(Error::BadRequest("storage key is invalid"));
    }
    std::error_code error;
    std::filesystem::remove(root_ / storage_key, error);
    if (error) {
        return std::unexpected(Error::Internal("cannot remove the workshop object"));
    }
    return {};
}

VoidResult WorkshopObjectStore::RemoveModObjects(const std::string& mod_id,
                                                 std::int64_t owner_id) {
    if (mod_id.empty() || mod_id.find('/') != std::string::npos ||
        mod_id.find('\\') != std::string::npos ||
        mod_id.find("..") != std::string::npos || owner_id <= 0) {
        return std::unexpected(Error::BadRequest("mod id is invalid"));
    }
    const std::filesystem::path base =
        root_ / "workshop" / mod_id / std::to_string(owner_id);
    std::error_code error;
    std::filesystem::remove_all(base, error);
    if (error) {
        return std::unexpected(Error::Internal("cannot remove the workshop objects"));
    }
    return {};
}

VoidResult WorkshopObjectStore::RemoveStaleForVersion(
    const std::string& mod_id, std::int64_t owner_id, const std::string& version,
    const std::string& keep_hash) {
    if (mod_id.empty() || mod_id.find('/') != std::string::npos ||
        mod_id.find('\\') != std::string::npos ||
        mod_id.find("..") != std::string::npos || owner_id <= 0 ||
        version.empty() || version.find('/') != std::string::npos ||
        version.find("..") != std::string::npos || keep_hash.empty()) {
        return std::unexpected(Error::BadRequest("object identity is invalid"));
    }
    const std::filesystem::path directory =
        root_ / "workshop" / mod_id / std::to_string(owner_id) / version;
    std::error_code error;
    if (!std::filesystem::is_directory(directory, error)) return {};
    const std::string keep = keep_hash + ".bundle.enc";
    for (const auto& entry : std::filesystem::directory_iterator(directory, error)) {
        if (error) break;
        if (!entry.is_regular_file()) continue;
        if (entry.path().filename() == keep) continue;
        std::filesystem::remove(entry.path(), error);
        if (error) {
            return std::unexpected(
                Error::Internal("cannot remove a stale workshop object"));
        }
    }
    return {};
}

Result<std::string> WorkshopObjectStore::Fetch(
    const std::string& mod_id, std::int64_t owner_id, const std::string& version,
    const std::string& hash) const {
    if (!IsSha256Hex(hash)) {
        return std::unexpected(Error::BadRequest("bundle hash is invalid"));
    }
    const std::filesystem::path target =
        root_ / StorageKey(mod_id, owner_id, version, hash);
    std::ifstream in(target, std::ios::binary);
    if (!in) return std::unexpected(Error::NotFound("bundle object is missing"));

    const json blob = json::parse(in, nullptr, false);
    if (blob.is_discarded() || !blob.is_object()) {
        return std::unexpected(Error::Internal("bundle object is malformed"));
    }
    const std::string nonce = blob.value("nonce", std::string());
    const std::string ciphertext = blob.value("ciphertext", std::string());
    if (nonce.empty() || ciphertext.empty()) {
        return std::unexpected(Error::Internal("bundle object is incomplete"));
    }

    auto plaintext =
        Crypto::Decrypt(Crypto::EncryptedBlob{nonce, ciphertext}, key_,
                        Aad(mod_id, owner_id, version, hash));
    if (!plaintext) {
        return std::unexpected(Error::Unauthorised("bundle decryption failed"));
    }
    if (plaintext->size() > kMaxBundleBodyBytes || BundleHash(*plaintext) != hash) {
        return std::unexpected(Error::Unauthorised("bundle hash does not match"));
    }
    return plaintext;
}

}  // namespace workshop
