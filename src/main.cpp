#include <avatar/catalogue.hpp>
#include <avatar/rules.hpp>
#include <common/boot_config.hpp>
#include <common/env.hpp>
#include <common/http.hpp>
#include <common/mod_access.hpp>
#include <common/ws.hpp>
#include <content/content_boot.hpp>
#include <content/content_store.hpp>
#include <common/email_queue.hpp>
#include <common/email_sender.hpp>
#include <controllers/auth_controller.hpp>
#include <controllers/avatar_controller.hpp>
#include <controllers/deck_controller.hpp>
#include <controllers/economy_controller.hpp>
#include <controllers/password_reset_controller.hpp>
#include <controllers/chat_controller.hpp>
#include <controllers/content_controller.hpp>
#include <controllers/friend_controller.hpp>
#include <controllers/lobby_controller.hpp>
#include <controllers/match_controller.hpp>
#include <controllers/stats_controller.hpp>
#include <controllers/workshop_controller.hpp>
#include <common/crypto.hpp>
#include <database.hpp>
#include <decks/deck_store.hpp>
#include <match/modload/mod_loader.hpp>
#include <match/modload/mod_source.hpp>
#include <workshop/object_store.hpp>
#include <workshop/workshop_store.hpp>
#include <economy/economy_service.hpp>
#include <logger.hpp>
#include <match/modload/base_mod.hpp>
#include <match/modload/mod_loader.hpp>
#include <match/modload/semantic_validator.hpp>
#include <nlohmann/json.hpp>
#include <nlohmann/json_fwd.hpp>
#include <transport/presence_registry.hpp>
#include <webserver.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

// Mirrors the UNI_HAS_LIBCURL switch in src/common/email_sender.cpp: only
// uni_server links libcurl (BrevoEmailSender), so curl_global_init/cleanup
// are only relevant in that binary.
#ifndef UNI_HAS_LIBCURL
#define UNI_HAS_LIBCURL 0
#endif
#if UNI_HAS_LIBCURL
#include <curl/curl.h>
#endif

using json = nlohmann::json;

namespace {

// INFO: `uni_server --validate-content <bundle.json>` runs the full boot
//       validation on a bundle and exits, so a publish can be dry-run on the
//       host before it is staged. Assets are looked up in UNI_CONTENT_DIR.
int RunValidateContent(const char* bundle_file) {
    Env::Load(".env");
    const std::string error = uni::content::ValidateBundleFile(
        bundle_file, Env::Get("UNI_CONTENT_DIR", "content"));
    if (!error.empty()) {
        std::cerr << "invalid: " << error << "\n";
        return 1;
    }
    std::cout << "ok\n";
    return 0;
}

/**
 * @brief The staged mods behind the deck routes, with a short shared TTL.
 *
 * Mirrors the lobby snapshot: one scan and one validation run serve every
 * request inside five seconds, so a request rate cannot drive filesystem
 * parsing. TODO(sp5): add the Workshop union to the availability provider
 * when that branch merges.
 */
struct DeckModsCache {
    std::mutex mutex;
    std::shared_ptr<const std::vector<match::modload::LoadedMod>> mods;
    std::chrono::steady_clock::time_point built_at;
};

std::shared_ptr<const std::vector<match::modload::LoadedMod>> DeckMods(
    DeckModsCache& cache) {
    std::lock_guard<std::mutex> guard(cache.mutex);
    const auto now = std::chrono::steady_clock::now();
    if (cache.mods && now - cache.built_at < std::chrono::seconds(5)) {
        return cache.mods;
    }

    match::modload::LoadResult loaded =
        match::modload::ScanModsDirectory(Env::Get("UNI_MODS_DIR", "mods"));
    if (!loaded.fatal()) {
        const match::modload::SemanticValidator validator(
            Env::Get("UNI_SCHEMA_DIR", "contract/schemas"));
        match::modload::ValidateLoadedMods(loaded, validator);
    }
    cache.mods = std::make_shared<const std::vector<match::modload::LoadedMod>>(
        std::move(loaded.mods));
    cache.built_at = now;
    return cache.mods;
}

/**
 * @brief The mods `username` may save or copy: official plus owned rule sets.
 *
 * TODO(sp5): the Workshop union replaces this once its branch merges. Until
 * then this is the host's Phase 1 source, per user instead of per lobby.
 */
std::vector<std::string> DeckAvailableMods(
    DeckModsCache& cache, uni::economy::EconomyService& economy,
    const std::string& username) {
    const std::shared_ptr<const std::vector<match::modload::LoadedMod>> mods =
        DeckMods(cache);

    std::vector<std::string> loaded;
    loaded.reserve(mods->size());
    for (const match::modload::LoadedMod& mod : *mods) {
        loaded.push_back(mod.manifest.id);
    }

    std::vector<uni::lobby::ModProvider> providers;
    uni::lobby::ModProvider owned;
    for (const uni::avatar::RuleSet& rule :
         uni::avatar::RuleCatalogue::Instance().All()) {
        if (economy.OwnsItem(username, rule.id)) owned.mods.push_back(rule.id);
    }
    providers.push_back(std::move(owned));

    std::vector<std::string> available =
        uni::lobby::AvailableMods(loaded, providers);

    // INFO: the base mod is always on and never sold, so `official.json`
    //       cannot name it; the deck gate must still accept it.
    const std::string base(match::modload::kBaseModId);
    if (std::ranges::find(loaded, base) != loaded.end()) {
        available.push_back(base);
        std::ranges::sort(available);
        available.erase(std::unique(available.begin(), available.end()),
                        available.end());
    }
    return available;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc == 3 && std::string(argv[1]) == "--validate-content") {
        return RunValidateContent(argv[2]);
    }
#if UNI_HAS_LIBCURL
    // curl_global_init/cleanup are not thread-safe against concurrent calls
    // and must run exactly once per process, before any thread may call into
    // libcurl (BrevoEmailSender::Send runs on an EmailQueue worker thread).
    // Doing this here, once, at startup — rather than lazily inside Send()
    // itself — avoids re-introducing that exact race on every call.
    curl_global_init(CURL_GLOBAL_DEFAULT);
#endif
    try {
        Env::Load(".env");
        ValidateBootConfigOrThrow();

        // INFO: the avatar catalogue is repo data; a missing or invalid file is
        //       a deployment error, so the load aborts start-up with a clear
        //       message instead of serving a half-working wardrobe.
        // INFO: rule sets live next to the avatar catalogue and gate what a
        //       host may enable. A published content version is tried first
        //       (active, then last_good); the repo tree is the last resort.
        uni::content::LoadActiveOrFallback();

        const int         port          = std::stoi(Env::Get("PORT", "9999"));
        const std::string db_path       = Env::Get("DB_PATH", "uni.sqlite");
        const std::string frontend_path = Env::Get("FRONTEND_PATH", "public");
        const std::string ssl_cert      = Env::Get("SSL_CERT_PATH", "cert.pem");
        const std::string ssl_key       = Env::Get("SSL_KEY_PATH", "key.pem");

        EmailQueue       email_queue(MakeEmailSender());
        WebServer server(port, ssl_key, ssl_cert, db_path, frontend_path, &email_queue);
        AuthController   auth(server.GetHTTPRouter(), email_queue);
        PasswordResetController password_reset(server.GetHTTPRouter(), email_queue);
        PresenceRegistry presence;
        // INFO: One ledger service owns the cash balance, the buys and the
        //       database-backed ownership the loadout rules and the shop use.
        uni::economy::EconomyService economy(Database::Get(),
                                             uni::avatar::Catalogue::Instance());
        // INFO: the deck store and its mod scan live for the whole server so
        //       the deck routes share one cached scan.
        uni::decks::DeckStore deck_store;
        DeckModsCache       deck_mods_cache;
        // INFO: the Workshop stays inert until both env vars are set. The
        //       stores, the source and the cache are declared before the
        //       lobby so they outlive every lobby lease at shutdown.
        std::optional<workshop::WorkshopStore> workshop_store;
        std::optional<workshop::WorkshopObjectStore> workshop_objects;
        std::optional<WorkshopController> workshop_controller;
        std::shared_ptr<match::modload::ModCache> mod_cache;
        if (!Env::Get("UNI_WORKSHOP_DIR", "").empty() &&
            !Env::Get("WORKSHOP_BUNDLE_KEY", "").empty()) {
            std::set<std::string> official_ids;
            const auto official_scan = match::modload::ScanModsDirectory(
                Env::Get("UNI_MODS_DIR", "mods"));
            for (const auto& mod : official_scan.mods) {
                official_ids.insert(mod.manifest.id);
            }
            const std::string workshop_dir =
                Env::Get("UNI_WORKSHOP_DIR", "workshop");
            workshop_objects.emplace(
                std::filesystem::path(workshop_dir),
                Crypto::LoadKeyFromEnv("WORKSHOP_BUNDLE_KEY"));
            workshop_store.emplace(Database::Get(), std::move(official_ids));
            workshop_controller.emplace(server.GetHTTPRouter(), Database::Get(),
                                        *workshop_store, *workshop_objects);
            match::modload::ModSourceConfig source_config;
            source_config.official_root = Env::Get("UNI_MODS_DIR", "mods");
            source_config.stage_dir = Env::Get(
                "UNI_WORKSHOP_STAGE_DIR", workshop_dir + "/staging");
            source_config.stage_cap_bytes =
                static_cast<std::size_t>(
                    Env::GetInt("UNI_WORKSHOP_STAGE_MB", 512))
                * 1024 * 1024;
            mod_cache = std::make_shared<match::modload::ModCache>(
                std::make_shared<match::modload::ModSource>(
                    std::move(source_config), &*workshop_store,
                    &*workshop_objects));
            workshop_controller->on_write = [cache = mod_cache] {
                cache->BumpGeneration();
            };
            Logger::Info("[Workshop] routes enabled");
        }
        LobbyController  lobby(server.GetActionRouter(), server.GetBroadcaster(),
                               server.GetTimerService(), presence,
                               &server.GetHTTPRouter());
        lobby.SetEconomyService(&economy);
        lobby.SetModCache(mod_cache);
        ChatController   chat(server.GetActionRouter(), server.GetBroadcaster(), presence, -1,
                              ChatController::kUnsetHistoryLimit, &lobby);

        server.OnConnectionOpen([&lobby, &presence, &chat](AppWebSocket* ws, PerSocketData* sd) {
            Logger::Info("[WS] connection opened: user=", sd->username, " ip=", sd->ip);
            presence.OnOpen(ws, sd);
            lobby.OnOpen(ws, sd);
            chat.OnOpen(ws, sd);
        });
        server.OnConnectionClose([&lobby, &presence](AppWebSocket* ws, PerSocketData* sd) {
            Logger::Info("[WS] connection closed: user=", sd->username, " ip=", sd->ip);
            presence.OnClose(ws, sd);
            lobby.OnClose(ws, sd);
        });
        server.SetActiveMatchProvider([&lobby] { return lobby.ActiveMatchCount(); });

        StatsController  stats(server.GetHTTPRouter());
        stats.SetOnlineCountProvider([&presence] { return presence.OnlineCount(); });
        AvatarController avatar(server.GetHTTPRouter(),
                                uni::avatar::Catalogue::Instance(), economy);
        DeckController decks(
            server.GetHTTPRouter(), deck_store,
            [&economy, &deck_mods_cache](const std::string& username) {
                return DeckAvailableMods(deck_mods_cache, economy, username);
            },
            [&deck_mods_cache] { return DeckMods(deck_mods_cache); });
        // INFO: A saved loadout reaches the saver's room as `loadout_changed`;
        //       the controller resolves the room and no-ops when there is none.
        avatar.on_saved = [&lobby](const std::string& username,
                                   const json& loadout) {
            lobby.BroadcastLoadoutChanged(username, loadout);
        };
        uni::content::ContentStore content_store{
            std::filesystem::path(Env::Get("UNI_CONTENT_DIR", "content"))};
        ContentController content_controller(server.GetHTTPRouter(), content_store);
        const uni::economy::BlanksRegistry blanks =
            uni::economy::BlanksRegistry::FromEnv();
        EconomyController economy_controller(
            server.GetHTTPRouter(), economy, uni::avatar::Catalogue::Instance(), blanks);
        MatchController  game(server.GetActionRouter(), server.GetBroadcaster(),
                              server.GetTimerService(), lobby);
        FriendController friends(server.GetActionRouter(), server.GetBroadcaster(), presence);
        // INFO: a friendship change flips friends-only Workshop visibility, so
        //       the cached registry view must be rebuilt.
        if (mod_cache) {
            friends.on_write = [cache = mod_cache] {
                cache->BumpGeneration();
            };
        }

        // INFO: Logging Middleware (Debug-level: enable with LOG_LEVEL=debug)
        const bool trust_proxy = (Env::Get("TRUST_PROXY", "0") != "0");
        server.GetHTTPRouter().OnAny([trust_proxy](AppResponse* response, AppRequest* request) {
            Logger::HTTP("route received: ", std::string(request->getFullUrl()),
                         " ip=", http::GetClientIp(response, request, trust_proxy));
            return true;
        });

        server.GetActionRouter().OnAny([](WsContext ctx, const json& msg) -> bool {
            Logger::WS("request received: ", ctx.socket_data->username, ".",
                       ws::GetOr<std::string>(msg, "action", "?"), "(",
                       ws::GetOr<std::string>(msg, "request_id", "?"), ") ip=",
                       ctx.socket_data->ip);
            return true;
        });

        server.Run();
#if UNI_HAS_LIBCURL
        curl_global_cleanup();
#endif
    } catch (const std::exception& e) {
        Logger::Error(std::string("Fatal: "), e.what());
#if UNI_HAS_LIBCURL
        curl_global_cleanup();
#endif
        return 1;
    }
}
