#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include <database.hpp>
#include <result.hpp>

/**
 * @file workshop_store.hpp
 * @brief SQLite registry for Workshop mods, versions, access and entitlements.
 *
 * Visibility is checked here, server-side. The store never reads or writes
 * bundle bytes; it only holds metadata and the object key.
 */

namespace workshop {

/**
 * Row metadata that names a mod to players.
 *
 * The bundle gives the defaults at upload and every new version refreshes the
 * derived fields: name, summary, description, credits, the art hashes and
 * `needs_identity`. Tags have no bundle source, so an upload preserves them.
 */
struct WorkshopIdentity {
    std::string name;            // empty: the row has no identity yet
    std::string summary;
    std::string description_md;  // raw markdown; a screen must sanitise it
    std::string credits;         // the bundle author string, free text
    std::string capsule_hash;    // empty: players see the generated capsule
    std::vector<std::string> gallery_hashes;
    std::vector<std::string> tags;
    bool needs_identity = false;  // fallback name or no picture
};

struct WorkshopMod {
    std::string mod_id;
    int owner_user_id = 0;
    std::string origin;      // official | workshop
    std::string visibility;  // private | public | whitelist | friends
    std::string status;      // draft | published | blocked
    std::string version;
    std::string bundle_hash;
    int bundle_bytes = 0;
    std::string storage_key;
    int created_s = 0;
    int updated_s = 0;
    int published_s = 0;
    bool entitlement_required = false;
    int author_user_id = 0;       // the uploading account, never the bundle
    std::string author_username;  // joined on read; empty when the user is gone
    WorkshopIdentity identity;
    // INFO: the next two are viewer-relative, so only a list read fills them.
    //       `players` counts the entitlement rows of this mod.
    int players = 0;
    bool owned = false;  // the viewer uploaded it or holds its entitlement
};

struct WorkshopViewer {
    int user_id = 0;
    std::string username;
};

/** @brief One stored version row, for the detail and rollback routes. */
struct WorkshopVersion {
    std::string version;
    std::string bundle_hash;
    int bundle_bytes = 0;
    int created_s = 0;
};

/** @brief What the registry says about one staged copy. */
enum class BundleState {
    kAbsent,   /**< No current row names it as public and published. */
    kPresent,  /**< A current public, published row names it. */
    kUnknown,  /**< The read failed; the caller must not treat it as absent. */
};

class WorkshopStore {
public:
    WorkshopStore(Database& db, std::set<std::string> official_ids);

    /** @brief Insert the current version or update it. Adds a version row. */
    VoidResult Upsert(const WorkshopMod& mod);

    std::optional<WorkshopMod> Get(std::string_view mod_id);
    /** @brief Rows that no identity was written to yet (`name` is NULL). */
    std::vector<WorkshopMod> ListPendingIdentity(std::size_t limit = 0);
    /** @brief Write identity to a row that still has none. No-op otherwise. */
    VoidResult SetIdentityIfPending(std::string_view mod_id,
                                    const WorkshopIdentity& identity);
    std::vector<WorkshopMod> ListUsable(const WorkshopViewer& viewer);
    /**
     * @brief Rows the viewer may browse, whether or not they may use them.
     *
     * Same visibility as `ListUsable`, without the entitlement filter, so a
     * locked item reaches its page and `owned` reads false there.
     */
    std::vector<WorkshopMod> ListVisible(const WorkshopViewer& viewer);
    /** @brief The viewer row for `username`, or nullopt when it is unknown. */
    std::optional<WorkshopViewer> ViewerFor(std::string_view username);
    /**
     * @brief Whether the current row keeps a staged copy.
     *
     * The state that keeps one is public and published with this version and
     * bundle. A failed read answers `kUnknown`, so a transient database error
     * never reads as "no such copy".
     */
    BundleState PersistentBundle(std::string_view mod_id,
                                 std::string_view version,
                                 std::string_view bundle_hash);

    /** @brief Owner-only visibility change. */
    VoidResult SetVisibility(std::string_view mod_id, int owner_user_id,
                             std::string_view visibility);
    /** @brief Review-token status change (draft/published/blocked). */
    VoidResult SetStatus(std::string_view mod_id, std::string_view status);
    /** @brief Owner-only whitelist replacement. */
    VoidResult SetAccess(std::string_view mod_id, int owner_user_id,
                         const std::vector<int>& user_ids);

    /** @brief Owner-only withdraw. Version rows and objects stay. */
    VoidResult Delete(std::string_view mod_id, int owner_user_id);
    /** @brief One stored version row, for the rollback route. */
    std::optional<WorkshopVersion> Version(std::string_view mod_id,
                                           std::string_view version);
    /**
     * @brief Point the current row back to a stored version.
     *
     * The art hashes travel with the version, so the row names only pictures
     * the bundle it points at carries.
     */
    VoidResult RollbackTo(std::string_view mod_id, std::string_view version,
                          std::string_view capsule_hash,
                          const std::vector<std::string>& gallery_hashes);
    std::vector<WorkshopVersion> Versions(std::string_view mod_id);

    /** @brief Sum of the current version bytes of one owner, for the quota. */
    std::int64_t OwnerBytes(int owner_user_id);
    /** @brief Hash of the earlier upload with this request id, if any. */
    std::optional<std::string> UploadHash(int user_id, std::string_view request_id);
    VoidResult RecordUpload(int user_id, std::string_view request_id,
                            std::string_view mod_id, std::string_view version,
                            std::string_view bundle_hash);

    bool IsEntitled(int user_id, std::string_view mod_id);
    /**
     * @brief Grant the free entitlement. A repeat writes no second row.
     *
     * The store owns the row shape: the primary key is (user_id, mod_id) and
     * the grant ref carries the player id, so the UNIQUE(source, ref) index
     * cannot swallow another player's grant of the same mod.
     */
    VoidResult GrantFree(int user_id, std::string_view mod_id);
    /** @brief Entitlement rows of one mod: the item page's Players number. */
    int Players(std::string_view mod_id);

    /**
     * @brief Whether the viewer may open the item: detail, art and acquire.
     *
     * Visibility and moderation state only. An entitlement-required mod is
     * browsable while locked; it stays out of `ListUsable`, which is what the
     * staging path reads, so a deck cannot name it before the grant.
     */
    bool CanView(const WorkshopViewer& viewer, const WorkshopMod& mod);
    bool IsOfficial(std::string_view mod_id) const;
    /**
     * @brief True when a bundle id's local part is an official mod id.
     *
     * Official ids are bare local ids; a bundle id is `namespace:local`. The
     * upload guard uses this so `author:uni` can never shadow `uni`.
     */
    bool IsOfficialBundleId(std::string_view bundle_mod_id) const;

private:
    bool IsFriend(const std::string& user_a, const std::string& user_b);
    bool HasAccess(int user_id, std::string_view mod_id);
    VoidResult GrantEntitlement(int user_id, std::string_view mod_id,
                                std::string_view source, std::string_view ref);
    /** @brief One list query; `usable_only` adds the entitlement filter. */
    std::vector<WorkshopMod> List(const WorkshopViewer& viewer, bool usable_only);

    Database& db_;
    std::set<std::string> official_ids_;
};

}  // namespace workshop
