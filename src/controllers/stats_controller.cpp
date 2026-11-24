#include <controllers/stats_controller.hpp>
#include <services/auth_service.hpp>
#include <common/http.hpp>
#include <nlohmann/json.hpp>
#include <logger.hpp>

using json = nlohmann::json;

StatsController::StatsController(HttpRouter& router) {
    router.Get("/stats/me", [this](AppResponse* res, AppRequest* req) {
        HandleGetMe(res, req);
    });

    router.Get("/stats/leaderboard", [this](AppResponse* res, AppRequest* req) {
        HandleGetLeaderboard(res, req);
    });

    // INFO: Public live player count consumed by the blog (playuni.app/blog).
    //       Same-origin, read-only, never cached. The route runs through the
    //       shared per-IP HTTP limiter, so a 30s poll per reader is negligible.
    router.Get("/stats/online", [this](AppResponse* res, AppRequest* req) {
        HandleGetOnline(res, req);
    });
}

void StatsController::HandleGetMe(AppResponse* res, AppRequest* req) {
    std::string_view cookies = req->getHeader("cookie");
    // INFO: auth_token (SameSite=Strict) first; ws_token (SameSite=None) is
    //       the fallback for guests and cross-origin embeds.
    auto token = http::GetCookieValue(cookies, "auth_token");
    if (!token || token->empty()) token = http::GetCookieValue(cookies, "ws_token");

    if (!token) {
        res->writeStatus("401 Unauthorized")->end();
        return;
    }

    auto payload = AuthService::VerifyToken(*token);
    if (!payload) {
        res->writeStatus("401 Unauthorized")->end();
        return;
    }

    auto stats_result = stats_service_.GetUserStats(payload->username);
    if (!stats_result) {
        Logger::Error("[Stats] DB query failed: " + stats_result.error().message);
        res->writeStatus("500 Internal Server Error")->end();
        return;
    }

    const UserStats& stats = stats_result.value();
    json response_data;
    if (stats.rank.has_value()) {
        response_data = {
            {"username", stats.username},
            {"total_wins", stats.total_wins},
            {"total_losses", stats.total_losses},
            {"rank", *stats.rank},

            {"cards_played_red", stats.cards_played_red},
            {"cards_played_blue", stats.cards_played_blue},
            {"cards_played_green", stats.cards_played_green},
            {"cards_played_yellow", stats.cards_played_yellow},
            {"cards_played_0", stats.cards_played_0},
            {"cards_played_1", stats.cards_played_1},
            {"cards_played_2", stats.cards_played_2},
            {"cards_played_3", stats.cards_played_3},
            {"cards_played_4", stats.cards_played_4},
            {"cards_played_5", stats.cards_played_5},
            {"cards_played_6", stats.cards_played_6},
            {"cards_played_7", stats.cards_played_7},
            {"cards_played_8", stats.cards_played_8},
            {"cards_played_9", stats.cards_played_9},
            {"cards_played_skip", stats.cards_played_skip},
            {"cards_played_reverse", stats.cards_played_reverse},
            {"cards_played_draw2", stats.cards_played_draw2},
            {"cards_played_draw4", stats.cards_played_draw4},
            {"cards_played_jolly", stats.cards_played_jolly}
        };
    } else {
        response_data = {
            {"username", stats.username},
            {"total_wins", 0},
            {"total_losses", 0},
            {"rank", nullptr}
        };
    }

    res->writeHeader("Content-Type", "application/json")
       ->end(response_data.dump());
}

void StatsController::HandleGetLeaderboard(AppResponse* res, AppRequest* req) {
    (void)req;
    // Fast path: serve the cached serialized body (no json alloc on loop).
    {
        std::lock_guard<std::mutex> lock(lb_body_mu_);
        if (!lb_body_.empty() && std::chrono::steady_clock::now() < lb_body_expires_) {
            res->writeHeader("Content-Type", "application/json")
               ->writeHeader("Cache-Control", "public, max-age=15")
               ->end(lb_body_);
            return;
        }
    }

    auto entries_result = stats_service_.GetLeaderboard();
    if (!entries_result) {
        Logger::Error("[Stats] DB query failed: " + entries_result.error().message);
        res->writeStatus("500 Internal Server Error")->end();
        return;
    }

    json leaderboard = json::array();
    for (const auto& entry : entries_result.value()) {
        leaderboard.push_back({
            {"username", entry.username},
            {"total_wins", entry.total_wins},
            {"total_losses", entry.total_losses},
            {"rank", entry.rank}
        });
    }

    json response_data = { {"leaderboard", leaderboard} };
    const std::string body = response_data.dump();
    {
        std::lock_guard<std::mutex> lock(lb_body_mu_);
        lb_body_ = body;
        lb_body_expires_ = std::chrono::steady_clock::now() + std::chrono::seconds(15);
    }

    res->writeHeader("Content-Type", "application/json")
       ->writeHeader("Cache-Control", "public, max-age=15")
       ->end(body);
}

void StatsController::HandleGetOnline(AppResponse* res, AppRequest* /*req*/) {
    const std::size_t count = online_count_provider_ ? online_count_provider_() : 0;
    res->writeHeader("Content-Type", "application/json")
       ->writeHeader("Cache-Control", "no-store")
       ->end(json({{"online", count}}).dump());
}
