#pragma once

#include <http_router.hpp>

/**
 * @file content_controller.hpp
 * @brief HTTP surface of the live shop content.
 *
 * Public read: `GET /content/catalogue` (the booted bundle with ETag).
 */

class ContentController {
  public:
    explicit ContentController(HttpRouter& router);

  private:
    void HandleGetCatalogue(AppResponse* res, AppRequest* req);
};
