#pragma once

#include "match/modload/artifacts.hpp"
#include "match/modload/asset_index.hpp"

#include <workshop/workshop_store.hpp>

#include <result.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

/**
 * @file mod_source.hpp
 * @brief Server-side source seam: candidates, staging leases and asset routing.
 *
 * A lobby stages only the mods it enables. Official mods are linked into the
 * scan root; Workshop mods are decrypted, extracted once into a content
 * addressed folder and then linked. Two lobbies with the same content share
 * one staged set through a weak cache.
 */

namespace workshop {
class WorkshopObjectStore;
}  // namespace workshop

namespace match::modload {

/**
 * @struct ModCandidate
 * @brief One mod a source can stage.
 *
 * `id` is the registry id (bundle id for Workshop, manifest id for official),
 * `local_id` is the folder name the loader sees. `source_hash` is the identity
 * known before any scan: the bundle hash for Workshop, the boot-time folder
 * hash for official. It never uses the loader's content hash.
 */
struct ModCandidate {
    std::string id;
    std::string local_id;
    std::string version;
    std::string origin;        /**< official | workshop */
    std::string bundle_hash;   /**< Workshop plaintext hash, else empty. */
    std::string folder_hash;   /**< Official boot-time folder hash. */
    std::filesystem::path folder;  /**< Official source folder. */
    std::string name;          /**< Official manifest name, else empty. */
    std::string description;   /**< Official manifest description. */
    int owner_user_id = 0;     /**< Workshop owner, for the object path. */
    int updated_s = 0;         /**< Registry update time, for the ruling. */
    bool persistent = false;   /**< Official or public+published. */
    bool dev_only = false;     /**< Official manifest `development_only`. */

    /** @brief The identity the stage key uses for this mod. */
    std::string SourceHash() const {
        return bundle_hash.empty() ? folder_hash : bundle_hash;
    }
};

/** @brief Sorted `id@source_hash` list of one loadable set. */
std::string StageKey(const std::vector<ModCandidate>& candidates);

/**
 * @struct ModSelection
 * @brief The candidate chosen for each required id, plus the ids with none.
 */
struct ModSelection {
    std::vector<ModCandidate> candidates;
    std::vector<std::string> missing;
};

/**
 * @struct ModCatalogEntry
 * @brief One picker row, built without staging, scanning or hashing.
 *
 * The picker lists the local id the loader, deck and client use; the registry
 * id is kept beside it so a Workshop mod stays traceable to its owner.
 */
struct ModCatalogEntry {
    std::string id;
    std::string local_id;
    std::string version;
    std::string origin;  /**< official | workshop */
    bool dev_only = false;  /**< Loaded only in a development server. */
    std::string name;
    std::string description;
};

/**
 * @struct StagedSet
 * @brief One staged, scanned and indexed mod set.
 *
 * `root` is assembled from symlinks to immutable folders; `stage_root` is the
 * folder those folders live in. The `lifetime` pointer removes the scan root
 * and, for a non-public set, the ephemeral root when the last lease drops.
 */
struct StagedSet {
    std::filesystem::path root;
    std::filesystem::path stage_root;
    LoadResult loaded;
    AssetIndex index;
    bool persistent = false;
    std::vector<ModCandidate> candidates;
    std::shared_ptr<void> lifetime;
};

/** @brief Shared ownership of one staged set; the lease is the lifetime. */
using StagingLease = std::shared_ptr<const StagedSet>;

/** @brief One servable asset resolved through the registry. */
struct RegistryAsset {
    std::string path;
    std::string content_type;
    std::string hash;
};

/**
 * @class AssetRegistry
 * @brief Process-wide map from the asset route tuple to a live staged file.
 *
 * The asset route has no lobby id, so it cannot reach a lobby's index. Entries
 * hold a weak pointer to their set: an entry resolves only while the set is
 * alive, and a dead entry answers "not found". Nothing unregisters on release.
 * A tuple may be registered by several live sets; the first live owner wins.
 */
class AssetRegistry {
public:
    static AssetRegistry& Instance();

    /** @brief Register every entry of `set`, holding only a weak pointer. */
    void Add(const std::shared_ptr<const StagedSet>& set);

    /** @brief Resolve a route tuple, or nullopt when it is dead or unknown. */
    std::optional<RegistryAsset> Resolve(const std::string& mod_id,
                                         const std::string& bundle_id,
                                         const std::string& slot,
                                         const std::string& tier,
                                         const std::string& hash) const;

    /** @brief Number of tuples with at least one live owner. */
    std::size_t Size() const;
    /** @brief Drop every entry. Tests and shutdown only. */
    void Reset();

private:
    struct Entry {
        RegistryAsset asset;
        std::weak_ptr<const StagedSet> owner;
    };

    mutable std::mutex mutex_;
    mutable std::unordered_map<std::string, std::vector<Entry>> entries_;
};

/** @brief Counters a cache hit must not move. */
struct ModSourceStats {
    std::uint64_t stages = 0;
    std::uint64_t scans = 0;
    std::uint64_t decrypts = 0;
};

/** @brief Where a `ModSource` reads and writes. */
struct ModSourceConfig {
    std::filesystem::path official_root;  /**< Image-baked `mods/` root. */
    std::filesystem::path stage_dir;      /**< Persistent staged class. */
    std::filesystem::path scratch_dir;    /**< Parent of per-process scratch. */
    /** @brief Soft cap: current copies are counted and logged, never evicted. */
    std::size_t stage_cap_bytes = 512ULL * 1024ULL * 1024ULL;
};

/** @brief Highest stage budget `UNI_WORKSHOP_STAGE_MB` may ask for: 1 TiB. */
inline constexpr std::int64_t kMaxStageCapMb = 1024 * 1024;

/**
 * @brief Stage budget in bytes for a value expressed in MB.
 *
 * Zero or less turns the budget off and warns; anything above
 * `kMaxStageCapMb` is clamped to it and warns as well.
 */
std::size_t StageCapBytesFromMb(std::int64_t megabytes);

/** @brief Folder and meta work the stage budget path did; tests only. */
struct StageBudgetWork {
    std::uint64_t meta_reads = 0;       /**< Meta files opened. */
    std::uint64_t directory_walks = 0;  /**< Folders walked for a size. */
};

/** @brief The counters since the last reset. */
StageBudgetWork StageBudgetWorkForTests();

/** @brief Zero the counters. */
void ResetStageBudgetWorkForTests();

namespace test {
/** @brief Reaches the stage total's private deltas from the unit tests. */
struct StageTotalPeer;
}  // namespace test

/**
 * @class ModSource
 * @brief Lists candidates, stages a set and keeps the registry view cached.
 *
 * The registry view is rebuilt only when the generation changes, and official
 * mods are scanned once per process. `Sweep` runs at construction and removes
 * leftovers of dead processes plus staged folders no current row points to.
 *
 * `stage_dir` is owned by exactly one server process: the boot sweeper assumes
 * no other process is staging into it.
 */
class ModSource {
public:
    ModSource(ModSourceConfig config, workshop::WorkshopStore* registry,
              workshop::WorkshopObjectStore* objects);
    ~ModSource();

    ModSource(const ModSource&) = delete;
    ModSource& operator=(const ModSource&) = delete;

    /**
     * @brief Re-run the boot sweep; tests and diagnostics only.
     *
     * A boot sweep resets the running total from the filesystem, so a live
     * server runs it once, in the constructor, before any publish can read the
     * figure. This entry exists so a fixture can seed a folder and reconcile.
     */
    void RescanStageForTests();

    /** @brief Official plus Workshop candidates `viewer` may use. */
    std::vector<ModCandidate> List(const workshop::WorkshopViewer& viewer);

    /** @brief Distinct candidates any of `viewers` may use. */
    std::vector<ModCandidate> UnionCandidates(
        const std::vector<workshop::WorkshopViewer>& viewers);

    /**
     * @brief Picker rows for `viewers`, built from candidates only.
     *
     * No decrypt, no extract, no scan, no asset hash: a caller can list the
     * union on every request without touching plaintext.
     */
    std::vector<ModCatalogEntry> Catalog(
        const std::vector<workshop::WorkshopViewer>& viewers);

    /** @brief Every official candidate, scanned once per process. */
    std::vector<ModCandidate> OfficialCandidates();

    /** @brief Official manifest ids, sorted. */
    std::vector<std::string> OfficialIds();

    /** @brief Resolve a username to a viewer, or nullopt when unknown. */
    std::optional<workshop::WorkshopViewer> ViewerFor(const std::string& username);

    /**
     * @brief Choose one candidate per required id from the viewers' union.
     *
     * An empty `required_ids` means every local id the union exposes. An
     * official candidate always wins a local id collision; then the host's
     * candidate, then the newest `updated_s`, then the lowest owner id. With
     * `official_only`, Workshop candidates are ignored entirely. An id with no
     * candidate is reported in `missing`, never silently dropped.
     */
    ModSelection SelectUnion(
        const std::vector<workshop::WorkshopViewer>& viewers,
        const std::string& host_username,
        const std::vector<std::string>& required_ids,
        bool official_only = false);

    /**
     * @brief Stage, scan and index `candidates`.
     *
     * A candidate that fails to stage is dropped from the set; the scan never
     * sees it. The returned set owns its roots through `lifetime`.
     */
    Result<StagedSet> Stage(const std::vector<ModCandidate>& candidates);

    /** @brief Identity of the Workshop registry, bumped on every write. */
    std::uint64_t Generation() const { return generation_.load(); }
    void BumpGeneration() { generation_.fetch_add(1); }

    ModSourceStats SnapshotStats() const;

    /**
     * @brief Bytes held by the current persistent copies; deletes nothing.
     *
     * A copy no row names is an orphan and a lobby may still read it, so only
     * the boot sweep removes one. Orphans, dot-named temp folders, an extract
     * still running and a copy renamed in before its metadata is written are
     * not counted, so the figure is a soft ceiling.
     *
     * The answer is the running total: the boot sweep fills it and each stage
     * or retire moves it, so a publish never opens a meta file or walks a
     * folder.
     */
    std::uintmax_t CurrentBytes() const;

    /**
     * @brief The folder name of a registry id: `author:cards` becomes `cards`.
     *
     * An id without a namespace is its own folder name. The registry stores
     * namespaced ids, so the broker and the stager name the same folder.
     */
    static std::string LocalIdOf(std::string_view mod_id);

    /**
     * @brief Bytes the running total credits one staged copy with.
     *
     * Zero when the copy is absent or the total does not count it, which is
     * the same rule the publish path's own budget check uses. The answer comes
     * from the running total, so no file is opened and no folder is walked.
     */
    std::uintmax_t StagedCopyBytes(std::string_view local_id,
                                   std::string_view version,
                                   std::string_view hash);

    /**
     * @brief Drop a copy from the running total once no row names it.
     *
     * The publish, delete and unpublish paths call this after their database
     * commit and after the registry generation has moved, so a copy that
     * stopped being current leaves the total at once instead of waiting for
     * the next boot. A copy the total never counted, a temp folder or an
     * unknown path is ignored, and the folder stays on disk for any lobby
     * still reading it.
     */
    void Retire(std::string_view local_id, std::string_view version,
                std::string_view hash);

    /**
     * @brief Count a copy the registry names again after a revive.
     *
     * A rollback, a review back to published and a visibility back to public
     * all make a copy that was retired current again. Its folder survived on
     * disk, so the size its meta recorded is the figure to count. The call
     * costs one meta read, on a review path rather than a publish.
     */
    void Reclaim(std::string_view local_id, std::string_view version,
                 std::string_view hash);

private:
    friend struct test::StageTotalPeer;

    struct FolderToken;
    struct FileGate;
    struct RootCleanup;
    struct StagedFolder;
    /** @brief One current copy the boot sweep kept, with its recorded size. */
    struct StagedCopy {
        std::filesystem::path path;
        std::uintmax_t bytes = 0;
    };

    std::filesystem::path ScratchRoot();
    std::filesystem::path StagedRoot();
    /** @brief Called with the folder's gate held. */
    std::shared_ptr<void> FolderTokenFor(const std::filesystem::path& folder);
    std::shared_ptr<FileGate> ModGateFor(const std::string& key);
    std::vector<workshop::WorkshopMod> RegistryView(
        const workshop::WorkshopViewer& viewer);
    Result<StagedFolder> StageWorkshopMod(const ModCandidate& candidate);
    bool WriteStageMeta(const ModCandidate& candidate,
                        const std::filesystem::path& base,
                        std::uintmax_t bytes);
    /** @brief Boot sweeper: dead every-process roots, orphans, stage cap. */
    void Sweep();
    void SweepScratch();
    void SweepPersistent();
    /** @brief Replace the running total; the boot sweep calls this once. */
    void Reset(std::uintmax_t bytes);
    /** @brief Every current copy the boot sweep kept; it deletes the rest. */
    std::vector<StagedCopy> WalkPersistent();
    /**
     * @brief Add or move `copy`; the caller holds `bytes_mutex_`.
     *
     * One hold covers the total and the per-copy figure, so a reader never
     * sees the copy counted without its own size. A copy already in the map
     * moves by the difference its restage measured.
     */
    void ApplyLocked(const std::filesystem::path& copy, std::uintmax_t bytes);

    /** @brief Record a copy the boot walk already proved persistent. */
    void CommitBootCopy(const std::filesystem::path& copy,
                        std::uintmax_t bytes);

    /**
     * @brief Record a staged copy, but only while a persistent row names it.
     *
     * A stage can carry a candidate from a registry view that a publish has
     * since replaced; the row is the authority, so the check and the delta
     * share one lock and a stale stage cannot re-add a retired copy. A failed
     * read counts the copy, because an undercount is the safe direction.
     *
     * Lock order: `ModCache::Gate`, `FileGate`, `bytes_mutex_`, then the
     * database worker. Nothing on the worker takes `bytes_mutex_`, so the
     * query held under it cannot wait on a holder of that mutex.
     *
     * @return True when the copy entered the total.
     */
    bool CommitStaged(const std::filesystem::path& copy,
                      const std::string& mod_id, const std::string& version,
                      const std::string& bundle_hash, std::uintmax_t bytes);

    ModSourceConfig config_;
    workshop::WorkshopStore* registry_ = nullptr;
    workshop::WorkshopObjectStore* objects_ = nullptr;

    std::mutex official_mutex_;
    bool official_scanned_ = false;
    std::vector<ModCandidate> official_;

    std::atomic<std::uint64_t> generation_{0};
    struct CachedView {
        std::uint64_t generation = 0;
        std::vector<workshop::WorkshopMod> mods;
    };
    std::mutex view_mutex_;
    std::unordered_map<std::string, CachedView> views_;

    std::mutex staged_root_mutex_;
    std::filesystem::path staged_root_;
    std::mutex folder_mutex_;
    std::unordered_map<std::string, std::weak_ptr<FolderToken>> folders_;
    std::mutex mod_gate_mutex_;
    std::unordered_map<std::string, std::weak_ptr<FileGate>> mod_gates_;

    std::filesystem::path scratch_root_;
    std::string boot_id_;

    mutable std::mutex bytes_mutex_;
    std::uintmax_t persistent_bytes_ = 0;
    std::unordered_map<std::string, std::uintmax_t> copy_bytes_;

    std::atomic<std::uint64_t> stages_{0};
    std::atomic<std::uint64_t> scans_{0};
    std::atomic<std::uint64_t> decrypts_{0};
};

/**
 * @class ModCache
 * @brief Tier 3 cache: one staged set per stage key, shared while alive.
 *
 * A per-key gate makes two concurrent lobbies stage one time. Entries are weak
 * and die with their last lease; expired entries are erased on the next miss.
 */
class ModCache {
public:
    explicit ModCache(std::shared_ptr<ModSource> source);

    /** @brief Acquire the staged set `required_ids` describes for `viewer`. */
    Result<StagingLease> Acquire(const workshop::WorkshopViewer& viewer,
                                 const std::vector<std::string>& required_ids);

    /** @brief Acquire for a username; an unknown name sees official only. */
    Result<StagingLease> AcquireForUsername(
        const std::string& username, const std::vector<std::string>& required_ids);

    /**
     * @brief Acquire the union set of several lobby members.
     *
     * `required_ids` is resolved against every member's visible candidates; an
     * empty list stages everything the union exposes. Ids nobody may use are
     * an invalid-input error naming them, not an empty set. `official_only`
     * forbids every Workshop candidate, for the official default lease.
     */
    Result<StagingLease> AcquireUnion(
        const std::vector<workshop::WorkshopViewer>& viewers,
        const std::string& host_username,
        const std::vector<std::string>& required_ids,
        bool official_only = false);

    /** @brief Distinct candidates any of `viewers` may use. */
    std::vector<ModCandidate> UnionCandidates(
        const std::vector<workshop::WorkshopViewer>& viewers) {
        return source_->UnionCandidates(viewers);
    }

    /** @brief Picker rows for `viewers`, built without staging. */
    std::vector<ModCatalogEntry> Catalog(
        const std::vector<workshop::WorkshopViewer>& viewers) {
        return source_->Catalog(viewers);
    }

    std::optional<workshop::WorkshopViewer> ViewerFor(
        const std::string& username) {
        return source_->ViewerFor(username);
    }

    std::uint64_t Generation() const { return source_->Generation(); }
    void BumpGeneration() { source_->BumpGeneration(); }

    ModSource& Source() { return *source_; }
    const ModSource& Source() const { return *source_; }

private:
    struct Gate {
        std::mutex mutex;
    };

    std::shared_ptr<Gate> GateFor(const std::string& key);
    Result<StagingLease> AcquireSelected(
        const std::vector<ModCandidate>& chosen);

    std::shared_ptr<ModSource> source_;
    mutable std::mutex mutex_;
    std::unordered_map<std::string, std::weak_ptr<const StagedSet>> sets_;
    std::unordered_map<std::string, std::weak_ptr<Gate>> gates_;
};

}  // namespace match::modload
