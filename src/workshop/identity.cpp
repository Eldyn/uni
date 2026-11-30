#include "workshop/identity.hpp"

#include <logger.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <string>
#include <vector>

namespace workshop {
namespace {

constexpr unsigned char kContinuationMask = 0xC0;
constexpr unsigned char kContinuationTag = 0x80;

/** The first `max_chars` code points, never cutting a UTF-8 sequence. */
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

/** Lower-case ASCII only; other bytes pass, so a UTF-8 tag keeps its bytes. */
std::string Lowered(std::string text) {
    for (char& byte : text) {
        if (byte >= 'A' && byte <= 'Z') byte = static_cast<char>(byte - 'A' + 'a');
    }
    return text;
}

/** Tags a manifest names: trimmed, lowered, unique, at most `kMaxTags`. */
std::vector<std::string> TagsFromManifest(const nlohmann::json& mod) {
    std::vector<std::string> tags;
    const auto it = mod.find("tags");
    if (it == mod.end() || !it->is_array()) return tags;
    for (const nlohmann::json& entry : *it) {
        if (tags.size() == kMaxTags) break;
        if (!entry.is_string()) continue;
        const std::string tag = Lowered(Trimmed(entry.get<std::string>()));
        // INFO: an over-long tag is dropped, not cut: a cut tag would name
        //       something the author never wrote.
        if (tag.empty() || CharCount(tag) > kMaxTagChars) continue;
        if (std::find(tags.begin(), tags.end(), tag) != tags.end()) continue;
        tags.push_back(tag);
    }
    return tags;
}

}  // namespace

WorkshopIdentity IdentityFromBundle(const Bundle& bundle, const BundleArt& art) {
    WorkshopIdentity identity = FallbackIdentity(bundle.mod_id);
    identity.capsule_hash = art.capsule_hash;
    identity.gallery_hashes = art.gallery_hashes;

    bool manifest_named = false;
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
        if (CharCount(name) >= kMinNameChars) {
            identity.name = name;
            manifest_named = true;
        }
        const std::string description = Trimmed(text_of("description"));
        identity.summary = TruncateChars(description, kMaxSummaryChars);
        identity.description_md = TruncateChars(description, kMaxDescriptionChars);
        identity.credits = TruncateChars(Trimmed(text_of("author")), kMaxCreditsChars);
        identity.tags = TagsFromManifest(mod);
        break;
    }
    // INFO: a manifest name that happens to equal the id still counts as a
    //       name: only a missing or too-short manifest name needs the owner's
    //       attention.
    identity.needs_identity = !manifest_named || identity.capsule_hash.empty();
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
                             const WorkshopObjectStore& objects,
                             std::size_t max_rows) {
    std::size_t written = 0;
    // INFO: ask for one extra row, so the cap can report that more wait
    //       without a second query.
    const std::vector<WorkshopMod> pending =
        store.ListPendingIdentity(max_rows + 1);
    const bool capped = pending.size() > max_rows;
    for (std::size_t index = 0; index < pending.size() && index < max_rows;
         ++index) {
        const WorkshopMod& mod = pending[index];
        WorkshopIdentity identity = FallbackIdentity(mod.mod_id);
        const auto body = objects.Fetch(mod.mod_id, mod.owner_user_id, mod.version,
                                        mod.bundle_hash);
        if (!body) {
            const Error::Code code = body.error().code;
            // INFO: only a missing or malformed object identity is definitive.
            //       Any other read failure may pass, so the row stays pending
            //       and the next boot retries it.
            if (code != Error::Code::kNotFound && code != Error::Code::kBadRequest) {
                Logger::Warn("[Workshop] identity deferred for ", mod.mod_id,
                             ": bundle read failed: ", body.error().message);
                continue;
            }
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
    if (capped) {
        Logger::Warn("[Workshop] identity backfill reached ", max_rows,
                     " row(s); the rest wait for the next boot");
    }
    return written;
}

}  // namespace workshop
