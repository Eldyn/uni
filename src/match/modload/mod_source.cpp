#include "match/modload/mod_source.hpp"

#include <workshop/bundle.hpp>
#include <workshop/object_store.hpp>

#include <common/env.hpp>
#include <logger.hpp>
#include <match/modload/mod_loader.hpp>
#include <match/modload/semantic_validator.hpp>

#include <nlohmann/json.hpp>

#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <set>
#include <system_error>
#include <utility>

/**
 * @file mod_source.cpp
 * @brief Content-addressed staging, symlink assembly and the tier 3 cache.
 */

namespace match::modload {

namespace {

namespace fs = std::filesystem;
using json = nlohmann::json;

constexpr std::string_view kScratchPrefix = "uni-workshop-";
constexpr std::string_view kStageMetaDir = ".stage-meta";

std::atomic<std::uint64_t> g_meta_reads{0};
std::atomic<std::uint64_t> g_directory_walks{0};

bool IsSha256Hex(std::string_view value) {
    if (value.size() != 64) return false;
    for (char c : value) {
        const bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
        if (!ok) return false;
    }
    return true;
}

bool IsSafeVersion(std::string_view version) {
    if (version.empty() || version.size() > 32) return false;
    // INFO: a dot-only or dot-prefixed version is a path segment, not a
    //       version: it would escape or hide the staged folder.
    if (version.front() == '.') return false;
    for (char c : version) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                        (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
        if (!ok) return false;
    }
    return true;
}

bool ProcessAlive(std::int64_t pid) {
    if (pid <= 0) return false;
    return ::kill(static_cast<pid_t>(pid), 0) == 0 || errno == EPERM;
}

/** @brief A stable per-boot token, so a recycled pid is not mistaken for us. */
std::string BootId() {
    std::ifstream in("/proc/sys/kernel/random/boot_id");
    std::string token;
    if (!in) return "noboot";
    in >> token;
    std::erase(token, '-');
    if (token.empty()) return "noboot";
    return token.substr(0, std::min<std::size_t>(8, token.size()));
}

std::string ScratchDirName(const std::string& boot_id, std::int64_t pid) {
    return std::string(kScratchPrefix) + boot_id + "-" + std::to_string(pid);
}

std::string RegistryKey(const std::string& mod_id, const std::string& bundle_id,
                        const std::string& slot, const std::string& tier,
                        const std::string& hash) {
    std::string key;
    key.reserve(mod_id.size() + bundle_id.size() + slot.size() + tier.size()
                + hash.size() + 4);
    key += mod_id;
    key += '\x1f';
    key += bundle_id;
    key += '\x1f';
    key += slot;
    key += '\x1f';
    key += tier;
    key += '\x1f';
    key += hash;
    return key;
}

fs::path StageMetaPath(const fs::path& base, const std::string& local_id,
                       const std::string& version, const std::string& hash) {
    return base / std::string(kStageMetaDir) / local_id / version
        / (hash + ".json");
}

struct StageMeta {
    std::string mod_id;
    std::string version;
    std::string bundle_hash;
    std::optional<std::uintmax_t> bytes;
};

// INFO: a hand-edited meta file reaches the publish path on the uWS loop
//       thread, so a wrong-typed field is a missing field, never a throw.
std::optional<std::string> MetaText(const json& document, const char* key) {
    const auto field = document.find(key);
    if (field == document.end() || !field->is_string()) return std::nullopt;
    return field->get<std::string>();
}

// INFO: the size is recorded when the copy is staged, so the publish path
//       reads it instead of walking every file of every copy.
std::optional<std::uintmax_t> MetaBytes(const json& document) {
    const auto field = document.find("bytes");
    if (field == document.end() || !field->is_number_unsigned()) {
        return std::nullopt;
    }
    return field->get<std::uintmax_t>();
}

std::optional<StageMeta> ReadStageMeta(const fs::path& path) {
    g_meta_reads.fetch_add(1);
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    const json document = json::parse(in, nullptr, false);
    if (document.is_discarded() || !document.is_object()) return std::nullopt;
    const auto mod_id = MetaText(document, "mod_id");
    const auto version = MetaText(document, "version");
    const auto bundle_hash = MetaText(document, "bundle_hash");
    if (!mod_id || !version || !bundle_hash) return std::nullopt;
    if (mod_id->empty() || version->empty() || bundle_hash->empty()) {
        return std::nullopt;
    }
    return StageMeta{*mod_id, *version, *bundle_hash, MetaBytes(document)};
}

std::uintmax_t DirectoryBytes(const fs::path& root) {
    g_directory_walks.fetch_add(1);
    std::error_code error;
    std::uintmax_t total = 0;
    std::string failure;
    for (fs::recursive_directory_iterator it(root, error), end; it != end;
         it.increment(error)) {
        if (error) {
            failure = error.message();
            break;
        }
        // INFO: a broken entry is skipped whole; a size of `uintmax_t(-1)` or
        //       a partial walk would distort the cap check.
        if (!it->is_regular_file(error)) {
            if (error && failure.empty()) failure = error.message();
            error.clear();
            continue;
        }
        const std::uintmax_t bytes = it->file_size(error);
        if (error) {
            if (failure.empty()) failure = error.message();
            error.clear();
            continue;
        }
        total += bytes;
    }
    if (!failure.empty()) {
        Logger::Warn("[ModSource] cannot measure ", root.string(), ": ",
                     failure);
    }
    return total;
}

}  // namespace

std::size_t StageCapBytesFromMb(std::int64_t megabytes) {
    if (megabytes <= 0) {
        Logger::Warn("[ModSource] stage budget off: UNI_WORKSHOP_STAGE_MB=",
                     megabytes);
        return 0;
    }
    if (megabytes > kMaxStageCapMb) {
        Logger::Warn("[ModSource] UNI_WORKSHOP_STAGE_MB=", megabytes,
                     " MB is above the ", kMaxStageCapMb, " MB ceiling");
        megabytes = kMaxStageCapMb;
    }
    return static_cast<std::size_t>(megabytes) * 1024 * 1024;
}

StageBudgetWork StageBudgetWorkForTests() {
    return StageBudgetWork{g_meta_reads.load(), g_directory_walks.load()};
}

void ResetStageBudgetWorkForTests() {
    g_meta_reads.store(0);
    g_directory_walks.store(0);
}

/** @brief Serializes staging and teardown of one content folder. */
struct ModSource::FileGate {
    std::mutex mutex;
};

/**
 * @struct ModSource::FolderToken
 * @brief One staged folder's lifetime, shared by every set that links it.
 *
 * Destruction runs under the folder's staging gate and only deletes when no
 * successor token was installed, so a re-stage never fights a release.
 */
struct ModSource::FolderToken {
    ModSource* owner = nullptr;
    std::string key;
    fs::path path;

    ~FolderToken() {
        if (owner == nullptr) return;
        const std::shared_ptr<FileGate> gate = owner->ModGateFor(key);
        std::lock_guard<std::mutex> serial(gate->mutex);
        {
            std::lock_guard<std::mutex> guard(owner->folder_mutex_);
            const auto found = owner->folders_.find(key);
            if (found != owner->folders_.end()) {
                const auto live = found->second.lock();
                if (live && live.get() != this) return;  // a successor owns it
                owner->folders_.erase(found);
            }
        }
        // INFO: a token only ever wraps a non-persistent copy, which never
        //       entered the running total, so its delete takes nothing off.
        std::error_code error;
        fs::remove_all(path, error);
    }
};

/** @brief One staged folder plus the token that keeps a private one alive. */
struct ModSource::StagedFolder {
    fs::path path;
    std::shared_ptr<void> token;
};

struct ModSource::RootCleanup {
    fs::path scan_root;
    std::vector<std::shared_ptr<void>> folders;

    ~RootCleanup() {
        std::error_code error;
        fs::remove_all(scan_root, error);
    }
};

std::string StageKey(const std::vector<ModCandidate>& candidates) {
    std::vector<std::string> keys;
    keys.reserve(candidates.size());
    for (const ModCandidate& candidate : candidates) {
        keys.push_back(candidate.id + '@' + candidate.SourceHash());
    }
    std::sort(keys.begin(), keys.end());
    keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
    std::string key;
    for (const std::string& part : keys) {
        if (!key.empty()) key += ';';
        key += part;
    }
    return key;
}

AssetRegistry& AssetRegistry::Instance() {
    static AssetRegistry registry;
    return registry;
}

void AssetRegistry::Add(const std::shared_ptr<const StagedSet>& set) {
    if (!set) return;
    std::lock_guard<std::mutex> guard(mutex_);
    if (entries_.size() > 4096) {
        std::erase_if(entries_, [](const auto& entry) {
            return std::ranges::none_of(entry.second, [](const Entry& live) {
                return !live.owner.expired();
            });
        });
    }
    for (const AssetEntry& entry : set->index.entries()) {
        Entry live;
        live.asset.path = entry.path;
        live.asset.content_type = entry.content_type;
        live.asset.hash = entry.hash;
        live.owner = set;
        auto& owners = entries_[RegistryKey(entry.mod_id, entry.bundle_id,
                                            entry.slot, ToString(entry.tier),
                                            entry.hash)];
        std::erase_if(owners, [](const Entry& existing) {
            return existing.owner.expired();
        });
        bool replaced = false;
        for (Entry& existing : owners) {
            if (existing.owner.lock() == set) {
                existing = std::move(live);
                replaced = true;
                break;
            }
        }
        if (!replaced) owners.push_back(std::move(live));
    }
}

std::optional<RegistryAsset> AssetRegistry::Resolve(
    const std::string& mod_id, const std::string& bundle_id,
    const std::string& slot, const std::string& tier,
    const std::string& hash) const {
    std::lock_guard<std::mutex> guard(mutex_);
    const auto found =
        entries_.find(RegistryKey(mod_id, bundle_id, slot, tier, hash));
    if (found == entries_.end()) return std::nullopt;
    // INFO: several live sets can hold the same tuple; the first live owner
    //       answers, and dead owners are pruned here.
    std::erase_if(found->second, [](const Entry& entry) {
        return entry.owner.expired();
    });
    if (found->second.empty()) {
        entries_.erase(found);
        return std::nullopt;
    }
    return found->second.front().asset;
}

std::size_t AssetRegistry::Size() const {
    std::lock_guard<std::mutex> guard(mutex_);
    std::size_t live = 0;
    for (const auto& [key, owners] : entries_) {
        (void)key;
        if (std::ranges::any_of(owners, [](const Entry& entry) {
                return !entry.owner.expired();
            })) {
            ++live;
        }
    }
    return live;
}

void AssetRegistry::Reset() {
    std::lock_guard<std::mutex> guard(mutex_);
    entries_.clear();
}

ModSource::ModSource(ModSourceConfig config,
                     workshop::WorkshopStore* registry,
                     workshop::WorkshopObjectStore* objects)
    : config_(std::move(config)), registry_(registry), objects_(objects) {
    if (config_.scratch_dir.empty()) {
        config_.scratch_dir = fs::temp_directory_path();
    }
    boot_id_ = BootId();
    scratch_root_ = config_.scratch_dir
        / ScratchDirName(boot_id_, static_cast<std::int64_t>(::getpid()));
    std::error_code error;
    fs::create_directories(scratch_root_, error);
    fs::permissions(scratch_root_, fs::perms::owner_all,
                    fs::perm_options::replace, error);
    Sweep();
}

ModSource::~ModSource() {
    std::error_code error;
    fs::remove_all(scratch_root_, error);
}

std::filesystem::path ModSource::ScratchRoot() { return scratch_root_; }

std::filesystem::path ModSource::StagedRoot() {
    std::lock_guard<std::mutex> guard(staged_root_mutex_);
    if (!staged_root_.empty()) return staged_root_;
    std::error_code error;
    const fs::path root = scratch_root_ / "staged";
    fs::create_directories(root, error);
    fs::permissions(root, fs::perms::owner_all, fs::perm_options::replace,
                    error);
    if (error) {
        Logger::Error("[ModSource] cannot create the ephemeral staging root");
        return {};
    }
    staged_root_ = root;
    return staged_root_;
}

std::shared_ptr<void> ModSource::FolderTokenFor(const fs::path& folder) {
    const std::string key = folder.string();
    std::lock_guard<std::mutex> guard(folder_mutex_);
    if (folders_.size() > 256) {
        std::erase_if(folders_, [](const auto& entry) {
            return entry.second.expired();
        });
    }
    if (auto alive = folders_[key].lock()) return alive;
    // INFO: the caller holds this folder's gate, so nothing can remove it
    //       between the staging check and this install.
    std::error_code error;
    if (!fs::is_directory(folder, error)) return nullptr;
    auto token = std::make_shared<FolderToken>();
    token->owner = this;
    token->key = key;
    token->path = folder;
    folders_[key] = token;
    return token;
}

std::shared_ptr<ModSource::FileGate> ModSource::ModGateFor(
    const std::string& key) {
    std::lock_guard<std::mutex> guard(mod_gate_mutex_);
    if (mod_gates_.size() > 256) {
        std::erase_if(mod_gates_, [](const auto& entry) {
            return entry.second.expired();
        });
    }
    if (auto alive = mod_gates_[key].lock()) return alive;
    auto gate = std::make_shared<FileGate>();
    mod_gates_[key] = gate;
    return gate;
}

std::vector<workshop::WorkshopMod> ModSource::RegistryView(
    const workshop::WorkshopViewer& viewer) {
    if (registry_ == nullptr) return {};
    const std::uint64_t before = generation_.load();
    // INFO: friends resolve by username, so the cache key carries both halves
    //       of the viewer, not only the id.
    const std::string key =
        std::to_string(viewer.user_id) + ':' + viewer.username;
    {
        std::lock_guard<std::mutex> guard(view_mutex_);
        const auto found = views_.find(key);
        if (found != views_.end() && found->second.generation == before) {
            return found->second.mods;
        }
    }
    // INFO: the usable set, not the browsable one: a locked item reaches its
    //       page but never a deck.
    std::vector<workshop::WorkshopMod> mods = registry_->ListUsable(viewer);
    // INFO: a write during the query bumps the generation, so the fresh rows
    //       must not be cached under the old (or the new) counter.
    if (generation_.load() != before) return mods;
    std::lock_guard<std::mutex> guard(view_mutex_);
    if (views_.size() > 64) views_.clear();
    views_[key] = CachedView{before, mods};
    return mods;
}

std::vector<ModCandidate> ModSource::OfficialCandidates() {
    std::lock_guard<std::mutex> guard(official_mutex_);
    if (official_scanned_) return official_;
    official_scanned_ = true;
    if (config_.official_root.empty()) return official_;
    const LoadResult loaded = ScanModsDirectory(config_.official_root.string());
    if (loaded.fatal()) {
        Logger::Error("[ModSource] official mods root is unreadable");
        return official_;
    }
    official_.reserve(loaded.mods.size());
    for (const LoadedMod& mod : loaded.mods) {
        if (!IsValidLocalId(mod.manifest.id)) continue;
        ModCandidate candidate;
        candidate.id = mod.manifest.id;
        candidate.local_id = mod.manifest.id;
        candidate.version = mod.manifest.version;
        candidate.origin = "official";
        candidate.folder_hash = mod.content_hash;
        candidate.folder = mod.path;
        candidate.name = mod.manifest.name;
        candidate.description = mod.manifest.description;
        candidate.persistent = true;
        candidate.dev_only = mod.manifest.dev_only;
        official_.push_back(std::move(candidate));
    }
    std::sort(official_.begin(), official_.end(),
              [](const ModCandidate& a, const ModCandidate& b) {
                  return a.id < b.id;
              });
    return official_;
}

std::vector<std::string> ModSource::OfficialIds() {
    std::vector<std::string> ids;
    for (const ModCandidate& candidate : OfficialCandidates()) {
        ids.push_back(candidate.id);
    }
    return ids;
}

std::optional<workshop::WorkshopViewer> ModSource::ViewerFor(
    const std::string& username) {
    if (registry_ == nullptr || username.empty()) return std::nullopt;
    return registry_->ViewerFor(username);
}

std::vector<ModCandidate> ModSource::List(
    const workshop::WorkshopViewer& viewer) {
    std::vector<ModCandidate> candidates = OfficialCandidates();
    std::vector<ModCandidate> workshop_mods;
    for (const workshop::WorkshopMod& mod : RegistryView(viewer)) {
        if (mod.origin != "workshop") continue;
        if (mod.mod_id.find(':') == std::string::npos) continue;
        const std::string local_id = LocalIdOf(mod.mod_id);
        if (local_id.empty()) continue;
        if (!IsSha256Hex(mod.bundle_hash)) continue;
        ModCandidate candidate;
        candidate.id = mod.mod_id;
        candidate.local_id = local_id;
        candidate.version = mod.version;
        candidate.origin = "workshop";
        candidate.bundle_hash = mod.bundle_hash;
        candidate.owner_user_id = mod.owner_user_id;
        candidate.updated_s = mod.updated_s;
        candidate.persistent =
            mod.visibility == "public" && mod.status == "published";
        workshop_mods.push_back(std::move(candidate));
    }
    std::sort(workshop_mods.begin(), workshop_mods.end(),
              [](const ModCandidate& a, const ModCandidate& b) {
                  return a.id < b.id;
              });
    candidates.insert(candidates.end(),
                      std::make_move_iterator(workshop_mods.begin()),
                      std::make_move_iterator(workshop_mods.end()));
    return candidates;
}

std::vector<ModCandidate> ModSource::UnionCandidates(
    const std::vector<workshop::WorkshopViewer>& viewers) {
    std::vector<workshop::WorkshopViewer> effective = viewers;
    if (effective.empty()) effective.emplace_back();
    std::vector<ModCandidate> union_list;
    std::set<std::string> seen;
    for (const workshop::WorkshopViewer& viewer : effective) {
        for (const ModCandidate& candidate : List(viewer)) {
            const std::string key = candidate.origin + '\x1f' + candidate.id
                + '\x1f' + candidate.SourceHash() + '\x1f'
                + std::to_string(candidate.owner_user_id);
            if (!seen.insert(key).second) continue;
            union_list.push_back(candidate);
        }
    }
    std::sort(union_list.begin(), union_list.end(),
              [](const ModCandidate& a, const ModCandidate& b) {
                  if (a.local_id != b.local_id) return a.local_id < b.local_id;
                  if (a.id != b.id) return a.id < b.id;
                  return a.SourceHash() < b.SourceHash();
              });
    return union_list;
}

namespace {

/** @brief True when `candidate` wins the one-local-id conflict over `current`. */
bool PreferCandidate(const ModCandidate& candidate,
                     const ModCandidate& current, int host_user_id) {
    // INFO: an official id is not up for auction: a Workshop mod reusing it
    //       must never shadow the shipped content.
    const bool candidate_official = candidate.origin == "official";
    const bool current_official = current.origin == "official";
    if (candidate_official != current_official) return candidate_official;
    if (candidate.origin != current.origin) return candidate.origin < current.origin;
    const bool candidate_is_host =
        host_user_id != 0 && candidate.owner_user_id == host_user_id;
    const bool current_is_host =
        host_user_id != 0 && current.owner_user_id == host_user_id;
    if (candidate_is_host != current_is_host) return candidate_is_host;
    if (candidate.updated_s != current.updated_s) {
        return candidate.updated_s > current.updated_s;
    }
    if (candidate.owner_user_id != current.owner_user_id) {
        return candidate.owner_user_id < current.owner_user_id;
    }
    if (candidate.id != current.id) return candidate.id < current.id;
    return candidate.SourceHash() < current.SourceHash();
}

}  // namespace

ModSelection ModSource::SelectUnion(
    const std::vector<workshop::WorkshopViewer>& viewers,
    const std::string& host_username,
    const std::vector<std::string>& required_ids, bool official_only) {
    const std::vector<ModCandidate> candidates = UnionCandidates(viewers);
    int host_user_id = 0;
    if (const auto host = ViewerFor(host_username)) {
        host_user_id = host->user_id;
    }

    auto eligible = [official_only](const ModCandidate& candidate) {
        return !official_only || candidate.origin == "official";
    };

    std::vector<std::string> ids = required_ids;
    if (ids.empty()) {
        std::set<std::string> local_ids;
        for (const ModCandidate& candidate : candidates) {
            if (!eligible(candidate)) continue;
            if (local_ids.insert(candidate.local_id).second) {
                ids.push_back(candidate.local_id);
            }
        }
    }
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());

    ModSelection selection;
    std::set<std::string> used_local;
    for (const std::string& id : ids) {
        const ModCandidate* best = nullptr;
        bool conflict = false;
        for (const ModCandidate& candidate : candidates) {
            if (!eligible(candidate)) continue;
            if (candidate.id != id && candidate.local_id != id) continue;
            if (best == nullptr) {
                best = &candidate;
                continue;
            }
            if (best->local_id != candidate.local_id) continue;
            conflict = true;
            if (PreferCandidate(candidate, *best, host_user_id)) {
                best = &candidate;
            }
        }
        if (best == nullptr) {
            selection.missing.push_back(id);
            continue;
        }
        // INFO: even an explicitly named bundle id may not shadow shipped
        //       content: the official candidate owns its local id.
        if (best->origin != "official") {
            for (const ModCandidate& candidate : candidates) {
                if (candidate.origin != "official") continue;
                if (candidate.local_id != best->local_id) continue;
                best = &candidate;
                conflict = true;
                break;
            }
        }
        if (!used_local.insert(best->local_id).second) continue;
        if (conflict) {
            Logger::Warn("[ModSource] version conflict for '", best->local_id,
                         "': staging ", best->id, "@", best->version);
        }
        selection.candidates.push_back(*best);
    }
    return selection;
}

std::vector<ModCatalogEntry> ModSource::Catalog(
    const std::vector<workshop::WorkshopViewer>& viewers) {
    // INFO: the picker needs ids and names only. Building it from candidates
    //       keeps private plaintext off the list path entirely.
    const std::vector<ModCandidate> candidates = UnionCandidates(viewers);
    std::vector<const ModCandidate*> chosen;
    for (const ModCandidate& candidate : candidates) {
        const ModCandidate* best = nullptr;
        for (const ModCandidate* existing : chosen) {
            if (existing->local_id != candidate.local_id) continue;
            best = existing;
            break;
        }
        if (best == nullptr) {
            chosen.push_back(&candidate);
            continue;
        }
        // INFO: the picker shows the same winner the stage would take.
        if (PreferCandidate(candidate, *best, 0)) {
            for (const ModCandidate*& entry : chosen) {
                if (entry == best) entry = &candidate;
            }
        }
    }
    std::vector<ModCatalogEntry> entries;
    entries.reserve(chosen.size());
    for (const ModCandidate* candidate : chosen) {
        ModCatalogEntry entry;
        entry.id = candidate->id;
        entry.local_id = candidate->local_id;
        entry.version = candidate->version;
        entry.origin = candidate->origin;
        entry.dev_only = candidate->dev_only;
        entry.name = candidate->name.empty() ? candidate->local_id
                                             : candidate->name;
        entry.description = candidate->description;
        entries.push_back(std::move(entry));
    }
    std::sort(entries.begin(), entries.end(),
              [](const ModCatalogEntry& a, const ModCatalogEntry& b) {
                  return a.local_id < b.local_id;
              });
    return entries;
}

Result<ModSource::StagedFolder> ModSource::StageWorkshopMod(
    const ModCandidate& candidate) {
    if (!IsSha256Hex(candidate.bundle_hash)) {
        return std::unexpected(Error::BadRequest("bundle hash is invalid"));
    }
    if (!IsSafeVersion(candidate.version)) {
        return std::unexpected(Error::BadRequest("version is invalid"));
    }
    const fs::path base = candidate.persistent ? config_.stage_dir
                                               : StagedRoot();
    if (base.empty()) {
        return std::unexpected(
            Error::Internal("no staging root is configured"));
    }
    const fs::path target = base / candidate.local_id / candidate.version
        / candidate.bundle_hash;

    // INFO: two sets with different stage keys can name the same mod; one
    //       gate per content folder means only one of them decrypts and
    //       extracts it. The token is installed under the same gate, so a
    //       release can never race a re-stage. The gate key is the folder path,
    //       which is exactly the key the token's destructor uses.
    const std::string gate_key = target.string();
    const std::shared_ptr<FileGate> gate = ModGateFor(gate_key);
    std::lock_guard<std::mutex> serial(gate->mutex);

    auto take_token = [&]() -> std::shared_ptr<void> {
        if (candidate.persistent) return nullptr;
        std::shared_ptr<void> token = FolderTokenFor(target);
        if (!token) {
            return nullptr;
        }
        return token;
    };

    std::error_code fs_error;
    if (fs::is_directory(target, fs_error)) {
        // INFO: a copy already on disk keeps the size its meta recorded; only
        //       a copy staged before the meta carried one is walked here.
        const auto known = ReadStageMeta(
            StageMetaPath(base, candidate.local_id, candidate.version,
                          candidate.bundle_hash));
        const std::uintmax_t recorded =
            known && known->bytes ? *known->bytes : 0;
        const std::uintmax_t bytes =
            recorded > 0 ? recorded : DirectoryBytes(target);
        if (!WriteStageMeta(candidate, base, bytes)) {
            Logger::Warn("[ModSource] cannot write stage metadata for '",
                         candidate.id, "'");
        } else if (candidate.persistent) {
            // INFO: a copy the total does not know joins it once; a known copy
            //       only moves when its recorded size changed. A size the boot
            //       sweep walked for the same immutable folder is no delta.
            CommitStaged(target, candidate.id, candidate.version,
                         candidate.bundle_hash, bytes);
        }
        StagedFolder staged{target, take_token()};
        if (!candidate.persistent && !staged.token) {
            return std::unexpected(
                Error::Internal("private folder vanished while staging"));
        }
        return staged;
    }
    if (objects_ == nullptr) {
        return std::unexpected(
            Error::Internal("the workshop object store is not configured"));
    }
    auto body = objects_->Fetch(candidate.id, candidate.owner_user_id,
                                candidate.version, candidate.bundle_hash);
    decrypts_.fetch_add(1);
    if (!body) return std::unexpected(body.error());
    auto bundle = workshop::ParseBundle(*body);
    if (!bundle) return std::unexpected(bundle.error());
    if (bundle->mod_id != candidate.id || bundle->version != candidate.version) {
        return std::unexpected(
            Error::Internal("bundle identity does not match the registry row"));
    }
    const fs::path parent = target.parent_path();
    fs::create_directories(parent, fs_error);
    if (fs_error) {
        return std::unexpected(
            Error::Internal("cannot create the staging directory"));
    }
    static std::atomic<std::uint64_t> temp_counter{0};
    const fs::path temporary = parent
        / ("." + candidate.bundle_hash + ".tmp."
           + std::to_string(::getpid()) + "."
           + std::to_string(temp_counter.fetch_add(1)));
    fs::remove_all(temporary, fs_error);
    // INFO: the slow extract runs outside any lock. The dot-named temp folder
    //       keeps `parent` non-empty and the sweep skips it.
    auto extracted = workshop::ExtractBundle(*bundle, temporary);
    if (!extracted) {
        fs::remove_all(temporary, fs_error);
        return std::unexpected(extracted.error());
    }
    fs::rename(temporary, target, fs_error);
    const bool published = !fs_error;
    if (fs_error) {
        fs::remove_all(temporary, fs_error);
        // INFO: a writer that lost the race may have published the folder.
        if (!fs::is_directory(target, fs_error)) {
            return std::unexpected(
                Error::Internal("cannot publish the staged folder"));
        }
    }
    const std::uintmax_t bytes = DirectoryBytes(target);
    if (!WriteStageMeta(candidate, base, bytes)) {
        Logger::Warn("[ModSource] cannot write stage metadata for '",
                     candidate.id, "'");
    } else if (candidate.persistent && published) {
        // INFO: only the writer whose rename created the folder owns the
        //       delta; the loser of a race leaves the total to its winner.
        CommitStaged(target, candidate.id, candidate.version,
                     candidate.bundle_hash, bytes);
    }
    stages_.fetch_add(1);
    StagedFolder staged{target, take_token()};
    if (!candidate.persistent && !staged.token) {
        return std::unexpected(
            Error::Internal("private folder vanished while staged"));
    }
    return staged;
}

bool ModSource::WriteStageMeta(const ModCandidate& candidate,
                               const std::filesystem::path& base,
                               std::uintmax_t bytes) {
    const fs::path meta = StageMetaPath(base, candidate.local_id,
                                        candidate.version,
                                        candidate.bundle_hash);
    std::error_code error;
    fs::create_directories(meta.parent_path(), error);
    if (error) return false;
    std::ofstream out(meta, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out << json{{"mod_id", candidate.id},
                {"version", candidate.version},
                {"bundle_hash", candidate.bundle_hash},
                {"bytes", bytes}}
               .dump();
    out.close();
    return static_cast<bool>(out);
}

Result<StagedSet> ModSource::Stage(
    const std::vector<ModCandidate>& candidates) {
    StagedSet set;
    set.candidates = candidates;
    bool all_persistent = true;
    std::vector<std::pair<std::string, fs::path>> folders;
    std::vector<std::shared_ptr<void>> folder_tokens;
    std::set<std::string> used_local;

    for (const ModCandidate& candidate : candidates) {
        if (!IsValidLocalId(candidate.local_id)) {
            Logger::Warn("[ModSource] skipping mod '", candidate.id,
                         "': unsafe local id");
            continue;
        }
        if (!used_local.insert(candidate.local_id).second) {
            Logger::Warn("[ModSource] skipping mod '", candidate.id,
                         "': local id already staged");
            continue;
        }
        fs::path folder;
        if (candidate.origin == "official") {
            std::error_code error;
            if (candidate.folder.empty()
                || !fs::is_directory(candidate.folder, error)) {
                Logger::Warn("[ModSource] official folder is missing for '",
                             candidate.id, "'");
                continue;
            }
            folder = candidate.folder;
        } else {
            auto staged = StageWorkshopMod(candidate);
            if (!staged) {
                Logger::Warn("[ModSource] cannot stage '", candidate.id,
                             "': ", staged.error().message);
                continue;
            }
            folder = staged->path;
            if (staged->token) {
                folder_tokens.push_back(std::move(staged->token));
            }
        }
        folders.emplace_back(candidate.local_id, folder);
        all_persistent = all_persistent && candidate.persistent;
    }

    const fs::path scan_root = scratch_root_ / "sets"
        / ShortContentHash(StageKey(candidates));
    std::error_code error;
    fs::remove_all(scan_root, error);
    fs::create_directories(scan_root, error);
    if (error) {
        return std::unexpected(Error::Internal("cannot create the scan root"));
    }
    for (const auto& [local_id, folder] : folders) {
        // INFO: a staged folder may be relative to the server cwd, while a
        //       symlink target resolves against the link's own directory.
        fs::create_directory_symlink(fs::absolute(folder), scan_root / local_id,
                                     error);
        if (error) {
            Logger::Warn("[ModSource] cannot link '", local_id, "'");
        }
    }

    set.root = scan_root;
    set.stage_root =
        folder_tokens.empty() ? config_.stage_dir : StagedRoot();
    set.persistent = all_persistent;
    set.loaded = ScanModsDirectory(scan_root.string());
    scans_.fetch_add(1);
    if (!set.loaded.fatal()) {
        const SemanticValidator validator(
            Env::Get("UNI_SCHEMA_DIR", "contract/schemas"));
        ValidateLoadedMods(set.loaded, validator);
    }
    set.index = AssetIndex::Build(set.loaded);
    auto cleanup = std::make_shared<RootCleanup>();
    cleanup->scan_root = scan_root;
    cleanup->folders = std::move(folder_tokens);
    set.lifetime = cleanup;
    return set;
}

ModSourceStats ModSource::SnapshotStats() const {
    ModSourceStats stats;
    stats.stages = stages_.load();
    stats.scans = scans_.load();
    stats.decrypts = decrypts_.load();
    return stats;
}

void ModSource::SweepScratch() {
    std::error_code error;
    if (!fs::is_directory(config_.scratch_dir, error)) return;
    const std::int64_t self = static_cast<std::int64_t>(::getpid());
    const auto now = fs::file_time_type::clock::now();

    auto remove_root = [](const fs::path& path, const std::string& why) {
        Logger::Info("[ModSource] removing stale scratch root ",
                     path.filename().string(), " (", why, ")");
        std::error_code ignored;
        fs::remove_all(path, ignored);
    };
    auto parse_pid = [](std::string_view text) -> std::int64_t {
        if (text.empty()) return 0;
        std::size_t used = 0;
        std::int64_t value = 0;
        try {
            value = std::stoll(std::string(text), &used);
        } catch (...) {
            return 0;
        }
        if (used != text.size() || value <= 0) return 0;
        return value;
    };

    for (fs::directory_iterator it(config_.scratch_dir, error), end; it != end;
         it.increment(error)) {
        if (error) break;
        if (!it->is_directory(error)) continue;
        const std::string name = it->path().filename().string();
        if (!name.starts_with(kScratchPrefix)) continue;
        const std::string_view suffix(name.data() + kScratchPrefix.size(),
                                      name.size() - kScratchPrefix.size());
        const std::size_t dash = suffix.find('-');
        const std::string_view boot =
            dash == std::string_view::npos ? std::string_view()
                                           : suffix.substr(0, dash);
        const std::string_view pid_text =
            dash == std::string_view::npos ? suffix : suffix.substr(dash + 1);
        const std::int64_t pid = parse_pid(pid_text);
        if (pid == 0) {
            // INFO: a name this build cannot parse is only old residue; age
            //       is the only signal left.
            const auto written = fs::last_write_time(it->path(), error);
            if (!error && now - written > std::chrono::hours(24 * 7)) {
                remove_root(it->path(), "unparseable and old");
            }
            continue;
        }
        if (!boot.empty() && boot != boot_id_) {
            // INFO: a different boot id means the pid cannot be the same
            //       process, however the pid table looks now.
            remove_root(it->path(), "previous boot");
            continue;
        }
        if (pid == self) continue;
        if (ProcessAlive(pid)) continue;
        remove_root(it->path(), "dead process");
    }
}

void ModSource::SweepPersistent() {
    std::vector<StagedCopy> kept = WalkPersistent();
    std::uintmax_t total = 0;
    for (const StagedCopy& copy : kept) total += copy.bytes;
    // INFO: the boot sweep is the one full walk. It cleans the folder first,
    //       then fills the running total, so every later measure and publish
    //       reads a figure instead of the files.
    Reset();
    for (const StagedCopy& copy : kept) CommitBootCopy(copy.path, copy.bytes);
    // INFO: a current copy is what a lobby would stage next; the cap is a
    //       soft limit and never evicts it, because deleting it only forces an
    //       immediate re-decrypt. A cap of 0 means no budget, so nothing is
    //       over it. Only one process may own this stage dir.
    if (config_.stage_cap_bytes > 0 && total > config_.stage_cap_bytes) {
        Logger::Warn("[ModSource] persistent stage holds ", total,
                     " bytes over the soft cap; every copy is current");
    }
}

std::vector<ModSource::StagedCopy> ModSource::WalkPersistent() {
    std::vector<StagedCopy> kept;
    std::error_code error;
    if (config_.stage_dir.empty() || registry_ == nullptr) return kept;
    if (!fs::is_directory(config_.stage_dir, error)) return kept;

    for (fs::directory_iterator local_it(config_.stage_dir, error), local_end;
         local_it != local_end; local_it.increment(error)) {
        if (error) break;
        if (!local_it->is_directory(error)) continue;
        const std::string local_id = local_it->path().filename().string();
        if (local_id.starts_with('.')) continue;
        for (fs::directory_iterator version_it(local_it->path(), error),
                 version_end;
             version_it != version_end; version_it.increment(error)) {
            if (error) break;
            if (!version_it->is_directory(error)) continue;
            const std::string version =
                version_it->path().filename().string();
            for (fs::directory_iterator hash_it(version_it->path(), error),
                     hash_end;
                 hash_it != hash_end; hash_it.increment(error)) {
                if (error) break;
                if (!hash_it->is_directory(error)) continue;
                const std::string hash = hash_it->path().filename().string();
                // INFO: a dot-named folder is a staging writer's temp. The
                //       boot sweep runs before serving, so no writer holds it
                //       and a leftover is removed.
                if (hash.starts_with('.')) {
                    std::error_code removed;
                    fs::remove_all(hash_it->path(), removed);
                    if (removed) {
                        Logger::Warn("[ModSource] cannot remove temp ",
                                     hash_it->path().string());
                    }
                    continue;
                }
                const auto meta = ReadStageMeta(
                    StageMetaPath(config_.stage_dir, local_id, version, hash));
                // INFO: only a row that says "absent" makes the copy an
                //       orphan; a failed read keeps it, so a transient
                //       database error cannot delete a live copy.
                const bool current = meta.has_value()
                    && registry_->PersistentBundle(
                           meta->mod_id, meta->version, meta->bundle_hash)
                        != workshop::BundleState::kAbsent;
                if (!current) {
                    std::error_code removed;
                    fs::remove_all(hash_it->path(), removed);
                    if (removed) {
                        Logger::Warn("[ModSource] cannot remove orphan ",
                                     hash_it->path().string());
                    }
                    continue;
                }
                StagedCopy copy;
                copy.path = hash_it->path();
                copy.bytes =
                    meta->bytes ? *meta->bytes : DirectoryBytes(copy.path);
                kept.push_back(std::move(copy));
            }
            std::error_code ignored;
            fs::remove(version_it->path(), ignored);
        }
        std::error_code ignored;
        fs::remove(local_it->path(), ignored);
    }
    return kept;
}

std::uintmax_t ModSource::CurrentBytes() const {
    std::lock_guard<std::mutex> guard(bytes_mutex_);
    return persistent_bytes_;
}

void ModSource::Reset() {
    std::lock_guard<std::mutex> guard(bytes_mutex_);
    persistent_bytes_ = 0;
    copy_bytes_.clear();
}

void ModSource::ApplyLocked(const std::filesystem::path& copy,
                            std::uintmax_t bytes) {
    const auto found = copy_bytes_.find(copy.string());
    if (found == copy_bytes_.end()) {
        persistent_bytes_ += bytes;
    } else if (bytes >= found->second) {
        persistent_bytes_ += bytes - found->second;
    } else {
        // INFO: the map keeps the total at or above every entry it holds, so
        //       this drop cannot wrap; a mismatch still stops at zero.
        const std::uintmax_t drop = found->second - bytes;
        persistent_bytes_ = drop > persistent_bytes_
            ? 0
            : persistent_bytes_ - drop;
    }
    copy_bytes_[copy.string()] = bytes;
}

void ModSource::CommitBootCopy(const std::filesystem::path& copy,
                               std::uintmax_t bytes) {
    std::lock_guard<std::mutex> guard(bytes_mutex_);
    ApplyLocked(copy, bytes);
}

bool ModSource::CommitStaged(const std::filesystem::path& copy,
                             const std::string& mod_id,
                             const std::string& version,
                             const std::string& bundle_hash,
                             std::uintmax_t bytes) {
    std::lock_guard<std::mutex> guard(bytes_mutex_);
    // INFO: a stale view can offer a copy the row no longer names; the check
    //       shares Retire's lock, so a stage that lost the race leaves no
    //       ghost behind. A failed read counts the copy: an undercount is the
    //       safe direction, and the next boot reconciles from the filesystem.
    if (registry_ != nullptr
        && registry_->PersistentBundle(mod_id, version, bundle_hash)
            == workshop::BundleState::kAbsent) {
        return false;
    }
    ApplyLocked(copy, bytes);
    return true;
}

std::string ModSource::LocalIdOf(std::string_view mod_id) {
    const std::size_t colon = mod_id.find(':');
    if (colon == std::string_view::npos) return std::string(mod_id);
    return std::string(mod_id.substr(colon + 1));
}

std::uintmax_t ModSource::StagedCopyBytes(std::string_view local_id,
                                          std::string_view version,
                                          std::string_view hash) {
    const std::string local(local_id);
    const std::string named(version);
    const std::string content(hash);
    if (!IsValidLocalId(local) || !IsSafeVersion(named)
        || !IsSha256Hex(content)) {
        return 0;
    }
    const fs::path copy = config_.stage_dir / local / named / content;
    {
        std::lock_guard<std::mutex> guard(bytes_mutex_);
        const auto found = copy_bytes_.find(copy.string());
        if (found != copy_bytes_.end()) return found->second;
    }
    return 0;
}

void ModSource::Reclaim(std::string_view local_id, std::string_view version,
                        std::string_view hash) {
    const std::string local(local_id);
    const std::string named(version);
    const std::string content(hash);
    if (config_.stage_dir.empty() || !IsValidLocalId(local)
        || !IsSafeVersion(named) || !IsSha256Hex(content)) {
        return;
    }
    const fs::path copy = config_.stage_dir / local / named / content;
    std::error_code error;
    if (!fs::is_directory(copy, error)) return;
    const auto meta =
        ReadStageMeta(StageMetaPath(config_.stage_dir, local, named, content));
    if (!meta) return;
    // INFO: a copy staged before the meta carried a size is walked, exactly as
    //       the boot sweep measures it, so a revive rejoins at the same figure.
    const std::uintmax_t bytes =
        meta->bytes ? *meta->bytes : DirectoryBytes(copy);
    CommitStaged(copy, meta->mod_id, meta->version, meta->bundle_hash, bytes);
}

void ModSource::Retire(std::string_view local_id, std::string_view version,
                       std::string_view hash) {
    const std::string local(local_id);
    const std::string named(version);
    const std::string content(hash);
    if (config_.stage_dir.empty() || !IsValidLocalId(local)
        || !IsSafeVersion(named) || !IsSha256Hex(content)) {
        return;
    }
    const std::string key =
        (config_.stage_dir / local / named / content).string();
    std::lock_guard<std::mutex> guard(bytes_mutex_);
    const auto found = copy_bytes_.find(key);
    if (found == copy_bytes_.end()) return;
    persistent_bytes_ = found->second > persistent_bytes_
        ? 0
        : persistent_bytes_ - found->second;
    copy_bytes_.erase(found);
}

void ModSource::Sweep() {
    SweepScratch();
    SweepPersistent();
}

ModCache::ModCache(std::shared_ptr<ModSource> source)
    : source_(std::move(source)) {}

std::shared_ptr<ModCache::Gate> ModCache::GateFor(const std::string& key) {
    std::lock_guard<std::mutex> guard(mutex_);
    if (gates_.size() > 128) {
        std::erase_if(gates_,
                      [](const auto& entry) { return entry.second.expired(); });
    }
    if (auto alive = gates_[key].lock()) return alive;
    auto gate = std::make_shared<Gate>();
    gates_[key] = gate;
    return gate;
}

Result<StagingLease> ModCache::AcquireSelected(
    const std::vector<ModCandidate>& chosen) {
    const std::string key = StageKey(chosen);

    // INFO: the gate is the single flight; the cache is only read under it, so
    //       two lobbies that open together decrypt and scan one time.
    const std::shared_ptr<Gate> gate = GateFor(key);
    std::lock_guard<std::mutex> serial(gate->mutex);
    {
        std::lock_guard<std::mutex> guard(mutex_);
        std::erase_if(sets_,
                      [](const auto& entry) { return entry.second.expired(); });
        const auto found = sets_.find(key);
        if (found != sets_.end()) {
            if (auto alive = found->second.lock()) return alive;
        }
    }
    auto staged = source_->Stage(chosen);
    if (!staged) return std::unexpected(staged.error());
    auto lease = std::make_shared<const StagedSet>(std::move(*staged));
    AssetRegistry::Instance().Add(lease);
    {
        std::lock_guard<std::mutex> guard(mutex_);
        sets_[key] = lease;
    }
    return lease;
}

Result<StagingLease> ModCache::Acquire(
    const workshop::WorkshopViewer& viewer,
    const std::vector<std::string>& required_ids) {
    return AcquireUnion({viewer}, viewer.username, required_ids);
}

Result<StagingLease> ModCache::AcquireForUsername(
    const std::string& username, const std::vector<std::string>& required_ids) {
    workshop::WorkshopViewer viewer;
    if (const auto resolved = source_->ViewerFor(username)) viewer = *resolved;
    return AcquireUnion({viewer}, username, required_ids);
}

Result<StagingLease> ModCache::AcquireUnion(
    const std::vector<workshop::WorkshopViewer>& viewers,
    const std::string& host_username,
    const std::vector<std::string>& required_ids, bool official_only) {
    ModSelection selection =
        source_->SelectUnion(viewers, host_username, required_ids,
                             official_only);
    if (!selection.missing.empty()) {
        // INFO: an id no member may use is a caller error, not an empty set:
        //       the empty set would hide the rejection from the lobby.
        std::string message = "mod not available: ";
        for (std::size_t i = 0; i < selection.missing.size(); ++i) {
            if (i != 0) message += ", ";
            message += selection.missing[i];
        }
        return std::unexpected(Error::InvalidInput(message));
    }
    return AcquireSelected(selection.candidates);
}

}  // namespace match::modload
