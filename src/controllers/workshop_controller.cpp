#include <controllers/workshop_controller.hpp>

#include <common/crypto_hash.hpp>
#include <common/env.hpp>
#include <common/http.hpp>
#include <logger.hpp>
#include <services/auth_service.hpp>
#include <workshop/art.hpp>
#include <workshop/bundle.hpp>
#include <workshop/identity.hpp>
#include <workshop/object_store.hpp>

#include <nlohmann/json.hpp>

#include <openssl/crypto.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

/**
 * @file workshop_controller.cpp
 * @brief Resolves the session, then delegates the rules to `WorkshopStore` and
 *        `WorkshopObjectStore`. Every body is capped before it reaches them.
 */

using nlohmann::json;

namespace {

namespace ws = workshop;

constexpr std::string_view kBearerPrefix = "Bearer ";
constexpr std::size_t kMaxSmallBodyBytes = 8 * 1024;
constexpr std::size_t kMaxRequestIdBytes = 128;
constexpr std::size_t kMaxWhitelistEntries = 512;
constexpr int kListReplySchema = 2;
constexpr std::size_t kHashHexChars = 64;
constexpr const char* kArtCacheControl = "private, max-age=31536000, immutable";

void WriteJson(AppResponse* res, const char* status, const json& body) {
    res->writeStatus(status)
       ->writeHeader("Content-Type", "application/json")
       ->end(body.dump());
}

void NotFound(AppResponse* res) { res->writeStatus("404 Not Found")->end(); }

void WriteError(AppResponse* res, const char* status, const std::string& code,
                const std::string& detail) {
    WriteJson(res, status, json{{"error", code}, {"detail", detail}});
}

/** @brief Decoded size of every file in one bundle. */
std::uintmax_t DecodedBytes(const ws::Bundle& bundle) {
    std::uintmax_t total = 0;
    for (const ws::BundleFile& file : bundle.files) total += file.bytes.size();
    return total;
}

// INFO: A GET without a session is a page load; send the browser to the root
//       like any unknown SPA route. A write keeps its 401 so a fetch cannot
//       follow the redirect and read the HTML as a success.
bool RedirectAnonymousGet(AppResponse* res, AppRequest* req) {
    if (!http::IsGetMethod(req->getMethod())) return false;
    res->writeStatus("302 Found")
       ->writeHeader("Location", "/")
       ->end();
    return true;
}

/** @brief Constant-time check of `header` against `Bearer <token>`. */
bool BearerMatches(std::string_view header, const std::string& token) {
    if (!header.starts_with(kBearerPrefix)) return false;
    const std::string given = Sha256Hex(header.substr(kBearerPrefix.size()));
    const std::string expected = Sha256Hex(token);
    if (given.empty() || given.size() != expected.size()) return false;
    return CRYPTO_memcmp(given.data(), expected.data(), given.size()) == 0;
}

/** @brief Session token: auth_token first, then ws_token for guests/embeds. */
std::optional<std::string> SessionToken(AppRequest* req) {
    const std::string_view cookies = req->getHeader("cookie");
    auto token = http::GetCookieValue(cookies, "auth_token");
    if (!token || token->empty()) {
        token = http::GetCookieValue(cookies, "ws_token");
    }
    if (!token || token->empty()) return std::nullopt;
    return token;
}

/** @brief The client-supplied idempotency key, or "" when it is absent. */
std::string RequestId(AppRequest* req) {
    return std::string(req->getHeader("x-request-id"));
}

std::int64_t EnvInt(const char* name, std::int64_t fallback) {
    try {
        return std::stoll(Env::Get(name, std::to_string(fallback)));
    } catch (...) {
        return fallback;
    }
}

/** @brief The art route of one hash. A hash names bytes, never a path. */
std::string ArtUrl(const std::string& mod_id, const std::string& hash) {
    return "/workshop/mods/" + mod_id + "/art/" + hash;
}

/** @brief True for 64 lowercase hex characters, the only hash shape served. */
bool IsArtHash(std::string_view hash) {
    if (hash.size() != kHashHexChars) return false;
    for (char c : hash) {
        const bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
        if (!ok) return false;
    }
    return true;
}

/** @brief True when an `If-None-Match` header names `etag` or `*`. */
bool IfNoneMatch(std::string_view header, const std::string& etag) {
    std::size_t at = 0;
    while (at <= header.size()) {
        const std::size_t comma = header.find(',', at);
        std::string_view part =
            header.substr(at, comma == std::string_view::npos
                                  ? std::string_view::npos
                                  : comma - at);
        while (!part.empty() && (part.front() == ' ' || part.front() == '\t')) {
            part.remove_prefix(1);
        }
        while (!part.empty() && (part.back() == ' ' || part.back() == '\t')) {
            part.remove_suffix(1);
        }
        if (part == etag || part == "*") return true;
        if (comma == std::string_view::npos) break;
        at = comma + 1;
    }
    return false;
}

/** @brief Lower-case ASCII copy, for the case-blind search and tag match. */
std::string LowerAscii(std::string text) {
    for (char& byte : text) {
        if (byte >= 'A' && byte <= 'Z') byte = static_cast<char>(byte - 'A' + 'a');
    }
    return text;
}

/** @brief True when `needle` (already lower case) is inside `text`. */
bool ContainsFolded(const std::string& text, const std::string& needle) {
    return LowerAscii(text).find(needle) != std::string::npos;
}

/** @brief True when the search text names the mod, summary, author or a tag. */
bool MatchesSearch(const ws::WorkshopMod& mod, const std::string& needle) {
    if (needle.empty()) return true;
    if (ContainsFolded(mod.identity.name, needle) ||
        ContainsFolded(mod.identity.summary, needle) ||
        ContainsFolded(mod.author_username, needle)) {
        return true;
    }
    return std::any_of(mod.identity.tags.begin(), mod.identity.tags.end(),
                       [&](const std::string& tag) {
                           return ContainsFolded(tag, needle);
                       });
}

/** @brief Tag counts over `mods`, most used first, then by name. */
json TagFacets(const std::vector<const ws::WorkshopMod*>& mods) {
    std::map<std::string, std::size_t> counts;
    for (const ws::WorkshopMod* mod : mods) {
        for (const std::string& tag : mod->identity.tags) ++counts[tag];
    }
    std::vector<std::pair<std::string, std::size_t>> ordered(counts.begin(),
                                                             counts.end());
    std::stable_sort(ordered.begin(), ordered.end(),
                     [](const auto& a, const auto& b) { return a.second > b.second; });
    json tags = json::array();
    for (const auto& [tag, count] : ordered) {
        tags.push_back(json{{"tag", tag}, {"count", count}});
    }
    return tags;
}

/** @brief Client view of one mod. Never a storage key, path or owner id. */
json ModJson(const ws::WorkshopMod& mod, bool owned) {
    const ws::WorkshopIdentity& identity = mod.identity;
    json gallery_urls = json::array();
    for (const std::string& hash : identity.gallery_hashes) {
        gallery_urls.push_back(ArtUrl(mod.mod_id, hash));
    }
    // INFO: description_md is raw bundle text. The client renders it through
    //       its allowlist markdown renderer; the server never trusts it as HTML.
    json body{{"mod_id", mod.mod_id},
              {"version", mod.version},
              {"visibility", mod.visibility},
              {"status", mod.status},
              {"bundle_bytes", mod.bundle_bytes},
              {"updated_s", mod.updated_s},
              {"published_s", mod.published_s},
              {"entitlement_required", mod.entitlement_required},
              {"owned", owned},
              {"name", identity.name.empty() ? mod.mod_id : identity.name},
              {"summary", identity.summary},
              {"description_md", identity.description_md.empty()
                                     ? std::string(ws::kNoDescription)
                                     : identity.description_md},
              {"credits", identity.credits.empty() ? json(nullptr)
                                                   : json(identity.credits)},
              {"author", mod.author_username.empty()
                             ? json(nullptr)
                             : json{{"username", mod.author_username}}},
              {"capsule_url", identity.capsule_hash.empty()
                                  ? json(nullptr)
                                  : json(ArtUrl(mod.mod_id, identity.capsule_hash))},
              {"gallery_urls", std::move(gallery_urls)},
              {"tags", identity.tags}};
    if (owned) body["needs_identity"] = identity.needs_identity;
    return body;
}

/** @brief Parse a small JSON object body, or write 400. */
void ReadSmallJson(AppResponse* res, AppRequest* req,
                   std::function<void(const json&)> next) {
    http::ReadBody(res, kMaxSmallBodyBytes,
                   [res, next = std::move(next)](const std::string& body) {
        const json request = json::parse(body, nullptr, false);
        if (request.is_discarded() || !request.is_object()) {
            WriteError(res, "400 Bad Request", "bad_json",
                       "body must be a JSON object");
            return;
        }
        next(request);
    });
}

}  // namespace

WorkshopController::WorkshopController(HttpRouter& router, Database& db,
                                       workshop::WorkshopStore& store,
                                       workshop::WorkshopObjectStore& objects)
    : db_(db), store_(store), objects_(objects) {
    router.Post("/workshop/mods", [this](AppResponse* res, AppRequest* req) {
        HandleUpload(res, req, false);
    });
    router.Put("/workshop/mods/:id", [this](AppResponse* res, AppRequest* req) {
        HandleUpload(res, req, true);
    });
    router.Post("/workshop/mods/:id/visibility",
                [this](AppResponse* res, AppRequest* req) {
        HandleVisibility(res, req);
    });
    router.Post("/workshop/mods/:id/access",
                [this](AppResponse* res, AppRequest* req) {
        HandleAccess(res, req);
    });
    router.Get("/workshop/mods", [this](AppResponse* res, AppRequest* req) {
        HandleList(res, req);
    });
    router.Get("/workshop/mods/:id", [this](AppResponse* res, AppRequest* req) {
        HandleDetail(res, req);
    });
    router.Delete("/workshop/mods/:id",
                  [this](AppResponse* res, AppRequest* req) {
        HandleDelete(res, req);
    });
    router.Get("/workshop/mods/:id/art/:hash",
               [this](AppResponse* res, AppRequest* req) {
        HandleArt(res, req);
    });
    router.Post("/internal/mods/:id/review",
                [this](AppResponse* res, AppRequest* req) {
        HandleReview(res, req);
    });
    router.Post("/internal/mods/:id/rollback",
                [this](AppResponse* res, AppRequest* req) {
        HandleRollback(res, req);
    });
}

bool WorkshopController::Enabled(AppResponse* res) const {
    if (!Env::Get("UNI_WORKSHOP_DIR", "").empty() &&
        !Env::Get("WORKSHOP_BUNDLE_KEY", "").empty()) {
        return true;
    }
    // INFO: the body separates "feature off" from "not found". Both stay 404,
    //       so nothing leaks about a hidden mod.
    WriteJson(res, "404 Not Found", json{{"error", "disabled"}});
    return false;
}

std::optional<WorkshopController::Viewer> WorkshopController::RequireViewer(
    AppResponse* res, AppRequest* req) {
    const std::optional<std::string> token = SessionToken(req);
    if (!token) {
        if (RedirectAnonymousGet(res, req)) return std::nullopt;
        res->writeStatus("401 Unauthorized")->end();
        return std::nullopt;
    }
    const auto payload = AuthService::VerifyToken(*token);
    if (!payload) {
        if (RedirectAnonymousGet(res, req)) return std::nullopt;
        res->writeStatus("401 Unauthorized")->end();
        return std::nullopt;
    }
    if (!AuthService::IsFullMember(payload->username)) {
        WriteError(res, "403 Forbidden", "guest",
                   "a full account is required to publish mods");
        return std::nullopt;
    }
    auto row = db_.QueryOne("SELECT id FROM users WHERE username = ?;",
                            {payload->username});
    if (!row) {
        WriteError(res, "500 Internal Server Error", "database", row.error().message);
        return std::nullopt;
    }
    if (!row->has_value()) {
        WriteError(res, "403 Forbidden", "guest",
                   "the account is not registered");
        return std::nullopt;
    }
    return Viewer{row->value().Get<int>("id"), payload->username};
}

bool WorkshopController::AuthoriseReviewer(AppResponse* res, AppRequest* req) {
    const std::string token = Env::Get("UNI_MOD_REVIEW_TOKEN", "");
    if (token.empty()) {
        NotFound(res);
        return false;
    }
    if (!BearerMatches(req->getHeader("authorization"), token)) {
        WriteError(res, "401 Unauthorized", "unauthorized", "review token rejected");
        return false;
    }
    return true;
}

void WorkshopController::RetireCopy(std::string_view mod_id,
                                    std::string_view version,
                                    std::string_view hash) const {
    if (!stage_budget || !stage_budget->retire_copy) return;
    if (mod_id.empty() || version.empty() || hash.empty()) return;
    stage_budget->retire_copy(mod_id, version, hash);
}

void WorkshopController::ReclaimCopy(std::string_view mod_id,
                                     std::string_view version,
                                     std::string_view hash) const {
    if (!stage_budget || !stage_budget->reclaim_copy) return;
    if (mod_id.empty() || version.empty() || hash.empty()) return;
    stage_budget->reclaim_copy(mod_id, version, hash);
}

void WorkshopController::SyncCopyState(std::string_view mod_id) const {
    if (!stage_budget) return;
    const auto row = store_.Get(mod_id);
    if (!row) return;
    if (row->visibility == "public" && row->status == "published") {
        ReclaimCopy(row->mod_id, row->version, row->bundle_hash);
    } else {
        RetireCopy(row->mod_id, row->version, row->bundle_hash);
    }
}

void WorkshopController::HandleUpload(AppResponse* res, AppRequest* req,
                                      bool update) {
    if (!Enabled(res)) return;
    const std::optional<Viewer> viewer = RequireViewer(res, req);
    if (!viewer) return;
    const std::string request_id = RequestId(req);
    if (request_id.empty() || request_id.size() > kMaxRequestIdBytes) {
        WriteError(res, "400 Bad Request", "request_id",
                   "x-request-id is required and must be short");
        return;
    }
    const std::optional<std::string> path_id =
        update ? std::optional<std::string>(req->getParameter(0)) : std::nullopt;
    http::ReadBody(res, ws::kMaxBundleBodyBytes,
                   [this, res, viewer = *viewer, request_id, path_id](
                       const std::string& body) {
        Upload(res, viewer, request_id, path_id, body);
    });
}

void WorkshopController::Upload(AppResponse* res, const Viewer& viewer,
                                const std::string& request_id,
                                const std::optional<std::string>& path_id,
                                const std::string& body) {
    const auto bundle = ws::ParseBundle(body);
    if (!bundle) {
        WriteError(res, "422 Unprocessable Entity", "invalid_bundle",
                   bundle.error().message);
        return;
    }
    if (path_id && *path_id != bundle->mod_id) {
        WriteError(res, "400 Bad Request", "mod_id_mismatch",
                   "the path id and the bundle id differ");
        return;
    }
    // INFO: a Workshop mod must never shadow an official id. Official ids are
    //       bare local ids, so compare the manifest half of the bundle id.
    if (store_.IsOfficialBundleId(bundle->mod_id)) {
        WriteError(res, "409 Conflict", "official_id",
                   "the id belongs to an official mod");
        return;
    }
    // INFO: art is checked before any byte is stored, so a bad picture never
    //       leaves an object behind.
    const auto art = ws::ValidateBundleArt(*bundle);
    if (!art) {
        WriteError(res, "422 Unprocessable Entity", "invalid_art",
                   art.error().message);
        return;
    }
    const auto existing = store_.Get(bundle->mod_id);
    if (existing && existing->owner_user_id != viewer.user_id) {
        NotFound(res);
        return;
    }
    if (path_id && !existing) {
        NotFound(res);
        return;
    }
    // INFO: the replay check comes before the conflict check. A retried POST
    //       sees the mod it created on the first attempt — but only when the
    //       bytes match; reusing an id for a different bundle is a conflict,
    //       not a replay.
    if (auto recorded_hash = store_.UploadHash(viewer.user_id, request_id)) {
        if (*recorded_hash != workshop::BundleHash(body)) {
            WriteError(res, "409 Conflict", "request_id_reused",
                       "this request id was already used for different content");
            return;
        }
        const auto current = store_.Get(bundle->mod_id);
        if (!current) {
            WriteJson(res, "200 OK", json{{"mod_id", bundle->mod_id},
                                          {"version", bundle->version},
                                          {"replayed", true}});
            return;
        }
        json replay = ModJson(*current, true);
        replay["replayed"] = true;
        WriteJson(res, "200 OK", replay);
        return;
    }
    if (!path_id && existing) {
        WriteError(res, "409 Conflict", "exists",
                   "use PUT to add a version to an existing mod");
        return;
    }

    // INFO: every handler and its body callback run on the uWS loop thread,
    //       so this check and the write below cannot interleave with another
    //       publish.
    const std::int64_t quota_mb = EnvInt("UNI_WORKSHOP_QUOTA_MB", 32);
    const std::int64_t limit = quota_mb * 1024 * 1024;
    // INFO: `used` covers every retained version (each is an object on disk).
    //       Only a same-version re-upload overwrites its object in place, so
    //       only then does the old size stop counting.
    const std::int64_t used = store_.OwnerBytes(viewer.user_id);
    const bool replaces_this_version =
        existing && existing->version == bundle->version;
    const std::int64_t replaced =
        replaces_this_version ? existing->bundle_bytes : 0;
    const std::int64_t added = static_cast<std::int64_t>(body.size());
    if (used - replaced + added > limit) {
        WriteError(res, "413 Payload Too Large", "quota",
                   "the workshop quota is full");
        return;
    }

    if (stage_budget) {
        const std::uintmax_t incoming = DecodedBytes(*bundle);
        const std::uintmax_t used_stage = stage_budget->current_bytes();
        // INFO: the copy this publish replaces stops being current, so it is
        //       an orphan from now on and must not count against the budget.
        const std::uintmax_t replaced_stage = existing
            ? stage_budget->copy_bytes(existing->mod_id, existing->version,
                                       existing->bundle_hash)
            : 0;
        const std::uintmax_t kept_stage =
            used_stage > replaced_stage ? used_stage - replaced_stage : 0;
        if (kept_stage + incoming > stage_budget->cap_bytes) {
            Logger::Warn("[Workshop] refusing ", bundle->mod_id, "@",
                         bundle->version, ": the stage budget is full");
            WriteError(res, "413 Payload Too Large", "quota",
                       "the workshop stage budget is full");
            return;
        }
    }

    auto stored = objects_.Put(bundle->mod_id, viewer.user_id, bundle->version,
                               body);
    if (!stored) {
        WriteError(res, "500 Internal Server Error", "storage",
                   stored.error().message);
        return;
    }

    ws::WorkshopMod row;
    row.mod_id = bundle->mod_id;
    row.owner_user_id = viewer.user_id;
    row.origin = "workshop";
    row.visibility = existing ? existing->visibility : "private";
    row.status = existing ? existing->status : "draft";
    // INFO: a published mod goes back to review when its bytes change.
    if (row.visibility == "public") row.status = "draft";
    row.version = bundle->version;
    row.bundle_hash = stored->hash;
    row.bundle_bytes = static_cast<int>(stored->bytes);
    row.storage_key = stored->storage_key;
    row.created_s = existing ? existing->created_s : 0;
    row.published_s =
        (row.status == "published" && existing) ? existing->published_s : 0;
    row.entitlement_required = existing ? existing->entitlement_required : false;
    row.author_user_id = viewer.user_id;
    row.identity = ws::IdentityFromBundle(*bundle, *art);

    if (auto upserted = store_.Upsert(row); !upserted) {
        (void)objects_.Remove(stored->storage_key);
        WriteError(res, "500 Internal Server Error", "storage",
                   upserted.error().message);
        return;
    }
    // INFO: the row is visible now. Bump the cache and retire first, so a
    //       stage holding the old view cannot re-add the copy as a ghost,
    //       and a failed request record cannot leave it counted either.
    if (on_write) on_write();
    if (existing && (existing->version != row.version
                     || existing->bundle_hash != row.bundle_hash)) {
        RetireCopy(existing->mod_id, existing->version,
                   existing->bundle_hash);
    }
    SyncCopyState(row.mod_id);
    if (auto recorded =
            store_.RecordUpload(viewer.user_id, request_id, row.mod_id,
                                row.version, row.bundle_hash);
        !recorded) {
        WriteError(res, "500 Internal Server Error", "database",
                   recorded.error().message);
        return;
    }
    // INFO: a same-version re-upload leaves the old object behind: the hash is
    //       in the path and no row points at it any more.
    if (replaces_this_version) {
        (void)objects_.RemoveStaleForVersion(row.mod_id, viewer.user_id,
                                            row.version, row.bundle_hash);
    }
    Logger::Info("[Workshop] stored ", row.mod_id, "@", row.version);
    const auto saved = store_.Get(row.mod_id);
    WriteJson(res, existing ? "200 OK" : "201 Created",
              ModJson(saved ? *saved : row, true));
}

void WorkshopController::HandleVisibility(AppResponse* res, AppRequest* req) {
    if (!Enabled(res)) return;
    const std::optional<Viewer> viewer = RequireViewer(res, req);
    if (!viewer) return;
    const std::string mod_id(req->getParameter(0));
    ReadSmallJson(res, req, [this, res, viewer = *viewer,
                             mod_id](const json& request) {
        if (!request.contains("visibility") ||
            !request["visibility"].is_string()) {
            WriteError(res, "400 Bad Request", "bad_json",
                       "body must be {visibility}");
            return;
        }
        const std::string visibility = request["visibility"].get<std::string>();
        auto result = store_.SetVisibility(mod_id, viewer.user_id, visibility);
        if (!result) {
            const std::string status = result.error().HttpStatus();
            WriteError(res, status.c_str(), "visibility",
                       result.error().message);
            return;
        }
        // INFO: the registry state is visible first; the copy follows it.
        if (on_write) on_write();
        SyncCopyState(mod_id);
        WriteJson(res, "200 OK", json{{"mod_id", mod_id},
                                      {"visibility", visibility}});
    });
}

void WorkshopController::HandleAccess(AppResponse* res, AppRequest* req) {
    if (!Enabled(res)) return;
    const std::optional<Viewer> viewer = RequireViewer(res, req);
    if (!viewer) return;
    const std::string mod_id(req->getParameter(0));
    ReadSmallJson(res, req, [this, res, viewer = *viewer,
                             mod_id](const json& request) {
        if (!request.contains("user_ids") || !request["user_ids"].is_array()) {
            WriteError(res, "400 Bad Request", "bad_json",
                       "body must be {user_ids: []}");
            return;
        }
        if (request["user_ids"].size() > kMaxWhitelistEntries) {
            WriteError(res, "400 Bad Request", "too_many",
                       "the whitelist is too long");
            return;
        }
        std::vector<int> user_ids;
        for (const json& entry : request["user_ids"]) {
            if (!entry.is_number_integer()) {
                WriteError(res, "400 Bad Request", "bad_json",
                           "user_ids must be integers");
                return;
            }
            user_ids.push_back(entry.get<int>());
        }
        auto result = store_.SetAccess(mod_id, viewer.user_id, user_ids);
        if (!result) {
            const std::string status = result.error().HttpStatus();
            WriteError(res, status.c_str(), "access", result.error().message);
            return;
        }
        if (on_write) on_write();
        WriteJson(res, "200 OK", json{{"mod_id", mod_id},
                                      {"user_ids", user_ids}});
    });
}

void WorkshopController::HandleList(AppResponse* res, AppRequest* req) {
    if (!Enabled(res)) return;
    const std::optional<Viewer> viewer = RequireViewer(res, req);
    if (!viewer) return;
    const ws::WorkshopViewer scope{viewer->user_id, viewer->username};

    // INFO: `scope` and `sort` are closed sets; an unknown value is a client
    //       bug, so it is refused instead of read as the default.
    const std::string list_scope(req->getQuery("scope"));
    const std::string sort(req->getQuery("sort"));
    if ((!list_scope.empty() && list_scope != "browse" && list_scope != "mine") ||
        (!sort.empty() && sort != "updated" && sort != "newest" && sort != "name")) {
        WriteError(res, "400 Bad Request", "bad_query",
                   "scope is browse or mine; sort is updated, newest or name");
        return;
    }
    const std::string tag = LowerAscii(std::string(req->getQuery("tag")));
    const std::string needle = LowerAscii(std::string(req->getQuery("q")));

    std::vector<ws::WorkshopMod> rows = store_.ListFor(scope);
    // INFO: `browse` shows approved rows of any author, own ones included.
    //       `mine` shows every own row, any status. No `scope` is the old reply.
    std::vector<const ws::WorkshopMod*> in_scope;
    for (const ws::WorkshopMod& mod : rows) {
        const bool own = mod.owner_user_id == viewer->user_id;
        if (list_scope == "mine" && !own) continue;
        if (list_scope == "browse" && mod.status != "published") continue;
        in_scope.push_back(&mod);
    }
    json facets{{"tags", TagFacets(in_scope)}};

    std::vector<const ws::WorkshopMod*> matched;
    for (const ws::WorkshopMod* mod : in_scope) {
        const auto& tags = mod->identity.tags;
        if (!tag.empty() && std::find(tags.begin(), tags.end(), tag) == tags.end()) continue;
        if (!MatchesSearch(*mod, needle)) continue;
        matched.push_back(mod);
    }
    if (sort == "newest") {
        std::stable_sort(matched.begin(), matched.end(), [](const auto* a, const auto* b) {
            return a->published_s > b->published_s;
        });
    } else if (sort == "name") {
        std::stable_sort(matched.begin(), matched.end(), [](const auto* a, const auto* b) {
            return LowerAscii(a->identity.name) < LowerAscii(b->identity.name);
        });
    }  // INFO: `updated` and no sort keep the store order, newest update first.

    json items = json::array();
    for (const ws::WorkshopMod* mod : matched) {
        items.push_back(ModJson(*mod, mod->owner_user_id == viewer->user_id));
    }
    // INFO: paging is a later phase; the reply already has its final shape, so
    //       one page holds every matching row. An empty list still reports a
    //       positive page size, so a client that divides by it does not see 0.
    const std::size_t total = items.size();
    const std::size_t page_size = total > 0 ? total : 1;
    WriteJson(res, "200 OK", json{{"schema", kListReplySchema},
                                  {"total", total},
                                  {"page", 1},
                                  {"page_size", page_size},
                                  {"facets", std::move(facets)},
                                  {"items", std::move(items)}});
}

void WorkshopController::HandleDetail(AppResponse* res, AppRequest* req) {
    if (!Enabled(res)) return;
    const std::optional<Viewer> viewer = RequireViewer(res, req);
    if (!viewer) return;
    const std::string mod_id(req->getParameter(0));
    const auto mod = store_.Get(mod_id);
    if (!mod) {
        NotFound(res);
        return;
    }
    const ws::WorkshopViewer scope{viewer->user_id, viewer->username};
    if (!store_.CanUse(scope, mod_id)) {
        NotFound(res);
        return;
    }
    json versions = json::array();
    for (const ws::WorkshopVersion& version : store_.Versions(mod_id)) {
        versions.push_back(json{{"version", version.version},
                                {"bundle_hash", version.bundle_hash},
                                {"bundle_bytes", version.bundle_bytes},
                                {"created_s", version.created_s}});
    }
    const bool owned = mod->owner_user_id == viewer->user_id;
    json body = ModJson(*mod, owned);
    body["versions"] = std::move(versions);
    auto owner = db_.QueryOne("SELECT username FROM users WHERE id = ?;",
                              {mod->owner_user_id});
    if (owner && owner->has_value()) {
        body["owner"] = owner->value().Get<std::string>("username");
    }
    if (owned) {
        json user_ids = json::array();
        auto rows = db_.Query(
            "SELECT user_id FROM workshop_access WHERE mod_id = ? "
            "ORDER BY user_id;",
            {mod_id});
        if (rows) {
            for (const DbRow& row : *rows) {
                user_ids.push_back(row.Get<int>("user_id"));
            }
        }
        body["user_ids"] = std::move(user_ids);
    }
    WriteJson(res, "200 OK", body);
}

const std::string* WorkshopController::CachedArt(std::string_view hash) {
    auto found = art_cache_.find(std::string(hash));
    if (found == art_cache_.end()) return nullptr;
    art_order_.splice(art_order_.begin(), art_order_, found->second.order);
    return &found->second.bytes;
}

void WorkshopController::RememberArt(const std::string& hash, std::string bytes) {
    if (bytes.size() > kMaxArtCacheBytes) return;
    auto found = art_cache_.find(hash);
    if (found != art_cache_.end()) {
        art_cache_bytes_ -= found->second.bytes.size();
        art_order_.erase(found->second.order);
        art_cache_.erase(found);
    }
    art_order_.push_front(hash);
    art_cache_bytes_ += bytes.size();
    art_cache_.emplace(hash, ArtCacheEntry{std::move(bytes), art_order_.begin()});
    while (art_cache_.size() > kMaxArtCacheEntries ||
           art_cache_bytes_ > kMaxArtCacheBytes) {
        const std::string& victim = art_order_.back();
        auto entry = art_cache_.find(victim);
        art_cache_bytes_ -= entry->second.bytes.size();
        art_cache_.erase(entry);
        art_order_.pop_back();
    }
}

void WorkshopController::HandleArt(AppResponse* res, AppRequest* req) {
    if (!Enabled(res)) return;
    const std::optional<Viewer> viewer = RequireViewer(res, req);
    if (!viewer) return;
    const std::string mod_id(req->getParameter(0));
    const std::string hash(req->getParameter(1));
    const auto mod = store_.Get(mod_id);
    const ws::WorkshopViewer scope{viewer->user_id, viewer->username};
    // INFO: the same gate as the detail route, so art never outlives the
    //       visibility of its mod. Only a hash the current row names is served,
    //       and only in its canonical hex form, so no request reaches a path.
    if (!mod || !IsArtHash(hash) || !store_.CanUse(scope, mod_id)) {
        NotFound(res);
        return;
    }
    const ws::WorkshopIdentity& identity = mod->identity;
    const bool named = hash == identity.capsule_hash ||
        std::find(identity.gallery_hashes.begin(), identity.gallery_hashes.end(),
                  hash) != identity.gallery_hashes.end();
    if (!named) {
        NotFound(res);
        return;
    }
    const std::string etag = "\"" + hash + "\"";
    // INFO: the ETag is the content hash, so a matching `If-None-Match` answers
    //       304 before a bundle read. The cache below repeats the headers.
    if (IfNoneMatch(req->getHeader("if-none-match"), etag)) {
        res->writeStatus("304 Not Modified")
           ->writeHeader("ETag", etag)
           ->writeHeader("Cache-Control", kArtCacheControl)
           ->writeHeader("X-Content-Type-Options", "nosniff")
           ->end();
        return;
    }
    if (const std::string* cached = CachedArt(hash)) {
        res->writeStatus("200 OK")
           ->writeHeader("Content-Type", "image/png")
           ->writeHeader("Cache-Control", kArtCacheControl)
           ->writeHeader("ETag", etag)
           ->writeHeader("X-Content-Type-Options", "nosniff")
           ->end(*cached);
        return;
    }
    const auto body = objects_.Fetch(mod->mod_id, mod->owner_user_id,
                                     mod->version, mod->bundle_hash);
    const auto bundle = body ? ws::ParseBundle(*body)
                             : std::unexpected(body.error());
    const ws::BundleFile* file = bundle ? ws::FindArtFile(*bundle, hash) : nullptr;
    if (!file) {
        NotFound(res);
        return;
    }
    RememberArt(hash, file->bytes);
    res->writeStatus("200 OK")
       ->writeHeader("Content-Type", "image/png")
       ->writeHeader("Cache-Control", kArtCacheControl)
       ->writeHeader("ETag", etag)
       ->writeHeader("X-Content-Type-Options", "nosniff")
       ->end(file->bytes);
}

void WorkshopController::HandleDelete(AppResponse* res, AppRequest* req) {
    if (!Enabled(res)) return;
    const std::optional<Viewer> viewer = RequireViewer(res, req);
    if (!viewer) return;
    const std::string mod_id(req->getParameter(0));
    const auto doomed = store_.Get(mod_id);
    auto result = store_.Delete(mod_id, viewer->user_id);
    if (!result) {
        NotFound(res);
        return;
    }
    // INFO: the registry rows are gone, so their objects must go too; version
    //       rows are deleted with the mod.
    (void)objects_.RemoveModObjects(mod_id, viewer->user_id);
    if (on_write) on_write();
    if (doomed) RetireCopy(doomed->mod_id, doomed->version, doomed->bundle_hash);
    WriteJson(res, "200 OK", json{{"mod_id", mod_id}, {"deleted", true}});
}

void WorkshopController::HandleReview(AppResponse* res, AppRequest* req) {
    if (!Enabled(res)) return;
    if (!AuthoriseReviewer(res, req)) return;
    const std::string mod_id(req->getParameter(0));
    ReadSmallJson(res, req, [this, res, mod_id](const json& request) {
        if (!request.contains("status") || !request["status"].is_string()) {
            WriteError(res, "400 Bad Request", "bad_json",
                       "body must be {status}");
            return;
        }
        const std::string status = request["status"].get<std::string>();
        auto result = store_.SetStatus(mod_id, status);
        if (!result) {
            const std::string code = result.error().HttpStatus();
            WriteError(res, code.c_str(), "status", result.error().message);
            return;
        }
        // INFO: a review either drops the copy or names it again.
        if (on_write) on_write();
        SyncCopyState(mod_id);
        Logger::Info("[Workshop] reviewed ", mod_id, " as ", status);
        WriteJson(res, "200 OK", json{{"mod_id", mod_id}, {"status", status}});
    });
}

void WorkshopController::HandleRollback(AppResponse* res, AppRequest* req) {
    if (!Enabled(res)) return;
    if (!AuthoriseReviewer(res, req)) return;
    const std::string mod_id(req->getParameter(0));
    ReadSmallJson(res, req, [this, res, mod_id](const json& request) {
        if (!request.contains("version") || !request["version"].is_string()) {
            WriteError(res, "400 Bad Request", "bad_json",
                       "body must be {version}");
            return;
        }
        const std::string version = request["version"].get<std::string>();
        const auto before = store_.Get(mod_id);
        // INFO: a rollback names a different bundle, so its art must come from
        //       that bundle. A missing or unreadable one drops the pictures,
        //       and the generated capsule shows instead of a broken image.
        ws::BundleArt art;
        const auto target = store_.Version(mod_id, version);
        if (before && target) {
            const auto body = objects_.Fetch(mod_id, before->owner_user_id,
                                             version, target->bundle_hash);
            if (!body) {
                Logger::Warn("[Workshop] rollback art for ", mod_id, "@", version,
                             ": bundle unreadable: ", body.error().message);
            } else if (const auto bundle = ws::ParseBundle(*body); !bundle) {
                Logger::Warn("[Workshop] rollback art for ", mod_id, "@", version,
                             ": bundle invalid: ", bundle.error().message);
            } else if (const auto checked = ws::ValidateBundleArt(*bundle);
                       !checked) {
                Logger::Warn("[Workshop] rollback art for ", mod_id, "@", version,
                             ": art ignored: ", checked.error().message);
            } else {
                art = *checked;
            }
        }
        auto result = store_.RollbackTo(mod_id, version, art.capsule_hash,
                                        art.gallery_hashes);
        if (!result) {
            const std::string code = result.error().HttpStatus();
            WriteError(res, code.c_str(), "version", result.error().message);
            return;
        }
        if (on_write) on_write();
        // INFO: the old current copy is no longer named, and the version the
        //       rollback points at may already sit on disk.
        if (before) {
            const auto after = store_.Get(mod_id);
            const bool moved = !after || after->version != before->version
                || after->bundle_hash != before->bundle_hash;
            if (moved) {
                RetireCopy(before->mod_id, before->version,
                           before->bundle_hash);
            }
        }
        SyncCopyState(mod_id);
        Logger::Info("[Workshop] rolled ", mod_id, " back to ", version);
        WriteJson(res, "200 OK", json{{"mod_id", mod_id}, {"version", version}});
    });
}
