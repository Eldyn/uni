#include <controllers/content_controller.hpp>

#include <common/crypto_hash.hpp>
#include <common/env.hpp>
#include <common/http.hpp>
#include <common/http_utils.hpp>
#include <content/content_boot.hpp>
#include <content/content_validate.hpp>
#include <logger.hpp>

#include <nlohmann/json.hpp>

#include <openssl/crypto.h>

#include <cstdint>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>

namespace {

namespace fs = std::filesystem;
using nlohmann::json;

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

constexpr std::size_t kAdminReadCapBytes =
    uni::content::kMaxAssetBytes + uni::content::kMaxBundleBytes;
constexpr std::string_view kBearerPrefix = "Bearer ";

void WriteJson(AppResponse* res, const char* status, const json& body) {
    res->writeStatus(status)
       ->writeHeader("Content-Type", "application/json")
       ->end(body.dump());
}

void WriteErrors(AppResponse* res, const char* status, const std::string& message) {
    WriteJson(res, status, json{{"errors", json::array({message})}});
}

/** @brief Constant-time check of `header` against `Bearer <token>`. */
bool BearerMatches(std::string_view header, const std::string& token) {
    if (!header.starts_with(kBearerPrefix)) return false;
    const std::string given_digest =
        Sha256Hex(header.substr(kBearerPrefix.size()));
    const std::string token_digest = Sha256Hex(token);
    if (given_digest.size() != token_digest.size() || given_digest.empty()) {
        return false;
    }
    return CRYPTO_memcmp(given_digest.data(), token_digest.data(),
                         given_digest.size()) == 0;
}

/**
 * @brief Gate for the publish routes: 404 while no token is configured, 401
 *        for a missing or wrong one. Returns true when the request may go on.
 */
bool AuthorisePublisher(AppResponse* res, AppRequest* req) {
    const std::string token = Env::Get("UNI_PUBLISH_TOKEN", "");
    if (token.empty()) {
        NotFound(res);
        return false;
    }
    if (!BearerMatches(req->getHeader("authorization"), token)) {
        WriteJson(res, "401 Unauthorized", json{{"error", "unauthorized"}});
        return false;
    }
    return true;
}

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
    router.Put("/content/admin/a/:sha", [this](AppResponse* res, AppRequest* req) {
        HandlePutAsset(res, req);
    });
    router.Post("/content/admin/versions", [this](AppResponse* res, AppRequest* req) {
        HandleStageVersion(res, req);
    });
    router.Get("/content/admin/versions", [this](AppResponse* res, AppRequest* req) {
        HandleListVersions(res, req);
    });
    router.Post("/content/admin/activate", [this](AppResponse* res, AppRequest* req) {
        HandleActivate(res, req);
    });
    router.Post("/content/admin/rollback", [this](AppResponse* res, AppRequest* req) {
        HandleRollback(res, req);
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

void ContentController::HandlePutAsset(AppResponse* res, AppRequest* req) {
    if (!AuthorisePublisher(res, req)) return;
    const std::string claimed(req->getParameter(0));
    if (!uni::content::IsSha256Hex(claimed)) {
        WriteErrors(res, "400 Bad Request", "asset hash must be 64 lowercase hex");
        return;
    }
    http::ReadBody(res, uni::content::kMaxAssetBytes,
                   [this, res, claimed](const std::string& body) {
        if (Sha256Hex(body) != claimed) {
            WriteErrors(res, "400 Bad Request", "body does not match the asset hash");
            return;
        }
        try {
            const bool existed = store_.HasAsset(claimed);
            store_.PutAsset(body);
            WriteJson(res, existed ? "200 OK" : "201 Created",
                      json{{"sha256", claimed}});
        } catch (const std::exception& error) {
            WriteErrors(res, "400 Bad Request", error.what());
        }
    });
}

void ContentController::HandleStageVersion(AppResponse* res, AppRequest* req) {
    if (!AuthorisePublisher(res, req)) return;
    http::ReadBody(res, uni::content::kMaxBundleBytes,
                   [this, res](const std::string& body) {
        const json bundle = json::parse(body, nullptr, false);
        if (bundle.is_discarded()) {
            WriteErrors(res, "400 Bad Request", "body is not valid JSON");
            return;
        }
        try {
            const std::int64_t version = store_.Stage(bundle);
            Logger::Info("[Content] staged version " + std::to_string(version));
            WriteJson(res, "201 Created", json{{"version", version}});
        } catch (const std::exception& error) {
            WriteErrors(res, "422 Unprocessable Entity", error.what());
        }
    });
}

void ContentController::HandleListVersions(AppResponse* res, AppRequest* req) {
    if (!AuthorisePublisher(res, req)) return;
    json versions = json::array();
    for (const uni::content::VersionInfo& info : store_.List()) {
        versions.push_back(json{{"version", info.version},
                                {"active", info.active},
                                {"last_good", info.last_good}});
    }
    WriteJson(res, "200 OK",
              json{{"versions", versions},
                   {"serving", uni::content::Live().content_version}});
}

void ContentController::HandleActivate(AppResponse* res, AppRequest* req) {
    if (!AuthorisePublisher(res, req)) return;
    http::ReadBody(res, 1024, [this, res](const std::string& body) {
        const json request = json::parse(body, nullptr, false);
        if (!request.is_object() || !request.contains("version")
            || !request["version"].is_number_integer()) {
            WriteErrors(res, "400 Bad Request", "body must be {version}");
            return;
        }
        const std::int64_t version = request["version"].get<std::int64_t>();
        try {
            store_.Activate(version);
            Logger::Info("[Content] activated version " + std::to_string(version)
                         + "; live after the next restart");
            WriteJson(res, "200 OK",
                      json{{"active", version}, {"effective", "restart"}});
        } catch (const std::exception& error) {
            WriteErrors(res, "422 Unprocessable Entity", error.what());
        }
    });
}

void ContentController::HandleRollback(AppResponse* res, AppRequest* req) {
    if (!AuthorisePublisher(res, req)) return;
    http::ReadBody(res, 1024, [this, res](const std::string&) {
        try {
            const std::int64_t version = store_.Rollback();
            Logger::Info("[Content] rolled back to version " + std::to_string(version)
                         + "; live after the next restart");
            WriteJson(res, "200 OK",
                      json{{"active", version}, {"effective", "restart"}});
        } catch (const std::exception& error) {
            WriteErrors(res, "422 Unprocessable Entity", error.what());
        }
    });
}
