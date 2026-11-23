#include "workshop/bundle.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <set>
#include <system_error>

#include <nlohmann/json.hpp>

#include <common/base64.hpp>
#include <common/crypto_hash.hpp>

namespace workshop {
namespace {

using json = nlohmann::json;

bool IsIdChar(char c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
}

bool IsValidModId(std::string_view id) {
    const std::size_t colon = id.find(':');
    if (colon == std::string_view::npos || colon == 0 || colon + 1 >= id.size()) {
        return false;
    }
    if (id.find(':', colon + 1) != std::string_view::npos) return false;
    if (id.size() > 129) return false;
    for (char c : id) {
        if (c != ':' && !IsIdChar(c)) return false;
    }
    return true;
}

bool IsValidVersion(std::string_view version) {
    if (version.empty() || version.size() > 32) return false;
    // INFO: a dot-only or dot-prefixed version is a path segment, not a
    //       version, and would escape or hide the staged folder.
    if (version.front() == '.') return false;
    for (char c : version) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                        (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
        if (!ok) return false;
    }
    return true;
}

bool IsValidPath(std::string_view path) {
    if (path.empty() || path.size() > kMaxBundlePathBytes) return false;
    if (path.front() == '/' || path.front() == '\\') return false;
    if (path.find('\\') != std::string_view::npos) return false;
    if (path.find(':') != std::string_view::npos) return false;

    std::size_t segments = 0;
    std::size_t start = 0;
    while (start <= path.size()) {
        const std::size_t slash = path.find('/', start);
        const std::size_t end = slash == std::string_view::npos ? path.size() : slash;
        if (end == start || end - start > 128) return false;
        const std::string_view segment = path.substr(start, end - start);
        if (segment == "." || segment == "..") return false;
        for (char c : segment) {
            const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                            (c >= '0' && c <= '9') || c == '_' || c == '-' ||
                            c == '.' || c == '@';
            if (!ok) return false;
        }
        if (++segments > kMaxBundlePathSegments) return false;
        if (slash == std::string_view::npos) break;
        start = slash + 1;
    }
    return true;
}

bool IsInside(const std::filesystem::path& root, const std::filesystem::path& target) {
    const std::string rootText = root.string();
    const std::string targetText = target.string();
    if (targetText.size() <= rootText.size()) return false;
    if (targetText.compare(0, rootText.size(), rootText) != 0) return false;
    return targetText[rootText.size()] == std::filesystem::path::preferred_separator;
}

}  // namespace

std::string BundleHash(std::string_view body) {
    return Sha256Hex(body);
}

Result<Bundle> ParseBundle(std::string_view body) {
    if (body.empty() || body.size() > kMaxBundleBodyBytes) {
        return std::unexpected(Error::BadRequest("bundle body is empty or too large"));
    }
    const json document = json::parse(body, nullptr, false);
    if (document.is_discarded() || !document.is_object()) {
        return std::unexpected(Error::BadRequest("bundle is not a JSON object"));
    }
    if (document.value("format_version", std::string()) != "1.0.0") {
        return std::unexpected(Error::BadRequest("bundle format_version must be 1.0.0"));
    }
    const std::string mod_id = document.value("mod_id", std::string());
    const std::string version = document.value("version", std::string());
    if (!IsValidModId(mod_id)) {
        return std::unexpected(Error::BadRequest("bundle mod_id is not namespace:name"));
    }
    if (!IsValidVersion(version)) {
        return std::unexpected(Error::BadRequest("bundle version is invalid"));
    }
    const auto files_it = document.find("files");
    if (files_it == document.end() || !files_it->is_object()) {
        return std::unexpected(Error::BadRequest("bundle files must be an object"));
    }
    if (files_it->size() == 0 || files_it->size() > kMaxBundleFiles) {
        return std::unexpected(Error::BadRequest("bundle file count is out of range"));
    }

    std::set<std::string> seen;
    std::vector<BundleFile> files;
    std::size_t decoded_total = 0;
    for (const auto& [path, encoded] : files_it->items()) {
        if (!IsValidPath(path)) {
            return std::unexpected(Error::BadRequest("bundle path is unsafe: " + path));
        }
        if (!seen.insert(path).second) {
            return std::unexpected(Error::BadRequest("bundle path is duplicated: " + path));
        }
        if (!encoded.is_string()) {
            return std::unexpected(Error::BadRequest("bundle file is not base64 text: " + path));
        }
        std::vector<std::uint8_t> bytes;
        try {
            bytes = Base64::Decode(encoded.get<std::string>());
        } catch (const std::exception&) {
            return std::unexpected(Error::BadRequest("bundle file is not valid base64: " + path));
        }
        if (bytes.size() > kMaxBundleFileBytes) {
            return std::unexpected(Error::BadRequest("bundle file is too large: " + path));
        }
        decoded_total += bytes.size();
        if (decoded_total > kMaxBundleDecodedBytes) {
            return std::unexpected(Error::BadRequest("bundle decoded size is too large"));
        }
        files.push_back({path, std::string(bytes.begin(), bytes.end())});
    }

    const auto mod_json = std::find_if(files.begin(), files.end(), [](const BundleFile& file) {
        return file.path == "mod.json";
    });
    if (mod_json == files.end()) {
        return std::unexpected(Error::BadRequest("bundle has no mod.json"));
    }
    const json manifest = json::parse(mod_json->bytes, nullptr, false);
    if (manifest.is_discarded() || !manifest.is_object()) {
        return std::unexpected(Error::BadRequest("bundle mod.json is not valid JSON"));
    }
    const auto mod_it = manifest.find("mod");
    if (mod_it == manifest.end() || !mod_it->is_object()) {
        return std::unexpected(Error::BadRequest("bundle mod.json has no mod object"));
    }
    // INFO: the bundle id is `namespace:local`, but the manifest keeps the
    //       bare local id the mod loader requires. Compare the local part.
    const std::string identifier = mod_it->value("identifier", std::string());
    const std::string local_id = mod_id.substr(mod_id.find(':') + 1);
    if (identifier != local_id) {
        return std::unexpected(Error::BadRequest(
            "bundle mod.json identifier does not match the bundle local id"));
    }

    return Bundle{mod_id, version, std::move(files)};
}

VoidResult ExtractBundle(const Bundle& bundle, const std::filesystem::path& root) {
    std::error_code error;
    std::filesystem::create_directories(root, error);
    if (error) {
        return std::unexpected(Error::Internal("cannot create the staging root"));
    }
    std::filesystem::permissions(root, std::filesystem::perms::owner_all,
                                 std::filesystem::perm_options::replace, error);
    const std::filesystem::path canonical_root =
        std::filesystem::weakly_canonical(root, error);
    if (error) return std::unexpected(Error::Internal("cannot resolve the staging root"));

    for (const BundleFile& file : bundle.files) {
        const std::filesystem::path target =
            std::filesystem::weakly_canonical(root / file.path, error);
        if (error || !IsInside(canonical_root, target)) {
            return std::unexpected(Error::BadRequest("bundle path escapes the staging root"));
        }
        std::filesystem::create_directories(target.parent_path(), error);
        if (error) {
            return std::unexpected(Error::Internal("cannot create a bundle directory"));
        }
        std::ofstream out(target, std::ios::binary | std::ios::trunc);
        if (!out) {
            return std::unexpected(Error::Internal("cannot write a bundle file"));
        }
        out.write(file.bytes.data(), static_cast<std::streamsize>(file.bytes.size()));
        out.close();
        if (!out) {
            return std::unexpected(Error::Internal("cannot finish a bundle file"));
        }
        std::filesystem::permissions(target,
                                     std::filesystem::perms::owner_read |
                                         std::filesystem::perms::owner_write,
                                     std::filesystem::perm_options::replace, error);
    }
    return {};
}

}  // namespace workshop
