#include "workshop/identity.hpp"

#include <logger.hpp>

#include <nlohmann/json.hpp>

#include <string>

namespace workshop {
namespace {

constexpr unsigned char kContinuationMask = 0xC0;
constexpr unsigned char kContinuationTag = 0x80;

/** @brief The first `max_chars` code points, never cutting a UTF-8 sequence. */
std::string TruncateChars(std::string_view text, std::size_t max_chars) {
    std::size_t chars = 0;
    std::size_t end = 0;
    while (end < text.size()) {
        const bool starts_char =
            (static_cast<unsigned char>(text[end]) & kContinuationMask) != kContinuationTag;
        if (starts_char && chars == max_chars) break;
        if (starts_char) ++chars;
        ++end;
    }
    return std::string(text.substr(0, end));
}

std::size_t CharCount(std::string_view text) {
    std::size_t chars = 0;
    for (char byte : text) {
        if ((static_cast<unsigned char>(byte) & kContinuationMask) != kContinuationTag) {
            ++chars;
        }
    }
    return chars;
}

std::string Trimmed(std::string_view text) {
    const std::size_t first = text.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos) return {};
    const std::size_t last = text.find_last_not_of(" \t\r\n");
    return std::string(text.substr(first, last - first + 1));
}

}  // namespace

WorkshopIdentity IdentityFromBundle(const Bundle& bundle, const BundleArt& art) {
    WorkshopIdentity identity = FallbackIdentity(bundle.mod_id);
    identity.capsule_hash = art.capsule_hash;
    identity.gallery_hashes = art.gallery_hashes;
    identity.needs_identity = true;

    for (const BundleFile& file : bundle.files) {
        if (file.path != "mod.json") continue;
        const nlohmann::json manifest = nlohmann::json::parse(file.bytes, nullptr, false);
        if (!manifest.is_object()) break;
        const auto mod_it = manifest.find("mod");
        if (mod_it == manifest.end() || !mod_it->is_object()) break;
        const nlohmann::json& mod = *mod_it;
        const auto text_of = [&mod](const char* key) {
            const auto it = mod.find(key);
            return it != mod.end() && it->is_string() ? it->get<std::string>()
                                                       : std::string();
        };
        const std::string name = TruncateChars(Trimmed(text_of("name")), kMaxNameChars);
        if (CharCount(name) >= kMinNameChars) identity.name = name;
        const std::string description = Trimmed(text_of("description"));
        identity.summary = TruncateChars(description, kMaxSummaryChars);
        identity.description_md = TruncateChars(description, kMaxDescriptionChars);
        identity.credits = TruncateChars(Trimmed(text_of("author")), kMaxCreditsChars);
        break;
    }
    const bool named = identity.name != bundle.mod_id;
    identity.needs_identity = !named || identity.capsule_hash.empty();
    return identity;
}

WorkshopIdentity FallbackIdentity(std::string_view mod_id) {
    WorkshopIdentity identity;
    identity.name = std::string(mod_id);
    identity.description_md = kNoDescription;
    identity.needs_identity = true;
    return identity;
}

std::size_t BackfillIdentity(WorkshopStore& store,
                             const WorkshopObjectStore& objects) {
    std::size_t written = 0;
    for (const WorkshopMod& mod : store.ListPendingIdentity()) {
        WorkshopIdentity identity = FallbackIdentity(mod.mod_id);
        const auto body = objects.Fetch(mod.mod_id, mod.owner_user_id, mod.version,
                                        mod.bundle_hash);
        if (!body) {
            Logger::Warn("[Workshop] identity fallback for ", mod.mod_id,
                         ": bundle unreadable: ", body.error().message);
        } else if (const auto bundle = ParseBundle(*body); !bundle) {
            Logger::Warn("[Workshop] identity fallback for ", mod.mod_id,
                         ": bundle invalid: ", bundle.error().message);
        } else if (const auto art = ValidateBundleArt(*bundle); !art) {
            // INFO: an old bundle may carry bad art. Keep its manifest text and
            //       drop only the pictures, so the generated capsule shows.
            Logger::Warn("[Workshop] art ignored for ", mod.mod_id, ": ",
                         art.error().message);
            identity = IdentityFromBundle(*bundle, BundleArt{});
        } else {
            identity = IdentityFromBundle(*bundle, *art);
        }
        if (store.SetIdentityIfPending(mod.mod_id, identity)) ++written;
    }
    return written;
}

}  // namespace workshop
