#pragma once
#include <atomic>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <App.h>
#include <nlohmann/json.hpp>
#include <database.hpp>
#include <action_router.hpp>
#include <http_router.hpp>
#include <websocket_context.hpp>
#include <common/http_utils.hpp>
#include <common/rate_limiter.hpp>
#include <transport/uws_broadcaster.hpp>
#include <transport/uws_timer_service.hpp>

class AccountReaper;
class EmailQueue;

/**
 * @file webserver.hpp
 * @brief Definition of the main WebServer class that manages the entire lifecycle of the network application.
 *
 * This file contains the base infrastructure for starting the HTTP and WebSocket server
 * based on uWebSockets. It manages the routes, the database initialization and the active connections.
 */

/**
 * @class WebServer
 * @brief Main engine of the backend application.
 * * Initializes the SSL application (if configured), configures the HTTP and WebSocket routers,
 * maintains a registry of the active connections and provides hooks for connection open/close events.
 * Does not support copying or assignment (non-copyable class).
 */
class WebServer {
public:
    /**
     * @brief Constructor of the WebServer.
     * @param port The port on which the server will listen (e.g. 443 or 8080).
     * @param keyFile Path to the SSL private key file.
     * @param certFile Path to the SSL certificate file.
     * @param dbFile Path to the SQLite database file.
     * @param frontendPath Path to the directory holding the built frontend static files.
     */
    explicit WebServer(int port,
                       std::string_view keyFile      = "key.pem",
                       std::string_view certFile     = "cert.pem",
                       std::string_view dbFile       = "uni.sqlite",
                       std::string_view frontendPath = "public",
                       EmailQueue* emailQueue        = nullptr);

    /**
     * @brief Destructor. Takes care of releasing any pending resources.
     */
    ~WebServer();

    WebServer(const WebServer&)            = delete;
    WebServer& operator=(const WebServer&) = delete;

    /**
     * @brief Starts the server's listening loop (blocking method).
     * Puts uWebSockets into listening mode on the specified port.
     * @param on_listen Optional callback invoked when the listen socket binds or fails.
     */
    void Run(std::function<void(bool)> on_listen = nullptr);

    /**
     * @brief Stops the server's listening loop and closes the listen socket.
     * Thread-safe; schedules socket close onto the uWS loop.
     */
    void Stop();

    /**
     * Port the listen socket actually bound, filled once the listen callback
     * fired. Equals the requested port unless that was 0 (OS-chosen); it is
     * -1 before the bind and after a failed one. Safe to read from any thread.
     */
    int GetBoundPort() const { return bound_port_.load(); }

    /**
     * @brief Sets the EmailQueue pointer for outbound transactional email.
     * @param queue Pointer to the live EmailQueue.
     */
    void SetEmailQueue(EmailQueue* queue) { email_queue_ = queue; }

    /**
     * @brief Retrieves a reference to the WebSocket action router.
     * @return IActionRouter& Router to register the WS message handlers.
     */
    IActionRouter& GetActionRouter()   { return ws_router_;    }

    /**
     * @brief Retrieves a reference to the HTTP request router.
     * @return HttpRouter& Router to register the REST/HTTP routes.
     */
    HttpRouter&    GetHTTPRouter()     { return http_router_;  }

    /**
     * @brief Retrieves the underlying instance of the uWebSockets application.
     * @return AppHttp& The uWS application (SSL or plain per kAppSSL).
     */
    AppHttp&       GetApp()            { return app_;          }

    /**
     * @brief Retrieves the broadcaster (transport layer for WS sends/publishes).
     * @return IBroadcaster& The production broadcaster backed by uWS.
     */
    IBroadcaster&  GetBroadcaster()    { return broadcaster_;  }

    /**
     * @brief Retrieves the timer service for scheduling keyed timers.
     * @return ITimerService& The production timer service backed by libuv.
     */
    ITimerService& GetTimerService()   { return timer_service_; }

    /**
     * @typedef ConnectionHandler
     * @brief Callback invoked when a WebSocket is opened or closed.
     */
    using ConnectionHandler = std::function<void(AppWebSocket*, PerSocketData*)>;

    /**
     * @brief Adds a callback to execute when a new WS connection opens.
     * @param handler The function to register.
     */
    void OnConnectionOpen(ConnectionHandler handler);

    /**
     * @brief Adds a callback to execute when a WS connection closes.
     * @param handler The function to register.
     */
    void OnConnectionClose(ConnectionHandler handler);

    /**
     * @brief Supplies the source for the count of in-progress matches.
     * Wired by the LobbyController (which owns the live lobbies) and read by the
     * internal `/internal/active-games` route used to gate zero-downtime deploys.
     * @param provider Callable returning the number of active matches.
     */
    void SetActiveMatchProvider(std::function<std::size_t()> provider) {
        active_match_provider_ = std::move(provider);
    }

private:
    int         port_;           /**< Listening port of the server. */
    std::string db_file_;        /**< Path of the sqlite DB file. */
    std::string frontend_path_;  /**< Path of the directory with built frontend static files. */
    bool        trust_proxy_;    /**< Honour X-Forwarded-For (set when behind a proxy). */
    /** Whether static files are pre-loaded into `static_file_cache_` at startup (STATIC_CACHE
     *  env var, default on). Set to 0 in dev so `ReadFile` always falls back to disk and a
     *  `npm run watch` rebuild is served without restarting the server. */
    bool        static_cache_enabled_;

    AppHttp app_;                /**< Main uWebSockets instance (SSL or plain per kAppSSL). */
    UwsBroadcaster  broadcaster_{app_}; /**< Transport layer: owned broadcaster backed by app_. */
    UwsTimerService timer_service_;     /**< Timer service backed by the uWS event loop. */

    ActionRouter ws_router_;    /**< Handler for dispatching WebSocket messages. */
    HttpRouter   http_router_;  /**< Handler for dispatching HTTP requests. */

    RateLimiter http_limiter_; /**< Per-IP limiter for general HTTP/API routes. */
    RateLimiter auth_limiter_; /**< Stricter per-IP limiter for the auth routes. */
    RateLimiter ws_limiter_;   /**< Per-connection limiter for WebSocket actions. */
    RateLimiter::Clock::time_point last_evict_; /**< Last idle-bucket sweep. */

    int max_conn_per_ip_;      /**< Max concurrent WS connections per IP (0 = off). */
    std::unordered_map<std::string, int> conn_per_ip_; /**< Live WS count per IP. */

    /**
     * @brief Initializes the database connection and applies the schema if necessary.
     * @return true if the initialization succeeded, false otherwise.
     */
    bool InitDB();

    /**
     * @brief Periodically drops idle rate-limiter buckets (at most once a minute)
     *        so the per-IP maps cannot grow without bound. Called from middleware.
     */
    void MaybeEvict();

    /**
     * @brief Registers the internal routes and applies the wildcards (middleware) to the uWS app.
     */
    void RegisterRoutes();

    /**
     * @brief Generic handler for HTTP POST requests (delegated to the HttpRouter).
     */
    void HandlePost(AppResponse*, AppRequest*);

    /**
     * @brief Generic handler for HTTP GET requests (delegated to the HttpRouter).
     */
    void HandleGet(AppResponse*, AppRequest*);
    void HandleHead(AppResponse*, AppRequest*);

    /**
     * @brief Handles the successful WebSocket upgrade event.
     */
    void OnSocketOpen(AppWebSocket*);

    /**
     * @brief Receives the incoming WebSocket frames and forwards them to the ActionRouter.
     */
    void OnSocketMessage(AppWebSocket*, std::string_view, uWS::OpCode);

    /**
     * @brief Handles the disconnection event of a socket.
     */
    void OnSocketClosed(AppWebSocket*);

    /**
     * @brief Internal utility to read the entire content of a file (e.g. for static resources).
     * Serves from `static_file_cache_` when present; falls back to a direct disk read
     * otherwise (e.g. a file created after startup, or the cache being disabled).
     * @param path Path of the file.
     * @return std::string The content of the file.
     */
    std::string             ReadFile(std::string_view path) const;

    /**
     * @brief Walks `frontend_path_` once at startup and loads every regular file's
     * contents into `static_file_cache_` as `CachedAsset{bytes, etag}`, so a cache
     * hit serves the frozen bytes with their frozen validator — no per-request
     * disk read, `stat`, or copy. A file replaced on disk after startup keeps
     * serving the startup bytes (and their ETag) until the process restarts;
     * only files added after startup miss the cache and fall back to `ReadFile`
     * + live `http::MakeETag`.
     */
    void LoadStaticFileCache();

    /**
     * @brief One cached static asset: its bytes plus the ETag computed once
     * at load time, so a cache hit serves the body and the validator with no
     * disk read, no `stat` and no per-request copy.
     */
    struct CachedAsset {
        std::string bytes;
        std::string etag;
    };

    /**
     * @brief Look up a startup-cached asset by canonical absolute path.
     * @return Pointer into `static_file_cache_`, or nullptr on a miss
     * (cache disabled, or a file added after startup — caller falls back
     * to `ReadFile` + live `http::MakeETag`).
     */
    const CachedAsset* FindCachedAsset(std::string_view path) const;

    /** In-memory cache of static file contents, keyed by canonical absolute path. */
    std::unordered_map<std::string, CachedAsset> static_file_cache_;

    std::vector<ConnectionHandler> on_open_hooks_;   /**< List of connection open hooks. */
    std::vector<ConnectionHandler> on_close_hooks_;  /**< List of connection close hooks. */

    /** Source for the active-match count (see /internal/active-games). */
    std::function<std::size_t()> active_match_provider_;

    std::unique_ptr<AccountReaper> reaper_;
    EmailQueue* email_queue_{nullptr};
    us_listen_socket_t* listen_socket_{nullptr};
    uWS::Loop* loop_{nullptr};
    std::atomic<int> bound_port_{-1};
};
