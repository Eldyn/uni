#include <doctest/doctest.h>

#include <App.h>
#include <controllers/user_controller.hpp>
#include <database.hpp>
#include <http_router.hpp>
#include <services/auth_service.hpp>
#include <services/user_service.hpp>
#include <websocket_context.hpp>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <future>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

/**
 * @file user_controller_test.cpp
 * @brief The `GET /users/lookup` route: the session gate, the bounded reply
 *        and the public-identity-only payload.
 *
 * Follows `deck_controller_test.cpp`: a real TLS uWS server on a local port,
 * driven with curl, because the handler needs a live `AppRequest` /
 * `AppResponse` pair.
 */

using nlohmann::json;

namespace {

// INFO: the port the running UserLookupTestServer bound; Curl reads it.
int g_bound_port = 0;
constexpr const char* kLookupPath = "/users/lookup";

struct TestHttpResponse {
    int status{0};
    std::multimap<std::string, std::string> headers;
    std::string raw_body;
    json body;
};

/** @brief Run `cmd` through a pipe and return its whole stdout. */
std::string Exec(const char* cmd) {
    std::array<char, 256> buffer;
    std::string result;
    std::unique_ptr<FILE, int (*)(FILE*)> pipe(popen(cmd, "r"), pclose);
    if (!pipe) throw std::runtime_error("popen() failed!");
    while (fgets(buffer.data(), buffer.size(), pipe.get()) != nullptr) {
        result += buffer.data();
    }
    return result;
}

/** @brief Drive one request with curl, the way `auth_controller_test` does. */
TestHttpResponse Curl(const std::string& method, const std::string& path,
                      const std::string& cookies) {
    std::string cmd = "curl -s -i -k -X " + method + " -H 'Content-Type: application/json' ";
    if (!cookies.empty()) cmd += "-H 'Cookie: " + cookies + "' ";
    cmd += "'https://127.0.0.1:" + std::to_string(g_bound_port) + path + "'";

    const std::string output = Exec(cmd.c_str());
    TestHttpResponse res;
    std::istringstream iss(output);
    std::string line;
    bool headers_done = false;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (res.status == 0 && line.starts_with("HTTP/")) {
            const auto pos = line.find(' ');
            if (pos != std::string::npos) {
                res.status = std::stoi(line.substr(pos + 1, 3));
            }
            continue;
        }
        if (line.empty()) {
            headers_done = true;
            continue;
        }
        if (!headers_done) {
            const auto pos = line.find(": ");
            if (pos != std::string::npos) {
                res.headers.insert({line.substr(0, pos), line.substr(pos + 2)});
            }
        } else {
            res.raw_body += line;
        }
    }
    if (!res.raw_body.empty()) {
        try {
            res.body = json::parse(res.raw_body);
        } catch (...) {}
    }
    return res;
}

/** @brief GET the lookup route with an optional cookie pair. */
TestHttpResponse Lookup(const std::string& query, const std::string& cookies,
                        const std::string& limit = "") {
    std::string path = std::string(kLookupPath) + "?q=" + query;
    if (!limit.empty()) path += "&limit=" + limit;
    return Curl("GET", path, cookies);
}

/** @brief Drop every row this file inserts, so cases cannot leak into each other. */
void CleanupRows() {
    Database& db = Database::Get();
    (void)db.Exec(
        "DELETE FROM email_verification_codes WHERE user_id IN "
        "(SELECT id FROM users WHERE username LIKE 'lookup_ctrl_%');");
    (void)db.Exec(
        "DELETE FROM cash_ledger WHERE user_id IN "
        "(SELECT id FROM users WHERE username LIKE 'lookup_ctrl_%');");
    (void)db.Exec(
        "DELETE FROM user_deck_slots WHERE user_id IN "
        "(SELECT id FROM users WHERE username LIKE 'lookup_ctrl_%');");
    (void)db.Exec(
        "DELETE FROM user_decks WHERE owner_user_id IN "
        "(SELECT id FROM users WHERE username LIKE 'lookup_ctrl_%');");
    (void)db.Exec("DELETE FROM friends WHERE user_a LIKE 'lookup_ctrl_%' "
                  "OR user_b LIKE 'lookup_ctrl_%';");
    (void)db.Exec("DELETE FROM users WHERE username LIKE 'lookup_ctrl_%';");
}

/** @brief Insert an account row without the cost of registration. */
void InsertUser(const std::string& username) {
    auto insert = Database::Get().Exec(
        "INSERT OR IGNORE INTO users (username, pass_hash, salt, email) VALUES (?, 'h', 's', ?);",
        {username, username + "@lookup.test"});
    REQUIRE(insert.has_value());
}

/** @brief A live server exposing only the lookup route. */
struct UserLookupTestServer {
    std::thread server_thread;
    uWS::Loop* loop{nullptr};
    us_listen_socket_t* listen_socket{nullptr};

    UserLookupTestServer() {
        setenv("JWT_SECRET", "test-jwt-secret", 1);
        setenv("PASSWORD_PEPPER", "test-password-pepper", 1);
        (void)Database::Get().RunMigrations();
        CleanupRows();

        std::promise<void> bound;
        server_thread = std::thread([this, &bound] {
            loop = uWS::Loop::get();

            uWS::SocketContextOptions options;
            options.key_file_name  = "key.pem";
            options.cert_file_name = "cert.pem";

            HttpRouter router;
            UserService users_store;
            UserController users(router, users_store);

            AppHttp app(options);
            router.Attach(app);

            app.listen(0, [this, &bound](auto* token) {
                if (token) {
                    listen_socket = token;
                    // INFO: port 0 asks the OS for a free port, so a busy
                    //       number cannot leave the tests talking to nothing.
                    g_bound_port = us_socket_local_port(kAppSSL,
                                                        reinterpret_cast<us_socket_t*>(token));
                }
                bound.set_value();
            });
            app.run();
        });

        bound.get_future().wait();
        if (listen_socket == nullptr || g_bound_port <= 0) {
            if (server_thread.joinable()) server_thread.join();
            throw std::runtime_error("user lookup test server failed to bind a port");
        }
    }

    ~UserLookupTestServer() {
        if (listen_socket && loop) {
            loop->defer([this]() { us_listen_socket_close(kAppSSL, listen_socket); });
        }
        if (server_thread.joinable()) server_thread.join();
        CleanupRows();
    }

    UserLookupTestServer(const UserLookupTestServer&) = delete;
    UserLookupTestServer& operator=(const UserLookupTestServer&) = delete;
};

/** @brief A registered account with a valid session cookie pair. */
struct TestUser {
    std::string username;
    std::string cookies;
};

/** @brief Register `tag` as a verified account and mint its cookie pair. */
TestUser RegisterVerified(const std::string& tag) {
    const std::string username = "lookup_ctrl_" + tag;
    AuthService auth;
    REQUIRE(auth.Register(username, username + "@lookup.test", "password123").has_value());
    REQUIRE(Database::Get()
                .Exec("UPDATE users SET email_verified = 1 WHERE username = ?;", {username})
                .has_value());
    auto token = AuthService::IssueToken(username);
    REQUIRE(token.has_value());
    return {username, "auth_token=" + *token + "; ws_token=" + *token};
}

/** @brief Register `tag` but leave the email unverified (not a full member). */
TestUser RegisterUnverified(const std::string& tag) {
    const std::string username = "lookup_ctrl_" + tag;
    AuthService auth;
    REQUIRE(auth.Register(username, username + "@lookup.test", "password123").has_value());
    auto token = AuthService::IssueToken(username);
    REQUIRE(token.has_value());
    return {username, "auth_token=" + *token + "; ws_token=" + *token};
}

/** @brief A fresh guest session, carrying only a ws_token like the server does. */
TestUser MakeGuest() {
    AuthService auth;
    auto guest = auth.CreateGuestSession();
    REQUIRE(guest.has_value());
    return {guest->username, "ws_token=" + guest->token};
}

/** @brief True when one result row names `username`. */
bool Holds(const json& body, const std::string& username) {
    for (const json& row : body.at("results")) {
        if (row.at("username") == username) return true;
    }
    return false;
}

}  // namespace

TEST_CASE("users lookup: a session is required and a guest cannot enumerate") {
    UserLookupTestServer server;

    const auto anonymous = Lookup("lookup_ctrl_a", "");
    CHECK_EQ(anonymous.status, 401);
    CHECK(anonymous.body.is_null());

    const auto garbage = Lookup("lookup_ctrl_a", "auth_token=not-a-token");
    CHECK_EQ(garbage.status, 401);

    // INFO: a guest holds a ws_token but has no account row.
    const TestUser guest = MakeGuest();
    const auto as_guest = Lookup("lookup_ctrl_a", guest.cookies);
    CHECK_EQ(as_guest.status, 403);
    CHECK_EQ(as_guest.body.at("error"), "guest");

    // INFO: the Workshop account routes need a verified account, and this
    //       route is one of them.
    const TestUser unverified = RegisterUnverified("unverified");
    const auto as_unverified = Lookup("lookup_ctrl_a", unverified.cookies);
    CHECK_EQ(as_unverified.status, 403);
}

TEST_CASE("users lookup: a verified account gets public identity only") {
    UserLookupTestServer server;
    const TestUser caller = RegisterVerified("owner");
    InsertUser("lookup_ctrl_bob");
    InsertUser("lookup_ctrl_bobby");

    const auto res = Lookup("lookup_ctrl_bob", caller.cookies);
    REQUIRE_EQ(res.status, 200);
    REQUIRE(res.body.contains("results"));
    CHECK(res.body.at("results").is_array());
    CHECK(Holds(res.body, "lookup_ctrl_bob"));
    CHECK(Holds(res.body, "lookup_ctrl_bobby"));

    // INFO: exactly the two public keys, and no private column anywhere in the
    //       raw body.
    for (const json& row : res.body.at("results")) {
        CHECK_EQ(row.size(), 2u);
        CHECK(row.contains("username"));
        CHECK(row.contains("display_name"));
        CHECK_FALSE(row.contains("id"));
        CHECK_FALSE(row.contains("user_id"));
        CHECK_FALSE(row.contains("email"));
    }
    for (const char* private_field :
         {"email", "pass_hash", "salt", "cash_balance", "privacy_mode", "token_version"}) {
        CHECK(res.raw_body.find(private_field) == std::string::npos);
    }
}

TEST_CASE("users lookup: the query is case-insensitive and self is excluded") {
    UserLookupTestServer server;
    const TestUser caller = RegisterVerified("alice");
    InsertUser("lookup_ctrl_Alice_2");
    InsertUser("lookup_ctrl_bob");

    const auto upper = Lookup("LOOKUP_CTRL_ALICE", caller.cookies);
    REQUIRE_EQ(upper.status, 200);
    CHECK(Holds(upper.body, "lookup_ctrl_Alice_2"));
    // INFO: the caller is registered under lookup_ctrl_alice and is dropped.
    CHECK_FALSE(Holds(upper.body, "lookup_ctrl_alice"));
}

TEST_CASE("users lookup: a short or unmatched query is an empty list, not an error") {
    UserLookupTestServer server;
    const TestUser caller = RegisterVerified("probe");
    InsertUser("lookup_ctrl_carol");

    const auto one_char = Lookup("l", caller.cookies);
    CHECK_EQ(one_char.status, 200);
    CHECK(one_char.body.at("results").empty());

    // INFO: the route does not tell a caller whether a name exists: a miss and
    //       a one-character query are the same empty 200.
    const auto missing = Lookup("lookup_ctrl_ghost", caller.cookies);
    CHECK_EQ(missing.status, 200);
    CHECK(missing.body.at("results").empty());
    CHECK(missing.raw_body.find("ghost") == std::string::npos);
    CHECK_EQ(one_char.raw_body, missing.raw_body);
}

TEST_CASE("users lookup: a percent-encoded wildcard matches nothing") {
    UserLookupTestServer server;
    const TestUser caller = RegisterVerified("wildcard");
    InsertUser("lookup_ctrl_dave");

    const auto wildcard = Lookup("%25", caller.cookies);
    CHECK_EQ(wildcard.status, 200);
    CHECK(wildcard.body.at("results").empty());

    const auto underscore = Lookup("lookup_ctrl_d_ve", caller.cookies);
    CHECK_EQ(underscore.status, 200);
    CHECK(underscore.body.at("results").empty());
}

TEST_CASE("users lookup: the limit defaults to 8 and caps at 20") {
    UserLookupTestServer server;
    const TestUser caller = RegisterVerified("pager");
    for (int i = 0; i < 25; ++i) {
        InsertUser("lookup_ctrl_page_" + std::to_string(i));
    }

    const auto by_default = Lookup("lookup_ctrl_page_", caller.cookies);
    CHECK_EQ(by_default.status, 200);
    CHECK_EQ(by_default.body.at("results").size(), static_cast<std::size_t>(8));

    const auto capped = Lookup("lookup_ctrl_page_", caller.cookies, "500");
    CHECK_EQ(capped.status, 200);
    CHECK_EQ(capped.body.at("results").size(), static_cast<std::size_t>(20));

    const auto narrowed = Lookup("lookup_ctrl_page_", caller.cookies, "2");
    CHECK_EQ(narrowed.status, 200);
    CHECK_EQ(narrowed.body.at("results").size(), static_cast<std::size_t>(2));

    const auto malformed = Lookup("lookup_ctrl_page_", caller.cookies, "many");
    CHECK_EQ(malformed.status, 200);
    CHECK_EQ(malformed.body.at("results").size(), static_cast<std::size_t>(8));
}
