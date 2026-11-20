#include "match/modload/asset_index.hpp"

#include "common/crypto_hash.hpp"
#include "match/modload/sound_definition_keys.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace fs = std::filesystem;

/**
 * @file asset_index.cpp
 * @brief AssetIndex build + resolve.
 */

namespace match::modload {

namespace {

bool ReadBytes(const std::string& path, std::string& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) return false;
    out.assign(std::istreambuf_iterator<char>(in),
               std::istreambuf_iterator<char>());
    return true;
}

}  // namespace

constexpr std::size_t kShortHashLength = 16;

std::string FullContentHash(const std::string& bytes) {
    return Sha256Hex(bytes);
}

std::string ShortContentHash(const std::string& bytes) {
    return FullContentHash(bytes).substr(0, kShortHashLength);
}

std::string AssetContentType(const std::string& path) {
    std::string ext = fs::path(path).extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    if (ext == ".png") return "image/png";
    if (ext == ".webp") return "image/webp";
    if (ext == ".jpg") return "image/jpeg";
    if (ext == ".gif") return "image/gif";
    if (ext == ".glb") return "model/gltf-binary";
    if (ext == ".gltf") return "model/gltf+json";
    if (ext == ".frag") return "text/plain";
    if (ext == ".json") return "application/json";
    if (ext == ".m4a") return std::string(sound_keys::kMimeAac);
    if (ext == ".ogg") return std::string(sound_keys::kMimeOpus);
    return std::string();
}

AssetIndex AssetIndex::Build(const LoadResult& loaded) {
    return BuildFromMods(loaded.mods);
}

AssetIndex AssetIndex::BuildFromMods(const std::vector<LoadedMod>& mods) {
    AssetIndex index;
    for (const LoadedMod& mod : mods) {
        // INFO: a texts file is the slot of its locale in the bundle
        //       `texts`, in the lowest tier. Files over the limit never get
        //       here: the mod is rejected, or the hash is empty.
        for (const TextsFileDef& texts : mod.texts) {
            if (texts.hash.size() < kShortHashLength) continue;
            AssetEntry entry;
            entry.mod_id = mod.manifest.id;
            entry.bundle_id = std::string(kTextsBundleId);
            entry.slot = texts.locale;
            entry.tier = AssetTier::kLow;
            entry.hash = texts.hash.substr(0, kShortHashLength);
            entry.full_hash = texts.hash;
            entry.content_type = AssetContentType(texts.path);
            entry.path = texts.path;
            entry.size = texts.size;
            index.entries_.push_back(std::move(entry));
        }
        for (const AssetBundleDef& bundle : mod.assets) {
            for (const AssetSlot& slot : bundle.slots) {
                for (const AssetVariant& variant : slot.variants) {
                    if (!variant.file.has_value()) continue;
                    std::error_code ec;
                    const fs::path path = fs::weakly_canonical(
                        fs::path(bundle.folder) / *variant.file, ec);
                    if (ec) continue;
                    std::string bytes;
                    if (!ReadBytes(path.string(), bytes)) continue;
                    AssetEntry entry;
                    entry.mod_id = mod.manifest.id;
                    entry.bundle_id = bundle.id;
                    entry.slot = slot.name;
                    entry.tier = variant.tier;
                    entry.full_hash = FullContentHash(bytes);
                    entry.hash = entry.full_hash.substr(0, kShortHashLength);
                    entry.content_type = AssetContentType(path.string());
                    entry.path = path.string();
                    entry.size = bytes.size();
                    index.entries_.push_back(std::move(entry));
                }
            }
            // A cue take is a servable file variant under slot `sound`, tier
            // `low`, with the cue id and codec kept for the defs listing.
            for (const SoundCueDef& cue : bundle.sounds) {
                for (const SoundTakeDef& take : cue.takes) {
                    std::error_code ec;
                    const fs::path path = fs::weakly_canonical(
                        fs::path(bundle.folder) / take.path, ec);
                    if (ec) continue;
                    std::string bytes;
                    if (!ReadBytes(path.string(), bytes)) continue;
                    AssetEntry entry;
                    entry.mod_id = mod.manifest.id;
                    entry.bundle_id = bundle.id;
                    entry.slot = "sound";
                    entry.tier = AssetTier::kLow;
                    entry.full_hash = FullContentHash(bytes);
                    entry.hash = entry.full_hash.substr(0, kShortHashLength);
                    entry.sound_cue = cue.id;
                    entry.codec = take.codec;
                    entry.duration_ms = take.duration_ms;
                    entry.content_type = AssetContentType(path.string());
                    entry.path = path.string();
                    entry.size = bytes.size();
                    index.entries_.push_back(std::move(entry));
                }
            }
        }
    }
    return index;
}

const AssetEntry* AssetIndex::Resolve(const std::string& mod_id,
                                      const std::string& bundle_id,
                                      const std::string& slot,
                                      const std::string& tier,
                                      const std::string& hash) const {
    for (const AssetEntry& entry : entries_) {
        if (entry.mod_id == mod_id && entry.bundle_id == bundle_id
            && entry.slot == slot && ToString(entry.tier) == tier
            && entry.hash == hash) {
            return &entry;
        }
    }
    return nullptr;
}

const AssetEntry* AssetIndex::Find(const std::string& mod_id,
                                   const std::string& bundle_id,
                                   const std::string& slot,
                                   AssetTier tier) const {
    for (const AssetEntry& entry : entries_) {
        if (entry.mod_id == mod_id && entry.bundle_id == bundle_id
            && entry.slot == slot && entry.tier == tier) {
            return &entry;
        }
    }
    return nullptr;
}

std::vector<const AssetEntry*> AssetIndex::Variants(
    const std::string& mod_id,
    const std::string& bundle_id,
    const std::string& slot) const {
    std::vector<const AssetEntry*> out;
    for (const AssetEntry& entry : entries_) {
        if (entry.mod_id == mod_id && entry.bundle_id == bundle_id
            && entry.slot == slot) {
            out.push_back(&entry);
        }
    }
    std::stable_sort(out.begin(), out.end(),
                     [](const AssetEntry* a, const AssetEntry* b) {
                         return static_cast<int>(a->tier)
                             < static_cast<int>(b->tier);
                     });
    return out;
}

std::string AssetIndex::Url(const std::string& mod_id,
                            const std::string& bundle_id,
                            const std::string& slot,
                            AssetTier tier,
                            const std::string& hash) {
    return "/assets/" + mod_id + "/" + bundle_id + "/" + slot + "/"
        + ToString(tier) + "/" + hash;
}

}  // namespace match::modload
