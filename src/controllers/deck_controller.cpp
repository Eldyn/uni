#include <controllers/deck_controller.hpp>

#include <common/env.hpp>
#include <common/http.hpp>
#include <database.hpp>
#include <logger.hpp>
#include <services/auth_service.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

/**
 * @file deck_controller.cpp
 * @brief Wire glue for the deck API: resolve the session, resolve the deck,
 *        then delegate the rules to `DeckStore` and `DeckService`.
 *
 * Every id route reads the deck through `DeckStore::Get(id, viewer)` before it
 * touches the payload. That order is the no-existence-leak rule (design D13):
 * hidden, deleted and never-created decks answer the one 404 body.
 */

using json = nlohmann::json;

namespace {

/** @brief The documented body limit for a deck payload. */
constexpr std::size_t kMaxDeckBodyBytes = 32 * 1024;

// INFO: A page load without a session is a browser navigation, not an API
//       call. Answer it like any unknown SPA route: send the browser to the
//       root. A write keeps the JSON 401 so a fetch cannot follow the redirect
//       and mistake the HTML it gets back for a successful save.
bool RedirectAnonymousGet(AppResponse* res, AppRequest* req) {
    if (!http::IsGetMethod(req->getMethod())) return false;
    res->writeStatus("302 Found")
       ->writeHeader("Location", "/")
       ->end();
    return true;
}

// INFO: Transport cap above kMaxDeckBodyBytes so the handler owns the 32 KiB
//       rule and answers 400; ReadBody's own cap only stops runaway uploads
//       (413).
constexpr std::size_t kReadBodyCapBytes = 64 * 1024;

/** @brief The one body every invisible or missing deck answers (D13). */
constexpr const char* kNotFoundBody =
    R"({"error":"not_found","detail":"deck not found"})";

/** @brief A `{lobby_id}` save by a caller outside that lobby. */
constexpr const char* kLobbyNotFoundBody =
    R"({"error":"not_found","detail":"lobby not found"})";

/** @brief Guests are the only identities whose name carries a '#'. */
bool IsGuest(const std::string& username) {
    return username.starts_with("Guest#");
}

/** @brief Session token: auth_token first, then ws_token for guests/embeds. */
std::optional<std::string> SessionToken(AppRequest* req) {
    std::string_view cookies = req->getHeader("cookie");
    auto token = http::GetCookieValue(cookies, "auth_token");
    if (!token || token->empty()) {
        token = http::GetCookieValue(cookies, "ws_token");
    }
    if (!token || token->empty()) return std::nullopt;
    return token;
}

/** @brief Write `body` with `status` and a JSON content type. */
void WriteJson(AppResponse* res, const char* status, const json& body) {
    res->writeStatus(status)
       ->writeHeader("Content-Type", "application/json")
       ->end(body.dump());
}

/** @brief Write `{ "error": code, "detail": detail }` with `status`. */
void WriteError(AppResponse* res, const char* status, const std::string& code,
                const std::string& detail) {
    WriteJson(res, status, json{{"error", code}, {"detail", detail}});
}

/** @brief Write the shared 404 body for every unreadable deck. */
void WriteNotFound(AppResponse* res) {
    res->writeStatus("404 Not Found")
       ->writeHeader("Content-Type", "application/json")
       ->end(kNotFoundBody);
}

/** @brief One positive decimal path parameter, or nullopt for any other shape. */
std::optional<int> ParseDeckId(std::string_view raw) {
    if (raw.empty()) return std::nullopt;
    int value = 0;
    const auto [ptr, ec] =
        std::from_chars(raw.data(), raw.data() + raw.size(), value);
    if (ec != std::errc() || ptr != raw.data() + raw.size() || value <= 0) {
        return std::nullopt;
    }
    return value;
}

/** @brief True for the 8-character share-code alphabet (design D11). */
bool IsShareCodeShape(std::string_view code) {
    if (code.size() != 8) return false;
    constexpr std::string_view kAlphabet = "23456789ABCDEFGHJKMNPQRSTUVWXYZ";
    return std::all_of(code.begin(), code.end(), [kAlphabet](char c) {
        return kAlphabet.find(c) != std::string_view::npos;
    });
}

/** @brief One decimal query parameter: `fallback` when absent, nullopt when malformed. */
std::optional<int> QueryInt(AppRequest* req, std::string_view key, int fallback) {
    const std::string_view raw = req->getQuery(key);
    if (raw.empty()) return fallback;

    int value = 0;
    const auto [ptr, ec] =
        std::from_chars(raw.data(), raw.data() + raw.size(), value);
    if (ec != std::errc() || ptr != raw.data() + raw.size()) return std::nullopt;
    return value;
}

/** @brief The `X-Request-Id` header, empty when absent. */
std::string RequestId(AppRequest* req) {
    return std::string(req->getHeader("x-request-id"));
}

/** @brief `name` with " (copy)" appended inside the 64-character limit. */
std::string CopyName(const std::string& name) {
    constexpr std::size_t kSuffix = 7;  // " (copy)"
    const std::size_t max_points =
        static_cast<std::size_t>(uni::decks::kMaxDeckNameLength) - kSuffix;

    std::string base;
    std::size_t points = 0;
    for (std::size_t i = 0; i < name.size() && points < max_points;) {
        const unsigned char c = static_cast<unsigned char>(name[i]);
        std::size_t width = 1;
        if ((c & 0xE0) == 0xC0) width = 2;
        else if ((c & 0xF0) == 0xE0) width = 3;
        else if ((c & 0xF8) == 0xF0) width = 4;
        base.append(name, i, width);
        i += width;
        ++points;
    }
    return base + " (copy)";
}

}  // namespace

DeckController::DeckController(HttpRouter& router, uni::decks::DeckStore& store,
                                AvailabilityProvider available_mods,
                                StagedModsProvider staged_mods,
                                ShareLimits share_limits)
    : store_(store), available_mods_(std::move(available_mods)),
      staged_mods_(std::move(staged_mods)), share_limits_(share_limits),
      share_ip_limiter_(share_limits.per_ip.capacity,
                        share_limits.per_ip.refill_per_sec),
      share_user_limiter_(share_limits.per_user.capacity,
                          share_limits.per_user.refill_per_sec),
      trust_proxy_(Env::Get("TRUST_PROXY", "0") != "0") {
    RegisterRoutes(router);
}

void DeckController::RegisterRoutes(HttpRouter& router) {
    router.Get("/decks", [this](AppResponse* res, AppRequest* req) {
        HandleList(res, req);
    });
    router.Get("/decks/slots", [this](AppResponse* res, AppRequest* req) {
        HandleSlots(res, req);
    });
    router.Post("/decks/slots/unlock", [this](AppResponse* res, AppRequest* req) {
        HandleUnlockSlot(res, req);
    });
    router.Get("/decks/shared/:code", [this](AppResponse* res, AppRequest* req) {
        HandleSharedGet(res, req);
    });
    router.Get("/decks/:id", [this](AppResponse* res, AppRequest* req) {
        HandleGet(res, req);
    });
    router.Post("/decks", [this](AppResponse* res, AppRequest* req) {
        HandleCreate(res, req);
    });
    router.Post("/decks/shared/:code/copy",
                [this](AppResponse* res, AppRequest* req) {
        HandleSharedCopy(res, req);
    });
    router.Post("/decks/:id/visibility",
                [this](AppResponse* res, AppRequest* req) {
        HandleSetVisibility(res, req);
    });
    router.Post("/decks/:id/copy", [this](AppResponse* res, AppRequest* req) {
        HandleCopy(res, req);
    });
    router.Post("/decks/:id/share", [this](AppResponse* res, AppRequest* req) {
        HandleShareMint(res, req);
    });
    router.Put("/decks/:id", [this](AppResponse* res, AppRequest* req) {
        HandleUpdate(res, req);
    });
    router.Delete("/decks/:id", [this](AppResponse* res, AppRequest* req) {
        HandleDelete(res, req);
    });
    router.Delete("/decks/:id/share",
                  [this](AppResponse* res, AppRequest* req) {
        HandleShareRevoke(res, req);
    });
}

std::optional<DeckController::Viewer> DeckController::RequireViewer(
    AppResponse* res, AppRequest* req, bool write) {
    const std::optional<std::string> token = SessionToken(req);
    if (!token) {
        if (RedirectAnonymousGet(res, req)) return std::nullopt;
        WriteError(res, "401 Unauthorized", "unauthorised",
                   "a session is required");
        return std::nullopt;
    }

    auto payload = AuthService::VerifyToken(*token);
    if (!payload) {
        if (RedirectAnonymousGet(res, req)) return std::nullopt;
        WriteError(res, "401 Unauthorized", "unauthorised",
                   "a session is required");
        return std::nullopt;
    }

    if (write && (!AuthService::IsFullMember(payload->username)
                  || IsGuest(payload->username))) {
        WriteError(res, "403 Forbidden", "guest",
                   "a verified account is required");
        return std::nullopt;
    }

    auto user_id = UserIdFor(payload->username);
    if (!user_id) {
        WriteError(res, "500 Internal Server Error", "internal",
                   "could not resolve the account");
        return std::nullopt;
    }

    if (write && *user_id <= 0) {
        WriteError(res, "403 Forbidden", "guest",
                   "a verified account is required");
        return std::nullopt;
    }
    return Viewer{payload->username, *user_id};
}

Result<int> DeckController::UserIdFor(const std::string& username) const {
    auto row = Database::Get().QueryOne(
        "SELECT id FROM users WHERE username = ?;", {username});
    if (!row) return std::unexpected(row.error());
    if (!row->has_value()) return 0;
    return (*row)->Get<int>("id");
}

std::string DeckController::UsernameFor(int user_id) const {
    auto row = Database::Get().QueryOne(
        "SELECT username FROM users WHERE id = ?;", {user_id});
    if (!row || !row->has_value()) return {};
    return (*row)->GetOr<std::string>("username", "");
}

std::optional<uni::decks::DeckRow> DeckController::VisibleDeck(
    AppResponse* res, int deck_id, const Viewer& viewer) {
    auto row = store_.Get(deck_id, viewer.user_id);
    if (!row) {
        if (row.error().code == Error::Code::kNotFound) {
            // INFO: the real reason stays in the log, never in the answer.
            Logger::HTTP("[Decks] hidden or missing deck ", deck_id,
                         " for user ", viewer.username);
            WriteNotFound(res);
        } else {
            WriteError(res, "500 Internal Server Error", "internal",
                       "could not read the deck");
        }
        return std::nullopt;
    }
    return *row;
}

std::optional<uni::decks::DeckRow> DeckController::OwnedDeck(
    AppResponse* res, int deck_id, const Viewer& viewer) {
    auto row = VisibleDeck(res, deck_id, viewer);
    if (!row) return std::nullopt;
    if (row->owner_user_id != viewer.user_id) {
        // INFO: a visible deck the caller does not own is not theirs to act
        //       on; the store answers a non-owned write as not found too.
        WriteNotFound(res);
        return std::nullopt;
    }
    return row;
}

uni::decks::DeckAvailability DeckController::AvailabilityOf(
    const uni::decks::DeckRow& deck, const std::string& username) const {
    const std::vector<std::string> available =
        available_mods_ ? available_mods_(username) : std::vector<std::string>{};
    return uni::decks::Availability(deck, available);
}

bool DeckController::AllowShareLookup(AppResponse* res, AppRequest* req,
                                      const Viewer& viewer) {
    const std::string ip = http::GetClientIp(res, req, trust_proxy_);
    // INFO: both buckets are always consumed. A request denied by one still
    //       spends from the other, so neither limit can be bypassed by
    //       leaning on the other.
    const bool ip_ok   = share_ip_limiter_.Allow("ip:" + ip);
    const bool user_ok = share_user_limiter_.Allow("user:" + viewer.username);
    if (ip_ok && user_ok) return true;

    res->writeStatus("429 Too Many Requests")
       ->writeHeader("Retry-After", std::to_string(RetryAfterSeconds()))
       ->writeHeader("Content-Type", "application/json")
       ->end(json{{"error", "rate_limited"},
                  {"detail", "too many share-code lookups"}}
                 .dump());
    return false;
}

int DeckController::RetryAfterSeconds() const {
    const double refill = std::min(share_limits_.per_ip.refill_per_sec,
                                   share_limits_.per_user.refill_per_sec);
    if (refill <= 0.0) return 60;
    return std::max(1, static_cast<int>(std::ceil(1.0 / refill)));
}

void DeckController::WriteMissingMods(
    AppResponse* res, const uni::decks::DeckAvailability& availability) {
    WriteJson(res, "403 Forbidden",
              json{{"error", "missing_mods"},
                   {"detail", "the deck needs mods this account does not own"},
                   {"missing_mods", availability.missing_mods}});
}

void DeckController::WriteStoreError(AppResponse* res, const Error& error) {
    switch (error.code) {
        case Error::Code::kNotFound:
            WriteNotFound(res);
            return;
        case Error::Code::kConflict:
            WriteError(res, "409 Conflict", "slots_full", error.message);
            return;
        case Error::Code::kInvalidInput:
        case Error::Code::kBadRequest:
            WriteError(res, "400 Bad Request", "invalid_input", error.message);
            return;
        default:
            WriteError(res, "500 Internal Server Error", "internal",
                       "could not save the deck");
            return;
    }
}

std::optional<uni::decks::DeckRow> DeckController::ParseDeckBody(
    AppResponse* res, const json& body, const uni::decks::DeckRow* existing) const {
    if (!body.is_object()) {
        WriteError(res, "400 Bad Request", "bad_json",
                   "deck body must be a JSON object");
        return std::nullopt;
    }

    uni::decks::DeckRow deck;
    if (!body.contains("name") || !body["name"].is_string()) {
        WriteError(res, "400 Bad Request", "bad_json",
                   "name is required and must be a string");
        return std::nullopt;
    }
    deck.name = body["name"].get<std::string>();

    if (body.contains("description")) {
        if (!body["description"].is_string()) {
            WriteError(res, "400 Bad Request", "bad_json",
                       "description must be a string");
            return std::nullopt;
        }
        deck.description = body["description"].get<std::string>();
    }

    if (body.contains("visibility")) {
        if (!body["visibility"].is_string()) {
            WriteError(res, "400 Bad Request", "bad_json",
                       "visibility must be a string");
            return std::nullopt;
        }
        deck.visibility = body["visibility"].get<std::string>();
    } else if (existing != nullptr) {
        // INFO: a PUT without a visibility keeps the stored one rather than
        //       silently making a public deck private.
        deck.visibility = existing->visibility;
    }

    if (!body.contains("base_deck") || !body["base_deck"].is_string()) {
        WriteError(res, "400 Bad Request", "bad_json",
                   "base_deck is required and must be a string");
        return std::nullopt;
    }
    deck.base_deck = body["base_deck"].get<std::string>();

    if (!body.contains("mods") || !body["mods"].is_array()) {
        WriteError(res, "400 Bad Request", "bad_json",
                   "mods is required and must be an array of strings");
        return std::nullopt;
    }
    for (const json& mod : body["mods"]) {
        if (!mod.is_string()) {
            WriteError(res, "400 Bad Request", "bad_json",
                       "mods must be an array of strings");
            return std::nullopt;
        }
        deck.mods.push_back(mod.get<std::string>());
    }

    if (body.contains("overrides")) {
        if (!body["overrides"].is_object()) {
            WriteError(res, "400 Bad Request", "bad_json",
                       "overrides must be an object");
            return std::nullopt;
        }
        deck.overrides = body["overrides"];
    } else {
        deck.overrides = {{"cards", json::object()},
                          {"settings", json::object()}};
    }
    return deck;
}

bool DeckController::ResolveDeck(AppResponse* res, const uni::decks::DeckRow& deck,
                                 const std::string& username) {
    if (!staged_mods_) return true;
    const std::shared_ptr<const std::vector<match::modload::LoadedMod>> staged =
        staged_mods_(username, deck.mods);
    if (!staged) {
        WriteError(res, "500 Internal Server Error", "internal",
                   "could not stage the deck's mods");
        return false;
    }

    auto resolved = uni::decks::Resolve(deck, *staged);
    if (!resolved) {
        WriteError(res, "400 Bad Request", "invalid_input",
                   resolved.error().message);
        return false;
    }
    return true;
}

void DeckController::CopyInto(AppResponse* res,
                              const uni::decks::DeckRow& source,
                              const Viewer& viewer) {
    const uni::decks::DeckAvailability availability =
        AvailabilityOf(source, viewer.username);
    if (!availability.ok) {
        WriteMissingMods(res, availability);
        return;
    }

    uni::decks::DeckRow copy;
    copy.name        = CopyName(source.name);
    copy.description = source.description;
    copy.visibility  = "private";
    copy.base_deck   = source.base_deck;
    copy.mods        = source.mods;
    copy.overrides   = source.overrides;
    copy.copy_of     = source.id;

    if (!ResolveDeck(res, copy, viewer.username)) return;

    auto created = store_.Create(viewer.user_id, copy);
    if (!created) {
        WriteStoreError(res, created.error());
        return;
    }

    auto stored = store_.Get(*created, viewer.user_id);
    if (!stored) {
        WriteError(res, "500 Internal Server Error", "internal",
                   "could not read the copied deck");
        return;
    }
    WriteDeck(res, "201 Created", *stored, viewer);
}

void DeckController::WriteDeck(AppResponse* res, const char* status,
                               const uni::decks::DeckRow& row,
                               const Viewer& viewer) {
    const std::string owner = UsernameFor(row.owner_user_id);
    const uni::decks::DeckAvailability availability =
        AvailabilityOf(row, viewer.username);
    WriteJson(res, status,
              json{{"deck", DeckJson(row, viewer, owner, availability)}});
}

json DeckController::DeckJson(const uni::decks::DeckRow& row,
                              const Viewer& viewer, const std::string& owner,
                              const uni::decks::DeckAvailability& availability) const {
    json copy_of = nullptr;
    if (row.copy_of.has_value()) copy_of = *row.copy_of;

    return json{
        {"deck_id", row.id},
        {"name", row.name},
        {"description", row.description},
        {"visibility", row.visibility},
        {"base_deck", row.base_deck},
        {"mods", row.mods},
        {"overrides", row.overrides},
        {"copy_of", copy_of},
        {"shared", row.share_code.has_value()},
        {"owned", row.owner_user_id == viewer.user_id},
        {"owner", owner},
        {"availability", {{"ok", availability.ok},
                          {"missing_mods", availability.missing_mods}}},
        {"created_s", row.created_s},
        {"updated_s", row.updated_s},
    };
}

void DeckController::HandleList(AppResponse* res, AppRequest* req) {
    auto viewer = RequireViewer(res, req, false);
    if (!viewer) return;

    uni::decks::DeckFilter filter;
    filter.query = std::string(req->getQuery("q"));

    const std::string visibility(req->getQuery("visibility"));
    if (!visibility.empty()) filter.visibility = visibility;

    const std::string owner(req->getQuery("owner"));
    if (!owner.empty()) {
        if (owner == "me") {
            filter.owner = viewer->user_id;
        } else {
            auto owner_id = UserIdFor(owner);
            if (!owner_id) {
                WriteError(res, "500 Internal Server Error", "internal",
                           "could not resolve the owner filter");
                return;
            }
            filter.owner = *owner_id;
        }
    }
    const std::string scope(req->getQuery("scope"));
    if (!scope.empty()) filter.scope = scope;

    const auto limit  = QueryInt(req, "limit", filter.limit);
    const auto offset = QueryInt(req, "offset", 0);
    if (!limit || !offset) {
        WriteError(res, "400 Bad Request", "invalid_input",
                   "limit and offset must be whole numbers");
        return;
    }
    filter.limit  = *limit;
    filter.offset = *offset;

    auto rows = store_.ListFor(viewer->user_id, filter);
    if (!rows) {
        WriteStoreError(res, rows.error());
        return;
    }

    const std::vector<std::string> available =
        available_mods_ ? available_mods_(viewer->username)
                        : std::vector<std::string>{};
    json decks = json::array();
    for (const uni::decks::DeckRow& row : *rows) {
        decks.push_back(DeckJson(row, *viewer, row.owner_username,
                                 uni::decks::Availability(row, available)));
    }

    // INFO: total counts the whole filter, not the page. Only the first page
    //       pays for it; later pages leave it out and the client keeps its own.
    json body{{"decks", decks}, {"limit", filter.limit},
              {"offset", filter.offset}};
    if (filter.offset == 0) {
        auto total = store_.CountFor(viewer->user_id, filter);
        if (!total) {
            WriteStoreError(res, total.error());
            return;
        }
        body["total"] = *total;
    }
    WriteJson(res, "200 OK", body);
}

void DeckController::HandleGet(AppResponse* res, AppRequest* req) {
    auto viewer = RequireViewer(res, req, false);
    if (!viewer) return;

    const auto deck_id = ParseDeckId(req->getParameter(0));
    if (!deck_id) {
        WriteNotFound(res);
        return;
    }
    auto row = VisibleDeck(res, *deck_id, *viewer);
    if (!row) return;
    WriteDeck(res, "200 OK", *row, *viewer);
}

void DeckController::HandleCreate(AppResponse* res, AppRequest* req) {
    auto viewer = RequireViewer(res, req, true);
    if (!viewer) return;

    http::ReadBody(res, kReadBodyCapBytes,
                   [this, res, viewer = *viewer](const std::string& body) {
        if (body.size() > kMaxDeckBodyBytes) {
            WriteError(res, "400 Bad Request", "bad_json",
                       "deck body too large");
            return;
        }

        const json request = json::parse(body, nullptr, false);
        if (request.is_object() && request.contains("lobby_id")) {
            if (!lobby_deck_) {
                WriteError(res, "501 Not Implemented", "not_implemented",
                           "saving a lobby as a deck is not available yet");
                return;
            }
            if (!request["lobby_id"].is_number_integer()
                || request["lobby_id"].get<int>() <= 0) {
                WriteError(res, "400 Bad Request", "bad_json",
                           "lobby_id must be a positive integer");
                return;
            }
            auto source =
                lobby_deck_(request["lobby_id"].get<int>(), viewer.username);
            if (!source) {
                if (source.error().code == Error::Code::kNotFound) {
                    res->writeStatus("404 Not Found")
                       ->writeHeader("Content-Type", "application/json")
                       ->end(kLobbyNotFoundBody);
                } else {
                    WriteStoreError(res, source.error());
                }
                return;
            }
            uni::decks::DeckRow deck = *source;
            if (request.contains("name")) {
                if (!request["name"].is_string()) {
                    WriteError(res, "400 Bad Request", "bad_json",
                               "name must be a string");
                    return;
                }
                deck.name = request["name"].get<std::string>();
            }
            if (request.contains("description")) {
                if (!request["description"].is_string()) {
                    WriteError(res, "400 Bad Request", "bad_json",
                               "description must be a string");
                    return;
                }
                deck.description = request["description"].get<std::string>();
            }
            if (deck.name.empty()) deck.name = "Lobby deck";
            if (request.contains("visibility")) {
                if (!request["visibility"].is_string()
                    || !uni::decks::IsValidDeckVisibility(
                        request["visibility"].get<std::string>())) {
                    WriteError(res, "400 Bad Request", "bad_json",
                               "visibility must be private, friends or public");
                    return;
                }
                deck.visibility = request["visibility"].get<std::string>();
            }
            SaveNewDeck(res, viewer, deck);
            return;
        }

        auto deck = ParseDeckBody(res, request, nullptr);
        if (!deck) return;
        SaveNewDeck(res, viewer, *deck);
    });
}

void DeckController::SaveNewDeck(AppResponse* res, const Viewer& viewer,
                                 const uni::decks::DeckRow& deck) {
    const uni::decks::DeckAvailability availability =
        AvailabilityOf(deck, viewer.username);
    if (!availability.ok) {
        WriteMissingMods(res, availability);
        return;
    }
    if (!ResolveDeck(res, deck, viewer.username)) return;

    auto created = store_.Create(viewer.user_id, deck);
    if (!created) {
        WriteStoreError(res, created.error());
        return;
    }
    auto stored = store_.Get(*created, viewer.user_id);
    if (!stored) {
        WriteError(res, "500 Internal Server Error", "internal",
                   "could not read the new deck");
        return;
    }
    WriteDeck(res, "201 Created", *stored, viewer);
}

void DeckController::HandleUpdate(AppResponse* res, AppRequest* req) {
    auto viewer = RequireViewer(res, req, true);
    if (!viewer) return;

    const auto deck_id = ParseDeckId(req->getParameter(0));
    if (!deck_id) {
        WriteNotFound(res);
        return;
    }
    auto existing = OwnedDeck(res, *deck_id, *viewer);
    if (!existing) return;

    http::ReadBody(res, kReadBodyCapBytes,
                   [this, res, viewer = *viewer, deck_id = *deck_id,
                    existing = *existing](const std::string& body) {
        if (body.size() > kMaxDeckBodyBytes) {
            WriteError(res, "400 Bad Request", "bad_json",
                       "deck body too large");
            return;
        }

        const json request = json::parse(body, nullptr, false);
        auto deck = ParseDeckBody(res, request, &existing);
        if (!deck) return;

        const uni::decks::DeckAvailability availability =
            AvailabilityOf(*deck, viewer.username);
        if (!availability.ok) {
            WriteMissingMods(res, availability);
            return;
        }
        if (!ResolveDeck(res, *deck, viewer.username)) return;

        if (VoidResult updated = store_.Update(viewer.user_id, deck_id, *deck);
            !updated) {
            WriteStoreError(res, updated.error());
            return;
        }
        auto stored = store_.Get(deck_id, viewer.user_id);
        if (!stored) {
            WriteError(res, "500 Internal Server Error", "internal",
                       "could not read the updated deck");
            return;
        }
        WriteDeck(res, "200 OK", *stored, viewer);
    });
}

void DeckController::HandleDelete(AppResponse* res, AppRequest* req) {
    auto viewer = RequireViewer(res, req, true);
    if (!viewer) return;

    const auto deck_id = ParseDeckId(req->getParameter(0));
    if (!deck_id) {
        WriteNotFound(res);
        return;
    }
    if (!OwnedDeck(res, *deck_id, *viewer)) return;

    if (VoidResult removed = store_.Delete(viewer->user_id, *deck_id); !removed) {
        WriteStoreError(res, removed.error());
        return;
    }
    WriteJson(res, "200 OK",
              json{{"deck_id", *deck_id}, {"deleted", true}});
}

void DeckController::HandleSetVisibility(AppResponse* res, AppRequest* req) {
    auto viewer = RequireViewer(res, req, true);
    if (!viewer) return;

    const auto deck_id = ParseDeckId(req->getParameter(0));
    if (!deck_id) {
        WriteNotFound(res);
        return;
    }
    if (!OwnedDeck(res, *deck_id, *viewer)) return;

    http::ReadBody(res, kReadBodyCapBytes,
                   [this, res, viewer = *viewer,
                    deck_id = *deck_id](const std::string& body) {
        if (body.size() > kMaxDeckBodyBytes) {
            WriteError(res, "400 Bad Request", "bad_json",
                       "visibility body too large");
            return;
        }
        const json request = json::parse(body, nullptr, false);
        if (!request.is_object() || !request.contains("visibility")
            || !request["visibility"].is_string()) {
            WriteError(res, "400 Bad Request", "bad_json",
                       "body must be {visibility}");
            return;
        }
        const std::string visibility =
            request["visibility"].get<std::string>();

        if (VoidResult changed =
                store_.SetVisibility(viewer.user_id, deck_id, visibility);
            !changed) {
            WriteStoreError(res, changed.error());
            return;
        }
        auto stored = store_.Get(deck_id, viewer.user_id);
        if (!stored) {
            WriteError(res, "500 Internal Server Error", "internal",
                       "could not read the updated deck");
            return;
        }
        WriteDeck(res, "200 OK", *stored, viewer);
    });
}

void DeckController::HandleCopy(AppResponse* res, AppRequest* req) {
    auto viewer = RequireViewer(res, req, true);
    if (!viewer) return;

    const auto deck_id = ParseDeckId(req->getParameter(0));
    if (!deck_id) {
        WriteNotFound(res);
        return;
    }
    auto source = VisibleDeck(res, *deck_id, *viewer);
    if (!source) return;
    CopyInto(res, *source, *viewer);
}

void DeckController::HandleShareMint(AppResponse* res, AppRequest* req) {
    auto viewer = RequireViewer(res, req, true);
    if (!viewer) return;

    const auto deck_id = ParseDeckId(req->getParameter(0));
    if (!deck_id) {
        WriteNotFound(res);
        return;
    }
    if (!OwnedDeck(res, *deck_id, *viewer)) return;

    auto code = store_.MintShareCode(viewer->user_id, *deck_id);
    if (!code) {
        WriteStoreError(res, code.error());
        return;
    }
    WriteJson(res, "200 OK",
              json{{"deck_id", *deck_id},
                   {"share_code", *code},
                   {"shared", true}});
}

void DeckController::HandleShareRevoke(AppResponse* res, AppRequest* req) {
    auto viewer = RequireViewer(res, req, true);
    if (!viewer) return;

    const auto deck_id = ParseDeckId(req->getParameter(0));
    if (!deck_id) {
        WriteNotFound(res);
        return;
    }
    if (!OwnedDeck(res, *deck_id, *viewer)) return;

    if (VoidResult revoked = store_.RevokeShareCode(viewer->user_id, *deck_id);
        !revoked) {
        WriteStoreError(res, revoked.error());
        return;
    }
    WriteJson(res, "200 OK",
              json{{"deck_id", *deck_id}, {"shared", false}});
}

void DeckController::HandleSharedGet(AppResponse* res, AppRequest* req) {
    auto viewer = RequireViewer(res, req, false);
    if (!viewer) return;
    // INFO: the limit runs before the code is shape-checked or looked up, so a
    //       throttled caller cannot learn whether the code exists (D11/D13).
    if (!AllowShareLookup(res, req, *viewer)) return;

    const std::string code(req->getParameter(0));
    if (!IsShareCodeShape(code)) {
        WriteNotFound(res);
        return;
    }
    const std::optional<uni::decks::DeckRow> row = store_.FindByShareCode(code);
    if (!row) {
        WriteNotFound(res);
        return;
    }
    WriteDeck(res, "200 OK", *row, *viewer);
}

void DeckController::HandleSharedCopy(AppResponse* res, AppRequest* req) {
    auto viewer = RequireViewer(res, req, true);
    if (!viewer) return;
    if (!AllowShareLookup(res, req, *viewer)) return;

    const std::string code(req->getParameter(0));
    if (!IsShareCodeShape(code)) {
        WriteNotFound(res);
        return;
    }
    const std::optional<uni::decks::DeckRow> row = store_.FindByShareCode(code);
    if (!row) {
        WriteNotFound(res);
        return;
    }
    CopyInto(res, *row, *viewer);
}

void DeckController::HandleSlots(AppResponse* res, AppRequest* req) {
    auto viewer = RequireViewer(res, req, true);
    if (!viewer) return;
    WriteSlotState(res, *viewer);
}

void DeckController::WriteSlotState(AppResponse* res, const Viewer& viewer) {
    auto slots = store_.Slots(viewer.user_id);
    if (!slots) {
        WriteStoreError(res, slots.error());
        return;
    }
    auto used = store_.Used(viewer.user_id);
    if (!used) {
        WriteStoreError(res, used.error());
        return;
    }

    // INFO: the server owns the price (design D3), so the client never keeps
    //       its own copy of it.
    const int next_price = uni::decks::NextSlotPrice(*slots);
    // INFO: the card limit ships with the slot state because the deck UI
    //       already reads this route; the client never invents a limit (D12).
    const int card_limit = uni::decks::DeckCardLimit();
    WriteJson(res, "200 OK",
              json{{"used", *used},
                   {"available", std::max(0, *slots - *used)},
                   {"slots", *slots},
                   {"max_slots", uni::decks::kMaxDeckSlots},
                   {"card_limit", card_limit},
                   {"next_price",
                    next_price > 0 ? json(next_price) : json(nullptr)}});
}

void DeckController::HandleUnlockSlot(AppResponse* res, AppRequest* req) {
    auto viewer = RequireViewer(res, req, true);
    if (!viewer) return;

    const std::string request_id = RequestId(req);
    if (request_id.empty()
        || request_id.size() > uni::decks::kMaxRequestIdLength) {
        WriteError(res, "400 Bad Request", "request_id",
                   "x-request-id is required and must be short");
        return;
    }

    auto unlocked = store_.UnlockSlot(viewer->user_id, request_id);
    if (!unlocked) {
        WriteStoreError(res, unlocked.error());
        return;
    }
    auto used = store_.Used(viewer->user_id);
    if (!used) {
        WriteStoreError(res, used.error());
        return;
    }
    const uni::decks::SlotUnlockResult& result = *unlocked;

    if (result.status == uni::decks::SlotUnlockStatus::kInsufficient) {
        WriteJson(res, "402 Payment Required",
                  json{{"error", "insufficient_blanks"},
                       {"detail", "not enough Blanks for the next deck slot"},
                       {"balance", result.balance},
                       {"price", result.price},
                       {"next_price", result.price},
                       {"slots", result.slots}});
        return;
    }
    if (result.status == uni::decks::SlotUnlockStatus::kMaxSlots) {
        WriteJson(res, "409 Conflict",
                  json{{"error", "slots_full"},
                       {"detail", "all deck slots are already unlocked"},
                       {"slots", result.slots},
                       {"max_slots", uni::decks::kMaxDeckSlots}});
        return;
    }
    if (result.status == uni::decks::SlotUnlockStatus::kNoAccount) {
        WriteError(res, "403 Forbidden", "guest",
                   "a verified account is required");
        return;
    }

    const int next_price = uni::decks::NextSlotPrice(result.slots);
    WriteJson(res, "200 OK",
              json{{"slots", result.slots},
                   {"used", *used},
                   {"available", std::max(0, result.slots - *used)},
                   {"max_slots", uni::decks::kMaxDeckSlots},
                   {"next_price",
                    next_price > 0 ? json(next_price) : json(nullptr)},
                   {"price", result.price},
                   {"charged", result.charged},
                   {"balance", result.balance},
                   {"replayed", result.replayed}});
}
