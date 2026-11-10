#include <controllers/content_controller.hpp>

#include <content/content_boot.hpp>
#include <logger.hpp>

#include <cstdint>
#include <ctime>
#include <string>
#include <string_view>

namespace {

/** @brief True when `header` is `etag`, with or without a weak prefix. */
bool EtagMatches(std::string_view header, const std::string& etag) {
    if (header.starts_with("W/")) header.remove_prefix(2);
    return !etag.empty() && header == etag;
}

}  // namespace

ContentController::ContentController(HttpRouter& router) {
    router.Get("/content/catalogue", [this](AppResponse* res, AppRequest* req) {
        HandleGetCatalogue(res, req);
    });
}

void ContentController::HandleGetCatalogue(AppResponse* res, AppRequest* req) {
    const uni::content::LiveContent& live = uni::content::Live();
    if (EtagMatches(req->getHeader("if-none-match"), live.etag)) {
        res->writeStatus("304 Not Modified")
           ->writeHeader("ETag", live.etag)
           ->writeHeader("Cache-Control", "no-cache")
           ->end();
        return;
    }

    std::string body;
    body.reserve(live.catalogue_json.size() + live.rules_json.size() + 128);
    body += "{\"content_version\":" + std::to_string(live.content_version);
    body += ",\"schema\":1,\"server_time\":"
            + std::to_string(static_cast<std::int64_t>(std::time(nullptr)));
    body += ",\"catalogue\":" + live.catalogue_json;
    body += ",\"rules\":" + live.rules_json + "}";

    res->writeHeader("Content-Type", "application/json")
       ->writeHeader("ETag", live.etag)
       ->writeHeader("Cache-Control", "no-cache")
       ->end(body);
}
