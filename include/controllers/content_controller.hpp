#pragma once

#include <content/content_store.hpp>
#include <http_router.hpp>

/**
 * @file content_controller.hpp
 * @brief HTTP surface of the live shop content.
 *
 * Public reads: `GET /content/catalogue` (the booted bundle with ETag) and
 * `GET|HEAD /content/a/<sha256>.png` (content-addressed art, immutable).
 */

class ContentController {
  public:
    ContentController(HttpRouter& router, uni::content::ContentStore& store);

  private:
    void HandleGetCatalogue(AppResponse* res, AppRequest* req);
    void HandleAsset(AppResponse* res, AppRequest* req, bool head_only);

    uni::content::ContentStore& store_;
};
