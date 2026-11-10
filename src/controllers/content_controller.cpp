#include <controllers/content_controller.hpp>

#include <common/http_utils.hpp>
#include <content/content_boot.hpp>
#include <content/content_validate.hpp>
#include <logger.hpp>

#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>

namespace {

namespace fs = std::filesystem;

constexpr std::string_view kPngSuffix = ".png";
constexpr const char* kImmutableCache = "public, max-age=31536000, immutable";

/** @brief True when `header` is `etag`, with or without a weak prefix. */
bool EtagMatches(std::string_view header, const std::string& etag) {
    if (header.starts_with("W/")) header.remove_prefix(2);
    return !etag.empty() && header == etag;
}

/** @brief The 64-hex hash of `<sha256>.png`, or empty when it is not one. */
std::string AssetHashOf(std::string_view file) {
    if (!file.ends_with(kPngSuffix)) return {};
    const std::string hash(file.substr(0, file.size() - kPngSuffix.size()));
    return uni::content::IsSha256Hex(hash) ? hash : std::string();
}

void NotFound(AppResponse* res) { res->writeStatus("404 Not Found")->end(); }

}  // namespace

ContentController::ContentController(HttpRouter& router,
                                     uni::content::ContentStore& store)
    : store_(store) {
    router.Get("/content/catalogue", [this](AppResponse* res, AppRequest* req) {
        HandleGetCatalogue(res, req);
    });
    router.Get("/content/a/:file", [this](AppResponse* res, AppRequest* req) {
        HandleAsset(res, req, false);
    });
    router.Head("/content/a/:file", [this](AppResponse* res, AppRequest* req) {
        HandleAsset(res, req, true);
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

void ContentController::HandleAsset(AppResponse* res, AppRequest* req,
                                    bool head_only) {
    const std::string file(req->getParameter(0));
    const std::string hash = AssetHashOf(file);
    if (hash.empty() || !store_.HasAsset(hash)) {
        NotFound(res);
        return;
    }
    const auto resolved = http::ResolveSafePath(store_.root() / "assets", file);
    if (!resolved) {
        NotFound(res);
        return;
    }

    const std::string etag = "\"" + hash + "\"";
    if (EtagMatches(req->getHeader("if-none-match"), etag)) {
        res->writeStatus("304 Not Modified")
           ->writeHeader("ETag", etag)
           ->writeHeader("Cache-Control", kImmutableCache)
           ->end();
        return;
    }

    std::ifstream input(*resolved, std::ios::binary);
    const std::string bytes((std::istreambuf_iterator<char>(input)),
                            std::istreambuf_iterator<char>());
    res->writeHeader("Content-Type", "image/png")
       ->writeHeader("Cache-Control", kImmutableCache)
       ->writeHeader("ETag", etag)
       ->writeHeader("X-Content-Type-Options", "nosniff");
    if (head_only) {
        // INFO: endWithoutBody(length) waits for body bytes that never come,
        //       so the length goes out as a plain header.
        res->writeHeader("Content-Length", std::to_string(bytes.size()))
           ->endWithoutBody();
        return;
    }
    res->end(bytes);
}
