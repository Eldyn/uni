#pragma once
#include <websocket_context.hpp>
#include <functional>
#include <string>
#include <vector>

/**
 * @file http_router.hpp
 * @brief Implementation of the router for HTTP/REST requests.
 * * Accumulates the routes during the startup phase and applies them (Attach) in bulk
 * to the uWebSockets application instance before execution.
 */

/**
 * @typedef HttpHandler
 * @brief Signature for HTTP request handlers.
 * Receives pointers to the uWS `AppResponse` and `AppRequest` objects.
 */
using HttpHandler = std::function<void(AppResponse*, AppRequest*)>;

/**
 * @class HttpRouter
 * @brief Handles the registration and routing of HTTP calls (GET, POST, PUT,
 * DELETE and middleware).
 * * The approach differs slightly from the ActionRouter because uWebSockets requires
 * HTTP routes to be registered explicitly directly on its native instance.
 */
class HttpRouter {
public:
    HttpRouter()                             = default;
    HttpRouter(const HttpRouter&)            = delete;
    HttpRouter& operator=(const HttpRouter&) = delete;

    /**
     * @brief Registers a handler for a GET route.
     * Supports uWS's native wildcard paths (e.g. "/\*").
     * @param path The URI path, must start with "/".
     * @param handler The function to execute.
     * @return HttpRouter& Reference for chaining.
     */
    HttpRouter& Get(const std::string& path, HttpHandler handler);

    /**
     * @brief Registers a handler for a HEAD route.
     * @param path The URI path, must start with "/".
     * @param handler The function to execute.
     * @return HttpRouter& Reference for chaining.
     */
    HttpRouter& Head(const std::string& path, HttpHandler handler);

    /**
     * @brief Registers a handler for a POST route.
     * @param path The URI path, must start with "/".
     * @param handler The function to execute.
     * @return HttpRouter& Reference for chaining.
     */
    HttpRouter& Post(const std::string& path, HttpHandler handler);

    /**
     * @brief Registers a handler for a PUT route.
     * @param path The URI path, must start with "/".
     * @param handler The function to execute.
     * @return HttpRouter& Reference for chaining.
     */
    HttpRouter& Put(const std::string& path, HttpHandler handler);

    /**
     * @brief Registers a handler for a DELETE route.
     * @param path The URI path, must start with "/".
     * @param handler The function to execute.
     * @return HttpRouter& Reference for chaining.
     */
    HttpRouter& Delete(const std::string& path, HttpHandler handler);

    /**
     * @brief Registers a middleware that is executed before any HTTP request.
     * Very useful to configure global logging or CORS headers.
     * * WARNING: If it returns false to interrupt the chain, the middleware
     * must take care of sending the HTTP response to the client itself.
     * @param handler The middleware function.
     * @return HttpRouter& Reference for chaining.
     */
    HttpRouter& OnAny(std::function<bool(AppResponse*, AppRequest*)> handler);

    /**
     * @brief Applies all the accumulated routes (and their middleware) to the native uWebSockets instance.
     * Must be called exactly once by the `WebServer` before `Run()`.
     * @param app Reference to the current uWebSockets instance.
     */
    void Attach(AppHttp& app);

    /**
     * @brief Looks up a registered route by (method, path) and invokes its
     *        handler directly, bypassing uWS route-matching and the live app.
     *
     * Mirrors `ActionRouter::Dispatch`'s lookup-and-invoke shape for the HTTP
     * side: runs the registered wildcards first (any returning false aborts
     * the chain, exactly as in `Attach`'s wrapped handlers), then the exact
     * (method, path) match. Does not perform uWS-style wildcard/path-pattern
     * matching (e.g. "/*"), the path must match a registered route exactly.
     * Intended for tests that want to drive a registered handler without a
     * live uWS request; it does not fake `AppRequest`/`AppResponse` and so
     * still requires real (or otherwise obtained) instances of both.
     * @param method The HTTP method ("GET", "POST", "PUT" or "DELETE").
     * @param path The exact, registered URI path.
     * @param res Pointer to the HTTP response passed through to the handler.
     * @param req Pointer to the HTTP request passed through to the handler.
     * @return true if a matching handler was found and invoked, false otherwise.
     */
    bool Dispatch(const std::string& method, const std::string& path,
                  AppResponse* res, AppRequest* req) const;

private:
    /**
     * @struct Route
     * @brief Internal structure that temporarily stores the routes before loading.
     */
    struct Route {
        std::string method;   /**< HTTP method ("GET", "HEAD", "POST", "PUT" or "DELETE"). */
        std::string path;     /**< Registered URI path. */
        HttpHandler handler;  /**< Associated callback function. */

        Route(std::string m, std::string p, HttpHandler h) : method(m), path(p), handler(h) {}
    };

    std::vector<Route>                                          routes_;
    std::vector<std::function<bool(AppResponse*, AppRequest*)>> wildcards_;

    /**
     * @brief Wraps a specific handler so that it first runs the registered wildcards.
     * @param handler The original handler to decorate.
     * @return HttpHandler The handler packaged with the middleware logic.
     */
    HttpHandler WrapWithWildcards(HttpHandler handler);
};
