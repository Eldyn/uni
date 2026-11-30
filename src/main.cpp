#include "common/tick_metrics.hpp"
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
#include <controllers/user_controller.hpp>
#include <controllers/workshop_controller.hpp>
#include <common/crypto.hpp>
#include <database.hpp>
#include <decks/deck_store.hpp>
#include <match/modload/mod_loader.hpp>
#include <match/modload/mod_source.hpp>
#include <workshop/identity.hpp>
#include <workshop/object_store.hpp>
#include <workshop/workshop_store.hpp>
#include <economy/economy_service.hpp>
#include <logger.hpp>
#include <match/modload/base_mod.hpp>
#include <match/modload/semantic_validator.hpp>
#include <nlohmann/json.hpp>
#include <nlohmann/json_fwd.hpp>
#include <transport/presence_registry.hpp>
#include <webserver.hpp>

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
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
        // INFO: the metrics flag must be read here and only here: static init
        //       runs before Env::Load, so a namespace-scope read would miss
        //       `UNI_TICK_METRICS` in `.env`.
        uni::metrics::TickMetrics::Initialize();
        {
            std::error_code exe_error;
            const auto exe_path = std::filesystem::read_symlink("/proc/self/exe", exe_error);
            if (!exe_error) {
                Env::WarnOnDivergentEnvCopy(".env", exe_path.parent_path() / ".env");
            }
        }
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
        // INFO: the deck store lives for the whole server so the deck routes
        //       and the lobby share one connection and one slot view.
        uni::decks::DeckStore deck_store;
        // INFO: the Workshop stays inert until both env vars are set. The
        //       stores, the source and the cache are declared before the
        //       lobby so they outlive every lobby lease at shutdown.
        std::optional<workshop::WorkshopStore> workshop_store;
        std::optional<workshop::WorkshopObjectStore> workshop_objects;
        std::optional<WorkshopController> workshop_controller;
        std::shared_ptr<match::modload::ModCache> mod_cache;
        if (!Env::Get("UNI_WORKSHOP_DIR", "").empty() &&
            !Env::Get("WORKSHOP_BUNDLE_KEY", "").empty()) {
            // INFO: the store only needs the official ids to refuse a
            //       colliding bundle, so read the manifests and skip the full
            //       scan (schema parse and asset hash of every mod) at boot.
            std::set<std::string> official_ids =
                match::modload::ScanOfficialModIds(
                    Env::Get("UNI_MODS_DIR", "mods"));
            const std::string workshop_dir =
                Env::Get("UNI_WORKSHOP_DIR", "workshop");
            workshop_objects.emplace(
                std::filesystem::path(workshop_dir),
                Crypto::LoadKeyFromEnv("WORKSHOP_BUNDLE_KEY"));
            workshop_store.emplace(Database::Get(), std::move(official_ids));
            // INFO: rows from before the identity columns take their name and
            //       art from the stored bundle once; a lost bundle falls back.
            const std::size_t identified =
                workshop::BackfillIdentity(*workshop_store, *workshop_objects);
            if (identified > 0) {
                Logger::Info("[Workshop] identity written for ", identified,
                             " row(s)");
            }
            workshop_controller.emplace(server.GetHTTPRouter(), Database::Get(),
                                        *workshop_store, *workshop_objects);
            match::modload::ModSourceConfig source_config;
            source_config.official_root = Env::Get("UNI_MODS_DIR", "mods");
            source_config.stage_dir = Env::Get(
                "UNI_WORKSHOP_STAGE_DIR", workshop_dir + "/staging");
            const std::int64_t cap_mb =
                Env::GetInt64("UNI_WORKSHOP_STAGE_MB", 512);
            const std::size_t stage_cap_bytes =
                match::modload::StageCapBytesFromMb(cap_mb);
            source_config.stage_cap_bytes = stage_cap_bytes;
            const auto mod_source = std::make_shared<match::modload::ModSource>(
                std::move(source_config), &*workshop_store, &*workshop_objects);
            mod_cache = std::make_shared<match::modload::ModCache>(mod_source);
            if (stage_cap_bytes > 0) {
                workshop_controller->stage_budget =
                    WorkshopController::StageBudget{
                        stage_cap_bytes,
                        [source = mod_source] {
                            return source->CurrentBytes();
                        },
                        [source = mod_source](std::string_view mod_id,
                                              std::string_view version,
                                              std::string_view hash) {
                            return source->StagedCopyBytes(
                                match::modload::ModSource::LocalIdOf(mod_id),
                                version, hash);
                        },
                        [source = mod_source](std::string_view mod_id,
                                              std::string_view version,
                                              std::string_view hash) {
                            source->Retire(
                                match::modload::ModSource::LocalIdOf(mod_id),
                                version, hash);
                        },
                        [source = mod_source](std::string_view mod_id,
                                              std::string_view version,
                                              std::string_view hash) {
                            source->Reclaim(
                                match::modload::ModSource::LocalIdOf(mod_id),
                                version, hash);
                        }};
                Logger::Info("[Workshop] stage budget ",
                             stage_cap_bytes / (1024 * 1024), " MB");
            }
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
        lobby.SetDeckStore(&deck_store);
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
        // INFO: the deck routes resolve availability per caller (official,
        //       owned, Workshop visible to that user) and stage only what the
        //       deck names. A lobby save reads the lobby's own configuration.
        DeckController decks(
            server.GetHTTPRouter(), deck_store,
            [&lobby](const std::string& username) {
                return lobby.OwnAvailableMods(username);
            },
            [&lobby](const std::string& username,
                     const std::vector<std::string>& required) {
                return lobby.StagedModsFor(username, required);
            });
        decks.SetLobbyDeckProvider(
            [&lobby](int lobby_id, const std::string& username) {
                return lobby.LobbyDeckFor(lobby_id, username);
            });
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
        // INFO: the Workshop whitelist picker and the profile screens resolve
        //       a typed username through this bounded, session-gated search.
        UserService      user_service;
        UserController   user_lookup(server.GetHTTPRouter(), user_service);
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

        // INFO: UNI_TICK_METRICS: loop lag probe + 10 s metrics line. Arms
        //       nothing when the variable is off.
        uni::metrics::TickMetrics::Install(server.GetTimerService(),
                                           uni::metrics::TickMetrics::Global());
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
