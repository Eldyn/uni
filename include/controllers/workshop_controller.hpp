#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <list>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>

#include <database.hpp>
#include <http_router.hpp>
#include <workshop/workshop_store.hpp>

namespace workshop {
class WorkshopObjectStore;
}  // namespace workshop

/**
 * @file workshop_controller.hpp
 * @brief HTTP surface of the Workshop.
 *
 * Account routes use the session cookie and need a full, verified account:
 *   POST   /workshop/mods                 upload a first version
 *   PUT    /workshop/mods/:id             upload a new version (owner)
 *   POST   /workshop/mods/:id/visibility  set private/public/whitelist/friends
 *   POST   /workshop/mods/:id/access      replace the whitelist by username
 *   POST   /workshop/mods/:id/acquire     grant the caller the free entitlement
 *   GET    /workshop/mods                 public approved plus the caller's own
 *   GET    /workshop/mods/:id             detail, gated by visibility
 *   DELETE /workshop/mods/:id             withdraw (owner)
 *
 * Review routes need `Authorization: Bearer <UNI_MOD_REVIEW_TOKEN>` and answer
 * 404 while the token is unset:
 *   POST /internal/mods/:id/review        publish or block
 *   POST /internal/mods/:id/rollback      point back to a stored version
 *
 * Moderation routes need a signed-in account whose id is in
 * `UNI_OPERATOR_USER_IDS`. Every other caller, signed in or not, gets 404:
 *   GET  /workshop/moderation/queue                 public/friends drafts
 *   GET  /workshop/moderation/items/:id             preview one item
 *   POST /workshop/moderation/items/:id/approve     publish it
 *   POST /workshop/moderation/items/:id/reject      {reason}
 *   POST /workshop/moderation/items/:id/takedown    {reason}
 *
 * Every route answers 404 while `UNI_WORKSHOP_DIR` or `WORKSHOP_BUNDLE_KEY` is
 * unset, so the feature is inert until it is configured.
 */
class WorkshopController {
  public:
    WorkshopController(HttpRouter& router, Database& db,
                       workshop::WorkshopStore& store,
                       workshop::WorkshopObjectStore& objects);

    /// @brief Called after a successful write, to invalidate the mod cache.
    std::function<void()> on_write;

    /**
     * @struct StageBudget
     * @brief Ceiling on the staged copies, plus how to measure them.
     *
     * `current_bytes` answers the bytes the current copies hold and deletes
     * nothing; orphans go at restart and do not count. `copy_bytes`
     * answers one staged copy, or zero when it is absent. The controller never
     * touches the stage folder.
     */
    struct StageBudget {
        std::uintmax_t cap_bytes = 0;
        std::function<std::uintmax_t()> current_bytes;
        std::function<std::uintmax_t(std::string_view mod_id,
                                     std::string_view version,
                                     std::string_view hash)> copy_bytes;
        /**
         * @brief Drop a copy the old row named, after the database commit.
         *
         * A replaced version, a withdrawn mod and an unpublished one all stop
         * being current, so the total must stop counting them at once.
         */
        std::function<void(std::string_view mod_id, std::string_view version,
                           std::string_view hash)> retire_copy;
        /**
         * @brief Count a copy a revive made current again.
         *
         * A rollback, a review back to published or a visibility back to
         * public names a folder that already sits on disk.
         */
        std::function<void(std::string_view mod_id, std::string_view version,
                           std::string_view hash)> reclaim_copy;
    };

    /// @brief Bound on the staged copies; a publish over it answers 413.
    std::optional<StageBudget> stage_budget;

  private:
    struct Viewer {
        int user_id = 0;
        std::string username;
    };

    bool Enabled(AppResponse* res) const;
    std::optional<Viewer> RequireViewer(AppResponse* res, AppRequest* req);
    bool AuthoriseReviewer(AppResponse* res, AppRequest* req);
    /** @brief The signed-in operator, or 404 when the caller is not one. */
    std::optional<Viewer> RequireOperator(AppResponse* res, AppRequest* req);

    void HandleUpload(AppResponse* res, AppRequest* req, bool update);
    void HandleVisibility(AppResponse* res, AppRequest* req);
    void HandleAccess(AppResponse* res, AppRequest* req);
    void HandleAcquire(AppResponse* res, AppRequest* req);
    void HandleList(AppResponse* res, AppRequest* req);
    void HandleDetail(AppResponse* res, AppRequest* req);
    void HandleArt(AppResponse* res, AppRequest* req);
    void HandleDelete(AppResponse* res, AppRequest* req);
    void HandleReview(AppResponse* res, AppRequest* req);
    void HandleRollback(AppResponse* res, AppRequest* req);
    void HandleModerationQueue(AppResponse* res, AppRequest* req);
    void HandleModerationPreview(AppResponse* res, AppRequest* req);
    void HandleModerationAction(AppResponse* res, AppRequest* req,
                                std::string_view action);
    /** @brief Run one moderation action and answer its new status. */
    void ApplyModeration(AppResponse* res, int actor_user_id,
                         const std::string& mod_id, std::string_view action,
                         const std::string& reason);

    /** @brief Retire a staged copy through the wired budget, when present. */
    void RetireCopy(std::string_view mod_id, std::string_view version,
                    std::string_view hash) const;

    /** @brief Count a copy through the wired budget, when present. */
    void ReclaimCopy(std::string_view mod_id, std::string_view version,
                     std::string_view hash) const;

    /** @brief Retire or reclaim the current copy to match its row. */
    void SyncCopyState(std::string_view mod_id) const;

    void Upload(AppResponse* res, const Viewer& viewer,
                const std::string& request_id,
                const std::optional<std::string>& path_id,
                const std::string& body);

    /**
     * @struct ArtCacheEntry
     * @brief One cached picture and its place in the use order.
     */
    struct ArtCacheEntry {
        std::string bytes;
        std::list<std::string>::iterator order;
    };

    /** @brief The cached bytes of `hash`, or null when it is absent. */
    const std::string* CachedArt(std::string_view hash);
    /** @brief Cache one picture, evicting in use order past either cap. */
    void RememberArt(const std::string& hash, std::string bytes);

    Database& db_;
    workshop::WorkshopStore& store_;
    workshop::WorkshopObjectStore& objects_;
    // INFO: read once when the controller is built, so a restart is the only
    //       way to change who may moderate.
    std::set<int> operators_;

    // INFO: art is content-addressed, so an entry never goes stale: a new
    //       version names new hashes. One server-wide LRU holds up to
    //       `kMaxArtCacheBytes` or `kMaxArtCacheEntries`, whichever binds
    //       first, and the handlers run on the loop thread, so it needs no
    //       lock.
    static constexpr std::size_t kMaxArtCacheBytes = 8 * 1024 * 1024;
    static constexpr std::size_t kMaxArtCacheEntries = 256;
    std::list<std::string> art_order_;  // most recently used first
    std::unordered_map<std::string, ArtCacheEntry> art_cache_;
    std::size_t art_cache_bytes_ = 0;
};
