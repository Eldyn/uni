#include <controllers/user_controller.hpp>

#include <common/http.hpp>
#include <logger.hpp>
#include <services/auth_service.hpp>

#include <nlohmann/json.hpp>

#include <charconv>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

using nlohmann::json;

namespace {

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

/** @brief One decimal query parameter: `fallback` when absent or malformed. */
int QueryInt(AppRequest* req, std::string_view key, int fallback) {
    const std::string_view raw = req->getQuery(key);
    if (raw.empty()) return fallback;

    int value = 0;
    const auto [ptr, ec] = std::from_chars(raw.data(), raw.data() + raw.size(), value);
    if (ec != std::errc() || ptr != raw.data() + raw.size()) return fallback;
    return value;
}

void WriteJson(AppResponse* res, const char* status, const json& body) {
    res->writeStatus(status)
       ->writeHeader("Content-Type", "application/json")
       ->end(body.dump());
}

}  // namespace

UserController::UserController(HttpRouter& router, UserService& users) : users_(users) {
    router.Get("/users/lookup", [this](AppResponse* res, AppRequest* req) {
        HandleLookup(res, req);
    });
}

void UserController::HandleLookup(AppResponse* res, AppRequest* req) {
    // INFO: this route is API-only, never a page load, so an anonymous caller
    //       gets 401 instead of the Workshop's redirect to "/": a fetch cannot
    //       follow that and still read JSON.
    const std::optional<std::string> token = SessionToken(req);
    if (!token) {
        res->writeStatus("401 Unauthorized")->end();
        return;
    }
    const auto payload = AuthService::VerifyToken(*token);
    if (!payload) {
        res->writeStatus("401 Unauthorized")->end();
        return;
    }
    // INFO: a guest holds a ws_token but has no account row; requiring a
    //       verified account keeps the search from becoming an anonymous
    //       enumeration of every username.
    if (!AuthService::IsFullMember(payload->username)) {
        WriteJson(res, "403 Forbidden", json{{"error", "guest"}});
        return;
    }

    auto found = users_.SearchUsernames(
        req->getQuery("q"), QueryInt(req, "limit", UserService::kDefaultLimit),
        payload->username);
    if (!found) {
        Logger::Error("[Users] lookup failed: " + found.error().message);
        res->writeStatus("500 Internal Server Error")->end();
        return;
    }

    json results = json::array();
    for (const std::string& username : *found) {
        // INFO: accounts have no display name yet; the public name is the
        //       username, so the picker binds one shape either way.
        results.push_back({{"username", username}, {"display_name", username}});
    }

    res->writeStatus("200 OK")
       ->writeHeader("Content-Type", "application/json")
       ->writeHeader("Cache-Control", "private, no-store")
       ->end(json{{"results", std::move(results)}}.dump());
}
