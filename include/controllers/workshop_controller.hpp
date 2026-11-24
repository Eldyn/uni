#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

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
 *   POST   /workshop/mods/:id/access      replace the whitelist (owner)
 *   GET    /workshop/mods                 public published plus the caller's own
 *   GET    /workshop/mods/:id             detail, gated by visibility
 *   DELETE /workshop/mods/:id             withdraw (owner)
 *
 * Review routes need `Authorization: Bearer <UNI_MOD_REVIEW_TOKEN>` and answer
 * 404 while the token is unset:
 *   POST /internal/mods/:id/review        publish or block
 *   POST /internal/mods/:id/rollback      point back to a stored version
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
     * `measure_current_bytes` answers the bytes the current copies hold and
     * deletes nothing; orphans go at restart and do not count. `copy_bytes`
     * answers one staged copy, or zero when it is absent. The controller never
     * touches the stage folder.
     */
    struct StageBudget {
        std::uintmax_t cap_bytes = 0;
        std::function<std::uintmax_t()> measure_current_bytes;
        std::function<std::uintmax_t(std::string_view mod_id,
                                     std::string_view version,
                                     std::string_view hash)> copy_bytes;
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

    void HandleUpload(AppResponse* res, AppRequest* req, bool update);
    void HandleVisibility(AppResponse* res, AppRequest* req);
    void HandleAccess(AppResponse* res, AppRequest* req);
    void HandleList(AppResponse* res, AppRequest* req);
    void HandleDetail(AppResponse* res, AppRequest* req);
    void HandleDelete(AppResponse* res, AppRequest* req);
    void HandleReview(AppResponse* res, AppRequest* req);
    void HandleRollback(AppResponse* res, AppRequest* req);

    void Upload(AppResponse* res, const Viewer& viewer,
                const std::string& request_id,
                const std::optional<std::string>& path_id,
                const std::string& body);

    Database& db_;
    workshop::WorkshopStore& store_;
    workshop::WorkshopObjectStore& objects_;
};
