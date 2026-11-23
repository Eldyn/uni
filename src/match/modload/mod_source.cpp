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
};

std::optional<StageMeta> ReadStageMeta(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    const json document = json::parse(in, nullptr, false);
    if (document.is_discarded() || !document.is_object()) return std::nullopt;
    StageMeta meta;
    meta.mod_id = document.value("mod_id", std::string());
    meta.version = document.value("version", std::string());
    meta.bundle_hash = document.value("bundle_hash", std::string());
    if (meta.mod_id.empty() || meta.version.empty() || meta.bundle_hash.empty()) {
        return std::nullopt;
    }
    return meta;
}

std::uintmax_t DirectoryBytes(const fs::path& root) {
    std::error_code error;
    std::uintmax_t total = 0;
    for (fs::recursive_directory_iterator it(root, error), end; it != end;
         it.increment(error)) {
        if (error) break;
        if (!it->is_regular_file(error)) continue;
        total += it->file_size(error);
    }
    return total;
}

}  // namespace

struct ModSource::EphemeralRoot {
    fs::path path;

    ~EphemeralRoot() {
        std::error_code error;
        fs::remove_all(path, error);
    }
};

struct ModSource::RootCleanup {
    fs::path scan_root;
    std::shared_ptr<EphemeralRoot> ephemeral;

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
            return entry.second.owner.expired();
        });
    }
    for (const AssetEntry& entry : set->index.entries()) {
        Entry live;
        live.asset.path = entry.path;
        live.asset.content_type = entry.content_type;
        live.asset.hash = entry.hash;
        live.owner = set;
        entries_[RegistryKey(entry.mod_id, entry.bundle_id, entry.slot,
                             ToString(entry.tier), entry.hash)] =
            std::move(live);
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
    if (found->second.owner.expired()) {
        entries_.erase(found->first);
        return std::nullopt;
    }
    return found->second.asset;
}

std::size_t AssetRegistry::Size() const {
    std::lock_guard<std::mutex> guard(mutex_);
    return entries_.size();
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
    scratch_root_ = config_.scratch_dir
        / (std::string(kScratchPrefix) + std::to_string(::getpid()));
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

std::shared_ptr<ModSource::EphemeralRoot> ModSource::EnsureEphemeral() {
    std::lock_guard<std::mutex> guard(ephemeral_mutex_);
    if (auto alive = ephemeral_.lock()) return alive;
    auto root = std::make_shared<EphemeralRoot>();
    root->path = scratch_root_ / "staged";
    std::error_code error;
    fs::create_directories(root->path, error);
    fs::permissions(root->path, fs::perms::owner_all,
                    fs::perm_options::replace, error);
    if (error) {
        Logger::Error("[ModSource] cannot create the ephemeral staging root");
        return nullptr;
    }
    ephemeral_ = root;
    return root;
}

std::vector<workshop::WorkshopMod> ModSource::RegistryView(
    const workshop::WorkshopViewer& viewer) {
    if (registry_ == nullptr) return {};
    const std::uint64_t before = generation_.load();
    {
        std::lock_guard<std::mutex> guard(view_mutex_);
        const auto found = views_.find(viewer.user_id);
        if (found != views_.end() && found->second.generation == before) {
            return found->second.mods;
        }
    }
    std::vector<workshop::WorkshopMod> mods = registry_->ListFor(viewer);
    // INFO: a write during the query bumps the generation, so the fresh rows
    //       must not be cached under the old (or the new) counter.
    if (generation_.load() != before) return mods;
    std::lock_guard<std::mutex> guard(view_mutex_);
    if (views_.size() > 64) views_.clear();
    views_[viewer.user_id] = CachedView{before, mods};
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
        candidate.persistent = true;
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
        const std::size_t colon = mod.mod_id.find(':');
        if (colon == std::string::npos || colon + 1 >= mod.mod_id.size()) {
            continue;
        }
        if (!IsSha256Hex(mod.bundle_hash)) continue;
        ModCandidate candidate;
        candidate.id = mod.mod_id;
        candidate.local_id = mod.mod_id.substr(colon + 1);
        candidate.version = mod.version;
        candidate.origin = "workshop";
        candidate.bundle_hash = mod.bundle_hash;
        candidate.owner_user_id = mod.owner_user_id;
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

std::vector<ModCandidate> ModSource::Select(
    const workshop::WorkshopViewer& viewer,
    const std::vector<std::string>& required_ids) {
    const std::vector<ModCandidate> candidates = List(viewer);
    std::vector<ModCandidate> chosen;
    std::set<std::string> used_local;
    for (const std::string& id : required_ids) {
        for (const ModCandidate& candidate : candidates) {
            if (candidate.id != id && candidate.local_id != id) continue;
            if (!used_local.insert(candidate.local_id).second) break;
            chosen.push_back(candidate);
            break;
        }
    }
    return chosen;
}

std::filesystem::path ModSource::StageWorkshopMod(
    const ModCandidate& candidate, EphemeralRoot* ephemeral,
    std::string& error) {
    if (!IsSha256Hex(candidate.bundle_hash)) {
        error = "bundle hash is invalid";
        return {};
    }
    if (!IsSafeVersion(candidate.version)) {
        error = "version is invalid";
        return {};
    }
    const fs::path base = ephemeral != nullptr ? ephemeral->path
                                               : config_.stage_dir;
    if (base.empty()) {
        error = "no staging root is configured";
        return {};
    }
    const fs::path target = base / candidate.local_id / candidate.version
        / candidate.bundle_hash;
    std::error_code fs_error;
    if (fs::is_directory(target, fs_error)) return target;
    if (objects_ == nullptr) {
        error = "the workshop object store is not configured";
        return {};
    }
    auto body = objects_->Fetch(candidate.id, candidate.owner_user_id,
                                candidate.version, candidate.bundle_hash);
    decrypts_.fetch_add(1);
    if (!body) {
        error = body.error().message;
        return {};
    }
    auto bundle = workshop::ParseBundle(*body);
    if (!bundle) {
        error = bundle.error().message;
        return {};
    }
    if (bundle->mod_id != candidate.id || bundle->version != candidate.version) {
        error = "bundle identity does not match the registry row";
        return {};
    }
    const fs::path parent = target.parent_path();
    fs::create_directories(parent, fs_error);
    if (fs_error) {
        error = "cannot create the staging directory";
        return {};
    }
    const fs::path temporary = parent / ("." + candidate.bundle_hash + ".tmp");
    fs::remove_all(temporary, fs_error);
    auto extracted = workshop::ExtractBundle(*bundle, temporary);
    if (!extracted) {
        fs::remove_all(temporary, fs_error);
        error = extracted.error().message;
        return {};
    }
    fs::rename(temporary, target, fs_error);
    if (fs_error) {
        fs::remove_all(temporary, fs_error);
        error = "cannot publish the staged folder";
        return {};
    }
    WriteStageMeta(candidate, base);
    stages_.fetch_add(1);
    return target;
}

void ModSource::WriteStageMeta(const ModCandidate& candidate,
                               const std::filesystem::path& base) {
    const fs::path meta = StageMetaPath(base, candidate.local_id,
                                        candidate.version,
                                        candidate.bundle_hash);
    std::error_code error;
    fs::create_directories(meta.parent_path(), error);
    if (error) return;
    std::ofstream out(meta, std::ios::binary | std::ios::trunc);
    if (!out) return;
    out << json{{"mod_id", candidate.id},
                {"version", candidate.version},
                {"bundle_hash", candidate.bundle_hash}}
               .dump();
}

Result<StagedSet> ModSource::Stage(
    const std::vector<ModCandidate>& candidates) {
    StagedSet set;
    set.candidates = candidates;
    bool all_persistent = true;
    std::vector<std::pair<std::string, fs::path>> folders;
    std::set<std::string> used_local;
    std::shared_ptr<EphemeralRoot> ephemeral;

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
            if (!candidate.persistent) ephemeral = EnsureEphemeral();
            if (!candidate.persistent && ephemeral == nullptr) {
                Logger::Warn("[ModSource] no ephemeral root for '", candidate.id,
                             "'");
                continue;
            }
            std::string error;
            folder = StageWorkshopMod(
                candidate, candidate.persistent ? nullptr : ephemeral.get(),
                error);
            if (folder.empty()) {
                Logger::Warn("[ModSource] cannot stage '", candidate.id,
                             "': ", error);
                continue;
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
    set.stage_root = ephemeral != nullptr ? ephemeral->path : config_.stage_dir;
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
    cleanup->ephemeral = ephemeral;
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
    for (fs::directory_iterator it(config_.scratch_dir, error), end; it != end;
         it.increment(error)) {
        if (error) break;
        if (!it->is_directory(error)) continue;
        const std::string name = it->path().filename().string();
        if (!name.starts_with(kScratchPrefix)) continue;
        const std::int64_t pid = std::strtol(
            name.c_str() + kScratchPrefix.size(), nullptr, 10);
        if (pid <= 0 || pid == self) continue;
        if (ProcessAlive(pid)) continue;
        Logger::Info("[ModSource] removing stale scratch root ", name);
        fs::remove_all(it->path(), error);
    }
}

void ModSource::SweepPersistent() {
    std::error_code error;
    if (config_.stage_dir.empty() || registry_ == nullptr) return;
    if (!fs::is_directory(config_.stage_dir, error)) return;

    struct StagedCopy {
        fs::path path;
        fs::file_time_type written;
        std::uintmax_t bytes = 0;
    };
    std::vector<StagedCopy> kept;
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
                const auto meta = ReadStageMeta(
                    StageMetaPath(config_.stage_dir, local_id, version, hash));
                const bool current = meta.has_value()
                    && registry_->HasCurrentBundle(meta->mod_id, meta->version,
                                                   meta->bundle_hash);
                if (!current) {
                    fs::remove_all(hash_it->path(), error);
                    continue;
                }
                StagedCopy copy;
                copy.path = hash_it->path();
                copy.written = fs::last_write_time(copy.path, error);
                if (error) copy.written = fs::file_time_type::min();
                copy.bytes = DirectoryBytes(copy.path);
                kept.push_back(std::move(copy));
            }
            std::error_code ignored;
            fs::remove(version_it->path(), ignored);
        }
        std::error_code ignored;
        fs::remove(local_it->path(), ignored);
    }

    std::uintmax_t total = 0;
    for (const StagedCopy& copy : kept) total += copy.bytes;
    if (total <= config_.stage_cap_bytes) return;
    std::sort(kept.begin(), kept.end(),
              [](const StagedCopy& a, const StagedCopy& b) {
                  return a.written < b.written;
              });
    for (const StagedCopy& copy : kept) {
        if (total <= config_.stage_cap_bytes) break;
        Logger::Info("[ModSource] stage cap: dropping ", copy.path.string());
        std::error_code dropped;
        fs::remove_all(copy.path, dropped);
        // INFO: remove the now-empty <local>/<version> parents as well.
        fs::remove(copy.path.parent_path(), dropped);
        fs::remove(copy.path.parent_path().parent_path(), dropped);
        total -= copy.bytes;
    }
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

Result<StagingLease> ModCache::Acquire(
    const workshop::WorkshopViewer& viewer,
    const std::vector<std::string>& required_ids) {
    std::vector<std::string> ids = required_ids;
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    const std::vector<ModCandidate> chosen = source_->Select(viewer, ids);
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

Result<StagingLease> ModCache::AcquireForUsername(
    const std::string& username, const std::vector<std::string>& required_ids) {
    workshop::WorkshopViewer viewer;
    if (const auto resolved = source_->ViewerFor(username)) viewer = *resolved;
    return Acquire(viewer, required_ids);
}

}  // namespace match::modload
