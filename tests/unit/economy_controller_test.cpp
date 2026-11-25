#include <doctest/doctest.h>

#include <avatar/catalogue.hpp>
#include <controllers/economy_controller.hpp>
#include <economy/blanks_registry.hpp>
#include <database.hpp>
#include <economy/economy_service.hpp>
#include <http_router.hpp>
#include <services/auth_service.hpp>
#include <websocket_context.hpp>
#include <App.h>

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <future>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>

#include <nlohmann/json.hpp>

/**
 * @file economy_controller_test.cpp
 * @brief The economy HTTP API (spec sections 5 and 7): read a private balance,
 *        the owned ids and the recent ledger; buy once per request id.
 *
 * Follows `avatar_controller_test.cpp`: a real TLS uWS server on a local port,
 * driven with curl, because the handlers need a live `AppRequest` /
 * `AppResponse` pair.
 */

using nlohmann::json;
using uni::avatar::Catalogue;
using uni::economy::BlanksProviderRule;
using uni::economy::BlanksRegistry;
using uni::economy::EconomyService;
using uni::economy::IRewardVerifier;
using uni::economy::RejectAllVerifier;
using uni::economy::RewardRule;

namespace {

// INFO: the port the running EconomyTestServer bound; Curl reads it.
int g_bound_port = 0;
constexpr const char* kMePath = "/economy/me";
constexpr const char* kBuyPath = "/shop/buy";
constexpr const char* kWishlistPath = "/shop/wishlist";
constexpr const char* kPopularPath = "/shop/popular";
constexpr const char* kCosmeticsPath = "/cosmetics/me";
constexpr const char* kBlanksPath = "/economy/blanks";
constexpr const char* kBlanksClaimPath = "/economy/blanks/claim";

/** @brief A tiny catalogue with starters, two buyable items and one hidden. */
json ValidDoc() {
    return json::parse(R"({
        "version": 1,
        "shape_sockets": {
            "uni:round": {
                "eyes": [36, 26],
                "mouth": [42, 40],
                "head_top": [32, 4],
                "body_center": [48, 62]
            }
        },
        "palettes": [
            {
                "id": "basic",
                "name": "Basic",
                "price": 0,
                "starter": true,
                "swatches": [
                    { "id": "basic:red", "hex": "#e84a4a" },
                    { "id": "basic:blue", "hex": "#4a6ae8" }
                ]
            },
            {
                "id": "uni:neon",
                "name": "Neon",
                "price": 250,
                "swatches": [
                    {
                        "id": "uni:neon:hot",
                        "hex": "#ff2d95",
                        "price": 250,
                        "rarity": "rare"
                    },
                    {
                        "id": "uni:neon:secret",
                        "hex": "#00e5ff",
                        "price": 600,
                        "rarity": "rare",
                        "hidden": true
                    }
                ]
            }
        ],
        "items": [
            {
                "id": "uni:round",
                "slot": "shape",
                "name": "Round",
                "asset": { "kind": "strip", "path": "shapes/uni_round.png" },
                "regions": 1,
                "rarity": "common",
                "price": 0,
                "starter": true
            },
            {
                "id": "uni:eyes_dot",
                "slot": "eyes",
                "name": "Dot eyes",
                "asset": { "kind": "strip", "path": "eyes/uni_eyes_dot.png" },
                "regions": 1,
                "rarity": "common",
                "price": 0,
                "starter": true
            },
            {
                "id": "uni:mouth_smile",
                "slot": "mouth",
                "name": "Smile",
                "asset": { "kind": "strip", "path": "mouth/uni_mouth_smile.png" },
                "regions": 1,
                "rarity": "common",
                "price": 0,
                "starter": true
            },
            {
                "id": "uni:hat_cap",
                "slot": "head_top",
                "name": "Cap",
                "asset": { "kind": "strip", "path": "head_top/uni_hat_cap.png" },
                "regions": 1,
                "rarity": "common",
                "price": 100
            },
            {
                "id": "uni:mask_visor",
                "slot": "mask",
                "name": "Visor",
                "asset": { "kind": "strip", "path": "mask/uni_mask_visor.png" },
                "regions": 1,
                "rarity": "rare",
                "price": 250
            },
            {
                "id": "uni:hat_hidden",
                "slot": "head_top",
                "name": "Secret cap",
                "asset": { "kind": "strip", "path": "head_top/uni_hat_hidden.png" },
                "regions": 1,
                "rarity": "common",
                "price": 100,
                "hidden": true
            },
            {
                "id": "uni:hat_unlisted",
                "slot": "head_top",
                "name": "Draft cap",
                "asset": { "kind": "strip", "path": "head_top/uni_hat_draft.png" },
                "regions": 1,
                "rarity": "common",
                "price": 100,
                "unlisted": true
            },
            {
                "id": "uni:card_face_midnight",
                "slot": "card_face",
                "name": "Midnight face",
                "asset": {
                    "kind": "still",
                    "path": "cards/skins/midnight",
                    "bob": [[0, 0], [0, 0], [0, 0], [0, 0], [0, 0]]
                },
                "regions": 0,
                "tint": "none",
                "rarity": "rare",
                "price": 400
            },
            {
                "id": "uni:card_back_stars",
                "slot": "card_back",
                "name": "Stars back",
                "asset": {
                    "kind": "still",
                    "path": "cards/backs/stars.png",
                    "bob": [[0, 0], [0, 0], [0, 0], [0, 0], [0, 0]]
                },
                "regions": 0,
                "tint": "none",
                "rarity": "rare",
                "price": 300
            },
            {
                "id": "uni:playmat_dusk",
                "slot": "playmat",
                "name": "Dusk mat",
                "asset": {
                    "kind": "still",
                    "path": "playmat/dusk.png",
                    "bob": [[0, 0], [0, 0], [0, 0], [0, 0], [0, 0]]
                },
                "regions": 0,
                "tint": "none",
                "rarity": "rare",
                "price": 500
            },
            {
                "id": "uni:backdrop_midnight",
                "slot": "background",
                "name": "Midnight",
                "asset": {
                    "kind": "still",
                    "path": "backdrops/midnight.png",
                    "bob": [[0, 0], [0, 0], [0, 0], [0, 0], [0, 0]]
                },
                "regions": 0,
                "tint": "none",
                "rarity": "common",
                "price": 300
            },
            {
                "id": "uni:fx_win_burst",
                "slot": "fx_win",
                "name": "Burst",
                "asset": {
                    "kind": "still",
                    "path": "fx/win_burst.png",
                    "bob": [[0, 0], [0, 0], [0, 0], [0, 0], [0, 0]]
                },
                "regions": 0,
                "tint": "none",
                "rarity": "rare",
                "price": 400
            }
        ],
        "featured": ["uni:hat_cap"]
    })");
}

/** @brief One parsed HTTP response: status, headers and the JSON body. */
struct TestHttpResponse {
    int status{0};
    std::multimap<std::string, std::string> headers;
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
                      const std::string& cookies, const std::string& body) {
    std::string cmd = "curl -s -i -k -X " + method +
                      " -H 'Content-Type: application/json' ";
    if (!cookies.empty()) cmd += "-H 'Cookie: " + cookies + "' ";
    if (!body.empty()) cmd += "-d '" + body + "' ";
    cmd += "'https://127.0.0.1:" + std::to_string(g_bound_port) + path + "'";

    const std::string output = Exec(cmd.c_str());
    TestHttpResponse res;
    std::istringstream iss(output);
    std::string line;
    bool headers_done = false;
    std::string body_str;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (res.status == 0 && line.starts_with("HTTP/")) {
            const auto pos = line.find(' ');
            if (pos != std::string::npos) res.status = std::stoi(line.substr(pos + 1, 3));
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
            body_str += line;
        }
    }
    if (!body_str.empty()) {
        try {
            res.body = json::parse(body_str);
        } catch (...) {}
    }
    return res;
}

/** @brief A registered username this file owns, so cleanup stays scoped. */
std::string Name(const std::string& tag) { return "economy_ctrl_" + tag; }

/** @brief Drop every ledger, ownership and user row this file inserted. */
void CleanupRows() {
    REQUIRE(Database::Get()
                .Exec("DELETE FROM cash_ledger WHERE user_id IN "
                      "(SELECT id FROM users WHERE username LIKE 'economy_ctrl_%');")
                .has_value());
    REQUIRE(Database::Get()
                .Exec("DELETE FROM item_ownership WHERE user_id IN "
                      "(SELECT id FROM users WHERE username LIKE 'economy_ctrl_%');")
                .has_value());
    REQUIRE(Database::Get()
                .Exec("DELETE FROM users WHERE username LIKE 'economy_ctrl_%';")
                .has_value());
}

/** @brief Accepts only the proof "good", so a case can tell pass from fail. */
class ProofGoodVerifier : public IRewardVerifier {
  public:
    bool Verify(const std::string& proof) const override { return proof == "good"; }
};

/**
 * @brief An enabled `test` provider (25 Blanks, 1 h cooldown, 2 a day) that
 *        needs the proof "good", a disabled `ad`, and an enabled `strict`
 *        provider that rejects every proof.
 */
BlanksRegistry TestBlanksRegistry() {
    const auto rule = [](const std::string& id, bool enabled,
                         std::shared_ptr<const IRewardVerifier> verifier) {
        return BlanksProviderRule{
            id, RewardRule{BlanksRegistry::SourceOf(id), 25, 3600, 2}, enabled,
            std::move(verifier)};
    };
    return BlanksRegistry({rule("test", true, std::make_shared<ProofGoodVerifier>()),
                           rule("ad", false, std::make_shared<RejectAllVerifier>()),
                           rule("strict", true, std::make_shared<RejectAllVerifier>())});
}

/** @brief A live server exposing the EconomyController routes. */
struct EconomyTestServer {
    std::shared_ptr<Catalogue> catalogue;
    std::shared_ptr<BlanksRegistry> blanks =
        std::make_shared<BlanksRegistry>(TestBlanksRegistry());
    std::shared_ptr<EconomyService> economy;
    std::thread server_thread;
    uWS::Loop* loop{nullptr};
    us_listen_socket_t* listen_socket{nullptr};

    explicit EconomyTestServer(const json& catalogue_doc = ValidDoc()) {
        setenv("JWT_SECRET", "test-jwt-secret", 1);
        setenv("PASSWORD_PEPPER", "test-password-pepper", 1);
        (void)Database::Get().RunMigrations();

        catalogue = std::make_shared<Catalogue>(Catalogue::Parse(catalogue_doc));
        economy = std::make_shared<EconomyService>(Database::Get(), *catalogue);

        std::promise<void> bound;
        server_thread = std::thread([this, &bound] {
            loop = uWS::Loop::get();

            uWS::SocketContextOptions options;
            options.key_file_name = "key.pem";
            options.cert_file_name = "cert.pem";

            HttpRouter router;
            EconomyController economy_controller(router, *economy, *catalogue, *blanks);

            AppHttp app(options);
            router.Attach(app);

            // INFO: port 0 asks the OS for a free port, so a busy number
            //       cannot leave the tests talking to nothing.
            app.listen(0, [this, &bound](auto* token) {
                if (token) {
                    listen_socket = token;
                    g_bound_port = us_socket_local_port(
                        kAppSSL, reinterpret_cast<us_socket_t*>(token));
                }
                bound.set_value();
            });
            app.run();
        });

        bound.get_future().wait();
        if (listen_socket == nullptr || g_bound_port <= 0) {
            if (server_thread.joinable()) server_thread.join();
            throw std::runtime_error("economy test server failed to bind a port");
        }
    }

    ~EconomyTestServer() {
        if (listen_socket && loop) {
            loop->defer([this]() { us_listen_socket_close(kAppSSL, listen_socket); });
        }
        if (server_thread.joinable()) server_thread.join();
    }

    EconomyTestServer(const EconomyTestServer&) = delete;
    EconomyTestServer& operator=(const EconomyTestServer&) = delete;
};

/** @brief A registered account with a valid session cookie pair. */
struct TestUser {
    std::string username;
    std::string cookies;
};

/** @brief Register `username` and mint its session cookie (no HTTP hop). */
TestUser RegisterUser(const std::string& username) {
    AuthService auth;
    REQUIRE(auth.Register(username, username + "@example.com", "password123").has_value());
    // INFO: write routes need a verified member; the fixture models a real one.
    REQUIRE(Database::Get()
                .Exec("UPDATE users SET email_verified = 1 WHERE username = ?;",
                      {username})
                .has_value());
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

/** @brief The buy request body for `item` under `request_id`. */
std::string BuyBody(const std::string& item, const std::string& request_id) {
    return json{{"item", item}, {"request_id", request_id}}.dump();
}

}  // namespace

TEST_CASE("economy controller: GET without a cookie is 401") {
    EconomyTestServer server;

    const auto res = Curl("GET", kMePath, "", "");
    CHECK(res.status == 401);
}

TEST_CASE("economy controller: GET as guest is 403 guest") {
    EconomyTestServer server;
    const TestUser guest = MakeGuest();

    const auto res = Curl("GET", kMePath, guest.cookies, "");
    REQUIRE(res.status == 403);
    CHECK(res.body["error"] == "guest");
}

TEST_CASE("economy controller: GET returns balance, owned and at most 50 ledger rows") {
    EconomyTestServer server;
    const TestUser user = RegisterUser(Name("me"));
    for (int i = 0; i < 60; ++i) {
        REQUIRE(server.economy->Credit(user.username, 10, "grant",
                                       "seed-" + std::to_string(i), 1000 + i));
    }
    REQUIRE(server.economy->Buy(user.username, "uni:hat_cap", "req-me", 2000).status ==
            uni::economy::BuyStatus::kOk);

    const auto res = Curl("GET", kMePath, user.cookies, "");
    REQUIRE(res.status == 200);
    CHECK(res.body["balance"] == 600 - 100);
    REQUIRE(res.body.contains("owned"));
    REQUIRE(res.body.contains("ledger"));

    bool owns_cap = false;
    for (const json& id : res.body["owned"]) {
        if (id == "uni:hat_cap") owns_cap = true;
    }
    CHECK(owns_cap);

    CHECK(res.body["ledger"].size() == 50);
    const json& newest = res.body["ledger"].front();
    CHECK(newest["source"] == "purchase");
    CHECK(newest["ref"] == "req-me");
    CHECK(newest["amount"] == -100);
    CHECK(newest.contains("created_at"));
}

TEST_CASE("economy controller: GET lists a starter rule set without a purchase row") {
    EconomyTestServer server;
    const TestUser user = RegisterUser(Name("starter_owned"));

    const auto res = Curl("GET", kMePath, user.cookies, "");
    REQUIRE(res.status == 200);
    bool owns_starter_rule = false;
    for (const json& id : res.body["owned"]) {
        if (id == "uni:rules_starter") owns_starter_rule = true;
    }
    CHECK(owns_starter_rule);
    CHECK(res.body["ledger"].empty());
}

TEST_CASE("economy controller: buy succeeds and returns the new balance") {
    EconomyTestServer server;
    const TestUser user = RegisterUser(Name("buy"));
    REQUIRE(server.economy->Credit(user.username, 250, "grant", "seed", 1000));

    const auto res = Curl("POST", kBuyPath, user.cookies,
                          BuyBody("uni:hat_cap", "req-buy"));
    REQUIRE(res.status == 200);
    CHECK(res.body["item"] == "uni:hat_cap");
    CHECK(res.body["balance"] == 150);
}

TEST_CASE("economy controller: a stale expected_price is 409 price_changed and free") {
    EconomyTestServer server;
    const TestUser user = RegisterUser(Name("stale"));
    REQUIRE(server.economy->Credit(user.username, 250, "grant", "seed", 1000));

    const auto stale = Curl("POST", kBuyPath, user.cookies,
                            json{{"item", "uni:hat_cap"},
                                 {"request_id", "req-stale"},
                                 {"expected_price", 50}}
                                .dump());
    REQUIRE(stale.status == 409);
    CHECK(stale.body["error"] == "price_changed");
    CHECK(stale.body["price"] == 100);
    CHECK(server.economy->Balance(user.username) == 250);
    CHECK(server.economy->Recent(user.username).size() == 1);

    const auto fresh = Curl("POST", kBuyPath, user.cookies,
                            json{{"item", "uni:hat_cap"},
                                 {"request_id", "req-fresh"},
                                 {"expected_price", 100}}
                                .dump());
    REQUIRE(fresh.status == 200);
    CHECK(fresh.body["balance"] == 150);
}

TEST_CASE("economy controller: a bad expected_price is 400 bad_json") {
    EconomyTestServer server;
    const TestUser user = RegisterUser(Name("badprice"));
    REQUIRE(server.economy->Credit(user.username, 250, "grant", "seed", 1000));

    for (const json& bad : {json(-1), json("80"), json(8.5)}) {
        const auto res = Curl("POST", kBuyPath, user.cookies,
                              json{{"item", "uni:hat_cap"},
                                   {"request_id", "req-badprice"},
                                   {"expected_price", bad}}
                                  .dump());
        CHECK(res.status == 400);
        CHECK(res.body["error"] == "bad_json");
    }
    CHECK(server.economy->Balance(user.username) == 250);
}

TEST_CASE("economy controller: buy with a bad body is 400 bad_json") {
    EconomyTestServer server;
    const TestUser user = RegisterUser(Name("badjson"));

    const auto res = Curl("POST", kBuyPath, user.cookies, "{not valid json");
    REQUIRE(res.status == 400);
    CHECK(res.body["error"] == "bad_json");
}

TEST_CASE("economy controller: buy one cash short is 402 insufficient_cash") {
    EconomyTestServer server;
    const TestUser user = RegisterUser(Name("short"));
    REQUIRE(server.economy->Credit(user.username, 100, "grant", "seed", 1000));

    const auto res = Curl("POST", kBuyPath, user.cookies,
                          BuyBody("uni:mask_visor", "req-short"));
    REQUIRE(res.status == 402);
    CHECK(res.body["error"] == "insufficient_cash");
}

TEST_CASE("economy controller: buy of an unknown item is 404 unknown_item") {
    EconomyTestServer server;
    const TestUser user = RegisterUser(Name("unknown"));
    REQUIRE(server.economy->Credit(user.username, 500, "grant", "seed", 1000));

    const auto res = Curl("POST", kBuyPath, user.cookies,
                          BuyBody("uni:does_not_exist", "req-unknown"));
    REQUIRE(res.status == 404);
    CHECK(res.body["error"] == "unknown_item");
}

TEST_CASE("economy controller: buying an owned item again is 409 already_owned") {
    EconomyTestServer server;
    const TestUser user = RegisterUser(Name("owned"));
    REQUIRE(server.economy->Credit(user.username, 500, "grant", "seed", 1000));

    const auto first = Curl("POST", kBuyPath, user.cookies,
                            BuyBody("uni:hat_cap", "req-owned-1"));
    REQUIRE(first.status == 200);

    const auto second = Curl("POST", kBuyPath, user.cookies,
                             BuyBody("uni:hat_cap", "req-owned-2"));
    REQUIRE(second.status == 409);
    CHECK(second.body["error"] == "already_owned");
}

TEST_CASE("economy controller: buying a hidden item is 410 not_available") {
    EconomyTestServer server;
    const TestUser user = RegisterUser(Name("unavailable"));
    REQUIRE(server.economy->Credit(user.username, 500, "grant", "seed", 1000));

    const auto res = Curl("POST", kBuyPath, user.cookies,
                          BuyBody("uni:hat_hidden", "req-hidden"));
    REQUIRE(res.status == 410);
    CHECK(res.body["error"] == "not_available");
}

TEST_CASE("economy controller: a failed buy commit is 500 internal") {
    EconomyTestServer server;
    const TestUser user = RegisterUser(Name("commit"));
    REQUIRE(server.economy->Credit(user.username, 500, "grant", "seed", 1000));

    Database::Get().FailNextCommitForTests();
    const auto res = Curl("POST", kBuyPath, user.cookies,
                          BuyBody("uni:hat_cap", "req-commit"));
    REQUIRE(res.status == 500);
    CHECK(res.body["error"] == "internal");
}

TEST_CASE("economy controller: buying a secret item is 410 not_available") {
    json doc = ValidDoc();
    for (json& item : doc["items"]) {
        if (item["id"] == "uni:hat_cap") item["secret"] = json{{"hint", "x"}};
    }
    EconomyTestServer server(doc);
    const TestUser user = RegisterUser(Name("secret"));
    REQUIRE(server.economy->Credit(user.username, 500, "grant", "seed", 1000));

    const auto res = Curl("POST", kBuyPath, user.cookies,
                          BuyBody("uni:hat_cap", "req-secret"));
    REQUIRE(res.status == 410);
    CHECK(res.body["error"] == "not_available");
}

TEST_CASE("economy controller: buy as guest is 403 guest") {
    EconomyTestServer server;
    const TestUser guest = MakeGuest();

    const auto res = Curl("POST", kBuyPath, guest.cookies,
                          BuyBody("uni:hat_cap", "req-guest"));
    REQUIRE(res.status == 403);
    CHECK(res.body["error"] == "guest");
}

TEST_CASE("economy controller: buy a paid swatch and list it in owned") {
    EconomyTestServer server;
    const TestUser user = RegisterUser(Name("swatch"));
    REQUIRE(server.economy->Credit(user.username, 250, "grant", "seed", 1000));

    const auto bought = Curl("POST", kBuyPath, user.cookies,
                             BuyBody("uni:neon:hot", "req-swatch"));
    REQUIRE(bought.status == 200);
    CHECK(bought.body["item"] == "uni:neon:hot");
    CHECK(bought.body["balance"] == 0);

    const auto me = Curl("GET", kMePath, user.cookies, "");
    REQUIRE(me.status == 200);
    bool owns_swatch = false;
    for (const json& id : me.body["owned"]) {
        if (id == "uni:neon:hot") owns_swatch = true;
    }
    CHECK(owns_swatch);
}

TEST_CASE("economy controller: buy a palette and list its id in owned") {
    EconomyTestServer server;
    const TestUser user = RegisterUser(Name("palette"));
    REQUIRE(server.economy->Credit(user.username, 250, "grant", "seed", 1000));

    const auto bought = Curl("POST", kBuyPath, user.cookies,
                             BuyBody("uni:neon", "req-palette"));
    REQUIRE(bought.status == 200);
    CHECK(bought.body["item"] == "uni:neon");
    CHECK(bought.body["balance"] == 0);

    const auto me = Curl("GET", kMePath, user.cookies, "");
    REQUIRE(me.status == 200);
    bool owns_palette = false;
    for (const json& id : me.body["owned"]) {
        if (id == "uni:neon") owns_palette = true;
    }
    CHECK(owns_palette);
}

TEST_CASE("economy controller: buy a hidden swatch is 410 not_available") {
    EconomyTestServer server;
    const TestUser user = RegisterUser(Name("swatch_hidden"));
    REQUIRE(server.economy->Credit(user.username, 600, "grant", "seed", 1000));

    const auto res = Curl("POST", kBuyPath, user.cookies,
                          BuyBody("uni:neon:secret", "req-swatch-hidden"));
    REQUIRE(res.status == 410);
    CHECK(res.body["error"] == "not_available");
}

TEST_CASE("economy controller: wishlist round trip keeps the oldest first") {
    EconomyTestServer server;
    const TestUser user = RegisterUser(Name("wishlist"));

    const auto empty = Curl("GET", kWishlistPath, user.cookies, "");
    REQUIRE(empty.status == 200);
    CHECK(empty.body["items"].empty());

    const std::string first_body = json{{"item", "uni:hat_cap"}}.dump();
    const std::string second_body = json{{"item", "uni:mask_visor"}}.dump();

    const auto first = Curl("POST", kWishlistPath, user.cookies, first_body);
    REQUIRE(first.status == 200);
    CHECK(first.body["items"] == json::array({"uni:hat_cap"}));

    const auto second = Curl("POST", kWishlistPath, user.cookies, second_body);
    REQUIRE(second.status == 200);
    CHECK(second.body["items"] == json::array({"uni:hat_cap", "uni:mask_visor"}));

    const auto duplicate = Curl("POST", kWishlistPath, user.cookies, first_body);
    REQUIRE(duplicate.status == 200);
    CHECK(duplicate.body["items"].size() == 2);

    const auto listed = Curl("GET", kWishlistPath, user.cookies, "");
    REQUIRE(listed.status == 200);
    CHECK(listed.body["items"] == json::array({"uni:hat_cap", "uni:mask_visor"}));

    const auto removed = Curl("DELETE", kWishlistPath, user.cookies, first_body);
    REQUIRE(removed.status == 200);
    CHECK(removed.body["items"] == json::array({"uni:mask_visor"}));

    const auto again = Curl("DELETE", kWishlistPath, user.cookies, first_body);
    REQUIRE(again.status == 200);
    CHECK(again.body["items"] == json::array({"uni:mask_visor"}));
}

TEST_CASE("economy controller: wishlist rejects unknown or hidden, allows unlisted") {
    EconomyTestServer server;
    const TestUser user = RegisterUser(Name("wishlist_rules"));

    const auto unknown = Curl("POST", kWishlistPath, user.cookies,
                              json{{"item", "uni:does_not_exist"}}.dump());
    REQUIRE(unknown.status == 404);
    CHECK(unknown.body["error"] == "unknown_item");

    const auto hidden = Curl("POST", kWishlistPath, user.cookies,
                             json{{"item", "uni:hat_hidden"}}.dump());
    REQUIRE(hidden.status == 404);
    CHECK(hidden.body["error"] == "not_available");

    const auto unlisted = Curl("POST", kWishlistPath, user.cookies,
                               json{{"item", "uni:hat_unlisted"}}.dump());
    REQUIRE(unlisted.status == 200);
    CHECK(unlisted.body["items"] == json::array({"uni:hat_unlisted"}));

    const auto bad = Curl("POST", kWishlistPath, user.cookies, "{not valid json");
    REQUIRE(bad.status == 400);
    CHECK(bad.body["error"] == "bad_json");
}

TEST_CASE("economy controller: wishlist refuses guests and missing sessions") {
    EconomyTestServer server;
    const TestUser guest = MakeGuest();

    const auto no_cookie = Curl("GET", kWishlistPath, "", "");
    REQUIRE(no_cookie.status == 401);

    const auto as_guest = Curl("GET", kWishlistPath, guest.cookies, "");
    REQUIRE(as_guest.status == 403);
    CHECK(as_guest.body["error"] == "guest");

    const auto guest_add = Curl("POST", kWishlistPath, guest.cookies,
                                json{{"item", "uni:mask_visor"}}.dump());
    REQUIRE(guest_add.status == 403);
    CHECK(guest_add.body["error"] == "guest");
}

TEST_CASE("economy controller: popular orders by purchases and counts wishlists") {
    EconomyTestServer server;
    const TestUser buyer_a = RegisterUser(Name("popular_a"));
    const TestUser buyer_b = RegisterUser(Name("popular_b"));
    REQUIRE(server.economy->Credit(buyer_a.username, 1000, "grant", "seed", 1000));
    REQUIRE(server.economy->Credit(buyer_b.username, 1000, "grant", "seed", 1000));

    const auto now = static_cast<std::int64_t>(std::time(nullptr));
    REQUIRE(server.economy->Buy(buyer_a.username, "uni:card_back_stars",
                                "popular-a-1", now).status ==
            uni::economy::BuyStatus::kOk);
    REQUIRE(server.economy->Buy(buyer_b.username, "uni:card_back_stars",
                                "popular-b-1", now).status ==
            uni::economy::BuyStatus::kOk);
    REQUIRE(server.economy->Buy(buyer_a.username, "uni:playmat_dusk",
                                "popular-a-2", now).status ==
            uni::economy::BuyStatus::kOk);

    const auto wishlisted = Curl("POST", kWishlistPath, buyer_a.cookies,
                                 json{{"item", "uni:card_back_stars"}}.dump());
    REQUIRE(wishlisted.status == 200);

    const auto res = Curl("GET", std::string(kPopularPath) + "?days=7&limit=12",
                          buyer_a.cookies, "");
    REQUIRE(res.status == 200);
    CHECK(res.body["days"] == 7);

    int stars_at = -1;
    int dusk_at = -1;
    for (int i = 0; i < static_cast<int>(res.body["items"].size()); ++i) {
        const json& entry = res.body["items"][i];
        if (entry["item"] == "uni:card_back_stars") {
            stars_at = i;
            CHECK(entry["purchases"] == 2);
            CHECK(entry["wishlists"] == 1);
        }
        if (entry["item"] == "uni:playmat_dusk") {
            dusk_at = i;
            CHECK(entry["purchases"] == 1);
            CHECK(entry["wishlists"] == 0);
        }
    }
    REQUIRE(stars_at >= 0);
    REQUIRE(dusk_at >= 0);
    CHECK(stars_at < dusk_at);

    const auto clamped = Curl("GET", std::string(kPopularPath) + "?days=0&limit=1",
                              buyer_a.cookies, "");
    REQUIRE(clamped.status == 200);
    CHECK(clamped.body["days"] == 1);
    CHECK(clamped.body["items"].size() == 1);

    const TestUser guest = MakeGuest();
    const auto as_guest = Curl("GET", kPopularPath, guest.cookies, "");
    REQUIRE(as_guest.status == 403);
    CHECK(as_guest.body["error"] == "guest");
}

TEST_CASE("economy controller: cosmetics start empty and equip owned items") {
    EconomyTestServer server;
    const TestUser user = RegisterUser(Name("cosmetics"));

    const auto empty = Curl("GET", kCosmeticsPath, user.cookies, "");
    REQUIRE(empty.status == 200);
    REQUIRE(empty.body["slots"].is_object());
    CHECK(empty.body["slots"]["card_face"].is_null());
    CHECK(empty.body["slots"]["card_back"].is_null());
    CHECK(empty.body["slots"]["playmat"].is_null());
    REQUIRE(empty.body["slots"].contains("background"));
    CHECK(empty.body["slots"]["background"].is_null());
    CHECK(empty.body["slots"].size() == 4);

    REQUIRE(server.economy->GrantItem(user.username, "uni:card_back_stars",
                                      "test", 1000));
    const auto equipped = Curl(
        "PUT", kCosmeticsPath, user.cookies,
        json{{"slot", "card_back"}, {"item", "uni:card_back_stars"}}.dump());
    REQUIRE(equipped.status == 200);
    CHECK(equipped.body["slots"]["card_back"] == "uni:card_back_stars");
    CHECK(equipped.body["slots"]["card_face"].is_null());
    CHECK(equipped.body["slots"]["playmat"].is_null());

    REQUIRE(server.economy->GrantItem(user.username, "uni:card_face_midnight",
                                      "test", 1000));
    const auto second = Curl(
        "PUT", kCosmeticsPath, user.cookies,
        json{{"slot", "card_face"}, {"item", "uni:card_face_midnight"}}.dump());
    REQUIRE(second.status == 200);
    CHECK(second.body["slots"]["card_face"] == "uni:card_face_midnight");
    CHECK(second.body["slots"]["card_back"] == "uni:card_back_stars");

    REQUIRE(server.economy->GrantItem(user.username, "uni:backdrop_midnight",
                                      "test", 1000));
    const auto backdrop = Curl(
        "PUT", kCosmeticsPath, user.cookies,
        json{{"slot", "background"}, {"item", "uni:backdrop_midnight"}}.dump());
    REQUIRE(backdrop.status == 200);
    CHECK(backdrop.body["slots"]["background"] == "uni:backdrop_midnight");
    CHECK(backdrop.body["slots"]["card_face"] == "uni:card_face_midnight");
    CHECK(backdrop.body["slots"].size() == 4);

    const auto loaded = Curl("GET", kCosmeticsPath, user.cookies, "");
    REQUIRE(loaded.status == 200);
    CHECK(loaded.body["slots"] == backdrop.body["slots"]);
}

TEST_CASE("economy controller: a null item clears a cosmetic slot") {
    EconomyTestServer server;
    const TestUser user = RegisterUser(Name("cosmetics_clear"));
    REQUIRE(server.economy->GrantItem(user.username, "uni:backdrop_midnight",
                                      "test", 1000));
    REQUIRE(server.economy->GrantItem(user.username, "uni:card_back_stars",
                                      "test", 1000));
    REQUIRE(Curl("PUT", kCosmeticsPath, user.cookies,
                 json{{"slot", "background"}, {"item", "uni:backdrop_midnight"}}
                     .dump())
                .status == 200);
    REQUIRE(Curl("PUT", kCosmeticsPath, user.cookies,
                 json{{"slot", "card_back"}, {"item", "uni:card_back_stars"}}
                     .dump())
                .status == 200);

    const auto cleared =
        Curl("PUT", kCosmeticsPath, user.cookies,
             json{{"slot", "background"}, {"item", nullptr}}.dump());
    REQUIRE(cleared.status == 200);
    CHECK(cleared.body["slots"]["background"].is_null());
    CHECK(cleared.body["slots"]["card_back"] == "uni:card_back_stars");

    const auto again =
        Curl("PUT", kCosmeticsPath, user.cookies,
             json{{"slot", "background"}, {"item", nullptr}}.dump());
    REQUIRE(again.status == 200);
    CHECK(again.body["slots"]["background"].is_null());

    const auto loaded = Curl("GET", kCosmeticsPath, user.cookies, "");
    REQUIRE(loaded.status == 200);
    CHECK(loaded.body["slots"]["background"].is_null());
    CHECK(loaded.body["slots"]["card_back"] == "uni:card_back_stars");
}

TEST_CASE("economy controller: clearing a cosmetic stays strict") {
    EconomyTestServer server;
    const TestUser user = RegisterUser(Name("cosmetics_strict"));

    const auto missing_item = Curl("PUT", kCosmeticsPath, user.cookies,
                                   json{{"slot", "background"}}.dump());
    REQUIRE(missing_item.status == 400);
    CHECK(missing_item.body["error"] == "bad_json");

    const auto number_item =
        Curl("PUT", kCosmeticsPath, user.cookies,
             json{{"slot", "background"}, {"item", 7}}.dump());
    REQUIRE(number_item.status == 400);
    CHECK(number_item.body["error"] == "bad_json");

    const auto empty_item =
        Curl("PUT", kCosmeticsPath, user.cookies,
             json{{"slot", "background"}, {"item", ""}}.dump());
    REQUIRE(empty_item.status == 400);
    CHECK(empty_item.body["error"] == "bad_json");

    const auto bad_slot = Curl("PUT", kCosmeticsPath, user.cookies,
                               json{{"slot", "hat"}, {"item", nullptr}}.dump());
    REQUIRE(bad_slot.status == 400);
    CHECK(bad_slot.body["error"] == "bad_json");

    const auto fx_slot =
        Curl("PUT", kCosmeticsPath, user.cookies,
             json{{"slot", "fx_win"}, {"item", nullptr}}.dump());
    REQUIRE(fx_slot.status == 400);
    CHECK(fx_slot.body["error"] == "bad_json");

    const TestUser guest = MakeGuest();
    const auto as_guest =
        Curl("PUT", kCosmeticsPath, guest.cookies,
             json{{"slot", "background"}, {"item", nullptr}}.dump());
    REQUIRE(as_guest.status == 403);
    CHECK(as_guest.body["error"] == "guest");
}

TEST_CASE("economy controller: cosmetics reject unowned, unknown and bad slots") {
    EconomyTestServer server;
    const TestUser user = RegisterUser(Name("cosmetics_rules"));

    const auto unowned = Curl(
        "PUT", kCosmeticsPath, user.cookies,
        json{{"slot", "playmat"}, {"item", "uni:playmat_dusk"}}.dump());
    REQUIRE(unowned.status == 404);
    CHECK(unowned.body["error"] == "not_owned");

    const auto unknown = Curl(
        "PUT", kCosmeticsPath, user.cookies,
        json{{"slot", "card_back"}, {"item", "uni:does_not_exist"}}.dump());
    REQUIRE(unknown.status == 404);
    CHECK(unknown.body["error"] == "unknown_item");

    REQUIRE(server.economy->GrantItem(user.username, "uni:card_back_stars",
                                      "test", 1000));
    const auto wrong_slot = Curl(
        "PUT", kCosmeticsPath, user.cookies,
        json{{"slot", "card_face"}, {"item", "uni:card_back_stars"}}.dump());
    REQUIRE(wrong_slot.status == 400);
    CHECK(wrong_slot.body["error"] == "bad_json");

    const auto bad_slot = Curl(
        "PUT", kCosmeticsPath, user.cookies,
        json{{"slot", "hat"}, {"item", "uni:card_back_stars"}}.dump());
    REQUIRE(bad_slot.status == 400);
    CHECK(bad_slot.body["error"] == "bad_json");
    CHECK(bad_slot.body["detail"]
          == "slot must be card_face, card_back, playmat or background");

    REQUIRE(server.economy->GrantItem(user.username, "uni:fx_win_burst", "test",
                                      1000));
    const auto fx_slot = Curl(
        "PUT", kCosmeticsPath, user.cookies,
        json{{"slot", "fx_win"}, {"item", "uni:fx_win_burst"}}.dump());
    REQUIRE(fx_slot.status == 400);
    CHECK(fx_slot.body["error"] == "bad_json");

    const TestUser guest = MakeGuest();
    const auto as_guest = Curl("GET", kCosmeticsPath, guest.cookies, "");
    REQUIRE(as_guest.status == 403);
    CHECK(as_guest.body["error"] == "guest");
}

namespace {

/** @brief The claim body for `provider` under `request_id`. */
std::string ClaimBody(const std::string& provider, const std::string& request_id,
                      const std::string& proof = "good") {
    return json{{"provider", provider}, {"request_id", request_id}, {"proof", proof}}
        .dump();
}

/** @brief The number of `blanks:%` ledger rows for `username`. */
int BlanksRowCount(const std::string& username) {
    auto row = Database::Get().QueryOne(
        "SELECT COUNT(*) AS count FROM cash_ledger WHERE source LIKE 'blanks:%' "
        "AND user_id = (SELECT id FROM users WHERE username = ?);",
        {username});
    REQUIRE(row.has_value());
    REQUIRE(row->has_value());
    return row.value()->Get<int>("count");
}

}  // namespace

TEST_CASE("economy controller: blanks routes need a session and refuse guests") {
    EconomyTestServer server;
    const TestUser guest = MakeGuest();

    CHECK(Curl("GET", kBlanksPath, "", "").status == 401);
    CHECK(Curl("POST", kBlanksClaimPath, "", ClaimBody("test", "r")).status == 401);

    const auto list = Curl("GET", kBlanksPath, guest.cookies, "");
    REQUIRE(list.status == 403);
    CHECK(list.body["error"] == "guest");
    const auto claim = Curl("POST", kBlanksClaimPath, guest.cookies, ClaimBody("test", "r"));
    REQUIRE(claim.status == 403);
    CHECK(claim.body["error"] == "guest");
}

TEST_CASE("economy controller: GET blanks lists only enabled providers") {
    EconomyTestServer server;
    const TestUser user = RegisterUser(Name("blanks_list"));

    const auto res = Curl("GET", kBlanksPath, user.cookies, "");
    REQUIRE(res.status == 200);
    REQUIRE(res.body["providers"].size() == 2);
    const json& provider = res.body["providers"][0];
    CHECK(provider["id"] == "test");
    CHECK(provider["reward"] == 25);
    CHECK(provider["cooldown_s"] == 3600);
    CHECK(provider["daily_cap"] == 2);
    CHECK(provider["claims_today"] == 0);
    CHECK(provider["next_at"].is_number_integer());
    CHECK(provider["resets_at"].is_number_integer());
    CHECK(res.body["providers"][1]["id"] == "strict");
    CHECK(res.body["now"].is_number_integer());
    CHECK(provider["resets_at"].get<std::int64_t>() > res.body["now"].get<std::int64_t>());
}

TEST_CASE("economy controller: POST blanks claim rejects bad bodies and providers") {
    EconomyTestServer server;
    const TestUser user = RegisterUser(Name("blanks_bad"));

    const auto bad = Curl("POST", kBlanksClaimPath, user.cookies, "{\"provider\":1}");
    REQUIRE(bad.status == 400);
    CHECK(bad.body["error"] == "bad_json");
    const auto no_request = Curl("POST", kBlanksClaimPath, user.cookies,
                                 json{{"provider", "test"}}.dump());
    CHECK(no_request.status == 400);

    const auto unknown = Curl("POST", kBlanksClaimPath, user.cookies, ClaimBody("nope", "r"));
    REQUIRE(unknown.status == 404);
    CHECK(unknown.body["error"] == "unknown_provider");

    const auto disabled = Curl("POST", kBlanksClaimPath, user.cookies, ClaimBody("ad", "r"));
    REQUIRE(disabled.status == 403);
    CHECK(disabled.body["error"] == "provider_disabled");

    const auto rejected =
        Curl("POST", kBlanksClaimPath, user.cookies, ClaimBody("strict", "r"));
    REQUIRE(rejected.status == 403);
    CHECK(rejected.body["error"] == "unverified");
    const auto bad_proof =
        Curl("POST", kBlanksClaimPath, user.cookies, ClaimBody("test", "r", "bad"));
    CHECK(bad_proof.status == 403);
    CHECK(BlanksRowCount(user.username) == 0);
}

TEST_CASE("economy controller: POST blanks claim over 8 KiB is 400") {
    EconomyTestServer server;
    const TestUser user = RegisterUser(Name("blanks_big"));

    const auto res = Curl("POST", kBlanksClaimPath, user.cookies,
                          ClaimBody("test", "r", std::string(9000, 'x')));
    REQUIRE(res.status == 400);
    CHECK(res.body["error"] == "bad_json");
}

TEST_CASE("economy controller: POST blanks claim grants once per request id") {
    EconomyTestServer server;
    const TestUser user = RegisterUser(Name("blanks_grant"));

    const auto first = Curl("POST", kBlanksClaimPath, user.cookies, ClaimBody("test", "req-1"));
    REQUIRE(first.status == 200);
    CHECK(first.body["balance"] == 25);
    CHECK(first.body["reward"] == 25);
    CHECK(first.body["provider"] == "test");
    CHECK(BlanksRowCount(user.username) == 1);

    const auto replay = Curl("POST", kBlanksClaimPath, user.cookies, ClaimBody("test", "req-1"));
    REQUIRE(replay.status == 200);
    CHECK(replay.body["balance"] == 25);
    CHECK(BlanksRowCount(user.username) == 1);

    const auto list = Curl("GET", kBlanksPath, user.cookies, "");
    REQUIRE(list.status == 200);
    CHECK(list.body["providers"][0]["claims_today"] == 1);
}

TEST_CASE("economy controller: POST blanks claim answers cooldown with retry_at") {
    EconomyTestServer server;
    const TestUser user = RegisterUser(Name("blanks_cooldown"));
    REQUIRE(Curl("POST", kBlanksClaimPath, user.cookies, ClaimBody("test", "req-1")).status
            == 200);

    const auto res = Curl("POST", kBlanksClaimPath, user.cookies, ClaimBody("test", "req-2"));
    REQUIRE(res.status == 429);
    CHECK(res.body["error"] == "cooldown");
    CHECK(res.body["retry_at"].is_number_integer());
    CHECK(BlanksRowCount(user.username) == 1);
}

TEST_CASE("economy controller: POST blanks claim answers the daily cap with resets_at") {
    EconomyTestServer server;
    const TestUser user = RegisterUser(Name("blanks_cap"));
    const std::int64_t now = static_cast<std::int64_t>(std::time(nullptr));
    const RewardRule rule = server.blanks->Find("test")->reward;
    const std::int64_t day_start = uni::economy::UtcDayStart(now);
    for (int claim = 0; claim < rule.daily_cap; ++claim) {
        REQUIRE(server.economy
                    ->GrantReward(user.username, rule, "seed-" + std::to_string(claim),
                                  day_start + claim * rule.cooldown_s)
                    .status == uni::economy::GrantStatus::kOk);
    }

    const auto res = Curl("POST", kBlanksClaimPath, user.cookies, ClaimBody("test", "req-over"));
    REQUIRE(res.status == 429);
    CHECK(res.body["error"] == "daily_cap");
    CHECK(res.body["resets_at"].get<std::int64_t>() ==
          uni::economy::UtcDayStart(now) + uni::economy::kSecondsPerDay);
}
