#pragma once

#include <content/content_store.hpp>
#include <http_router.hpp>

/**
 * @file content_controller.hpp
 * @brief HTTP surface of the live shop content.
 *
 * Public reads: `GET /content/catalogue` (the booted bundle with ETag) and
 * `GET|HEAD /content/a/<sha256>.png` (content-addressed art, immutable).
 *
 * Publish routes under `/content/admin/` need `Authorization: Bearer
 * <UNI_PUBLISH_TOKEN>` and answer 404 while the token is unset:
 *   PUT  /content/admin/a/<sha256>   upload a PNG; the server re-hashes it
 *   POST /content/admin/versions     stage a bundle (201 or 422 `errors`)
 *   GET  /content/admin/versions     list versions and pointers
 *   POST /content/admin/activate     `{ "version": N }`, live after restart
 *   POST /content/admin/rollback     swap `active` back to the previous one
 */

class ContentController {
  public:
    ContentController(HttpRouter& router, uni::content::ContentStore& store);

  private:
    void HandleGetCatalogue(AppResponse* res, AppRequest* req);
    void HandleAsset(AppResponse* res, AppRequest* req, bool head_only);
    void HandlePutAsset(AppResponse* res, AppRequest* req);
    void HandleStageVersion(AppResponse* res, AppRequest* req);
    void HandleListVersions(AppResponse* res, AppRequest* req);
    void HandleActivate(AppResponse* res, AppRequest* req);
    void HandleRollback(AppResponse* res, AppRequest* req);

    uni::content::ContentStore& store_;
};
