#include <doctest/doctest.h>

#include <App.h>
#include <controllers/deck_controller.hpp>
#include <database.hpp>
#include <decks/deck_service.hpp>
#include <http_router.hpp>
#include <services/auth_service.hpp>
#include <websocket_context.hpp>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

/**
 * @file deck_controller_test.cpp
 * @brief The deck HTTP API: sessions, slots, visibility, copy, share and the
 *        no-existence-leak rule (design D13).
 *
 * Follows `economy_controller_test.cpp`: a real TLS uWS server on a local
 * port, driven with curl, because the handlers need a live `AppRequest` /
 * `AppResponse` pair. The port differs from the Workshop and content fixtures.
 */

using nlohmann::json;
using uni::decks::DeckStore;
using match::modload::DeckDef;
using match::modload::LoadedMod;
using match::modload::SettingDecl;

namespace {

// INFO: the port the running DeckTestServer bound; Curl reads it.
int g_bound_port = 0;
constexpr const char* kNotFoundBody =
    R"({"error":"not_found","detail":"deck not found"})";
constexpr const char* kDecksPath = "/decks";
constexpr const char* kSlotsPath = "/decks/slots";

/** @brief The base deck and the two mods every test knows about. */
match::modload::SettingDecl MakeSetting(const std::string& id, json range) {
    SettingDecl decl;
    decl.id    = id;
    decl.type  = "int";
    decl.range = std::move(range);
    return decl;
}

LoadedMod MakeUniMod() {
    LoadedMod mod;
    mod.manifest.id = "uni";
    mod.manifest.settings.push_back(
        MakeSetting("starting_cards", {{"min", 2}, {"max", 20}}));

    DeckDef classic;
    classic.id           = "classic";
    classic.namespace_id = "uni";
    classic.deck_id      = "uni:classic";
    classic.name         = "Classic";
    classic.mods         = {"uni"};
    classic.cards        = {{"uni:seven", 4}, {"uni:wild", 2}, {"sz:special", 1}};
    classic.settings     = json::object();
    classic.settings["uni:starting_cards"] = 7;
    classic.deal         = {{"hand_size", 7}, {"order", "sequential"}};
    mod.decks.push_back(classic);
    return mod;
}

LoadedMod MakeSevenZeroMod() {
    LoadedMod mod;
    mod.manifest.id = "seven_zero";
    return mod;
}

std::vector<LoadedMod> DefaultStagedMods() {
    return {MakeUniMod(), MakeSevenZeroMod()};
}

/**
 * @brief The availability and staged-mod providers under a test's control.
 *
 * Every username defaults to both test mods. `Set` narrows one account so a
 * copy test can exercise the missing-mod 403.
 */
struct ModState {
    std::mutex mutex;
    std::shared_ptr<const std::vector<LoadedMod>> staged;
    std::map<std::string, std::vector<std::string>> overrides;

    ModState()
        : staged(std::make_shared<const std::vector<LoadedMod>>(
              DefaultStagedMods())) {}

    std::vector<std::string> For(const std::string& username) {
        std::lock_guard<std::mutex> guard(mutex);
        const auto found = overrides.find(username);
        if (found != overrides.end()) return found->second;
        return {"seven_zero", "uni"};
    }

    std::shared_ptr<const std::vector<LoadedMod>> Staged() {
        std::lock_guard<std::mutex> guard(mutex);
        return staged;
    }

    void Set(const std::string& username, std::vector<std::string> mods) {
        std::lock_guard<std::mutex> guard(mutex);
        overrides[username] = std::move(mods);
    }
};

/** @brief One parsed HTTP response: status, headers and the JSON body. */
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
                      const std::string& cookies, const std::string& body,
                      const std::string& extra_headers = "") {
    std::string cmd = "curl -s -i -k -X " + method +
                      " -H 'Content-Type: application/json' ";
    if (!cookies.empty()) cmd += "-H 'Cookie: " + cookies + "' ";
    if (!body.empty()) cmd += "-d '" + body + "' ";
    cmd += extra_headers;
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

/** @brief Drop every row this file inserts, so cases cannot leak into each other. */
void CleanupRows() {
    Database& db = Database::Get();
    (void)db.Exec(
        "DELETE FROM cash_ledger WHERE user_id IN "
        "(SELECT id FROM users WHERE username LIKE 'deck_ctrl_%');");
    (void)db.Exec(
        "DELETE FROM user_decks WHERE owner_user_id IN "
        "(SELECT id FROM users WHERE username LIKE 'deck_ctrl_%');");
    (void)db.Exec(
        "DELETE FROM user_deck_slots WHERE user_id IN "
        "(SELECT id FROM users WHERE username LIKE 'deck_ctrl_%');");
    (void)db.Exec("DELETE FROM friends WHERE user_a LIKE 'deck_ctrl_%' "
                  "OR user_b LIKE 'deck_ctrl_%';");
    (void)db.Exec("DELETE FROM users WHERE username LIKE 'deck_ctrl_%';");
}

/** @brief The lobby configuration the `{lobby_id}` route reads in tests. */
struct LobbyStub {
    std::mutex mutex;
    std::string member;                 /**< Only this user is seated. */
    std::optional<uni::decks::DeckRow> row;
};

/** @brief A live server exposing the DeckController routes. */
struct DeckTestServer {
    std::shared_ptr<ModState>  state = std::make_shared<ModState>();
    std::shared_ptr<LobbyStub> lobby = std::make_shared<LobbyStub>();
    std::thread server_thread;
    uWS::Loop* loop{nullptr};
    us_listen_socket_t* listen_socket{nullptr};

    explicit DeckTestServer(ShareLimits share_limits = {}) {
        setenv("JWT_SECRET", "test-jwt-secret", 1);
        setenv("PASSWORD_PEPPER", "test-password-pepper", 1);
        (void)Database::Get().RunMigrations();
        CleanupRows();

        std::promise<void> bound;
        server_thread = std::thread([this, &bound, share_limits] {
            loop = uWS::Loop::get();

            uWS::SocketContextOptions options;
            options.key_file_name  = "key.pem";
            options.cert_file_name = "cert.pem";

            HttpRouter router;
            DeckStore store;
            const std::shared_ptr<ModState> state = this->state;
            const std::shared_ptr<LobbyStub> lobby = this->lobby;
            DeckController decks(
                router, store,
                [state](const std::string& username) {
                    return state->For(username);
                },
                [state](const std::string&, const std::vector<std::string>&) {
                    return state->Staged();
                },
                share_limits);
            decks.SetLobbyDeckProvider(
                [lobby](int lobby_id,
                        const std::string& username)
                    -> Result<uni::decks::DeckRow> {
                    std::lock_guard<std::mutex> guard(lobby->mutex);
                    if (lobby_id != 7 || username != lobby->member
                        || !lobby->row.has_value()) {
                        return std::unexpected(Error::NotFound("lobby not found"));
                    }
                    return *lobby->row;
                });

            AppHttp app(options);
            router.Attach(app);

            app.listen(0, [this, &bound](auto* token) {
                if (token) {
                    listen_socket = token;
                    // INFO: port 0 asks the OS for a free port, so a busy
                    //       number cannot leave the tests talking to nothing.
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
            throw std::runtime_error("deck test server failed to bind a port");
        }
    }

    ~DeckTestServer() {
        if (listen_socket && loop) {
            loop->defer([this]() { us_listen_socket_close(kAppSSL, listen_socket); });
        }
        if (server_thread.joinable()) server_thread.join();
        // INFO: `deck_store_test` lists public decks of every owner, so a
        //       leftover public row here would change its expected counts.
        CleanupRows();
    }

    DeckTestServer(const DeckTestServer&) = delete;
    DeckTestServer& operator=(const DeckTestServer&) = delete;
};

/** @brief A registered account with a valid session cookie pair. */
struct TestUser {
    std::string username;
    std::string cookies;
};

/** @brief Register `tag` as a verified account and mint its cookie pair. */
TestUser RegisterUser(const std::string& tag) {
    const std::string username = "deck_ctrl_" + tag;
    AuthService auth;
    REQUIRE(auth.Register(username, username + "@deck.test", "password123")
                .has_value());
    REQUIRE(Database::Get()
                .Exec("UPDATE users SET email_verified = 1 WHERE username = ?;",
                      {username})
                .has_value());
    auto token = AuthService::IssueToken(username);
    REQUIRE(token.has_value());
    return {username, "auth_token=" + *token + "; ws_token=" + *token};
}

/** @brief Register `tag` but leave the email unverified (not a full member). */
TestUser RegisterUnverified(const std::string& tag) {
    const std::string username = "deck_ctrl_" + tag;
    AuthService auth;
    REQUIRE(auth.Register(username, username + "@deck.test", "password123")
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

/** @brief Friend `a` and `b` through an accepted link. */
void MakeFriends(const std::string& a, const std::string& b) {
    REQUIRE(Database::Get()
                .Exec("INSERT INTO friends (user_a, user_b, status) "
                      "VALUES (?, ?, 'accepted');",
                      {a, b})
                .has_value());
}

/** @brief A complete deck payload with both override bags present. */
json DeckPayload(const std::string& name,
                 const std::string& visibility = "private",
                 std::vector<std::string> mods = {"uni"},
                 json cards = json::object(),
                 json settings = json::object()) {
    return json{{"name", name},
                {"description", "a controller test deck"},
                {"visibility", visibility},
                {"base_deck", "uni:classic"},
                {"mods", std::move(mods)},
                {"overrides",
                 {{"cards", std::move(cards)},
                  {"settings", std::move(settings)}}}};
}

/** @brief POST one payload and return the whole response. */
TestHttpResponse PostDeck(const TestUser& user, const json& payload) {
    return Curl("POST", kDecksPath, user.cookies, payload.dump());
}

/** @brief Create a deck and require 201, returning its wire row. */
json NewDeck(const TestUser& user, const json& payload) {
    const TestHttpResponse res = PostDeck(user, payload);
    REQUIRE(res.status == 201);
    REQUIRE(res.body.contains("deck"));
    return res.body["deck"];
}

/** @brief True when `list` (a `/decks` body) contains `deck_id`. */
bool ContainsDeck(const json& list, int deck_id) {
    for (const json& row : list["decks"]) {
        if (row["deck_id"] == deck_id) return true;
    }
    return false;
}

/** @brief Assert one response is the shared 404 body and nothing else. */
void CheckNotFound(const TestHttpResponse& res) {
    CHECK_EQ(res.status, 404);
    CHECK_EQ(res.raw_body, kNotFoundBody);
    CHECK_FALSE(res.raw_body.find("name") != std::string::npos);
    CHECK_FALSE(res.raw_body.find("deck_id") != std::string::npos);
    CHECK_FALSE(res.raw_body.find("availability") != std::string::npos);
}

/** @brief Give `username` a Blanks balance directly, as a purchase would. */
void SetBalance(const std::string& username, int balance) {
    REQUIRE(Database::Get()
                .Exec("UPDATE users SET cash_balance = ? WHERE username = ?;",
                      {balance, username})
                .has_value());
}

/** @brief The ledger amounts of `username`, oldest first. */
std::vector<int> LedgerAmounts(const std::string& username) {
    std::vector<int> amounts;
    auto rows = Database::Get().Query(
        "SELECT amount FROM cash_ledger WHERE user_id = "
        "(SELECT id FROM users WHERE username = ?) ORDER BY id;",
        {username});
    if (!rows.has_value()) return amounts;
    for (const DbRow& row : *rows) amounts.push_back(row.Get<int>("amount"));
    return amounts;
}

/** @brief POST one unlock with an `X-Request-Id`, optionally with a body. */
TestHttpResponse UnlockSlot(const TestUser& user, const std::string& request_id,
                            const std::string& body = "") {
    return Curl("POST", "/decks/slots/unlock", user.cookies, body,
                "-H 'X-Request-Id: " + request_id + "' ");
}

/** @brief Sets `UNI_DECK_CARD_LIMIT` for one test and restores it after. */
struct CardLimitGuard {
    explicit CardLimitGuard(const std::string& value) {
        const char* current = std::getenv("UNI_DECK_CARD_LIMIT");
        if (current != nullptr) previous_ = std::string(current);
        setenv("UNI_DECK_CARD_LIMIT", value.c_str(), 1);
    }
    ~CardLimitGuard() {
        if (previous_.has_value()) {
            setenv("UNI_DECK_CARD_LIMIT", previous_->c_str(), 1);
        } else {
            unsetenv("UNI_DECK_CARD_LIMIT");
        }
    }
    CardLimitGuard(const CardLimitGuard&)            = delete;
    CardLimitGuard& operator=(const CardLimitGuard&) = delete;

private:
    std::optional<std::string> previous_;
};

}  // namespace

TEST_CASE("deck controller: session is required and writes need a full member") {
    DeckTestServer server;

    // INFO: a GET without a session is a page load; it goes to the root like
    //       any SPA route. A write keeps its JSON 401.
    const auto anonymous = Curl("GET", kDecksPath, "", "");
    CHECK_EQ(anonymous.status, 302);
    std::string location;
    for (const auto& [name, value] : anonymous.headers) {
        std::string lower = name;
        for (char& c : lower) c = static_cast<char>(std::tolower(c));
        if (lower == "location") location = value;
    }
    CHECK_EQ(location, "/");
    CHECK_EQ(Curl("GET", "/decks/slots", "", "").status, 302);

    const auto anonymous_write = Curl("POST", kDecksPath, "", "{}");
    CHECK_EQ(anonymous_write.status, 401);
    CHECK_EQ(anonymous_write.body["error"], "unauthorised");

    const TestUser guest = MakeGuest();
    CHECK_EQ(Curl("GET", kDecksPath, guest.cookies, "").status, 200);
    const auto guest_write = PostDeck(guest, DeckPayload("guest deck"));
    CHECK_EQ(guest_write.status, 403);
    CHECK_EQ(guest_write.body["error"], "guest");

    const TestUser unverified = RegisterUnverified("unverified");
    const auto unverified_write = PostDeck(unverified, DeckPayload("nope"));
    CHECK_EQ(unverified_write.status, 403);
    CHECK_EQ(unverified_write.body["error"], "guest");
}

TEST_CASE("deck controller: create returns the documented row and strips controls") {
    DeckTestServer server;
    const TestUser owner = RegisterUser("create_owner");

    json payload = DeckPayload("  My\nDeck\t ");
    payload["description"] = " line one\nline two ";

    const auto created = PostDeck(owner, payload);
    REQUIRE(created.status == 201);
    const json& deck = created.body["deck"];

    CHECK(deck["deck_id"].is_number_integer());
    CHECK_EQ(deck["name"], "MyDeck");
    CHECK_EQ(deck["description"], "line oneline two");
    CHECK_EQ(deck["visibility"], "private");
    CHECK_EQ(deck["base_deck"], "uni:classic");
    CHECK_EQ(deck["mods"], json::array({"uni"}));
    CHECK(deck["overrides"]["cards"].is_object());
    CHECK(deck["overrides"]["settings"].is_object());
    CHECK(deck["copy_of"].is_null());
    CHECK_EQ(deck["shared"], false);
    CHECK_EQ(deck["owned"], true);
    CHECK_EQ(deck["owner"], owner.username);
    CHECK_EQ(deck["availability"]["ok"], true);
    CHECK(deck["availability"]["missing_mods"].empty());
    CHECK(deck["created_s"].get<int>() > 0);

    CHECK_FALSE(deck.contains("share_code"));
    CHECK_FALSE(deck.contains("owner_user_id"));

    const std::string path = "/decks/" + std::to_string(deck["deck_id"].get<int>());
    const auto fetched = Curl("GET", path, owner.cookies, "");
    REQUIRE(fetched.status == 200);
    CHECK_EQ(fetched.body["deck"]["deck_id"], deck["deck_id"]);
    CHECK_EQ(fetched.body["deck"]["name"], "MyDeck");
}

TEST_CASE("deck controller: a lobby save uses the lobby row for the caller") {
    DeckTestServer server;
    const TestUser owner = RegisterUser("lobby_owner");

    uni::decks::DeckRow row;
    row.name       = "Lobby copy";
    row.base_deck  = "uni:classic";
    row.mods       = {"uni"};
    row.overrides  = {{"cards", json::object()},
                      {"settings", {{"uni:starting_cards", 9}}}};
    row.copy_of    = 42;
    {
        std::lock_guard<std::mutex> guard(server.lobby->mutex);
        server.lobby->member = owner.username;
        server.lobby->row    = row;
    }

    const auto created = Curl("POST", kDecksPath, owner.cookies,
                              json{{"lobby_id", 7}, {"name", "From lobby"}}.dump());
    REQUIRE(created.status == 201);
    CHECK_EQ(created.body["deck"]["name"], "From lobby");
    CHECK_EQ(created.body["deck"]["base_deck"], "uni:classic");
    CHECK_EQ(created.body["deck"]["copy_of"], 42);
    CHECK_EQ(created.body["deck"]["overrides"]["settings"]["uni:starting_cards"], 9);

    // INFO: the caller leaves the lobby, then the route answers like a
    //       missing lobby; no deck row exists to leak.
    {
        std::lock_guard<std::mutex> guard(server.lobby->mutex);
        server.lobby->member = "someone_else";
    }
    const auto denied = Curl("POST", kDecksPath, owner.cookies,
                             json{{"lobby_id", 7}}.dump());
    CHECK_EQ(denied.status, 404);
    CHECK_EQ(denied.raw_body, R"({"error":"not_found","detail":"lobby not found"})");

    // INFO: the caller does not own a mod the lobby needs (design D7).
    {
        std::lock_guard<std::mutex> guard(server.lobby->mutex);
        server.lobby->member = owner.username;
        row.mods             = {"uni", "seven_zero"};
        server.lobby->row    = row;
    }
    server.state->Set(owner.username, {"uni"});
    const auto missing = Curl("POST", kDecksPath, owner.cookies,
                              json{{"lobby_id", 7}}.dump());
    CHECK_EQ(missing.status, 403);
    CHECK_EQ(missing.body["error"], "missing_mods");
    CHECK_EQ(missing.body["missing_mods"], json::array({"seven_zero"}));
}

TEST_CASE("deck controller: three free slots, the fourth is 409, delete frees one") {
    DeckTestServer server;
    const TestUser owner = RegisterUser("slots_owner");

    for (int i = 0; i < 3; ++i) {
        NewDeck(owner, DeckPayload("slots " + std::to_string(i)));
    }

    const auto full = PostDeck(owner, DeckPayload("slots 4"));
    REQUIRE(full.status == 409);
    CHECK_EQ(full.body["error"], "slots_full");

    const auto before = Curl("GET", kSlotsPath, owner.cookies, "");
    REQUIRE(before.status == 200);
    CHECK_EQ(before.body["used"], 3);
    CHECK_EQ(before.body["available"], 0);
    CHECK_EQ(before.body["slots"], 3);
    CHECK_EQ(before.body["max_slots"], 5);
    CHECK_EQ(before.body["next_price"], 100);

    const auto list = Curl("GET", kDecksPath, owner.cookies, "");
    REQUIRE(list.status == 200);
    REQUIRE(list.body["decks"].size() == 3);
    const int first_id = list.body["decks"][0]["deck_id"].get<int>();

    const std::string path = "/decks/" + std::to_string(first_id);
    const auto removed = Curl("DELETE", path, owner.cookies, "");
    REQUIRE(removed.status == 200);
    CHECK_EQ(removed.body["deleted"], true);

    const auto after = Curl("GET", kSlotsPath, owner.cookies, "");
    REQUIRE(after.status == 200);
    CHECK_EQ(after.body["used"], 2);
    CHECK_EQ(after.body["available"], 1);

    CHECK_EQ(PostDeck(owner, DeckPayload("slots 5")).status, 201);
}

TEST_CASE("deck controller: unlock charges 100 then 200 Blanks and reaches five") {
    DeckTestServer server;
    const TestUser owner = RegisterUser("unlock_owner");
    SetBalance(owner.username, 1000);

    // INFO: a body price is ignored: the server owns the price (design D3).
    const auto first = UnlockSlot(owner, "unlock-4", R"({"price":1})");
    REQUIRE(first.status == 200);
    CHECK_EQ(first.body["slots"], 4);
    CHECK_EQ(first.body["price"], 100);
    CHECK_EQ(first.body["charged"], 100);
    CHECK_EQ(first.body["balance"], 900);
    CHECK_EQ(first.body["next_price"], 200);
    CHECK_EQ(first.body["replayed"], false);
    CHECK_EQ(first.body["max_slots"], 5);
    CHECK_EQ(first.body["used"], 0);
    CHECK_EQ(first.body["available"], 4);

    const auto second = UnlockSlot(owner, "unlock-5");
    REQUIRE(second.status == 200);
    CHECK_EQ(second.body["slots"], 5);
    CHECK_EQ(second.body["price"], 200);
    CHECK_EQ(second.body["charged"], 200);
    CHECK_EQ(second.body["balance"], 700);
    CHECK(second.body["next_price"].is_null());

    const auto maxed = UnlockSlot(owner, "unlock-6");
    REQUIRE(maxed.status == 409);
    CHECK_EQ(maxed.body["error"], "slots_full");
    CHECK_EQ(maxed.body["slots"], 5);
    CHECK_EQ(maxed.body["max_slots"], 5);

    CHECK(LedgerAmounts(owner.username) == std::vector<int>({-100, -200}));

    const auto slots = Curl("GET", kSlotsPath, owner.cookies, "");
    REQUIRE(slots.status == 200);
    CHECK_EQ(slots.body["slots"], 5);
    CHECK_EQ(slots.body["used"], 0);
    CHECK_EQ(slots.body["available"], 5);
    CHECK(slots.body["next_price"].is_null());

    for (int i = 0; i < 5; ++i) {
        NewDeck(owner, DeckPayload("unlocked " + std::to_string(i)));
    }
    CHECK_EQ(PostDeck(owner, DeckPayload("unlocked 6")).status, 409);
}

TEST_CASE("deck controller: a replayed unlock charges once and returns the state") {
    DeckTestServer server;
    const TestUser owner = RegisterUser("unlock_replay");
    SetBalance(owner.username, 500);

    const auto first = UnlockSlot(owner, "replay-1");
    REQUIRE(first.status == 200);
    CHECK_EQ(first.body["slots"], 4);
    CHECK_EQ(first.body["charged"], 100);
    CHECK_EQ(first.body["balance"], 400);
    CHECK_EQ(first.body["replayed"], false);

    const auto replay = UnlockSlot(owner, "replay-1");
    REQUIRE(replay.status == 200);
    CHECK_EQ(replay.body["slots"], 4);
    CHECK_EQ(replay.body["price"], 100);
    CHECK_EQ(replay.body["charged"], 0);
    CHECK_EQ(replay.body["balance"], 400);
    CHECK_EQ(replay.body["replayed"], true);

    CHECK(LedgerAmounts(owner.username) == std::vector<int>({-100}));
}

TEST_CASE("deck controller: concurrent retries of one unlock charge once") {
    DeckTestServer server;
    const TestUser owner = RegisterUser("unlock_race");
    SetBalance(owner.username, 500);

    TestHttpResponse first;
    TestHttpResponse second;
    std::thread a([&] { first = UnlockSlot(owner, "race-1"); });
    std::thread b([&] { second = UnlockSlot(owner, "race-1"); });
    a.join();
    b.join();

    REQUIRE(first.status == 200);
    REQUIRE(second.status == 200);
    CHECK_EQ(first.body["slots"], 4);
    CHECK_EQ(second.body["slots"], 4);
    CHECK_EQ(first.body["charged"].get<int>() + second.body["charged"].get<int>(),
             100);
    CHECK(first.body["replayed"].get<bool>() != second.body["replayed"].get<bool>());
    CHECK(LedgerAmounts(owner.username) == std::vector<int>({-100}));
}

TEST_CASE("deck controller: an unlock without enough Blanks adds no slot") {
    DeckTestServer server;
    const TestUser owner = RegisterUser("unlock_poor");
    SetBalance(owner.username, 50);

    const auto poor = UnlockSlot(owner, "poor-1");
    REQUIRE(poor.status == 402);
    CHECK_EQ(poor.body["error"], "insufficient_blanks");
    CHECK_EQ(poor.body["balance"], 50);
    CHECK_EQ(poor.body["price"], 100);
    CHECK_EQ(poor.body["slots"], 3);

    CHECK(LedgerAmounts(owner.username).empty());

    const auto slots = Curl("GET", kSlotsPath, owner.cookies, "");
    REQUIRE(slots.status == 200);
    CHECK_EQ(slots.body["slots"], 3);
    CHECK_EQ(slots.body["available"], 3);
}

TEST_CASE("deck controller: unlock needs a session, a full member and a request id") {
    DeckTestServer server;
    const TestUser owner = RegisterUser("unlock_auth");
    SetBalance(owner.username, 1000);

    const auto anonymous = Curl("POST", "/decks/slots/unlock", "", "",
                                "-H 'X-Request-Id: anon-1' ");
    CHECK_EQ(anonymous.status, 401);

    const TestUser guest = MakeGuest();
    const auto guest_unlock = UnlockSlot(guest, "guest-1");
    CHECK_EQ(guest_unlock.status, 403);
    CHECK_EQ(guest_unlock.body["error"], "guest");

    const TestUser unverified = RegisterUnverified("unlock_unverified");
    const auto unverified_unlock = UnlockSlot(unverified, "unverified-1");
    CHECK_EQ(unverified_unlock.status, 403);
    CHECK_EQ(unverified_unlock.body["error"], "guest");

    const auto no_header = Curl("POST", "/decks/slots/unlock", owner.cookies, "");
    CHECK_EQ(no_header.status, 400);
    CHECK_EQ(no_header.body["error"], "request_id");

    CHECK(LedgerAmounts(owner.username).empty());
    const auto slots = Curl("GET", kSlotsPath, owner.cookies, "");
    REQUIRE(slots.status == 200);
    CHECK_EQ(slots.body["slots"], 3);
}

TEST_CASE("deck controller: private and friends-only decks are invisible to a stranger") {
    DeckTestServer server;
    const TestUser owner    = RegisterUser("vis_owner");
    const TestUser friend_  = RegisterUser("vis_friend");
    const TestUser stranger = RegisterUser("vis_stranger");

    const json private_deck =
        NewDeck(owner, DeckPayload("zz_vis_private", "private"));
    const json friends_deck =
        NewDeck(owner, DeckPayload("zz_vis_friends", "friends"));
    const json public_deck =
        NewDeck(owner, DeckPayload("zz_vis_public", "public"));

    auto path = [](const json& deck) {
        return "/decks/" + std::to_string(deck["deck_id"].get<int>());
    };

    CHECK_EQ(Curl("GET", path(private_deck), stranger.cookies, "").status, 404);
    CHECK_EQ(Curl("GET", path(friends_deck), stranger.cookies, "").status, 404);
    CHECK_EQ(Curl("GET", path(public_deck), stranger.cookies, "").status, 200);

    MakeFriends(owner.username, friend_.username);
    CHECK_EQ(Curl("GET", path(friends_deck), friend_.cookies, "").status, 200);
    CHECK_EQ(Curl("GET", path(private_deck), friend_.cookies, "").status, 404);

    const auto stranger_list =
        Curl("GET", "/decks?q=zz_vis_", stranger.cookies, "");
    REQUIRE(stranger_list.status == 200);
    REQUIRE(stranger_list.body["decks"].size() == 1);
    CHECK_EQ(stranger_list.body["decks"][0]["name"], "zz_vis_public");

    const auto owner_list = Curl("GET", "/decks?q=zz_vis_", owner.cookies, "");
    REQUIRE(owner_list.status == 200);
    CHECK_EQ(owner_list.body["decks"].size(), 3);

    const auto published = Curl(
        "POST", path(private_deck) + "/visibility", owner.cookies,
        json{{"visibility", "public"}}.dump());
    REQUIRE(published.status == 200);
    CHECK_EQ(published.body["deck"]["visibility"], "public");
    CHECK_EQ(Curl("GET", path(private_deck), stranger.cookies, "").status, 200);
}

TEST_CASE("deck controller: copy keeps copy_of and refuses mods the caller lacks") {
    DeckTestServer server;
    const TestUser owner   = RegisterUser("copy_owner");
    const TestUser copier  = RegisterUser("copy_target");
    const TestUser blocked = RegisterUser("copy_blocked");

    const json source = NewDeck(
        owner, DeckPayload("copy source", "public", {"seven_zero", "uni"}));

    const auto copied = Curl(
        "POST", "/decks/" + std::to_string(source["deck_id"].get<int>()) + "/copy",
        copier.cookies, "");
    REQUIRE(copied.status == 201);
    const json& copy = copied.body["deck"];
    CHECK_EQ(copy["copy_of"], source["deck_id"]);
    CHECK_EQ(copy["owned"], true);
    CHECK_EQ(copy["visibility"], "private");
    CHECK_EQ(copy["shared"], false);
    CHECK_EQ(copy["name"], "copy source (copy)");

    const auto slots = Curl("GET", kSlotsPath, copier.cookies, "");
    REQUIRE(slots.status == 200);
    CHECK_EQ(slots.body["used"], 1);

    server.state->Set(blocked.username, {"uni"});
    const auto missing = Curl(
        "POST", "/decks/" + std::to_string(source["deck_id"].get<int>()) + "/copy",
        blocked.cookies, "");
    REQUIRE(missing.status == 403);
    CHECK_EQ(missing.body["error"], "missing_mods");
    REQUIRE(missing.body["missing_mods"].size() == 1);
    CHECK_EQ(missing.body["missing_mods"][0], "seven_zero");
}

TEST_CASE("deck controller: share mint is idempotent, the code reaches, revoke is 404") {
    DeckTestServer server;
    const TestUser owner    = RegisterUser("share_owner");
    const TestUser stranger = RegisterUser("share_stranger");

    const json deck = NewDeck(owner, DeckPayload("share me", "private"));
    const std::string id_path =
        "/decks/" + std::to_string(deck["deck_id"].get<int>());

    const auto minted = Curl("POST", id_path + "/share", owner.cookies, "");
    REQUIRE(minted.status == 200);
    const std::string code = minted.body["share_code"].get<std::string>();
    CHECK_EQ(code.size(), 8);
    CHECK_EQ(code.find_first_of("0O1IL"), std::string::npos);
    CHECK_EQ(minted.body["shared"], true);

    const auto again = Curl("POST", id_path + "/share", owner.cookies, "");
    REQUIRE(again.status == 200);
    CHECK_EQ(again.body["share_code"], code);

    const auto viewed =
        Curl("GET", "/decks/shared/" + code, stranger.cookies, "");
    REQUIRE(viewed.status == 200);
    CHECK_EQ(viewed.body["deck"]["name"], "share me");
    CHECK_EQ(viewed.body["deck"]["owned"], false);

    // INFO: the code is the only way to reach an unlisted deck, so the
    //       stranger's ordinary list still does not show it.
    const auto list = Curl("GET", "/decks?q=share%20me", stranger.cookies, "");
    REQUIRE(list.status == 200);
    CHECK_FALSE(ContainsDeck(list.body, deck["deck_id"]));

    const auto copied =
        Curl("POST", "/decks/shared/" + code + "/copy", stranger.cookies, "");
    REQUIRE(copied.status == 201);
    CHECK_EQ(copied.body["deck"]["copy_of"], deck["deck_id"]);

    const auto revoked = Curl("DELETE", id_path + "/share", owner.cookies, "");
    REQUIRE(revoked.status == 200);
    CHECK_EQ(revoked.body["shared"], false);

    CheckNotFound(Curl("GET", "/decks/shared/" + code, stranger.cookies, ""));
    CheckNotFound(
        Curl("POST", "/decks/shared/" + code + "/copy", stranger.cookies, ""));

    const auto owner_view = Curl("GET", id_path, owner.cookies, "");
    REQUIRE(owner_view.status == 200);
    CHECK_EQ(owner_view.body["deck"]["shared"], false);
}

TEST_CASE("deck controller: share lookups are throttled per user without leaking") {
    ShareLimits limits;
    limits.per_ip   = {1000.0, 0.0};
    limits.per_user = {2.0, 0.0};
    DeckTestServer server(limits);

    const TestUser owner  = RegisterUser("throttle_owner");
    const TestUser reader = RegisterUser("throttle_reader");
    const TestUser other  = RegisterUser("throttle_other");

    const json deck = NewDeck(owner, DeckPayload("throttle share", "private"));
    const auto minted = Curl(
        "POST", "/decks/" + std::to_string(deck["deck_id"].get<int>()) + "/share",
        owner.cookies, "");
    REQUIRE(minted.status == 200);
    const std::string code = minted.body["share_code"].get<std::string>();

    CHECK_EQ(Curl("GET", "/decks/shared/" + code, reader.cookies, "").status, 200);
    CHECK_EQ(Curl("GET", "/decks/shared/" + code, reader.cookies, "").status, 200);

    const auto limited_valid =
        Curl("GET", "/decks/shared/" + code, reader.cookies, "");
    REQUIRE(limited_valid.status == 429);
    CHECK_EQ(limited_valid.body["error"], "rate_limited");
    CHECK(limited_valid.headers.contains("Retry-After"));
    CHECK_FALSE(limited_valid.raw_body.find("not_found") != std::string::npos);

    // INFO: at the limit a wrong code answers the same 429 body as a valid
    //       one, so the throttle is not an existence oracle (D11).
    const auto limited_wrong =
        Curl("GET", "/decks/shared/ZZZZZZZZ", reader.cookies, "");
    REQUIRE(limited_wrong.status == 429);
    CHECK_EQ(limited_wrong.raw_body, limited_valid.raw_body);

    // INFO: the buckets are per account, so another user on the same IP still
    //       gets the exact 404 for a wrong code and the deck for the right one.
    CheckNotFound(Curl("GET", "/decks/shared/ZZZZZZZZ", other.cookies, ""));
    CHECK_EQ(Curl("GET", "/decks/shared/" + code, other.cookies, "").status, 200);
}

TEST_CASE("deck controller: share lookups are throttled per client IP") {
    ShareLimits limits;
    limits.per_ip   = {2.0, 0.0};
    limits.per_user = {1000.0, 0.0};
    DeckTestServer server(limits);

    const TestUser owner  = RegisterUser("ip_throttle_owner");
    const TestUser reader = RegisterUser("ip_throttle_reader");
    const TestUser other  = RegisterUser("ip_throttle_other");

    const json deck = NewDeck(owner, DeckPayload("ip throttle share", "private"));
    const auto minted = Curl(
        "POST", "/decks/" + std::to_string(deck["deck_id"].get<int>()) + "/share",
        owner.cookies, "");
    REQUIRE(minted.status == 200);
    const std::string code = minted.body["share_code"].get<std::string>();

    CHECK_EQ(Curl("GET", "/decks/shared/" + code, reader.cookies, "").status, 200);
    CHECK_EQ(Curl("GET", "/decks/shared/" + code, other.cookies, "").status, 200);

    // INFO: the owner's account bucket is untouched, so this 429 comes from
    //       the shared client-IP bucket.
    const auto limited =
        Curl("GET", "/decks/shared/" + code, owner.cookies, "");
    REQUIRE(limited.status == 429);
    CHECK(limited.headers.contains("Retry-After"));

    const auto wrong = Curl("GET", "/decks/shared/ZZZZZZZZ", owner.cookies, "");
    REQUIRE(wrong.status == 429);
    CHECK_EQ(wrong.raw_body, limited.raw_body);
}

TEST_CASE("deck controller: a hidden, missing, deleted or malformed id leaks nothing") {
    DeckTestServer server;
    const TestUser owner    = RegisterUser("leak_owner");
    const TestUser stranger = RegisterUser("leak_stranger");

    const json private_deck = NewDeck(owner, DeckPayload("leak private"));
    const json friends_deck =
        NewDeck(owner, DeckPayload("leak friends", "friends"));
    const json public_deck =
        NewDeck(owner, DeckPayload("leak public", "public"));

    auto id_path = [](const json& deck) {
        return "/decks/" + std::to_string(deck["deck_id"].get<int>());
    };

    for (const std::string& path :
         {id_path(private_deck), id_path(friends_deck)}) {
        CheckNotFound(Curl("GET", path, stranger.cookies, ""));
        CheckNotFound(Curl("PUT", path, stranger.cookies, "{"));
        CheckNotFound(Curl("DELETE", path, stranger.cookies, ""));
        CheckNotFound(Curl("POST", path + "/copy", stranger.cookies, ""));
        CheckNotFound(Curl("POST", path + "/share", stranger.cookies, ""));
        CheckNotFound(Curl("DELETE", path + "/share", stranger.cookies, ""));
    }

    // INFO: a visible deck owned by someone else is not the caller's to edit.
    CheckNotFound(Curl("PUT", id_path(public_deck), stranger.cookies,
                       DeckPayload("hijack").dump()));
    CheckNotFound(
        Curl("DELETE", id_path(public_deck), stranger.cookies, ""));
    CheckNotFound(
        Curl("POST", id_path(public_deck) + "/share", stranger.cookies, ""));

    CheckNotFound(Curl("GET", "/decks/2147483000", stranger.cookies, ""));
    CheckNotFound(Curl("GET", "/decks/not-a-number", stranger.cookies, ""));
    CheckNotFound(Curl("PUT", "/decks/not-a-number", stranger.cookies, "{"));

    const auto deleted = Curl("DELETE", id_path(public_deck), owner.cookies, "");
    REQUIRE(deleted.status == 200);
    CheckNotFound(Curl("GET", id_path(public_deck), stranger.cookies, ""));
}

TEST_CASE("deck controller: the card limit applies on create and on update") {
    DeckTestServer server;
    const TestUser owner = RegisterUser("limit_owner");
    CardLimitGuard guard("5");

    const auto too_many = PostDeck(owner, DeckPayload("limit too many"));
    REQUIRE(too_many.status == 400);
    CHECK_EQ(too_many.body["error"], "invalid_input");
    CHECK(too_many.body["detail"].get<std::string>().find("limit is 5")
          != std::string::npos);

    const auto slots = Curl("GET", kSlotsPath, owner.cookies, "");
    REQUIRE(slots.status == 200);
    CHECK_EQ(slots.body["used"], 0);

    const json small =
        NewDeck(owner, DeckPayload("limit under", "private", {"uni"},
                                   {{"uni:wild", 0}, {"sz:special", 0}}));
    const std::string path =
        "/decks/" + std::to_string(small["deck_id"].get<int>());

    const auto update =
        Curl("PUT", path, owner.cookies, DeckPayload("limit update").dump());
    REQUIRE(update.status == 400);
    CHECK_EQ(update.body["error"], "invalid_input");
    CHECK(update.body["detail"].get<std::string>().find("limit is 5")
          != std::string::npos);

    const auto unchanged = Curl("GET", path, owner.cookies, "");
    REQUIRE(unchanged.status == 200);
    CHECK_EQ(unchanged.body["deck"]["name"], "limit under");
}

TEST_CASE("deck controller: slots expose the card limit, default and override") {
    DeckTestServer server;
    const TestUser owner = RegisterUser("limit_slots_owner");

    {
        // INFO: a non-positive value falls back to the documented default.
        CardLimitGuard guard("0");
        const auto slots = Curl("GET", kSlotsPath, owner.cookies, "");
        REQUIRE(slots.status == 200);
        CHECK_EQ(slots.body["card_limit"], uni::decks::kDefaultDeckCardLimit);
        CHECK_EQ(slots.body["max_slots"], 5);
        CHECK_EQ(slots.body["used"], 0);
    }

    {
        CardLimitGuard guard("37");
        const auto slots = Curl("GET", kSlotsPath, owner.cookies, "");
        REQUIRE(slots.status == 200);
        CHECK_EQ(slots.body["card_limit"], 37);
        CHECK_EQ(slots.body["available"], 3);
        CHECK_EQ(slots.body["next_price"], 100);
    }
}

TEST_CASE("deck controller: list filters by owner and visibility") {
    DeckTestServer server;
    const TestUser owner    = RegisterUser("list_owner");
    const TestUser stranger = RegisterUser("list_stranger");

    const json hidden =
        NewDeck(owner, DeckPayload("zz_list_private", "private"));
    const json public_deck =
        NewDeck(owner, DeckPayload("zz_list_public", "public"));

    const auto by_owner = Curl(
        "GET", "/decks?q=zz_list_&owner=" + owner.username, stranger.cookies, "");
    REQUIRE(by_owner.status == 200);
    REQUIRE(by_owner.body["decks"].size() == 1);
    CHECK_EQ(by_owner.body["decks"][0]["deck_id"], public_deck["deck_id"]);

    const auto mine = Curl("GET", "/decks?q=zz_list_&owner=me", owner.cookies, "");
    REQUIRE(mine.status == 200);
    CHECK_EQ(mine.body["decks"].size(), 2);

    const auto publics = Curl(
        "GET", "/decks?q=zz_list_&visibility=public", stranger.cookies, "");
    REQUIRE(publics.status == 200);
    REQUIRE(publics.body["decks"].size() == 1);
    CHECK_FALSE(ContainsDeck(publics.body, hidden["deck_id"]));

    const auto guest = MakeGuest();
    const auto guest_list = Curl("GET", "/decks?q=zz_list_", guest.cookies, "");
    REQUIRE(guest_list.status == 200);
    REQUIRE(guest_list.body["decks"].size() == 1);
    CHECK_EQ(guest_list.body["decks"][0]["deck_id"], public_deck["deck_id"]);
}

TEST_CASE("deck controller: list search decodes the query term") {
    DeckTestServer server;
    const TestUser owner = RegisterUser("search_decode");

    const json spaced =
        NewDeck(owner, DeckPayload("zz search 100% pure", "public"));
    const json plain = NewDeck(owner, DeckPayload("zz search plain", "public"));

    const auto by_space =
        Curl("GET", "/decks?q=zz%20search%20plain", owner.cookies, "");
    REQUIRE(by_space.status == 200);
    REQUIRE(by_space.body["total"] == 1);
    CHECK_EQ(by_space.body["decks"][0]["deck_id"], plain["deck_id"]);

    const auto by_percent =
        Curl("GET", "/decks?q=zz%20search%20100%25", owner.cookies, "");
    REQUIRE(by_percent.status == 200);
    REQUIRE(by_percent.body["total"] == 1);
    CHECK_EQ(by_percent.body["decks"][0]["deck_id"], spaced["deck_id"]);
}

TEST_CASE("deck controller: list pages report total, limit and offset") {
    DeckTestServer server;
    const TestUser owner    = RegisterUser("page_owner");
    const TestUser stranger = RegisterUser("page_stranger");

    for (const char* name : {"zz_page_a", "zz_page_b", "zz_page_c"}) {
        (void)NewDeck(owner, DeckPayload(name, "public"));
    }

    const auto first = Curl(
        "GET", "/decks?q=zz_page_&limit=2&offset=0", stranger.cookies, "");
    REQUIRE(first.status == 200);
    CHECK_EQ(first.body["decks"].size(), 2);
    CHECK_EQ(first.body["total"], 3);
    CHECK_EQ(first.body["limit"], 2);
    CHECK_EQ(first.body["offset"], 0);
    CHECK_EQ(first.body["decks"][0]["owner"], owner.username);

    const auto second = Curl(
        "GET", "/decks?q=zz_page_&limit=2&offset=2", stranger.cookies, "");
    REQUIRE(second.status == 200);
    CHECK_EQ(second.body["decks"].size(), 1);
    CHECK_FALSE(second.body.contains("total"));

    const auto own_scope = Curl(
        "GET", "/decks?q=zz_page_&scope=own", stranger.cookies, "");
    REQUIRE(own_scope.status == 200);
    CHECK_EQ(own_scope.body["total"], 0);
    const auto public_scope = Curl(
        "GET", "/decks?q=zz_page_&scope=public", stranger.cookies, "");
    REQUIRE(public_scope.status == 200);
    CHECK_EQ(public_scope.body["total"], 3);
}

TEST_CASE("deck controller: only the first page pays for the count") {
    DeckTestServer server;
    const TestUser owner  = RegisterUser("count_owner");
    const TestUser viewer = RegisterUser("count_viewer");

    for (int index = 0; index < 3; ++index) {
        (void)NewDeck(owner,
                      DeckPayload("zz_count_" + std::to_string(index), "public"));
    }

    // INFO: one warm-up pass so the statement cache and the session path do
    //       not land in the measurement.
    (void)Curl("GET", "/decks?q=zz_count_&limit=2&offset=0", viewer.cookies, "");
    (void)Curl("GET", "/decks?q=zz_count_&limit=2&offset=2", viewer.cookies, "");

    const std::uint64_t before_first = Database::Get().StatementsRunForTests();
    const auto first = Curl(
        "GET", "/decks?q=zz_count_&limit=2&offset=0", viewer.cookies, "");
    const std::uint64_t first_cost =
        Database::Get().StatementsRunForTests() - before_first;

    const std::uint64_t before_second = Database::Get().StatementsRunForTests();
    const auto second = Curl(
        "GET", "/decks?q=zz_count_&limit=2&offset=2", viewer.cookies, "");
    const std::uint64_t second_cost =
        Database::Get().StatementsRunForTests() - before_second;

    REQUIRE(first.status == 200);
    REQUIRE(second.status == 200);
    CHECK_EQ(first.body["total"], 3);
    CHECK_FALSE(second.body.contains("total"));
    CHECK_EQ(second_cost, first_cost - 1);
}

TEST_CASE("deck controller: list refuses bad paging parameters") {
    DeckTestServer server;
    const TestUser viewer = RegisterUser("page_bad");

    for (const char* query : {"limit=0", "limit=101", "limit=abc", "offset=-1",
                              "offset=1.5", "scope=everyone"}) {
        const auto refused =
            Curl("GET", std::string("/decks?") + query, viewer.cookies, "");
        CHECK_EQ(refused.status, 400);
        CHECK_EQ(refused.body["error"], "invalid_input");
    }
}

TEST_CASE("deck controller: update keeps the stored visibility and share code") {
    DeckTestServer server;
    const TestUser owner = RegisterUser("update_owner");

    const json deck = NewDeck(owner, DeckPayload("update me", "public"));
    const std::string path =
        "/decks/" + std::to_string(deck["deck_id"].get<int>());

    const auto minted = Curl("POST", path + "/share", owner.cookies, "");
    REQUIRE(minted.status == 200);

    json payload = DeckPayload("update renamed", "private");
    payload.erase("visibility");
    const auto updated = Curl("PUT", path, owner.cookies, payload.dump());
    REQUIRE(updated.status == 200);
    CHECK_EQ(updated.body["deck"]["name"], "update renamed");
    CHECK_EQ(updated.body["deck"]["visibility"], "public");
    CHECK_EQ(updated.body["deck"]["shared"], true);
    CHECK(updated.body["deck"]["copy_of"].is_null());
}
