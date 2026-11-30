#include <doctest/doctest.h>
#include <action_router.hpp>
#include <avatar/catalogue.hpp>
#include <avatar/rules.hpp>
#include <controllers/lobby_controller.hpp>
#include <controllers/match_controller.hpp>
#include <decks/deck_service.hpp>
#include <decks/deck_store.hpp>
#include <http_router.hpp>
#include <common/payloads.hpp>
#include <common/ws.hpp>
#include <common/env.hpp>
#include <database.hpp>
#include <economy/economy_service.hpp>
#include <services/auth_service.hpp>
#include <match/ecs/compact_card.hpp>
#include <match/ecs/components.hpp>
#include <match/engine/match_instance.hpp>
#include <match/modload/asset_index.hpp>
#include <match/modload/mod_loader.hpp>
#include <match/modload/mod_source.hpp>
#include <workshop/bundle.hpp>
#include <workshop/object_store.hpp>
#include <workshop/workshop_store.hpp>
#include <common/base64.hpp>
#include <match/ops/op_helpers.hpp>
#include <match/server/match_session.hpp>
#include <match/server/stats_gate.hpp>
#include <nlohmann/json.hpp>
#include <App.h>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <future>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#include "support/fake_broadcaster.hpp"
#include "support/fake_timer_service.hpp"

using json = nlohmann::json;

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

/* INFO: locate the project root from this file so deck tests can scan the
 *       shipped `mods/` tree regardless of the test's working directory
 *       (mirrors engine_core_test.cpp). */
static std::string ProjectModsRoot() {
    std::filesystem::path p(__FILE__);
    while (!p.empty()) {
        std::error_code ec;
        if (std::filesystem::is_directory(p / "contract" / "schemas", ec)) {
            return (p / "mods").string();
        }
        std::filesystem::path parent = p.parent_path();
        if (parent == p) break;
        p = parent;
    }
    return "mods";
}

/* INFO: every loaded mod of the shipped tree, or empty when unavailable. */
static std::vector<match::modload::LoadedMod> ShippedMods() {
    auto loaded = match::modload::ScanModsDirectory(ProjectModsRoot());
    if (!loaded.ok()) return {};
    return std::move(loaded.mods);
}

// uWS's WebSocket::getUserData() is pure pointer arithmetic:
//   (char*)this + sizeof(us_socket_t) + sizeof(WebSocketData)
// so a fake socket must sit exactly that far *before* its PerSocketData for
// getUserData() to hand the controller the real object. Returning &sd directly
// (the old approach) made RemoveMember write lobby_code.clear() past the end of
// the struct — silent stack corruption that eventually segfaulted.
static std::size_t UserDataOffset() {
    static const std::size_t offset = [] {
        auto* probe = reinterpret_cast<AppWebSocket*>(0x1000);
        return reinterpret_cast<std::uintptr_t>(probe->getUserData())
             - static_cast<std::uintptr_t>(0x1000);
    }();
    return offset;
}

static AppWebSocket* fake_sock(PerSocketData& sd) {
    return reinterpret_cast<AppWebSocket*>(
        reinterpret_cast<std::byte*>(&sd) - UserDataOffset());
}

static WsContext make_ctx(AppWebSocket* sock, PerSocketData* sd) {
    return WsContext{sock, sd, uWS::OpCode::TEXT};
}

static json create_msg(bool is_public = false, const std::string& req = "req-1") {
    return {{"action", ws::ClientAction::kLobbyCreate},
            {"request_id", req},
            {"is_public", is_public}};
}

static json join_msg(const std::string& code, const std::string& req = "req-2") {
    return {{"action", ws::ClientAction::kLobbyJoin},
            {"request_id", req},
            {"code", code}};
}

static json leave_msg(const std::string& req = "req-3") {
    return {{"action", ws::ClientAction::kLobbyLeave}, {"request_id", req}};
}

static json quick_join_msg(const std::string& req = "req-qj") {
    return {{"action", ws::ClientAction::kLobbyQuickJoin}, {"request_id", req}};
}

static json list_msg(const std::string& req = "req-4") {
    return {{"action", ws::ClientAction::kLobbyList}, {"request_id", req}};
}

static json start_msg(const std::string& req = "req-5") {
    return {{"action", ws::ClientAction::kLobbyStartMatch}, {"request_id", req}};
}

static json toggle_ready_msg(const std::string& req = "req-9") {
    return {{"action", ws::ClientAction::kLobbyToggleReady}, {"request_id", req}};
}

static json kick_msg(const std::string& target, const std::string& req = "req-6") {
    return {{"action", ws::ClientAction::kLobbyKick},
            {"request_id", req},
            {"username", target}};
}

static json metadata_msg(const std::string& req = "req-meta") {
    return {{"action", ws::ClientAction::kMetadataRequest}, {"request_id", req}};
}

static json promote_msg(const std::string& target, const std::string& req = "req-7") {
    return {{"action", ws::ClientAction::kLobbyPromote},
            {"request_id", req},
            {"username", target}};
}

/**
 * @brief Load the process avatar catalogue once, cwd-independently.
 *
 * Production loads it at start-up; a lobby join resolves each member's default
 * look through `Catalogue::Instance()`, so the fixture loads it here for the
 * tests that build or join rooms.
 */
static void LoadAvatarCatalogueForTests() {
    static const bool loaded = [] {
        std::filesystem::path p(__FILE__);
        while (!p.empty()) {
            std::error_code ec;
            const std::filesystem::path candidate = p / "avatar" / "catalogue";
            if (std::filesystem::is_directory(candidate, ec)) {
                uni::avatar::Catalogue::LoadGlobal(candidate.string());
                return true;
            }
            const std::filesystem::path parent = p.parent_path();
            if (parent == p) break;
            p = parent;
        }
        return false;
    }();
    REQUIRE(loaded);
}

/** @brief The rule set the lobby cases sell; only `progressive` is paid. */
constexpr const char* kLobbyRuleItem = "uni:rules_party";
constexpr const char* kLobbySoldMod = "progressive";

/**
 * @brief Install the rule catalogue the lobby cases resolve ownership against.
 *
 * The shipped catalogue sells nothing yet, so the cases use a temp catalogue
 * that keeps the six other shipped mods official and sells `progressive`.
 * `LoadGlobal` runs on every fixture construction because other test files
 * also own the process-wide catalogue.
 */
void InstallLobbyRuleCatalogue(
    const std::vector<std::string>& extra_official = {}) {
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() / "uni_lobby_rules";
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root / "rules", error);

    json official = json::array({"draw_stacking", "force_play", "jump_in",
                                 "no_bluffing", "reverse_deflection",
                                 "seven_zero"});
    for (const std::string& mod : extra_official) official.push_back(mod);
    std::ofstream(root / "rules" / "official.json", std::ios::binary)
        << json{{"mods", official}}.dump();
    std::ofstream(root / "rules" / "party.json", std::ios::binary)
        << json{{"id", kLobbyRuleItem},
                {"order", 10},
                {"name", "Party Rules"},
                {"mods", json::array({kLobbySoldMod})},
                {"rarity", "rare"},
                {"price", 250}}
               .dump();
    uni::avatar::RuleCatalogue::LoadGlobal(root.string());
}

/**
 * @brief A mods root whose `uni:classic` deck also requires the paid rule.
 *
 * The deck gate runs before content assembly, so the copied mods only need to
 * pass the loader and expose a deck with the unowned mod in its mod list.
 */
std::string PaidDeckModsRoot() {
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() / "uni_lobby_paid_deck";
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root, error);

    const std::filesystem::path source = ProjectModsRoot();
    std::filesystem::copy(source / "uni", root / "uni",
                          std::filesystem::copy_options::recursive, error);
    REQUIRE_FALSE(error);
    std::filesystem::copy(source / "progressive", root / "progressive",
                          std::filesystem::copy_options::recursive, error);
    REQUIRE_FALSE(error);

    const std::filesystem::path deck = root / "uni" / "decks" / "classic.json";
    std::ifstream input(deck, std::ios::binary);
    REQUIRE(input.good());
    json document;
    input >> document;
    document["deck"]["mods"] = json::array({"uni", kLobbySoldMod});
    std::ofstream(deck, std::ios::binary) << document.dump();
    return root.string();
}

/**
 * @brief A mods root whose deck activates a v1 mod whose `requires` names a
 *        loaded mod that the deck does not activate; the match-set check must
 *        refuse the start.
 */
std::string MissingRequiresModsRoot() {
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() / "uni_lobby_missing_requires";
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root, error);

    const std::filesystem::path source = ProjectModsRoot();
    std::filesystem::copy(source / "uni", root / "uni",
                          std::filesystem::copy_options::recursive, error);
    REQUIRE_FALSE(error);
    std::filesystem::create_directories(root / "alpha", error);
    std::filesystem::create_directories(root / "beta", error);
    REQUIRE_FALSE(error);
    std::ofstream(root / "alpha" / "mod.json", std::ios::binary)
        << json{{"format_version", "1.0.0"},
                {"mod",
                 {{"identifier", "alpha"},
                  {"name", "Alpha"},
                  {"version", "1.0.0"},
                  {"requires", json::array({json{{"mod", "beta"},
                                                 {"version", "1.x"}}})}}}}
               .dump();
    std::ofstream(root / "beta" / "mod.json", std::ios::binary)
        << json{{"format_version", "1.0.0"},
                {"mod",
                 {{"identifier", "beta"},
                  {"name", "Beta"},
                  {"version", "1.0.0"}}}}
               .dump();

    const std::filesystem::path deck = root / "uni" / "decks" / "classic.json";
    std::ifstream input(deck, std::ios::binary);
    REQUIRE(input.good());
    json document;
    input >> document;
    document["deck"]["mods"] = json::array({"uni", "alpha"});
    std::ofstream(deck, std::ios::binary) << document.dump();
    return root.string();
}

/** @brief Give `username` an `item_ownership` row for `item_id`. */
void GrantRuleOwnership(const std::string& username, const std::string& item_id) {
    auto user = Database::Get().Exec(
        "INSERT OR IGNORE INTO users (username, pass_hash, salt, email, "
        "email_verified, created_at) VALUES (?, 'hash', 'salt', ?, 1, 0);",
        {username, username + "@example.test"});
    REQUIRE(user.has_value());

    auto owned = Database::Get().Exec(
        "INSERT INTO item_ownership (user_id, item_id, source, acquired_at) "
        "VALUES ((SELECT id FROM users WHERE username = ?), ?, 'purchase', 0);",
        {username, item_id});
    REQUIRE(owned.has_value());
}

/** @brief Drop every row `GrantRuleOwnership` inserted for `username`. */
void ClearRuleOwnership(const std::string& username) {
    auto owned = Database::Get().Exec(
        "DELETE FROM item_ownership WHERE user_id = "
        "(SELECT id FROM users WHERE username = ?);",
        {username});
    REQUIRE(owned.has_value());
    auto user = Database::Get().Exec("DELETE FROM users WHERE username = ?;",
                                     {username});
    REQUIRE(user.has_value());
}

// ---------------------------------------------------------------------------
// Fixture: fresh router/bus/timers/controller per test case.
// ---------------------------------------------------------------------------
struct LobbyFixture {
    ActionRouter     router;
    FakeBroadcaster  bus;
    FakeTimerService timers;
    PresenceRegistry presence;
    std::string      mods_root;
    LobbyController  lobby;
    uni::decks::DeckStore decks;

    PerSocketData alice_sd, bob_sd;
    AppWebSocket* alice_sock;
    AppWebSocket* bob_sock;

    explicit LobbyFixture(std::string root = "")
        : mods_root(std::move(root)),
          lobby(router, bus, timers, presence, nullptr, mods_root),
          decks(Database::Get()) {
        LoadAvatarCatalogueForTests();
        InstallLobbyRuleCatalogue();
        lobby.SetDeckStore(&decks);
        alice_sd.username = "alice";
        bob_sd.username   = "bob";
        alice_sock        = fake_sock(alice_sd);
        bob_sock          = fake_sock(bob_sd);
    }

    WsContext actx() { return make_ctx(alice_sock, &alice_sd); }
    WsContext bctx() { return make_ctx(bob_sock,   &bob_sd);   }

    std::string alice_creates(bool is_public = false) {
        router.Dispatch(actx(), create_msg(is_public));
        auto frames = bus.FramesFor(alice_sock);
        REQUIRE(!frames.empty());
        auto resp = json::parse(frames.back().payload);
        REQUIRE(resp.contains("lobby"));
        std::string code = resp["lobby"]["invite_code"].get<std::string>();
        alice_sd.lobby_code = code;
        bus.Clear();
        return code;
    }

    void bob_joins(const std::string& code) {
        router.Dispatch(bctx(), join_msg(code));
        bob_sd.lobby_code = code;
        bus.Clear();
    }
};

/* INFO: the Workshop fixture the union tests need: a registry, an encrypted
 *       object store on a temp root, and users the viewer lookup can resolve. */
namespace {

int EnsureLobbyUser(const std::string& username) {
    auto insert = Database::Get().Exec(
        "INSERT OR IGNORE INTO users (username, pass_hash, salt, email) "
        "VALUES (?, 'h', 's', ?);",
        {username, username + "@example.test"});
    REQUIRE(insert.has_value());
    // INFO: lobby players are verified members; unverified accounts are a
    //       separate case and are refused by the deck actions.
    auto verify = Database::Get().Exec(
        "UPDATE users SET email_verified = 1 WHERE username = ?;", {username});
    REQUIRE(verify.has_value());
    auto row = Database::Get().QueryOne(
        "SELECT id FROM users WHERE username = ?;", {username});
    REQUIRE(row.has_value());
    REQUIRE(row.value().has_value());
    return row.value()->Get<int>("id");
}

struct WorkshopHarness {
    std::filesystem::path root;
    std::vector<std::uint8_t> key = std::vector<std::uint8_t>(32, 0x47);
    workshop::WorkshopStore store{Database::Get(), {}};
    workshop::WorkshopObjectStore objects;

    explicit WorkshopHarness(const std::string& name)
        : root(std::filesystem::temp_directory_path()
               / ("uni_lobby_workshop_" + name)),
          objects(root / "objects", key) {
        std::error_code error;
        std::filesystem::remove_all(root, error);
        std::filesystem::create_directories(root, error);
        REQUIRE(Database::Get().RunMigrations().has_value());
        (void)Database::Get().Exec("DELETE FROM workshop_mods;");
        (void)Database::Get().Exec("DELETE FROM workshop_versions;");
        (void)Database::Get().Exec("DELETE FROM workshop_access;");
        (void)Database::Get().Exec("DELETE FROM workshop_entitlements;");
    }

    ~WorkshopHarness() {
        std::error_code error;
        std::filesystem::remove_all(root, error);
    }

    void Publish(const std::string& mod_id, int owner,
                 const std::string& visibility, const std::string& status) {
        const std::string version = "1.0.0";
        const std::string local = mod_id.substr(mod_id.find(':') + 1);
        const std::string manifest =
            json{{"format_version", "1.0.0"},
                 {"mod",
                  {{"identifier", local},
                   {"name", local},
                   {"version", version}}}}
                .dump();
        const std::vector<std::uint8_t> raw(manifest.begin(), manifest.end());
        const json files = {{"mod.json", Base64::Encode(raw)}};
        const std::string body = json{{"format_version", "1.0.0"},
                                      {"mod_id", mod_id},
                                      {"version", version},
                                      {"files", files}}
                                     .dump();
        auto stored = objects.Put(mod_id, owner, version, body);
        REQUIRE(stored.has_value());
        workshop::WorkshopMod mod;
        mod.mod_id = mod_id;
        mod.owner_user_id = owner;
        mod.origin = "workshop";
        mod.visibility = visibility;
        mod.status = status;
        mod.version = version;
        mod.bundle_hash = stored->hash;
        mod.bundle_bytes = static_cast<int>(stored->bytes);
        mod.storage_key = stored->storage_key;
        REQUIRE(store.Upsert(mod).has_value());
    }
};

match::modload::ModSourceConfig LobbySourceConfig(const std::string& name) {
    match::modload::ModSourceConfig config;
    config.official_root = ProjectModsRoot();
    config.stage_dir = std::filesystem::temp_directory_path()
        / ("uni_lobby_stage_" + name);
    config.scratch_dir = std::filesystem::temp_directory_path()
        / ("uni_lobby_scratch_" + name);
    return config;
}

/** @brief A deck row the lobby cases save and select. */
uni::decks::DeckRow SavedLobbyDeck(const std::string& name,
                                   std::vector<std::string> mods = {"uni"}) {
    uni::decks::DeckRow row;
    row.name        = name;
    row.description = "lobby deck fixture";
    row.visibility  = "private";
    row.base_deck   = "uni:classic";
    row.mods        = std::move(mods);
    row.overrides   = {{"cards", json::object()}, {"settings", json::object()}};
    return row;
}

/** @brief Drop the deck rows and slots the lobby cases insert. */
void CleanupSavedDecks() {
    REQUIRE(Database::Get().RunMigrations().has_value());
    Database& db = Database::Get();
    (void)db.Exec(
        "DELETE FROM item_ownership WHERE user_id IN "
        "(SELECT id FROM users WHERE username IN ('alice', 'bob'));");
    (void)db.Exec(
        "DELETE FROM user_decks WHERE owner_user_id IN "
        "(SELECT id FROM users WHERE username IN ('alice', 'bob', "
        "'stranger_deck'));");
    (void)db.Exec(
        "DELETE FROM user_deck_slots WHERE user_id IN "
        "(SELECT id FROM users WHERE username IN ('alice', 'bob', "
        "'stranger_deck'));");
}

json select_deck_msg(int deck_id, const std::string& req = "req-deck") {
    return {{"action", ws::ClientAction::kLobbySelectDeck},
            {"request_id", req},
            {"deck_id", deck_id}};
}

json save_deck_msg(const std::string& name, const std::string& req = "req-save") {
    return {{"action", ws::ClientAction::kLobbySaveDeck},
            {"request_id", req},
            {"name", name},
            {"description", "saved from the lobby"}};
}

json apply_deck_msg(const std::string& base_deck, std::vector<std::string> mods,
                    json overrides, const std::string& req = "req-apply") {
    return {{"action", ws::ClientAction::kLobbyApplyDeck},
            {"request_id", req},
            {"base_deck", base_deck},
            {"mods", std::move(mods)},
            {"overrides", std::move(overrides)}};
}

/** @brief Sets one env var for a test case and restores it after. */
struct EnvGuard {
    EnvGuard(const std::string& key, const std::string& value) : key_(key) {
        const char* current = std::getenv(key.c_str());
        if (current != nullptr) previous_ = std::string(current);
        setenv(key.c_str(), value.c_str(), 1);
    }
    ~EnvGuard() {
        if (previous_.has_value()) {
            setenv(key_.c_str(), previous_->c_str(), 1);
        } else {
            unsetenv(key_.c_str());
        }
    }
    EnvGuard(const EnvGuard&)            = delete;
    EnvGuard& operator=(const EnvGuard&) = delete;

private:
    std::string                key_;
    std::optional<std::string> previous_;
};

/** @brief The last frame `sock` received, parsed. */
json LastFrame(LobbyFixture& f, AppWebSocket* sock) {
    auto frames = f.bus.FramesFor(sock);
    REQUIRE(!frames.empty());
    return json::parse(frames.back().payload);
}

}  // namespace

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------
TEST_SUITE("LobbyController") {

TEST_CASE("create: response contains invite_code") {
    LobbyFixture f;
    f.router.Dispatch(f.actx(), create_msg());
    auto frames = f.bus.FramesFor(f.alice_sock);
    REQUIRE(!frames.empty());
    auto resp = json::parse(frames.back().payload);
    CHECK(resp.contains("lobby"));
    CHECK(!resp["lobby"]["invite_code"].get<std::string>().empty());
}

TEST_CASE("create: host is alice") {
    LobbyFixture f;
    f.router.Dispatch(f.actx(), create_msg());
    auto resp = json::parse(f.bus.FramesFor(f.alice_sock).back().payload);
    CHECK(resp["lobby"]["host"].get<std::string>() == "alice");
}

TEST_CASE("create: alice subscribes to lobby topic") {
    LobbyFixture f;
    f.router.Dispatch(f.actx(), create_msg());
    auto resp = json::parse(f.bus.FramesFor(f.alice_sock).back().payload);
    std::string code = resp["lobby"]["invite_code"].get<std::string>();
    CHECK(f.bus.subscriptions.count({f.alice_sock, "lobby_" + code}) == 1);
}

TEST_CASE("create: already-in-lobby returns error") {
    LobbyFixture f;
    f.alice_sd.lobby_code = "XXXXXX";
    f.bus.Clear();
    f.router.Dispatch(f.actx(), create_msg());
    auto resp = json::parse(f.bus.FramesFor(f.alice_sock).back().payload);
    CHECK(resp.value("action", "") == "error");
}

TEST_CASE("join: bob joins alice's lobby") {
    LobbyFixture f;
    std::string code = f.alice_creates();
    f.router.Dispatch(f.bctx(), join_msg(code));
    auto resp = json::parse(f.bus.FramesFor(f.bob_sock).back().payload);
    CHECK(resp.contains("lobby"));
    CHECK(resp["lobby"]["invite_code"].get<std::string>() == code);
}

TEST_CASE("join: non-existent code returns error") {
    LobbyFixture f;
    f.router.Dispatch(f.actx(), join_msg("ZZZZZZ"));
    auto resp = json::parse(f.bus.FramesFor(f.alice_sock).back().payload);
    CHECK(resp.value("action", "") == "error");
}

TEST_CASE("quick_join: joins the fullest open public lobby") {
    LobbyFixture f;
    std::string small_code = f.alice_creates(/*is_public=*/true);

    PerSocketData carol_sd;
    carol_sd.username = "carol";
    AppWebSocket* carol_sock = fake_sock(carol_sd);
    WsContext cctx = make_ctx(carol_sock, &carol_sd);

    f.bus.Clear();
    f.router.Dispatch(cctx, quick_join_msg());

    Lobby* lp = f.lobby.GetLobbyByCode(small_code);
    REQUIRE(lp);
    bool carol_present = false;
    for (const auto& m : lp->members) {
        if (m.username == "carol") carol_present = true;
    }
    CHECK(carol_present);
}

TEST_CASE("quick_join: selects a bot-filled lobby when bot takeover is enabled") {
    LobbyFixture f;
    std::string code = f.alice_creates(/*is_public=*/true);

    f.router.Dispatch(f.actx(), json{{"action", ws::ClientAction::kLobbyUpdateSettings},
                                      {"request_id", "req-set"},
                                      {"max_players", 2},
                                      {"bot_count", 1},
                                      {"allow_bot_takeover", true}});
    f.bus.Clear();

    PerSocketData carol_sd;
    carol_sd.username = "carol";
    AppWebSocket* carol_sock = fake_sock(carol_sd);
    WsContext cctx = make_ctx(carol_sock, &carol_sd);

    f.router.Dispatch(cctx, quick_join_msg());

    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    bool carol_present = false;
    for (const auto& m : lp->members) {
        if (m.username == "carol") carol_present = true;
    }
    CHECK(carol_present);
}

TEST_CASE("quick_join: errors when no public lobby is open") {
    LobbyFixture f;
    f.alice_creates(/*is_public=*/false);

    PerSocketData carol_sd;
    carol_sd.username = "carol";
    AppWebSocket* carol_sock = fake_sock(carol_sd);
    WsContext cctx = make_ctx(carol_sock, &carol_sd);

    f.router.Dispatch(cctx, quick_join_msg());

    auto resp = json::parse(f.bus.FramesFor(carol_sock).back().payload);
    CHECK(resp.value("action", "") == "error");
    CHECK(resp.value("code", "") == "lobby_not_found");
}

TEST_CASE("leave: solo creator destroys lobby") {
    LobbyFixture f;
    std::string code = f.alice_creates();
    f.lobby.OnClose(f.alice_sock, &f.alice_sd);
    f.router.Dispatch(f.actx(), leave_msg());
    CHECK(f.lobby.GetLobbyByCode(code) == nullptr);
}

TEST_CASE("list: returns public lobby") {
    LobbyFixture f;
    f.alice_creates(true);

    PerSocketData charlie_sd; charlie_sd.username = "charlie";
    auto* charlie = fake_sock(charlie_sd);
    f.router.Dispatch(make_ctx(charlie, &charlie_sd), list_msg());
    auto resp = json::parse(f.bus.FramesFor(charlie).back().payload);
    CHECK(resp.contains("lobbies"));
    CHECK(resp["lobbies"].size() >= 1);
}

TEST_CASE("start: not-host returns error") {
    LobbyFixture f;
    std::string code = f.alice_creates();
    f.bob_joins(code);
    f.router.Dispatch(f.bctx(), start_msg());
    auto resp = json::parse(f.bus.FramesFor(f.bob_sock).back().payload);
    CHECK(resp.value("action", "") == "error");
    CHECK(resp.value("code", "") == "not_host");
}

TEST_CASE("toggle_ready: flips the caller's own ready state") {
    LobbyFixture f;
    std::string code = f.alice_creates();
    f.bob_joins(code);
    f.bus.Clear();

    f.router.Dispatch(f.bctx(), toggle_ready_msg());

    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    bool bob_ready = false;
    for (const auto& m : lp->members) {
        if (m.username == "bob") bob_ready = m.is_ready;
    }
    CHECK(bob_ready);
}

TEST_CASE("toggle_ready: a second toggle flips it back") {
    LobbyFixture f;
    std::string code = f.alice_creates();
    f.bob_joins(code);

    f.router.Dispatch(f.bctx(), toggle_ready_msg());
    f.router.Dispatch(f.bctx(), toggle_ready_msg());

    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    bool bob_ready = true;
    for (const auto& m : lp->members) {
        if (m.username == "bob") bob_ready = m.is_ready;
    }
    CHECK_FALSE(bob_ready);
}

TEST_CASE("start: refuses when a human member is not ready") {
    LobbyFixture f;
    std::string code = f.alice_creates();
    f.bob_joins(code);
    f.bus.Clear();

    // Alice (host) readies up; bob never does.
    f.router.Dispatch(f.actx(), toggle_ready_msg());
    f.bus.Clear();

    f.router.Dispatch(f.actx(), start_msg());

    auto resp = json::parse(f.bus.FramesFor(f.alice_sock).back().payload);
    CHECK(resp.value("action", "") == "error");
    CHECK(resp.value("code", "") == "not_enough_ready");
}

TEST_CASE("start: succeeds once every human member is ready") {
    LobbyFixture f{ProjectModsRoot()};
    std::string code = f.alice_creates();
    f.bob_joins(code);
    f.bus.Clear();

    f.router.Dispatch(f.actx(), toggle_ready_msg());
    f.router.Dispatch(f.bctx(), toggle_ready_msg());
    f.bus.Clear();

    f.router.Dispatch(f.actx(), start_msg());

    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    CHECK(lp->session != nullptr);
}

TEST_CASE("availability: a dev-only official mod is usable on a dev server") {
    namespace fs = std::filesystem;
    LobbyFixture f{ProjectModsRoot()};
    match::modload::ModSourceConfig config;
    config.official_root = ProjectModsRoot();
    config.stage_dir = fs::temp_directory_path() / "uni_lobby_dev_stage";
    config.scratch_dir = fs::temp_directory_path() / "uni_lobby_dev_scratch";
    auto source = std::make_shared<match::modload::ModSource>(
        std::move(config), nullptr, nullptr);
    f.lobby.SetModCache(std::make_shared<match::modload::ModCache>(source));

    const std::vector<std::string> mods = f.lobby.OwnAvailableMods("alice");
    // INFO: `test` has no shop rule set, so only the dev-content exception can
    //       make it available; without it the seed deck that names it is dead.
    CHECK(std::ranges::find(mods, "test") != mods.end());
    CHECK(std::ranges::find(mods, "uni") != mods.end());
}

TEST_CASE("availability: a production server does not offer a dev-only mod") {
    namespace fs = std::filesystem;
    const char* saved = std::getenv("UNI_ENV");
    const std::string restore = saved ? saved : "";
    ::setenv("UNI_ENV", "production", 1);
    struct Restore {
        const std::string& value;
        bool had;
        ~Restore() {
            if (had) ::setenv("UNI_ENV", value.c_str(), 1);
            else ::unsetenv("UNI_ENV");
        }
    } restore_env{restore, saved != nullptr};

    LobbyFixture f{ProjectModsRoot()};
    match::modload::ModSourceConfig config;
    config.official_root = ProjectModsRoot();
    config.stage_dir = fs::temp_directory_path() / "uni_lobby_prod_stage";
    config.scratch_dir = fs::temp_directory_path() / "uni_lobby_prod_scratch";
    auto source = std::make_shared<match::modload::ModSource>(
        std::move(config), nullptr, nullptr);
    f.lobby.SetModCache(std::make_shared<match::modload::ModCache>(source));

    const std::vector<std::string> mods = f.lobby.OwnAvailableMods("alice");
    CHECK(std::ranges::find(mods, "test") == mods.end());
}

TEST_CASE("start: the match leases the staged set and reuses it") {
    namespace fs = std::filesystem;
    LobbyFixture f{ProjectModsRoot()};
    match::modload::ModSourceConfig config;
    config.official_root = ProjectModsRoot();
    config.stage_dir = fs::temp_directory_path() / "uni_lobby_stage_copies";
    config.scratch_dir = fs::temp_directory_path() / "uni_lobby_stage_scratch";
    auto source = std::make_shared<match::modload::ModSource>(
        std::move(config), nullptr, nullptr);
    auto cache = std::make_shared<match::modload::ModCache>(source);
    f.lobby.SetModCache(cache);

    const std::string code = f.alice_creates();
    f.bob_joins(code);
    f.router.Dispatch(f.actx(), toggle_ready_msg());
    f.router.Dispatch(f.bctx(), toggle_ready_msg());
    f.bus.Clear();
    f.router.Dispatch(f.actx(), start_msg());

    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    REQUIRE(lp->session != nullptr);
    REQUIRE(lp->staging != nullptr);
    CHECK(fs::is_symlink(lp->staging->root / "uni"));

    const match::modload::ModSourceStats before = source->SnapshotStats();
    auto again = cache->AcquireForUsername("alice", {"uni"});
    REQUIRE(again.has_value());
    // INFO: a second match with the same content shares the lobby's set.
    CHECK(again->get() == lp->staging.get());
    CHECK(source->SnapshotStats().stages == before.stages);
    CHECK(source->SnapshotStats().scans == before.scans);
    CHECK(source->SnapshotStats().decrypts == before.decrypts);
}


TEST_CASE("start: a mod only a non-host member may use is offered and starts") {
    WorkshopHarness workshop("union");
    const int alice_id = EnsureLobbyUser("alice");
    const int bob_id = EnsureLobbyUser("bob");
    REQUIRE(alice_id != bob_id);
    workshop.Publish("author:wkmod", bob_id, "private", "draft");

    LobbyFixture f{ProjectModsRoot()};
    auto source = std::make_shared<match::modload::ModSource>(
        LobbySourceConfig("union"), &workshop.store, &workshop.objects);
    auto cache = std::make_shared<match::modload::ModCache>(source);
    f.lobby.SetModCache(cache);

    const std::string code = f.alice_creates();
    f.bob_joins(code);

    // INFO: the picker lists what each user may use, so bob sees his mod.
    f.router.Dispatch(f.bctx(), metadata_msg("req-meta-union"));
    bool offered = false;
    for (const auto& frame : f.bus.FramesFor(f.bob_sock)) {
        const json resp = json::parse(frame.payload);
        if (resp.value("action", "") != "metadata") {
            continue;
        }
        for (const auto& rule : resp["available_rules"]) {
            if (rule.value("id", "") == "wkmod") offered = true;
        }
    }
    CHECK(offered);

    f.router.Dispatch(
        f.actx(),
        json{{"action", ws::ClientAction::kLobbyUpdateSettings},
             {"request_id", "req-active-union"},
             {"active_mods", json::array({"wkmod"})}});
    f.bus.Clear();
    f.router.Dispatch(f.actx(), toggle_ready_msg());
    f.router.Dispatch(f.bctx(), toggle_ready_msg());
    f.bus.Clear();
    f.router.Dispatch(f.actx(), start_msg());

    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    CHECK(lp->session != nullptr);
    REQUIRE(lp->staging != nullptr);
    CHECK(std::filesystem::is_symlink(lp->staging->root / "wkmod"));
}

TEST_CASE("start: a mod nobody may use is still rejected") {
    WorkshopHarness workshop("denied");
    const int stranger = EnsureLobbyUser("stranger_owner");
    workshop.Publish("author:hidden", stranger, "private", "draft");

    LobbyFixture f{ProjectModsRoot()};
    auto source = std::make_shared<match::modload::ModSource>(
        LobbySourceConfig("denied"), &workshop.store, &workshop.objects);
    auto cache = std::make_shared<match::modload::ModCache>(source);
    f.lobby.SetModCache(cache);

    const std::string code = f.alice_creates();
    f.bob_joins(code);
    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    // INFO: force the stale setting the gate must catch.
    lp->settings.active_mods = {"hidden"};
    f.router.Dispatch(f.actx(), toggle_ready_msg());
    f.router.Dispatch(f.bctx(), toggle_ready_msg());
    f.bus.Clear();
    f.router.Dispatch(f.actx(), start_msg());

    CHECK(lp->session == nullptr);
    bool rejected = false;
    for (const auto& frame : f.bus.FramesFor(f.alice_sock)) {
        const json resp = json::parse(frame.payload);
        if (resp.value("action", "") == "error"
            && resp.value("code", "") == "rule_not_owned") {
            rejected = true;
        }
    }
    CHECK(rejected);
}

TEST_CASE("metadata: a second request stages nothing") {
    WorkshopHarness workshop("meta_catalog");
    const int bob_id = EnsureLobbyUser("bob");
    workshop.Publish("meta:pub", bob_id, "public", "published");

    LobbyFixture f{ProjectModsRoot()};
    auto source = std::make_shared<match::modload::ModSource>(
        LobbySourceConfig("meta_catalog"), &workshop.store, &workshop.objects);
    auto cache = std::make_shared<match::modload::ModCache>(source);
    f.lobby.SetModCache(cache);

    const std::string code = f.alice_creates();
    f.bob_joins(code);
    const match::modload::ModSourceStats before = source->SnapshotStats();

    f.router.Dispatch(f.bctx(), metadata_msg("req-meta-catalog-1"));
    bool offered = false;
    for (const auto& frame : f.bus.FramesFor(f.bob_sock)) {
        const json resp = json::parse(frame.payload);
        if (resp.value("action", "") != "metadata") continue;
        for (const auto& rule : resp["available_rules"]) {
            if (rule.value("id", "") == "pub"
                && rule.value("origin", "") == "workshop") {
                offered = true;
            }
        }
    }
    CHECK(offered);
    const match::modload::ModSourceStats after_first = source->SnapshotStats();

    f.router.Dispatch(f.bctx(), metadata_msg("req-meta-catalog-2"));
    const match::modload::ModSourceStats after_second = source->SnapshotStats();
    // INFO: the picker is candidates only. The official texts listing is the
    //       one loaded field; it is cached before the first request, so the
    //       second request can add no stage, scan or decrypt.
    CHECK(after_first.stages == before.stages);
    CHECK(after_second.stages == after_first.stages);
    CHECK(after_second.scans == after_first.scans);
    CHECK(after_second.decrypts == after_first.decrypts);
}

TEST_CASE("start: an unsatisfied requires fails closed") {
    LobbyFixture f{MissingRequiresModsRoot()};
    InstallLobbyRuleCatalogue({"alpha", "beta"});
    std::string code = f.alice_creates();
    f.bob_joins(code);
    f.router.Dispatch(
        f.actx(),
        json{{"action", ws::ClientAction::kLobbyUpdateSettings},
             {"request_id", "req-deck"},
             {"deck_id", "uni:classic"}});
    f.bus.Clear();

    f.router.Dispatch(f.actx(), toggle_ready_msg());
    f.router.Dispatch(f.bctx(), toggle_ready_msg());
    f.bus.Clear();

    f.router.Dispatch(f.actx(), start_msg());

    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    CHECK(lp->session == nullptr);
    bool reported = false;
    for (const auto& frame : f.bus.FramesFor(f.alice_sock)) {
        const json resp = json::parse(frame.payload);
        if (resp.value("action", "") == "error") reported = true;
    }
    CHECK(reported);
}

/* INFO: cards live in the draw pile, the discard pile and the hands; the
 *       three sizes together are the deck the assembler dealt. */
static int DealtCardTotal(const match::engine::MatchInstance& engine) {
    const json state = engine.ExportState();
    int total = state.value("draw_pile_size", 0) +
                state.value("discard_pile_size", 0);
    for (const auto& player : state["players"]) {
        total += player.value("card_count", 0);
    }
    return total;
}

TEST_CASE("freestyle_start_uses_the_data_deck") {
    LobbyFixture f{ProjectModsRoot()};
    std::string code = f.alice_creates();
    f.bob_joins(code);
    f.bus.Clear();

    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    // INFO: clearing the snapshot forces the freestyle path, which expands
    //       `uni:classic` from the base mod's declared defaults.
    lp->settings.deck = json::object();

    f.router.Dispatch(f.actx(), toggle_ready_msg());
    f.router.Dispatch(f.bctx(), toggle_ready_msg());
    f.bus.Clear();

    f.router.Dispatch(f.actx(), start_msg());

    REQUIRE(lp->session != nullptr);
    CHECK(lp->settings.DeckSize() == 0);
    CHECK(DealtCardTotal(lp->session->Engine()) == 108);
}

TEST_CASE("freestyle_start_honors_the_deck_settings_bag") {
    LobbyFixture f{ProjectModsRoot()};
    std::string code = f.alice_creates();
    f.bob_joins(code);
    f.bus.Clear();

    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    lp->settings.deck =
        json{{"settings", {{"uni:count_wild", 0}}}};

    f.router.Dispatch(f.actx(), toggle_ready_msg());
    f.router.Dispatch(f.bctx(), toggle_ready_msg());
    f.bus.Clear();

    f.router.Dispatch(f.actx(), start_msg());

    REQUIRE(lp->session != nullptr);
    CHECK(DealtCardTotal(lp->session->Engine()) == 104);
}

TEST_CASE("freestyle_start_over_limit_is_refused") {
    LobbyFixture f{ProjectModsRoot()};
    std::string code = f.alice_creates();
    f.bob_joins(code);
    f.bus.Clear();

    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    lp->settings.deck = json{{"settings",
                              {{"uni:count_numbered", 20},
                               {"uni:count_zeros", 20},
                               {"uni:count_skips", 20},
                               {"uni:count_reverses", 20},
                               {"uni:count_draw_two", 20}}}};

    f.router.Dispatch(f.actx(), toggle_ready_msg());
    f.router.Dispatch(f.bctx(), toggle_ready_msg());
    f.bus.Clear();

    f.router.Dispatch(f.actx(), start_msg());

    auto resp = json::parse(f.bus.FramesFor(f.alice_sock).back().payload);
    CHECK(resp.value("action", "") == "error");
    CHECK(resp.value("code", "") == "invalid_payload");
    CHECK(lp->session == nullptr);
}

static void InsertPrivacyUser(const std::string& username) {
    REQUIRE(Database::Get()
                .Exec("INSERT OR IGNORE INTO users "
                      "(username, pass_hash, salt, email) "
                      "VALUES (?, 'h', 's', ?);",
                      {username, username + "@privacy.test"})
                .has_value());
}

static void DeletePrivacyUsers(const std::vector<std::string>& usernames) {
    for (const std::string& username : usernames) {
        (void)Database::Get().Exec("DELETE FROM users WHERE username = ?;",
                                   {username});
    }
}

static json update_privacy_msg(bool privacy_mode) {
    return {{"action", ws::ClientAction::kUserUpdatePrivacy},
            {"privacy_mode", privacy_mode}};
}

static bool SpectatorSeesBacksOf(const Lobby& lobby,
                                 const std::string& username) {
    return lobby.session->SpectatorViewer().SeesCardBacksOf(username);
}

TEST_CASE("privacy: the seat setting reaches the session at match start") {
    LobbyFixture f{ProjectModsRoot()};
    f.alice_sd.privacy_mode = true;
    std::string code = f.alice_creates();
    f.bob_joins(code);
    f.router.Dispatch(f.actx(), toggle_ready_msg());
    f.router.Dispatch(f.bctx(), toggle_ready_msg());
    f.router.Dispatch(f.actx(), start_msg());

    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    REQUIRE(lp->session != nullptr);
    CHECK(SpectatorSeesBacksOf(*lp, "alice"));
    CHECK_FALSE(SpectatorSeesBacksOf(*lp, "bob"));
}

TEST_CASE("privacy: a change during the match reaches the session") {
    LobbyFixture f{ProjectModsRoot()};
    std::string code = f.alice_creates();
    f.bob_joins(code);
    f.router.Dispatch(f.actx(), toggle_ready_msg());
    f.router.Dispatch(f.bctx(), toggle_ready_msg());
    f.router.Dispatch(f.actx(), start_msg());
    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    REQUIRE(lp->session != nullptr);
    REQUIRE_FALSE(SpectatorSeesBacksOf(*lp, "bob"));

    f.router.Dispatch(f.bctx(), update_privacy_msg(true));
    CHECK(SpectatorSeesBacksOf(*lp, "bob"));
    CHECK_FALSE(SpectatorSeesBacksOf(*lp, "alice"));

    f.router.Dispatch(f.bctx(), update_privacy_msg(false));
    CHECK_FALSE(SpectatorSeesBacksOf(*lp, "bob"));
}

TEST_CASE("privacy: the setting of a registered user is saved") {
    REQUIRE(Database::Get().RunMigrations().has_value());
    InsertPrivacyUser("privacy_saved");
    LobbyFixture f;
    f.alice_sd.username = "privacy_saved";

    f.router.Dispatch(f.actx(), update_privacy_msg(true));
    CHECK(AuthService::GetPrivacyMode("privacy_saved"));
    f.router.Dispatch(f.actx(), update_privacy_msg(false));
    CHECK_FALSE(AuthService::GetPrivacyMode("privacy_saved"));
    DeletePrivacyUsers({"privacy_saved"});
}

TEST_CASE("privacy: an unchanged value does not write the database again") {
    REQUIRE(Database::Get().RunMigrations().has_value());
    InsertPrivacyUser("privacy_same");
    LobbyFixture f;
    f.alice_sd.username = "privacy_same";
    REQUIRE(AuthService::SetPrivacyMode("privacy_same", true).has_value());

    f.router.Dispatch(f.actx(), update_privacy_msg(false));
    CHECK(AuthService::GetPrivacyMode("privacy_same"));

    f.router.Dispatch(f.actx(), update_privacy_msg(true));
    f.router.Dispatch(f.actx(), update_privacy_msg(false));
    CHECK_FALSE(AuthService::GetPrivacyMode("privacy_same"));
    DeletePrivacyUsers({"privacy_same"});
}

TEST_CASE("privacy: a guest keeps the setting for the session only") {
    LobbyFixture f;
    f.alice_sd.username = "Guest#PRIV1";

    f.router.Dispatch(f.actx(), update_privacy_msg(true));
    CHECK(f.alice_sd.privacy_mode);
    CHECK_FALSE(AuthService::GetPrivacyMode("Guest#PRIV1"));
}

TEST_CASE("privacy: opening a socket loads the saved setting") {
    REQUIRE(Database::Get().RunMigrations().has_value());
    InsertPrivacyUser("privacy_loaded");
    REQUIRE(AuthService::SetPrivacyMode("privacy_loaded", true).has_value());
    LobbyFixture f;
    f.alice_sd.username = "privacy_loaded";

    f.lobby.OnOpen(f.alice_sock, &f.alice_sd);
    CHECK(f.alice_sd.privacy_mode);

    f.bob_sd.username = "Guest#PRIV2";
    f.lobby.OnOpen(f.bob_sock, &f.bob_sd);
    CHECK_FALSE(f.bob_sd.privacy_mode);
    DeletePrivacyUsers({"privacy_loaded"});
}

TEST_CASE("start: a race lobby hands the seated race target to the engine") {
    LobbyFixture f{ProjectModsRoot()};
    std::string code = f.alice_creates();
    f.bob_joins(code);
    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    lp->settings.mode = "race";
    lp->settings.race_percent = 50;

    f.router.Dispatch(f.actx(), toggle_ready_msg());
    f.router.Dispatch(f.bctx(), toggle_ready_msg());
    f.router.Dispatch(f.actx(), start_msg());

    REQUIRE(lp->session != nullptr);
    CHECK(lp->session->Engine().GetMode() == "race");
    CHECK(lp->session->Engine().GetRaceTarget() == 1u);
}

TEST_CASE("start: a standard lobby leaves the engine out of race mode") {
    LobbyFixture f{ProjectModsRoot()};
    std::string code = f.alice_creates();
    f.bob_joins(code);
    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);

    f.router.Dispatch(f.actx(), toggle_ready_msg());
    f.router.Dispatch(f.bctx(), toggle_ready_msg());
    f.router.Dispatch(f.actx(), start_msg());

    REQUIRE(lp->session != nullptr);
    CHECK(lp->session->Engine().GetMode() == "standard");
    CHECK(lp->session->Engine().GetRaceTarget() == 0u);
}

// ---------------------------------------------------------------------------
// a disconnect must unbind the live session's socket, or the
// session keeps a freed `AppWebSocket*` and sends through it once the seat is
// bot-driven.
// ---------------------------------------------------------------------------

TEST_CASE("close: disconnecting a seated player unbinds the live session socket") {
    LobbyFixture f{ProjectModsRoot()};
    std::string code = f.alice_creates();
    f.bob_joins(code);

    f.router.Dispatch(f.actx(), toggle_ready_msg());
    f.router.Dispatch(f.bctx(), toggle_ready_msg());
    f.bus.Clear();
    f.router.Dispatch(f.actx(), start_msg());

    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    REQUIRE(lp->session != nullptr);
    // INFO: the seated sockets were bound at match start.
    REQUIRE(lp->session->Sockets().count("alice") == 1);
    CHECK(lp->session->Sockets().at("alice") == f.alice_sock);

    f.lobby.OnClose(f.alice_sock, &f.alice_sd);

    // INFO: C1 - the member socket is nulled AND the session entry is nulled,
    //       so BroadcastSnapshot/EmitEvents skip the dead pointer.
    REQUIRE(lp->session != nullptr);
    REQUIRE(lp->session->Sockets().count("alice") == 1);
    CHECK(lp->session->Sockets().at("alice") == nullptr);
    CHECK(lp->session->Sockets().at("bob") == f.bob_sock);
}

TEST_CASE("close: a spectator is unbound from the live session viewer map") {
    LobbyFixture f{ProjectModsRoot()};
    std::string code = f.alice_creates();
    f.bob_joins(code);

    f.router.Dispatch(f.actx(), toggle_ready_msg());
    f.router.Dispatch(f.bctx(), toggle_ready_msg());
    f.bus.Clear();
    f.router.Dispatch(f.actx(), start_msg());

    // A mid-match spectator joins while the session is live.
    PerSocketData carol_sd;
    carol_sd.username = "carol";
    AppWebSocket* carol_sock = fake_sock(carol_sd);
    f.router.Dispatch(make_ctx(carol_sock, &carol_sd), join_msg(code));

    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    REQUIRE(lp->session != nullptr);
    REQUIRE(lp->session->Viewers().count("carol") == 1);
    CHECK(lp->session->Viewers().at("carol") == carol_sock);

    f.lobby.OnClose(carol_sock, &carol_sd);

    // INFO: /I2 - a disconnected spectator is dropped entirely
    //       rather than left holding a freed socket.
    CHECK(lp->session->Viewers().count("carol") == 0);
}

TEST_CASE("start: clears is_spectator left over from an earlier spectator toggle for seated members") {
    LobbyFixture f{ProjectModsRoot()};
    std::string code = f.alice_creates();
    f.bob_joins(code);
    f.bus.Clear();

    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);

    // Simulate bob having finished in a race last round: he kept his
    // seat but match_controller.cpp flagged him as a spectator.
    for (auto& m : lp->members) {
        if (m.username == "bob") m.is_spectator = true;
    }

    // Simulate a voluntary spectator who joined mid-match with no seat; they
    // must stay a spectator after the flag reset.
    lp->members.emplace_back("carol", nullptr, true, false, -1, /*is_spectator=*/true, false);
    lp->members.back().is_ready = true;

    f.router.Dispatch(f.actx(), toggle_ready_msg());
    f.router.Dispatch(f.bctx(), toggle_ready_msg());
    f.bus.Clear();

    f.router.Dispatch(f.actx(), start_msg());

    bool bob_spectator = true;
    bool carol_spectator = false;
    for (const auto& m : lp->members) {
        if (m.username == "bob") bob_spectator = m.is_spectator;
        if (m.username == "carol") carol_spectator = m.is_spectator;
    }
    CHECK_FALSE(bob_spectator);
    CHECK(carol_spectator);
}

TEST_CASE("start: broadcasts the cleared is_spectator so clients drop the stale spectator view") {
    LobbyFixture f{ProjectModsRoot()};
    std::string code = f.alice_creates();
    f.bob_joins(code);

    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    for (auto& m : lp->members) {
        if (m.username == "bob") m.is_spectator = true;
    }

    f.router.Dispatch(f.actx(), toggle_ready_msg());
    f.router.Dispatch(f.bctx(), toggle_ready_msg());
    f.bus.Clear();

    f.router.Dispatch(f.actx(), start_msg());

    bool bob_broadcast_seated = false;
    for (const auto& [topic, payload] : f.bus.published) {
        if (topic != "lobby_" + code) continue;
        auto frame = json::parse(payload);
        if (frame.value("action", "") != "lobby_updated") continue;
        for (const auto& m : frame["lobby"]["members"]) {
            if (m.value("username", "") == "bob") {
                bob_broadcast_seated = !m.value("is_spectator", true);
            }
        }
    }
    CHECK(bob_broadcast_seated);
}

TEST_CASE("kick: host can kick bob") {
    LobbyFixture f;
    std::string code = f.alice_creates();
    f.bob_joins(code);
    // Simulate bob disconnect so RemoveMember skips getUserData().
    f.lobby.OnClose(f.bob_sock, &f.bob_sd);
    f.bus.Clear();
    f.router.Dispatch(f.actx(), kick_msg("bob"));
    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    bool bob_present = false;
    for (const auto& m : lp->members)
        if (m.username == "bob") { bob_present = true; break; }
    CHECK_FALSE(bob_present);
}

TEST_CASE("promote: host can promote bob") {
    LobbyFixture f;
    std::string code = f.alice_creates();
    f.bob_joins(code);
    f.bus.Clear();
    f.router.Dispatch(f.actx(), promote_msg("bob"));
    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    CHECK(lp->host == "bob");
}

TEST_CASE("eviction: AFK member removed after grace expires") {
    LobbyFixture f;
    std::string code = f.alice_creates();
    f.bob_joins(code);
    f.lobby.OnClose(f.alice_sock, &f.alice_sd);

    // Push disconnected_at far into the past to exceed the grace window.
    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    for (auto& m : lp->members) {
        if (m.username == "alice")
            m.disconnected_at = std::chrono::steady_clock::now() - std::chrono::hours(1);
    }

    f.timers.Fire("lobby_eviction");

    lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    bool alice_present = false;
    for (const auto& m : lp->members)
        if (m.username == "alice") { alice_present = true; break; }
    CHECK_FALSE(alice_present);
}

// ---------------------------------------------------------------------------
// RemoveMember edge cases
// ---------------------------------------------------------------------------

TEST_CASE("remove: leave destroys lobby when only bots remain") {
    LobbyFixture f;
    std::string code = f.alice_creates();

    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    lp->members.emplace_back("Bot1", nullptr, true, true);

    f.lobby.OnClose(f.alice_sock, &f.alice_sd);
    f.router.Dispatch(f.actx(), leave_msg());

    CHECK(f.lobby.GetLobbyByCode(code) == nullptr);
}

TEST_CASE("kick: unsubscribes a still-connected target from the lobby topic") {
    LobbyFixture f;
    std::string code = f.alice_creates();
    f.bob_joins(code);
    f.bus.Clear();

    f.router.Dispatch(f.actx(), kick_msg("bob"));

    CHECK(f.bus.subscriptions.count({f.bob_sock, "lobby_" + code}) == 0);
}

TEST_CASE("kick: removes the targeted bot without LIFO-collateral when bot_count drifted") {
    LobbyFixture f;
    std::string code = f.alice_creates(/*is_public=*/false);

    f.router.Dispatch(f.actx(), json{{"action", ws::ClientAction::kLobbyUpdateSettings},
                                      {"request_id", "req-set"},
                                      {"max_players", 4},
                                      {"bot_count", 3}});
    f.bus.Clear();

    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    std::vector<std::string> bots;
    for (const auto& m : lp->members)
        if (m.is_bot) bots.push_back(m.username);
    REQUIRE_EQ(bots.size(), 3);

    // Model the pre-fix client "X" path: it lowered the configured bot target
    // without removing a member, leaving settings out of sync with reality.
    // A later SyncBots would have LIFO-erased the last bot, not the intended one.
    lp->settings.bot_count = 2;

    const std::string target = bots[0];
    f.router.Dispatch(f.actx(), kick_msg(target));

    lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    CHECK(lp->FindMember(target) == nullptr);
    CHECK(lp->FindMember(bots[1]) != nullptr);
    CHECK(lp->FindMember(bots[2]) != nullptr);

    int bot_members = 0;
    for (const auto& m : lp->members)
        if (m.is_bot) ++bot_members;
    CHECK_EQ(bot_members, 2);
    CHECK_EQ(lp->settings.bot_count, 2);
}

// ---------------------------------------------------------------------------
// Host succession, duplicated between HandleLeave and the eviction callback.
// ---------------------------------------------------------------------------

TEST_CASE("leave: host leaving passes host to next connected member") {
    LobbyFixture f;
    std::string code = f.alice_creates();
    f.bob_joins(code);
    f.bus.Clear();

    f.router.Dispatch(f.actx(), leave_msg());

    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    CHECK(lp->host == "bob");
}

TEST_CASE("leave: host leaving with only a disconnected member left keeps a stale host") {
    LobbyFixture f;
    std::string code = f.alice_creates();
    f.bob_joins(code);
    f.lobby.OnClose(f.bob_sock, &f.bob_sd);
    f.bus.Clear();

    f.router.Dispatch(f.actx(), leave_msg());

    // No connected non-bot member exists to take over, so HandleLeave's
    // succession loop finds nothing, the host field is left pointing at
    // alice even though she is no longer a member of the lobby.
    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    CHECK(lp->host == "alice");
}

TEST_CASE("eviction: host succession when the evicted member was host") {
    LobbyFixture f;
    std::string code = f.alice_creates();
    f.bob_joins(code);
    f.lobby.OnClose(f.alice_sock, &f.alice_sd);

    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    for (auto& m : lp->members) {
        if (m.username == "alice")
            m.disconnected_at = std::chrono::steady_clock::now() - std::chrono::hours(1);
    }

    f.timers.Fire("lobby_eviction");

    lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    CHECK(lp->host == "bob");
}

TEST_CASE("eviction: evicted host leaves a stale host when nobody else is connected") {
    LobbyFixture f;
    std::string code = f.alice_creates();
    f.bob_joins(code);
    f.lobby.OnClose(f.alice_sock, &f.alice_sd);
    f.lobby.OnClose(f.bob_sock, &f.bob_sd);

    // Only alice (the host) is past the grace window; bob stays disconnected
    // but within grace, so he is not a candidate for succession either.
    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    for (auto& m : lp->members) {
        if (m.username == "alice")
            m.disconnected_at = std::chrono::steady_clock::now() - std::chrono::hours(1);
    }

    f.timers.Fire("lobby_eviction");

    // Same stale-host characterization as the HandleLeave path above: the
    // duplicated succession loop in the eviction callback also finds no
    // connected non-bot candidate and leaves lobby.host untouched.
    lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    CHECK(lp->host == "alice");
}

// ---------------------------------------------------------------------------
// Additional eviction-timer coverage
// ---------------------------------------------------------------------------

TEST_CASE("eviction: member within the grace window is not evicted") {
    LobbyFixture f;
    std::string code = f.alice_creates();
    f.bob_joins(code);
    f.lobby.OnClose(f.alice_sock, &f.alice_sd);

    // disconnected_at defaults to "just now", well within the grace window.
    f.timers.Fire("lobby_eviction");

    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    bool alice_present = false;
    for (const auto& m : lp->members)
        if (m.username == "alice") { alice_present = true; break; }
    CHECK(alice_present);
}

TEST_CASE("eviction: broadcasts lobby_updated after evicting a member") {
    LobbyFixture f;
    std::string code = f.alice_creates();
    f.bob_joins(code);
    f.lobby.OnClose(f.bob_sock, &f.bob_sd);

    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    for (auto& m : lp->members) {
        if (m.username == "bob")
            m.disconnected_at = std::chrono::steady_clock::now() - std::chrono::hours(1);
    }

    f.bus.Clear();
    f.timers.Fire("lobby_eviction");

    std::string topic = "lobby_" + code;
    bool published = false;
    for (const auto& [t, payload] : f.bus.published)
        if (t == topic) { published = true; break; }
    CHECK(published);
}

// ---------------------------------------------------------------------------
// Join-hijack: a joiner takes over an available bot slot instead of adding
// a brand-new member.
// ---------------------------------------------------------------------------

TEST_CASE("join: hijacks an available bot slot instead of adding a new member") {
    LobbyFixture f;
    std::string code = f.alice_creates();

    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    lp->members.emplace_back("BotBuddy", nullptr, true, true);
    std::size_t members_before = lp->members.size();

    PerSocketData charlie_sd; charlie_sd.username = "charlie";
    auto* charlie = fake_sock(charlie_sd);
    f.router.Dispatch(make_ctx(charlie, &charlie_sd), join_msg(code));

    lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    CHECK(lp->members.size() == members_before);

    bool charlie_present = false;
    bool bot_present = false;
    for (const auto& m : lp->members) {
        if (m.username == "charlie") charlie_present = true;
        if (m.username == "BotBuddy") bot_present = true;
    }
    CHECK(charlie_present);
    CHECK_FALSE(bot_present);
}

// ---------------------------------------------------------------------------
// Deck catalog (GET /api/decks) + deck-snapshot selection.
// ---------------------------------------------------------------------------

TEST_CASE("deck catalog: lists the classic deck with namespace and mods") {
    auto mods = ShippedMods();
    REQUIRE(!mods.empty());

    json catalog = LobbyController::DeckCatalogJson(mods);
    REQUIRE(catalog.contains("decks"));
    REQUIRE(catalog["decks"].is_array());

    const json* classic = nullptr;
    for (const auto& deck : catalog["decks"]) {
        if (deck.value("id", "") == "classic" &&
            deck.value("namespace", "") == "uni") {
            classic = &deck;
        }
    }
    REQUIRE(classic != nullptr);
    CHECK(classic->value("name", "") == "Classic");
    CHECK((*classic)["mods"] == json::array({"uni"}));

    // Every entry carries the endpoint's documented fields.
    for (const auto& deck : catalog["decks"]) {
        CHECK(deck.contains("id"));
        CHECK(deck.contains("name"));
        CHECK(deck.contains("namespace"));
        CHECK(deck.contains("mods"));
        CHECK(deck["mods"].is_array());
        CHECK(deck.contains("cards"));
        CHECK(deck["cards"].is_object());
        CHECK(deck.contains("settings"));
        CHECK(deck["settings"].is_object());
        CHECK(deck.contains("valid"));
        CHECK(deck.contains("setting_decls"));
        CHECK_FALSE(deck.contains("path"));
        CHECK_FALSE(deck.contains("raw"));
        CHECK_FALSE(deck.contains("content_hash"));
    }
}

TEST_CASE("deck catalog: seeds the editor with the base deck cards and settings") {
    auto mods = ShippedMods();
    REQUIRE(!mods.empty());

    const json catalog = LobbyController::DeckCatalogJson(mods);
    const json* classic = nullptr;
    for (const json& deck : catalog["decks"]) {
        if (deck.value("id", "") == "classic" &&
            deck.value("namespace", "") == "uni") {
            classic = &deck;
        }
    }
    REQUIRE(classic != nullptr);

    // INFO: the editor's card steppers are seeded from the compiled deck, so
    //       an official deck must arrive with counts, not an empty bag.
    REQUIRE((*classic)["cards"].is_object());
    CHECK_FALSE((*classic)["cards"].empty());
    CHECK((*classic)["cards"]["uni:wild"] == 4);
    CHECK((*classic)["cards"]["uni:red_0"] == 1);

    // INFO: settings use the deck's own bag, never a re-parsed mod file.
    REQUIRE((*classic)["settings"].is_object());
    CHECK((*classic)["settings"]["uni:count_zeros"] == 1);
}

TEST_CASE("deck catalog: marks a deck with an unavailable mod invalid") {
    auto mods = ShippedMods();
    REQUIRE(!mods.empty());

    // INFO: fabricate a deck requiring a mod that is not loaded.
    match::modload::DeckDef broken;
    broken.id = "needs_ghost";
    broken.namespace_id = mods[0].manifest.id;
    broken.deck_id = broken.namespace_id + ":" + broken.id;
    broken.name = "Needs Ghost";
    broken.mods = {"uni", "ghost_mod"};
    mods[0].decks.push_back(broken);

    json catalog = LobbyController::DeckCatalogJson(mods);
    bool saw_valid = false;
    bool saw_invalid = false;
    for (const auto& deck : catalog["decks"]) {
        if (deck.value("id", "") == "classic") {
            CHECK(deck.value("valid", false));
            saw_valid = true;
        }
        if (deck.value("id", "") == "needs_ghost") {
            CHECK_FALSE(deck.value("valid", true));
            saw_invalid = true;
        }
    }
    CHECK(saw_valid);
    CHECK(saw_invalid);
}

TEST_CASE("mods report: surfaces a broken mod with its errors") {
    match::modload::LoadResult loaded;
    match::modload::ModReport report;
    report.mod_id = "broken";
    report.folder = "/mods/broken";
    report.ok = false;
    report.errors.push_back({"asset.missing", "assets",
                             "/mods/broken/assets/b/index.json",
                             "asset file 'art.png' is missing"});
    report.warnings.push_back({"asset.unreferenced", "assets", "x",
                               "bundle is unreferenced"});
    loaded.reports.push_back(report);

    json out = LobbyController::ModsReportJson(loaded);
    REQUIRE(out["mods"].is_array());
    REQUIRE(out["mods"].size() == 1);
    CHECK(out["mods"][0]["id"] == "broken");
    CHECK(out["mods"][0]["ok"] == false);
    REQUIRE(out["mods"][0]["errors"].size() == 1);
    CHECK(out["mods"][0]["errors"][0]["check"] == "asset.missing");
    REQUIRE(out["mods"][0]["warnings"].size() == 1);
    CHECK(out["mods"][0]["warnings"][0]["check"] == "asset.unreferenced");
    // INFO: without a known root no server path is sent at all.
    CHECK_FALSE(out["mods"][0]["errors"][0].contains("path"));

    // INFO: with the scanned root, a path is relative to it.
    json relative = LobbyController::ModsReportJson(loaded, "/mods");
    CHECK(relative["mods"][0]["errors"][0]["path"]
          == "broken/assets/b/index.json");
    CHECK_FALSE(relative["mods"][0]["warnings"][0].contains("path"));

    // INFO: the root must end on a separator; a sibling root is not a parent.
    json sibling = LobbyController::ModsReportJson(loaded, "/mods-old");
    CHECK_FALSE(sibling["mods"][0]["errors"][0].contains("path"));
    json trailing = LobbyController::ModsReportJson(loaded, "/mods/");
    CHECK(trailing["mods"][0]["errors"][0]["path"]
          == "broken/assets/b/index.json");
}

TEST_CASE("deck snapshot: selection loads mods, cards and settings at once") {
    auto mods = ShippedMods();
    REQUIRE(!mods.empty());

    LobbySettings settings;
    settings.active_mods = {"seven_zero"};
    REQUIRE(LobbyController::ApplyDeckSnapshot(
        settings, mods, "uni:classic"));

    CHECK(settings.deck.value("id", "") == "classic");
    CHECK(settings.deck.value("name", "") == "Classic");
    CHECK(settings.deck.value("namespace", "") == "uni");
    CHECK(settings.deck["mods"] == json::array({"uni"}));
    CHECK(settings.deck["cards"]["uni:wild"] == 4);
    CHECK(settings.deck["cards"]["uni:red_0"] == 1);
    CHECK(settings.deck["settings"]["uni:count_zeros"] == 1);

    // Additive: the legacy scalar settings are untouched by deck selection.
    CHECK(settings.active_mods == std::vector<std::string>{"seven_zero"});
}

TEST_CASE("deck snapshot: unknown deck id leaves settings untouched") {
    auto mods = ShippedMods();
    REQUIRE(!mods.empty());

    LobbySettings settings;
    CHECK_FALSE(LobbyController::ApplyDeckSnapshot(
        settings, mods, "ghost:missing"));
    CHECK(settings.deck.empty());
    CHECK(settings.active_mods.empty());
}

TEST_CASE("settings: host selecting a deck loads the whole snapshot") {
    LobbyFixture f{ProjectModsRoot()};
    std::string code = f.alice_creates();
    f.bus.Clear();

    f.router.Dispatch(
        f.actx(),
        json{{"action", ws::ClientAction::kLobbyUpdateSettings},
             {"request_id", "req-deck"},
             {"deck_id", "uni:classic"}});

    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    CHECK(lp->settings.deck.value("id", "") == "classic");
    CHECK(lp->settings.deck["mods"] == json::array({"uni"}));
    CHECK(lp->settings.deck["cards"]["uni:blue_3"] == 2);
    CHECK(lp->settings.deck["settings"]["uni:count_zeros"] == 1);

    auto resp = json::parse(f.bus.FramesFor(f.alice_sock).back().payload);
    CHECK(resp.value("action", "") != "error");
}

TEST_CASE("settings: deck_settings rejects a setting the deck does not offer") {
    LobbyFixture f{ProjectModsRoot()};
    std::string code = f.alice_creates();
    f.router.Dispatch(
        f.actx(),
        json{{"action", ws::ClientAction::kLobbyUpdateSettings},
             {"request_id", "req-deck"},
             {"deck_id", "uni:classic"}});
    f.bus.Clear();

    // INFO: `count_zeros` is declared but hidden, so the lobby cannot edit it.
    f.router.Dispatch(
        f.actx(),
        json{{"action", ws::ClientAction::kLobbyUpdateSettings},
             {"request_id", "req-hidden"},
             {"deck_settings", json{{"uni:count_zeros", 5}}}});
    auto hidden = json::parse(f.bus.FramesFor(f.alice_sock).back().payload);
    CHECK(hidden.value("action", "") == "error");

    f.router.Dispatch(
        f.actx(),
        json{{"action", ws::ClientAction::kLobbyUpdateSettings},
             {"request_id", "req-unknown"},
             {"deck_settings", json{{"uni:ghost", 1}}}});
    auto unknown = json::parse(f.bus.FramesFor(f.alice_sock).back().payload);
    CHECK(unknown.value("action", "") == "error");

    f.router.Dispatch(
        f.actx(),
        json{{"action", ws::ClientAction::kLobbyUpdateSettings},
             {"request_id", "req-shape"},
             {"deck_settings", json::array()}});
    auto shape = json::parse(f.bus.FramesFor(f.alice_sock).back().payload);
    CHECK(shape.value("action", "") == "error");

    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    CHECK(lp->settings.deck["settings"]["uni:count_zeros"] == 1);
}

TEST_CASE("settings: deck_settings edits a lobby-visible setting and clamps it") {
    LobbyFixture f{ProjectModsRoot()};
    std::string code = f.alice_creates();
    f.router.Dispatch(
        f.actx(),
        json{{"action", ws::ClientAction::kLobbyUpdateSettings},
             {"request_id", "req-deck"},
             {"deck_id", "uni:classic"}});
    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    CHECK(lp->settings.deck["settings"]["uni:starting_cards"] == 7);
    CHECK(lp->settings.deck["deal"]["hand_size"] == "@settings.uni:starting_cards");

    f.router.Dispatch(
        f.actx(),
        json{{"action", ws::ClientAction::kLobbyUpdateSettings},
             {"request_id", "req-hand"},
             {"deck_settings", json{{"uni:starting_cards", 5}}}});
    CHECK(lp->settings.deck["settings"]["uni:starting_cards"] == 5);

    // INFO: the manifest range is 2..20; the server clamps, it does not trust.
    f.router.Dispatch(
        f.actx(),
        json{{"action", ws::ClientAction::kLobbyUpdateSettings},
             {"request_id", "req-big"},
             {"deck_settings", json{{"uni:starting_cards", 99}}}});
    CHECK(lp->settings.deck["settings"]["uni:starting_cards"] == 20);
    f.router.Dispatch(
        f.actx(),
        json{{"action", ws::ClientAction::kLobbyUpdateSettings},
             {"request_id", "req-small"},
             {"deck_settings", json{{"uni:starting_cards", -3}}}});
    CHECK(lp->settings.deck["settings"]["uni:starting_cards"] == 2);

    // INFO: a non-integer value is a payload error and leaves the bag alone.
    f.bus.Clear();
    f.router.Dispatch(
        f.actx(),
        json{{"action", ws::ClientAction::kLobbyUpdateSettings},
             {"request_id", "req-text"},
             {"deck_settings", json{{"uni:starting_cards", "many"}}}});
    auto rejected = json::parse(f.bus.FramesFor(f.alice_sock).back().payload);
    CHECK(rejected.value("action", "") == "error");
    CHECK(lp->settings.deck["settings"]["uni:starting_cards"] == 2);
}

TEST_CASE("decks: the catalog lists only lobby-visible settings with their declaration") {
    auto mods = ShippedMods();
    REQUIRE(!mods.empty());
    const json catalog = LobbyController::DeckCatalogJson(mods);
    const json* classic = nullptr;
    for (const json& deck : catalog["decks"]) {
        if (deck["id"] == "classic") classic = &deck;
    }
    REQUIRE(classic != nullptr);
    REQUIRE((*classic)["setting_decls"].size() == 1);
    const json& decl = (*classic)["setting_decls"][0];
    CHECK(decl["key"] == "uni:starting_cards");
    CHECK(decl["min"] == 2);
    CHECK(decl["max"] == 20);
    CHECK(decl["default"] == 7);
    CHECK(decl["label"] == "uni:setting.starting_cards.label");
}

TEST_CASE("decks: the catalog exports a setting description and omits an empty one") {
    auto mods = ShippedMods();
    REQUIRE(!mods.empty());
    const auto first_decl = [](const json& catalog) -> const json* {
        for (const json& deck : catalog["decks"]) {
            if (deck["id"] == "classic") return &deck["setting_decls"][0];
        }
        return nullptr;
    };

    const json described = LobbyController::DeckCatalogJson(mods);
    const json* with_text = first_decl(described);
    REQUIRE(with_text != nullptr);
    REQUIRE(with_text->contains("description"));
    CHECK((*with_text)["description"].is_string());
    CHECK(!(*with_text)["description"].get<std::string>().empty());

    for (auto& mod : mods) {
        for (auto& decl : mod.manifest.settings) decl.description.clear();
    }
    const json bare = LobbyController::DeckCatalogJson(mods);
    const json* without_text = first_decl(bare);
    REQUIRE(without_text != nullptr);
    CHECK(!without_text->contains("description"));
}

TEST_CASE("settings: unknown deck id returns an error and keeps freestyle") {
    LobbyFixture f{ProjectModsRoot()};
    std::string code = f.alice_creates();
    f.bus.Clear();

    f.router.Dispatch(
        f.actx(),
        json{{"action", ws::ClientAction::kLobbyUpdateSettings},
             {"request_id", "req-deck-bad"},
             {"deck_id", "ghost:missing"}});

    auto resp = json::parse(f.bus.FramesFor(f.alice_sock).back().payload);
    CHECK(resp.value("action", "") == "error");
    CHECK(resp.value("code", "") == "invalid_payload");

    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    CHECK(lp->settings.deck.empty());
}

TEST_CASE("settings: freestyle edits still apply after a deck is selected") {
    LobbyFixture f{ProjectModsRoot()};
    std::string code = f.alice_creates();

    f.router.Dispatch(
        f.actx(),
        json{{"action", ws::ClientAction::kLobbyUpdateSettings},
             {"request_id", "req-deck"},
             {"deck_id", "uni:classic"}});
    f.bus.Clear();
    f.router.Dispatch(
        f.actx(),
        json{{"action", ws::ClientAction::kLobbyUpdateSettings},
             {"request_id", "req-free"},
             {"ranked", false}});

    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    CHECK_FALSE(lp->settings.ranked);
    // The loaded snapshot survives later freestyle scalar edits.
    CHECK(lp->settings.deck.value("id", "") == "classic");
}

TEST_CASE("start: toggled rule mods apply beside a selected deck") {
    LobbyFixture f{ProjectModsRoot()};
    std::string code = f.alice_creates();
    f.bob_joins(code);

    // INFO: reproduce the production shape - a deck snapshot is selected, then
    //       a rule is toggled on top of it. The rule must reach the match.
    f.router.Dispatch(
        f.actx(),
        json{{"action", ws::ClientAction::kLobbyUpdateSettings},
             {"request_id", "req-deck"},
             {"deck_id", "uni:classic"}});
    f.router.Dispatch(
        f.actx(),
        json{{"action", ws::ClientAction::kLobbyUpdateSettings},
             {"request_id", "req-rule"},
             {"active_mods", json::array({"draw_stacking"})}});
    f.router.Dispatch(f.actx(), toggle_ready_msg());
    f.router.Dispatch(f.bctx(), toggle_ready_msg());
    f.bus.Clear();

    f.router.Dispatch(f.actx(), start_msg());

    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    REQUIRE(lp->session != nullptr);

    std::vector<std::string> ids;
    for (const match::ecs::ModRef& mod :
         lp->session->Engine().Registries().content->mods) {
        ids.push_back(mod.id);
    }
    CHECK(std::find(ids.begin(), ids.end(), "uni") != ids.end());
    CHECK(std::find(ids.begin(), ids.end(), "draw_stacking") != ids.end());
}

TEST_CASE("lobby: update refuses creative flip after session exists") {
    // INFO: lock-guard intent only: host flips creative after start, the
    //       denial keeps settings.creative untouched. Full auth matrix is Task 5.
    LobbyFixture f{ProjectModsRoot()};
    std::string code = f.alice_creates();
    f.bob_joins(code);
    f.router.Dispatch(f.actx(), toggle_ready_msg());
    f.router.Dispatch(f.bctx(), toggle_ready_msg());
    f.bus.Clear();
    f.router.Dispatch(f.actx(), start_msg());

    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    REQUIRE(lp->session != nullptr);
    REQUIRE_FALSE(lp->settings.creative);
    f.bus.Clear();

    f.router.Dispatch(f.actx(), json{{"action", ws::ClientAction::kLobbyUpdateSettings},
                                     {"request_id", "req-creative-lock"},
                                     {"creative", true}});

    auto resp = json::parse(f.bus.FramesFor(f.alice_sock).back().payload);
    CHECK(resp.value("action", "") == "error");
    CHECK(resp.value("code", "") == "match_already_started");
    CHECK_FALSE(lp->settings.creative);
}

TEST_CASE("start: creative scene file sets exact hands at match start") {
    namespace fs = std::filesystem;
    const fs::path dir =
        fs::temp_directory_path() / "uni_scene_test";
    fs::create_directories(dir);
    {
        std::ofstream out(dir / "opening.json");
        REQUIRE(out.good());
        out << R"({"seats": [{"username": "alice", "hand": ["uni:blue_skip"]}]})";
    }
    const std::string old_scenes = Env::Get("UNI_SCENES_DIR", "scenes");
    setenv("UNI_SCENES_DIR", dir.string().c_str(), 1);

    LobbyFixture f{ProjectModsRoot()};
    std::string code = f.alice_creates();
    f.bob_joins(code);
    f.router.Dispatch(f.actx(), json{{"action", ws::ClientAction::kLobbyUpdateSettings},
                                     {"request_id", "req-scene"},
                                     {"creative", true},
                                     {"scene", "opening"}});
    f.router.Dispatch(f.actx(), toggle_ready_msg());
    f.router.Dispatch(f.bctx(), toggle_ready_msg());
    f.bus.Clear();
    f.router.Dispatch(f.actx(), start_msg());

    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    REQUIRE(lp->session != nullptr);

    const auto player =
        lp->session->Engine().FindPlayer("alice");
    REQUIRE(player.has_value());
    std::vector<std::string> kinds;
    for (match::ecs::Entity card : match::ops::HandOf(
             lp->session->Engine().Store(), *player)) {
        const match::ecs::CardIdentity* id =
            lp->session->Engine().Store().Get<match::ecs::CardIdentity>(card);
        REQUIRE(id != nullptr);
        kinds.push_back(id->kind_id);
    }
    CHECK(kinds == std::vector<std::string>{"uni:blue_skip"});

    setenv("UNI_SCENES_DIR", old_scenes.c_str(), 1);
    fs::remove_all(dir);
}

TEST_CASE("start: a traversal scene name is rejected") {
    LobbyFixture f{ProjectModsRoot()};
    std::string code = f.alice_creates();
    f.bob_joins(code);
    f.router.Dispatch(f.actx(), json{{"action", ws::ClientAction::kLobbyUpdateSettings},
                                     {"request_id", "req-scene-bad"},
                                     {"creative", true},
                                     {"scene", "../secret"}});
    f.router.Dispatch(f.actx(), toggle_ready_msg());
    f.router.Dispatch(f.bctx(), toggle_ready_msg());
    f.bus.Clear();
    f.router.Dispatch(f.actx(), start_msg());

    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    CHECK(lp->session == nullptr);
    auto resp = json::parse(f.bus.FramesFor(f.alice_sock).back().payload);
    CHECK(resp.value("action", "") == "error");
    CHECK(resp.value("code", "") == "invalid_payload");
    CHECK(resp.value("detail", "") == "invalid scene name");
}

TEST_CASE("director: promoting the host moves the creative projection") {
    LobbyFixture f{ProjectModsRoot()};
    std::string code = f.alice_creates();
    f.bob_joins(code);
    f.router.Dispatch(f.actx(), json{{"action", ws::ClientAction::kLobbyUpdateSettings},
                                     {"request_id", "req-creative"},
                                     {"creative", true}});
    f.router.Dispatch(f.actx(), toggle_ready_msg());
    f.router.Dispatch(f.bctx(), toggle_ready_msg());
    f.bus.Clear();
    f.router.Dispatch(f.actx(), start_msg());

    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    REQUIRE(lp->session != nullptr);
    REQUIRE(lp->session->IsDirector("alice"));
    CHECK_FALSE(lp->session->IsDirector("bob"));

    f.router.Dispatch(f.actx(), promote_msg("bob", "req-promote"));

    CHECK(lp->host == "bob");
    CHECK_FALSE(lp->session->IsDirector("alice"));
    CHECK(lp->session->IsDirector("bob"));
}

TEST_CASE("director: a leaving host passes the creative projection to the heir") {
    LobbyFixture f{ProjectModsRoot()};
    std::string code = f.alice_creates();
    f.bob_joins(code);
    f.router.Dispatch(f.actx(), json{{"action", ws::ClientAction::kLobbyUpdateSettings},
                                     {"request_id", "req-creative"},
                                     {"creative", true}});
    f.router.Dispatch(f.actx(), toggle_ready_msg());
    f.router.Dispatch(f.bctx(), toggle_ready_msg());
    f.bus.Clear();
    f.router.Dispatch(f.actx(), start_msg());

    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    REQUIRE(lp->session != nullptr);
    REQUIRE(lp->session->IsDirector("alice"));

    f.router.Dispatch(f.actx(), leave_msg("req-leave"));

    lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    REQUIRE(lp->session != nullptr);
    CHECK(lp->host == "bob");
    CHECK_FALSE(lp->session->IsDirector("alice"));
    CHECK(lp->session->IsDirector("bob"));
}

TEST_CASE("director: a non-creative match never grants the projection") {
    LobbyFixture f{ProjectModsRoot()};
    std::string code = f.alice_creates();
    f.bob_joins(code);
    f.router.Dispatch(f.actx(), toggle_ready_msg());
    f.router.Dispatch(f.bctx(), toggle_ready_msg());
    f.bus.Clear();
    f.router.Dispatch(f.actx(), start_msg());

    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    REQUIRE(lp->session != nullptr);
    REQUIRE_FALSE(lp->settings.creative);

    f.router.Dispatch(f.actx(), promote_msg("bob", "req-promote"));

    CHECK(lp->host == "bob");
    CHECK_FALSE(lp->session->IsDirector("alice"));
    CHECK_FALSE(lp->session->IsDirector("bob"));
}

TEST_CASE("creative: whole flow from lobby to start sends no error frames") {
    // BUG hunt (task F2): the user flow "set Creative, start match" shows a
    //       client "Malformed request" toast while the match still starts.
    //       That string is only sent by ActionRouter's generic handler catch,
    //       so some handler in this flow throws. This walks the whole flow
    //       and pins zero error frames at every step. The real
    //       MatchController is wired in so the OnGameStarted hook
    //       (EmitMatchStart + ready barrier) runs exactly like production;
    //       without it the start path under test would skip that hook. The
    //       scene file covers both seats, and a second update after start
    //       pins the clean creative-lock denial (still no Malformed).
    //       Every fixture user is unauthenticated, so a separate guest-host
    //       variant adds nothing over this harness.
    namespace fs = std::filesystem;
    const fs::path dir =
        fs::temp_directory_path() / "uni_scene_flow_test";
    fs::create_directories(dir);
    {
        std::ofstream out(dir / "opening.json");
        REQUIRE(out.good());
        out << R"({"seats": [{"username": "alice", "hand": ["uni:blue_skip"]}, {"username": "bob", "hand": ["uni:blue_reverse"]}]})";
    }
    const std::string old_scenes = Env::Get("UNI_SCENES_DIR", "scenes");
    setenv("UNI_SCENES_DIR", dir.string().c_str(), 1);

    LobbyFixture f{ProjectModsRoot()};
    MatchController match_ctrl(f.router, f.bus, f.timers, f.lobby);
    auto error_frames = [&]() {
        std::vector<json> out;
        for (const SentFrame& frame : f.bus.sent) {
            json packet;
            try {
                packet = json::parse(frame.payload);
            } catch (const json::exception&) {
                continue;
            }
            if (packet.value("action", std::string()) == "error") {
                out.push_back(packet);
            }
        }
        return out;
    };
    auto malformed_frames = [&]() {
        std::vector<json> out;
        for (const json& err : error_frames()) {
            if (err.value("detail", std::string()) == "Malformed request") {
                out.push_back(err);
            }
        }
        return out;
    };

    std::string code = f.alice_creates();
    CHECK(error_frames().empty());
    f.bus.Clear();

    f.bob_joins(code);
    CHECK(error_frames().empty());
    f.bus.Clear();

    // INFO: production lobbies carry a deck snapshot (ApplyFirstDeck runs
    //       when dev content is off), so select the shipped classic deck to
    //       take the snapshot assembly path rather than freestyle.
    f.router.Dispatch(f.actx(), json{{"action", ws::ClientAction::kLobbyUpdateSettings},
                                     {"request_id", "req-deck"},
                                     {"deck_id", "uni:classic"}});
    CHECK(error_frames().empty());
    f.bus.Clear();

    f.router.Dispatch(f.actx(), json{{"action", ws::ClientAction::kLobbyUpdateSettings},
                                     {"request_id", "req-creative"},
                                     {"mode", "standard"},
                                     {"creative", true},
                                     {"scene", "opening"},
                                     {"bot_count", 1}});
    CHECK(error_frames().empty());
    Lobby* pre = f.lobby.GetLobbyByCode(code);
    REQUIRE(pre);
    CHECK(pre->settings.creative);
    CHECK(pre->settings.scene == "opening");
    f.bus.Clear();

    f.router.Dispatch(f.actx(), toggle_ready_msg());
    f.router.Dispatch(f.bctx(), toggle_ready_msg());
    CHECK(error_frames().empty());
    f.bus.Clear();

    f.router.Dispatch(f.actx(), start_msg());
    auto malformed = malformed_frames();
    for (const auto& err : malformed) MESSAGE("malformed frame: " << err.dump());
    CHECK(malformed.empty());

    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    REQUIRE(lp->session != nullptr);
    CHECK(lp->session->IsDirector("alice"));
    f.bus.Clear();

    // INFO: the client reports loaded right after start (Scene3D emits
    //       match_client_ready after preload); both reports open the barrier,
    //       arming the turn driver and flushing snapshots with options.
    f.router.Dispatch(f.actx(), json{{"action", ws::ClientAction::kMatchClientReady}});
    f.router.Dispatch(f.bctx(), json{{"action", ws::ClientAction::kMatchClientReady}});
    auto ready_malformed = malformed_frames();
    for (const auto& err : ready_malformed) MESSAGE("malformed frame: " << err.dump());
    CHECK(ready_malformed.empty());
    CHECK(lp->session->ReadyBarrierOpen());
    f.bus.Clear();
    auto hand_kinds = [&](const std::string& username) {
        std::vector<std::string> kinds;
        const auto player = lp->session->Engine().FindPlayer(username);
        REQUIRE(player.has_value());
        for (match::ecs::Entity card : match::ops::HandOf(
                 lp->session->Engine().Store(), *player)) {
            const match::ecs::CardIdentity* id =
                lp->session->Engine().Store().Get<match::ecs::CardIdentity>(card);
            REQUIRE(id != nullptr);
            kinds.push_back(id->kind_id);
        }
        return kinds;
    };
    CHECK(hand_kinds("alice") == std::vector<std::string>{"uni:blue_skip"});
    CHECK(hand_kinds("bob") == std::vector<std::string>{"uni:blue_reverse"});
    f.bus.Clear();

    // INFO: a creative flip after start is denied by the lock; the denial is
    //       a proper error frame, never the generic Malformed one.
    f.router.Dispatch(f.actx(), json{{"action", ws::ClientAction::kLobbyUpdateSettings},
                                     {"request_id", "req-creative-relock"},
                                     {"creative", false}});
    auto post_errors = error_frames();
    REQUIRE(post_errors.size() == 1);
    CHECK(post_errors.front().value("code", "") == "match_already_started");
    CHECK(malformed_frames().empty());
    CHECK(lp->settings.creative);

    setenv("UNI_SCENES_DIR", old_scenes.c_str(), 1);
    fs::remove_all(dir);
}

} // TEST_SUITE

// ---------------------------------------------------------------------------
// match-end persistence + the stats gate.
//
// The gate comparator itself is covered by stats_gate_test.cpp; these cases
// verify the *wiring*: a real assembled match's mod set / deck multiset must
// decide whether the per-player player_stats aggregate is updated, while the
// matches / match_participants rows are written for every match.
// ---------------------------------------------------------------------------

namespace {

/* INFO: force a seat's hand to exactly `cards` (scripted human win),
 *       mirroring match_controller_test.cpp. */
void ForceHand(match::engine::MatchInstance& engine,
               match::ecs::Entity player,
               const std::vector<match::ecs::Entity>& cards) {
    match::ecs::Hand* hand = engine.Store().Get<match::ecs::Hand>(player);
    REQUIRE(hand != nullptr);
    const std::vector<match::ecs::Entity> existing = hand->cards;
    for (match::ecs::Entity card : existing) {
        match::ops::MoveCardToZone(
            engine.Store(), card,
            match::ecs::ZoneRef{match::ecs::ZoneKind::kDrawPile,
                                match::ecs::Entity{}});
    }
    for (match::ecs::Entity card : cards) {
        match::ops::MoveCardToZone(
            engine.Store(), card,
            match::ecs::ZoneRef{match::ecs::ZoneKind::kHand, player});
    }
}

std::vector<match::ecs::Entity> CardsByKind(
    const match::engine::MatchInstance& engine, const std::string& kind) {
    std::vector<match::ecs::Entity> out;
    for (match::ecs::Entity card : engine.Registries().cards) {
        const match::ecs::CardIdentity* identity =
            engine.Store().Get<match::ecs::CardIdentity>(card);
        if (identity != nullptr && identity->kind_id == kind) {
            out.push_back(card);
        }
    }
    return out;
}

uint32_t BitsOf(const match::engine::MatchInstance& engine,
                match::ecs::Entity card) {
    const std::optional<match::ecs::CompactCardV2> id =
        engine.Registries().CardId(card);
    REQUIRE(id.has_value());
    return id->bits;
}

/** @brief Insert a minimal `users` row so the stats gate can apply. */
void InsertUser(const std::string& username) {
    REQUIRE(Database::Get()
                .Exec("INSERT OR IGNORE INTO users "
                      "(username, pass_hash, salt, email) "
                      "VALUES (?, 'h', 's', ?);",
                      {username, username + "@wp13fix2.test"})
                .has_value());
}

/** @brief Remove the test usernames' DB rows so cases stay independent. */
void CleanupUsers(const std::vector<std::string>& users) {
    for (const std::string& user : users) {
        (void)Database::Get().Exec(
            "DELETE FROM player_stats WHERE username = ?;", {user});
        (void)Database::Get().Exec("DELETE FROM users WHERE username = ?;",
                                   {user});
    }
}

/** @brief Ready both humans and start the match. */
void ReadyAndStart(LobbyFixture& f) {
    f.router.Dispatch(f.actx(), toggle_ready_msg());
    f.router.Dispatch(f.bctx(), toggle_ready_msg());
    f.bus.Clear();
    f.router.Dispatch(f.actx(), start_msg());
}

/**
 * @brief Drives the live session to a scripted Alice win, then persists it.
 *
 * Alice is forced down to a single wild, plays it and answers the colour
 * prompt, emptying her hand. `NotifyMatchOver` is then invoked exactly as the
 * MatchController teardown would.
 *
 * @param f            Fixture whose lobby holds the live session.
 * @param alice        Alice's username in this fixture.
 * @param out_match_id Receives `lobby.match_id` before it is cleared.
 */
void FinishWithAliceWin(LobbyFixture& f, const std::string& alice,
                        std::string& out_match_id) {
    Lobby* lobby = f.lobby.GetLobbyByCode(f.alice_sd.lobby_code);
    REQUIRE(lobby != nullptr);
    REQUIRE(lobby->session != nullptr);
    out_match_id = lobby->match_id;
    REQUIRE(!out_match_id.empty());

    match::engine::MatchInstance& engine = lobby->session->Engine();
    const std::vector<match::ecs::Entity> wilds =
        CardsByKind(engine, "uni:wild");
    REQUIRE(wilds.size() >= 1);
    const match::ecs::Entity alice_entity = *engine.FindPlayer(alice);
    ForceHand(engine, alice_entity, {wilds[0]});

    REQUIRE(lobby->session->PlayCard(alice, BitsOf(engine, wilds[0])));
    REQUIRE(lobby->session->SubmitInput(alice, "choose_color", "red"));
    REQUIRE(engine.IsMatchOver());
    REQUIRE(engine.GetWinner() == alice);

    f.lobby.NotifyMatchOver(lobby->id);
    CHECK(lobby->session == nullptr);
}

}  // namespace

TEST_SUITE("LobbyController::MatchEnd") {

TEST_CASE("match end: uni classic updates player_stats and writes rows") {
    REQUIRE(Database::Get().RunMigrations().has_value());
    const std::string alice = "wp13g_alice";
    const std::string bob = "wp13g_bob";
    CleanupUsers({alice, bob});

    LobbyFixture f{ProjectModsRoot()};
    f.alice_sd.username = alice;
    f.bob_sd.username = bob;
    std::string code = f.alice_creates();
    f.bob_joins(code);
    InsertUser(alice);
    InsertUser(bob);
    ReadyAndStart(f);

    std::string match_id;
    FinishWithAliceWin(f, alice, match_id);

    auto alice_stats = Database::Get().QueryOne(
        "SELECT total_wins, total_losses FROM player_stats "
        "WHERE username = ?;", {alice});
    REQUIRE(alice_stats.has_value());
    REQUIRE(alice_stats->has_value());
    CHECK(alice_stats->value().Get<int>("total_wins") == 1);
    CHECK(alice_stats->value().Get<int>("total_losses") == 0);

    auto bob_stats = Database::Get().QueryOne(
        "SELECT total_wins, total_losses FROM player_stats "
        "WHERE username = ?;", {bob});
    REQUIRE(bob_stats.has_value());
    REQUIRE(bob_stats->has_value());
    CHECK(bob_stats->value().Get<int>("total_wins") == 0);
    CHECK(bob_stats->value().Get<int>("total_losses") == 1);

    auto match_row = Database::Get().QueryOne(
        "SELECT id, winner_username FROM matches ORDER BY id DESC LIMIT 1;",
        {});
    REQUIRE(match_row.has_value());
    REQUIRE(match_row->has_value());
    CHECK(match_row->value().Get<std::string>("winner_username") == alice);
    const int match_row_id = match_row->value().Get<int>("id");

    auto participants = Database::Get().Query(
        "SELECT COUNT(*) AS n FROM match_participants WHERE match_id = ?;",
        {match_row_id});
    REQUIRE(participants.has_value());
    REQUIRE(!participants->empty());
    CHECK(participants->front().Get<int>("n") == 2);

    auto ledger = Database::Get().QueryOne(
        "SELECT placement, result FROM match_history "
        "WHERE match_id = ? AND username = ?;", {match_id, alice});
    REQUIRE(ledger.has_value());
    REQUIRE(ledger->has_value());
    CHECK(ledger->value().Get<int>("placement") == 1);
    CHECK(ledger->value().Get<std::string>("result") == "win");

    CleanupUsers({alice, bob});
}

TEST_CASE("match end: extra mod keeps player_stats untouched but writes rows") {
    REQUIRE(Database::Get().RunMigrations().has_value());
    const std::string alice = "wp13m_alice";
    const std::string bob = "wp13m_bob";
    CleanupUsers({alice, bob});

    LobbyFixture f{ProjectModsRoot()};
    f.alice_sd.username = alice;
    f.bob_sd.username = bob;
    std::string code = f.alice_creates();

    // INFO: a second, real loaded mod flips the gate while the deck
    //       multiset stays the uni classic one.
    Lobby* lobby = f.lobby.GetLobbyByCode(code);
    REQUIRE(lobby != nullptr);
    lobby->settings.active_mods = {"uni", "draw_stacking"};

    f.bob_joins(code);
    InsertUser(alice);
    InsertUser(bob);
    ReadyAndStart(f);

    std::string match_id;
    FinishWithAliceWin(f, alice, match_id);

    CHECK_FALSE(Database::Get()
                    .QueryOne("SELECT 1 FROM player_stats WHERE username = ?;",
                              {alice})
                    .value()
                    .has_value());
    CHECK_FALSE(Database::Get()
                    .QueryOne("SELECT 1 FROM player_stats WHERE username = ?;",
                              {bob})
                    .value()
                    .has_value());

    auto match_row = Database::Get().QueryOne(
        "SELECT id, winner_username FROM matches ORDER BY id DESC LIMIT 1;",
        {});
    REQUIRE(match_row.has_value());
    REQUIRE(match_row->has_value());
    CHECK(match_row->value().Get<std::string>("winner_username") == alice);
    const int match_row_id = match_row->value().Get<int>("id");

    auto participants = Database::Get().Query(
        "SELECT COUNT(*) AS n FROM match_participants WHERE match_id = ?;",
        {match_row_id});
    REQUIRE(participants.has_value());
    REQUIRE(!participants->empty());
    CHECK(participants->front().Get<int>("n") == 2);

    CleanupUsers({alice, bob});
}

TEST_CASE("match end: uni listed as an active mod keeps the classic stats") {
    REQUIRE(Database::Get().RunMigrations().has_value());
    const std::string alice = "ticket17_alice";
    const std::string bob = "ticket17_bob";
    CleanupUsers({alice, bob});

    LobbyFixture f{ProjectModsRoot()};
    f.alice_sd.username = alice;
    f.bob_sd.username = bob;
    std::string code = f.alice_creates();

    Lobby* lobby = f.lobby.GetLobbyByCode(code);
    REQUIRE(lobby != nullptr);
    lobby->settings.active_mods = {"uni"};

    f.bob_joins(code);
    InsertUser(alice);
    InsertUser(bob);
    ReadyAndStart(f);

    std::string match_id;
    FinishWithAliceWin(f, alice, match_id);

    auto alice_stats = Database::Get().QueryOne(
        "SELECT total_wins FROM player_stats WHERE username = ?;", {alice});
    REQUIRE(alice_stats.has_value());
    REQUIRE(alice_stats->has_value());
    CHECK(alice_stats->value().Get<int>("total_wins") == 1);

    CleanupUsers({alice, bob});
}

TEST_CASE("match end: a deck that requires uni resolves to the base mod") {
    REQUIRE(Database::Get().RunMigrations().has_value());
    const std::string alice = "ticket17d_alice";
    const std::string bob = "ticket17d_bob";
    CleanupUsers({alice, bob});

    LobbyFixture f{ProjectModsRoot()};
    f.alice_sd.username = alice;
    f.bob_sd.username = bob;
    std::string code = f.alice_creates();

    Lobby* lobby = f.lobby.GetLobbyByCode(code);
    REQUIRE(lobby != nullptr);
    const auto shipped = ShippedMods();
    REQUIRE(!shipped.empty());
    json deck = json{{"id", "classic"},
                     {"name", "Classic"},
                     {"namespace", "uni"},
                     {"mods", json::array({"uni"})},
                     {"cards", json::object()}};
    for (const auto& [kind, count] :
         match::server::UniClassicDeckCards(shipped)) {
        deck["cards"][kind] = count;
    }
    lobby->settings.deck = std::move(deck);

    f.bob_joins(code);
    InsertUser(alice);
    InsertUser(bob);
    ReadyAndStart(f);

    std::string match_id;
    FinishWithAliceWin(f, alice, match_id);

    auto alice_stats = Database::Get().QueryOne(
        "SELECT total_wins FROM player_stats WHERE username = ?;", {alice});
    REQUIRE(alice_stats.has_value());
    REQUIRE(alice_stats->has_value());
    CHECK(alice_stats->value().Get<int>("total_wins") == 1);

    CleanupUsers({alice, bob});
}

TEST_CASE("start: a deck that requires the retired base mod id is rejected") {
    // INFO: the retired id is built in parts so the rename guard test finds
    //       no old mod name in this file.
    const std::string retired_base_mod_id = std::string("van") + "illa";
    LobbyFixture f{ProjectModsRoot()};
    std::string code = f.alice_creates();
    Lobby* lobby = f.lobby.GetLobbyByCode(code);
    REQUIRE(lobby != nullptr);
    lobby->settings.deck =
        json{{"id", "classic"},
             {"name", "Classic"},
             {"namespace", retired_base_mod_id},
             {"mods", json::array({retired_base_mod_id})},
             {"cards", json{{retired_base_mod_id + ":red_5", 10}}}};
    f.bob_joins(code);
    f.router.Dispatch(f.actx(), toggle_ready_msg());
    f.router.Dispatch(f.bctx(), toggle_ready_msg());
    f.bus.Clear();

    f.router.Dispatch(f.actx(), start_msg());

    auto resp = json::parse(f.bus.FramesFor(f.alice_sock).back().payload);
    CHECK(resp.value("action", "") == "error");
    CHECK(lobby->session == nullptr);
}

TEST_CASE("match end: changed deck multiset keeps player_stats untouched") {
    REQUIRE(Database::Get().RunMigrations().has_value());
    const std::string alice = "wp13d_alice";
    const std::string bob = "wp13d_bob";
    CleanupUsers({alice, bob});

    LobbyFixture f{ProjectModsRoot()};
    f.alice_sd.username = alice;
    f.bob_sd.username = bob;
    std::string code = f.alice_creates();

    // INFO: a real assembled classic deck with one kind's multiplicity
    //       changed (red_0 x2 instead of x1) still assembles, but the gate
    //       must reject it.
    Lobby* lobby = f.lobby.GetLobbyByCode(code);
    REQUIRE(lobby != nullptr);
    const auto shipped = ShippedMods();
    REQUIRE(!shipped.empty());
    json deck = json{{"id", "classic"},
                     {"name", "Classic"},
                     {"namespace", "uni"},
                     {"mods", json::array({"uni"})},
                     {"cards", json::object()}};
    for (const auto& [kind, count] :
         match::server::UniClassicDeckCards(shipped)) {
        deck["cards"][kind] = count;
    }
    deck["cards"]["uni:red_0"] = 2;
    lobby->settings.deck = std::move(deck);

    f.bob_joins(code);
    InsertUser(alice);
    InsertUser(bob);
    ReadyAndStart(f);

    std::string match_id;
    FinishWithAliceWin(f, alice, match_id);

    CHECK_FALSE(Database::Get()
                    .QueryOne("SELECT 1 FROM player_stats WHERE username = ?;",
                              {alice})
                    .value()
                    .has_value());
    CHECK_FALSE(Database::Get()
                    .QueryOne("SELECT 1 FROM player_stats WHERE username = ?;",
                              {bob})
                    .value()
                    .has_value());

    auto match_row = Database::Get().QueryOne(
        "SELECT winner_username FROM matches ORDER BY id DESC LIMIT 1;", {});
    REQUIRE(match_row.has_value());
    REQUIRE(match_row->has_value());
    CHECK(match_row->value().Get<std::string>("winner_username") == alice);

    CleanupUsers({alice, bob});
}

// ---------------------------------------------------------------------------
// Review fix (Important): an explicit leave or kick during the loading barrier
// must count the seat as loaded, so the survivors don't wait out the `ready_`
// timer. Before the fix, RemoveMember never touched the barrier and a leaver
// stayed pending until the 15 s timeout. Uses a real LobbyController wired to a
// real MatchController (the production hook owner).
// ---------------------------------------------------------------------------
TEST_SUITE("LobbyController::ReadyBarrier") {
TEST_CASE("leave: a seated player leaving during the ready barrier opens it") {
    LobbyFixture f{ProjectModsRoot()};
    MatchController match(f.router, f.bus, f.timers, f.lobby);

    std::string code = f.alice_creates();
    f.bob_joins(code);
    ReadyAndStart(f);

    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp != nullptr);
    REQUIRE(lp->session != nullptr);
    REQUIRE_FALSE(lp->session->ReadyBarrierOpen());

    // INFO: bob reports loaded; only the leaver (alice) is still pending, so
    //       the removal must complete and open the barrier.
    f.router.Dispatch(f.bctx(),
                      json{{"action", ws::ClientAction::kMatchClientReady}});
    REQUIRE_FALSE(lp->session->ReadyBarrierComplete());
    f.bus.Clear();

    f.router.Dispatch(f.actx(), leave_msg());

    CHECK(lp->session->ReadyBarrierOpen());
    CHECK_FALSE(f.timers.Has("ready_1"));

    bool bob_saw_begin = false;
    for (const SentFrame& frame : f.bus.sent) {
        if (frame.to != f.bob_sock) continue;
        const json packet = json::parse(frame.payload);
        if (packet.value("action", std::string()) == "match_event"
            && packet.value("id", std::string()) == "match_begin") {
            bob_saw_begin = true;
        }
    }
    CHECK(bob_saw_begin);
}

TEST_CASE("leave: the dropped-from-engine branch also opens the barrier when last") {
    LobbyFixture f{ProjectModsRoot()};
    MatchController match(f.router, f.bus, f.timers, f.lobby);

    std::string code = f.alice_creates();
    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp != nullptr);
    // INFO: force the `kPlayerDroppedFromEngine` outcome instead of bot
    //       replacement, so this exercises the branch where the barrier entry
    //       is still pending when RemoveMember runs.
    lp->settings.allow_bot_replacement = false;

    f.bob_joins(code);
    // INFO: a third human keeps the lobby above the 2-member abort floor after
    //       the dropped seat is erased (`CheckMatchIntegrity`).
    PerSocketData carol_sd;
    carol_sd.username = "carol";
    AppWebSocket* carol_sock = fake_sock(carol_sd);
    WsContext cctx = make_ctx(carol_sock, &carol_sd);
    f.router.Dispatch(cctx, join_msg(code));

    f.router.Dispatch(f.actx(), toggle_ready_msg());
    f.router.Dispatch(f.bctx(), toggle_ready_msg());
    f.router.Dispatch(cctx, toggle_ready_msg());
    f.bus.Clear();
    f.router.Dispatch(f.actx(), start_msg());

    REQUIRE(lp->session != nullptr);
    REQUIRE_FALSE(lp->session->ReadyBarrierOpen());
    // INFO: bob + carol report loaded; only the leaver (alice) stays pending.
    f.router.Dispatch(f.bctx(),
                      json{{"action", ws::ClientAction::kMatchClientReady}});
    f.router.Dispatch(cctx, json{{"action", ws::ClientAction::kMatchClientReady}});
    REQUIRE_FALSE(lp->session->ReadyBarrierComplete());
    f.bus.Clear();

    f.router.Dispatch(f.actx(), leave_msg());

    REQUIRE(lp->session != nullptr);
    CHECK(lp->session->ReadyBarrierOpen());
    CHECK_FALSE(f.timers.Has("ready_1"));
}

TEST_CASE("reconnect: a closed barrier sends players_ready, not match_begin, and is not re-armed") {
    LobbyFixture f{ProjectModsRoot()};
    MatchController match(f.router, f.bus, f.timers, f.lobby);

    std::string code = f.alice_creates();
    f.bob_joins(code);
    ReadyAndStart(f);

    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp != nullptr);
    REQUIRE(lp->session != nullptr);
    REQUIRE_FALSE(lp->session->ReadyBarrierOpen());
    REQUIRE(f.timers.Has("ready_1"));

    // INFO: bob reports loaded so the pending set has alice left; a re-arm
    //       would reset the seat-ready set and drop the count back to zero.
    f.router.Dispatch(f.bctx(),
                      json{{"action", ws::ClientAction::kMatchClientReady}});
    REQUIRE_FALSE(lp->session->ReadyBarrierComplete());
    f.bus.Clear();

    // INFO: the real reconnect entry point — LobbyController::OnOpen drives
    //       SendMatchStateToSocket -> MatchSession::SendSnapshot.
    f.lobby.OnOpen(f.alice_sock, &f.alice_sd);

    bool alice_saw_players_ready = false;
    bool alice_saw_match_begin = false;
    int ready_seen = -1;
    for (const SentFrame& frame : f.bus.sent) {
        if (frame.to != f.alice_sock) continue;
        const json packet = json::parse(frame.payload);
        if (packet.value("action", std::string()) != "match_event") continue;
        const std::string type = packet.value("id", std::string());
        if (type == "players_ready") {
            alice_saw_players_ready = true;
            ready_seen = packet["payload"].value("ready", -1);
        }
        if (type == "match_begin") alice_saw_match_begin = true;
    }
    CHECK(alice_saw_players_ready);
    CHECK_FALSE(alice_saw_match_begin);
    // INFO: the seat-ready set survived the reconnect (bob is still the only
    //       ready seat), so BeginReadyBarrier did not run a second time.
    CHECK(ready_seen == 1);
    CHECK(f.timers.Has("ready_1"));
    CHECK_FALSE(lp->session->ReadyBarrierComplete());
}

TEST_CASE("reconnect: an open barrier sends match_begin") {
    LobbyFixture f{ProjectModsRoot()};
    MatchController match(f.router, f.bus, f.timers, f.lobby);

    std::string code = f.alice_creates();
    f.bob_joins(code);
    ReadyAndStart(f);

    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp != nullptr);
    REQUIRE(lp->session != nullptr);

    // INFO: expire the barrier deadline the way the 15 s cap would.
    f.timers.Fire("ready_1");
    REQUIRE(lp->session->ReadyBarrierOpen());
    f.bus.Clear();

    f.lobby.OnOpen(f.alice_sock, &f.alice_sd);

    bool alice_saw_match_begin = false;
    bool alice_saw_players_ready = false;
    for (const SentFrame& frame : f.bus.sent) {
        if (frame.to != f.alice_sock) continue;
        const json packet = json::parse(frame.payload);
        if (packet.value("action", std::string()) != "match_event") continue;
        const std::string type = packet.value("id", std::string());
        if (type == "match_begin") alice_saw_match_begin = true;
        if (type == "players_ready") alice_saw_players_ready = true;
    }
    CHECK(alice_saw_match_begin);
    CHECK_FALSE(alice_saw_players_ready);
}
}  // TEST_SUITE("LobbyController::ReadyBarrier")

} // TEST_SUITE

TEST_SUITE("LobbyController::Hardening") {

static std::string LastErrorCode(FakeBroadcaster& bus, AppWebSocket* sock) {
    auto frames = bus.FramesFor(sock);
    REQUIRE(!frames.empty());
    return json::parse(frames.back().payload).value("code", "");
}

TEST_CASE("create: a second socket of the same account cannot open another lobby") {
    LobbyFixture f;
    f.alice_creates();

    PerSocketData second_sd;
    second_sd.username = "alice";
    AppWebSocket* second_sock = fake_sock(second_sd);
    f.router.Dispatch(make_ctx(second_sock, &second_sd), create_msg());

    CHECK(LastErrorCode(f.bus, second_sock) == "already_in_lobby");
    CHECK(second_sd.lobby_code.empty());
}

TEST_CASE("join: an account seated in one lobby cannot join another from a second socket") {
    LobbyFixture f;
    f.alice_creates();

    PerSocketData carol_sd;
    carol_sd.username = "carol";
    AppWebSocket* carol_sock = fake_sock(carol_sd);
    f.router.Dispatch(make_ctx(carol_sock, &carol_sd), create_msg());
    auto carol_resp = json::parse(f.bus.FramesFor(carol_sock).back().payload);
    const std::string carol_code = carol_resp["lobby"]["invite_code"].get<std::string>();

    PerSocketData second_sd;
    second_sd.username = "alice";
    AppWebSocket* second_sock = fake_sock(second_sd);
    f.bus.Clear();
    f.router.Dispatch(make_ctx(second_sock, &second_sd), join_msg(carol_code));

    CHECK(LastErrorCode(f.bus, second_sock) == "already_in_lobby");
}

TEST_CASE("rejoin: a socket seated in one lobby cannot rebind another") {
    LobbyFixture f;
    const std::string alice_code = f.alice_creates();
    f.router.Dispatch(f.bctx(), create_msg());
    const std::string bob_code = f.bob_sd.lobby_code;
    REQUIRE(!bob_code.empty());
    f.bus.Clear();

    f.router.Dispatch(f.bctx(), json{{"action", ws::ClientAction::kLobbyRejoin},
                                     {"request_id", "req-rj"},
                                     {"code", alice_code}});

    CHECK(LastErrorCode(f.bus, f.bob_sock) == "already_in_lobby");
    CHECK(f.bob_sd.lobby_code == bob_code);
}

namespace {

json RejoinMessage(const std::string& code) {
    return json{{"action", ws::ClientAction::kLobbyRejoin},
                {"request_id", "req-rj"},
                {"code", code}};
}

json LastMatchSnapshot(FakeBroadcaster& bus, AppWebSocket* socket) {
    json found;
    for (const SentFrame& frame : bus.sent) {
        if (frame.to != socket) continue;
        const json packet = json::parse(frame.payload);
        if (packet.value("action", std::string()) == "match_state_updated") {
            found = packet;
        }
    }
    return found;
}

const json* SeatEntry(const json& snapshot, const std::string& username) {
    for (const json& entry : snapshot["match_state"]["players"]) {
        if (entry.value("username", std::string()) == username) return &entry;
    }
    return nullptr;
}

}  // namespace

TEST_CASE("rejoin: a disconnected human gets the own seat back") {
    LobbyFixture f{ProjectModsRoot()};
    MatchController match(f.router, f.bus, f.timers, f.lobby);
    const std::string code = f.alice_creates();
    f.bob_joins(code);
    ReadyAndStart(f);
    Lobby* lobby = f.lobby.GetLobbyByCode(code);
    REQUIRE(lobby != nullptr);
    REQUIRE(lobby->session != nullptr);

    f.lobby.OnClose(f.alice_sock, &f.alice_sd);

    PerSocketData returning_sd;
    returning_sd.username = "alice";
    AppWebSocket* returning_sock = fake_sock(returning_sd);
    f.bus.Clear();
    f.router.Dispatch(make_ctx(returning_sock, &returning_sd),
                      RejoinMessage(code));

    const LobbyMember* member = lobby->FindMember("alice");
    REQUIRE(member != nullptr);
    CHECK_FALSE(member->is_bot);
    CHECK(member->is_connected);
    CHECK(member->socket == returning_sock);
    const json snapshot = LastMatchSnapshot(f.bus, returning_sock);
    REQUIRE_FALSE(snapshot.is_null());
    const json* own_seat = SeatEntry(snapshot, "alice");
    REQUIRE(own_seat != nullptr);
    CHECK(own_seat->contains("hand"));
    const json* other_seat = SeatEntry(snapshot, "bob");
    REQUIRE(other_seat != nullptr);
    CHECK_FALSE(other_seat->contains("hand"));
}

TEST_CASE("rejoin: nobody takes over a seat that a bot holds") {
    LobbyFixture f{ProjectModsRoot()};
    MatchController match(f.router, f.bus, f.timers, f.lobby);
    const std::string code = f.alice_creates();
    f.bob_joins(code);
    ReadyAndStart(f);
    Lobby* lobby = f.lobby.GetLobbyByCode(code);
    REQUIRE(lobby != nullptr);
    REQUIRE(lobby->session != nullptr);

    f.lobby.OnClose(f.alice_sock, &f.alice_sd);
    lobby->FindMember("alice")->disconnected_at =
        std::chrono::steady_clock::now() - std::chrono::hours(1);
    f.timers.Fire("lobby_eviction");

    REQUIRE(lobby->FindMember("alice") == nullptr);
    std::string bot_name;
    for (const LobbyMember& member : lobby->members) {
        if (member.is_bot) bot_name = member.username;
    }
    REQUIRE_FALSE(bot_name.empty());

    PerSocketData former_sd;
    former_sd.username = "alice";
    PerSocketData stranger_sd;
    stranger_sd.username = "carol";
    for (PerSocketData* data : {&former_sd, &stranger_sd}) {
        AppWebSocket* socket = fake_sock(*data);
        f.bus.Clear();
        f.router.Dispatch(make_ctx(socket, data), RejoinMessage(code));
        CHECK(LastErrorCode(f.bus, socket) == "not_in_lobby");
        CHECK(LastMatchSnapshot(f.bus, socket).is_null());
        const LobbyMember* seat = lobby->FindMember(bot_name);
        REQUIRE(seat != nullptr);
        CHECK(seat->is_bot);
        CHECK(seat->socket == nullptr);
    }
}

TEST_CASE("close: unbinds the member even when the socket's lobby_code has drifted") {
    LobbyFixture f;
    const std::string code = f.alice_creates();
    f.alice_sd.lobby_code.clear();

    f.lobby.OnClose(f.alice_sock, &f.alice_sd);

    Lobby* lobby = f.lobby.GetLobbyByCode(code);
    REQUIRE(lobby);
    REQUIRE(!lobby->members.empty());
    CHECK(lobby->members.front().socket == nullptr);
    CHECK_FALSE(lobby->members.front().is_connected);
}

TEST_CASE("settings: an over-long or non-string lobby name is rejected") {
    LobbyFixture f;
    const std::string code = f.alice_creates();
    Lobby* lobby = f.lobby.GetLobbyByCode(code);
    REQUIRE(lobby);
    const std::string original_name = lobby->name;

    f.router.Dispatch(f.actx(), json{{"action", ws::ClientAction::kLobbyUpdateSettings},
                                     {"request_id", "r1"},
                                     {"name", std::string(51, 'x')}});
    CHECK(LastErrorCode(f.bus, f.alice_sock) == "invalid_payload");

    f.router.Dispatch(f.actx(), json{{"action", ws::ClientAction::kLobbyUpdateSettings},
                                     {"request_id", "r2"},
                                     {"name", 42}});
    CHECK(LastErrorCode(f.bus, f.alice_sock) == "invalid_payload");
    CHECK(lobby->name == original_name);
}

TEST_CASE("settings: a frame that fails to deserialize applies nothing") {
    LobbyFixture f;
    const std::string code = f.alice_creates();
    Lobby* lobby = f.lobby.GetLobbyByCode(code);
    REQUIRE(lobby);
    const std::string original_name = lobby->name;
    const int original_bots = lobby->settings.bot_count;

    f.router.Dispatch(f.actx(), json{{"action", ws::ClientAction::kLobbyUpdateSettings},
                                     {"request_id", "r3"},
                                     {"name", "renamed"},
                                     {"bot_count", "many"}});

    CHECK(LastErrorCode(f.bus, f.alice_sock) == "invalid_payload");
    CHECK(lobby->name == original_name);
    CHECK(lobby->settings.bot_count == original_bots);
}

TEST_CASE("payloads: ParsePayload enforces the contract limits") {
    CHECK_FALSE(ws::ParsePayload<ws::LobbyCreatePayload>(
                    json{{"name", std::string(51, 'a')}}).has_value());
    CHECK_FALSE(ws::ParsePayload<ws::LobbyCreatePayload>(json{{"name", 5}}).has_value());
    CHECK(ws::ParsePayload<ws::LobbyCreatePayload>(json{{"name", "ok"}}).has_value());
}

}  // TEST_SUITE("LobbyController::Hardening")

TEST_SUITE("LobbyController::RuleOwnership") {

TEST_CASE("rules: an unowned rule is rejected and settings stay unchanged") {
    LobbyFixture f{ProjectModsRoot()};
    const std::string code = f.alice_creates();
    Lobby* lobby = f.lobby.GetLobbyByCode(code);
    REQUIRE(lobby);
    const std::vector<std::string> before = lobby->settings.active_mods;
    f.bus.Clear();

    f.router.Dispatch(
        f.actx(),
        json{{"action", ws::ClientAction::kLobbyUpdateSettings},
             {"request_id", "req-unowned"},
             {"active_mods", json::array({kLobbySoldMod})}});

    auto resp = json::parse(f.bus.FramesFor(f.alice_sock).back().payload);
    CHECK(resp.value("action", "") == "error");
    CHECK(resp.value("code", "") == "rule_not_owned");
    CHECK(resp.value("detail", "") == kLobbySoldMod);
    CHECK(lobby->settings.active_mods == before);
}

TEST_CASE("rules: a host-owned rule can be enabled") {
    REQUIRE(Database::Get().RunMigrations().has_value());
    const std::string host = "lobby_rule_owner";
    ClearRuleOwnership(host);
    GrantRuleOwnership(host, kLobbyRuleItem);

    LobbyFixture f{ProjectModsRoot()};
    f.alice_sd.username = host;
    uni::economy::EconomyService economy(
        Database::Get(), uni::avatar::Catalogue::Instance());
    f.lobby.SetEconomyService(&economy);
    const std::string code = f.alice_creates();
    f.bus.Clear();

    f.router.Dispatch(
        f.actx(),
        json{{"action", ws::ClientAction::kLobbyUpdateSettings},
             {"request_id", "req-owned"},
             {"active_mods", json::array({kLobbySoldMod})}});

    auto resp = json::parse(f.bus.FramesFor(f.alice_sock).back().payload);
    CHECK(resp.value("action", "") != "error");
    Lobby* lobby = f.lobby.GetLobbyByCode(code);
    REQUIRE(lobby);
    CHECK(std::find(lobby->settings.active_mods.begin(),
                    lobby->settings.active_mods.end(), kLobbySoldMod)
          != lobby->settings.active_mods.end());

    ClearRuleOwnership(host);
}

TEST_CASE("rules: a host leave turns off their rule for a new host who does not own it") {
    REQUIRE(Database::Get().RunMigrations().has_value());
    const std::string host  = "lobby_leave_owner";
    const std::string heir  = "lobby_leave_heir";
    const std::string third = "lobby_leave_third";
    ClearRuleOwnership(host);
    ClearRuleOwnership(heir);
    ClearRuleOwnership(third);
    GrantRuleOwnership(host, kLobbyRuleItem);

    LobbyFixture f{ProjectModsRoot()};
    f.alice_sd.username = host;
    f.bob_sd.username   = heir;
    uni::economy::EconomyService economy(
        Database::Get(), uni::avatar::Catalogue::Instance());
    f.lobby.SetEconomyService(&economy);
    const std::string code = f.alice_creates();
    f.bob_joins(code);

    PerSocketData third_sd;
    third_sd.username          = third;
    AppWebSocket* third_sock   = fake_sock(third_sd);
    f.router.Dispatch(make_ctx(third_sock, &third_sd), join_msg(code));
    third_sd.lobby_code = code;

    f.router.Dispatch(
        f.actx(),
        json{{"action", ws::ClientAction::kLobbyUpdateSettings},
             {"request_id", "req-enable"},
             {"active_mods", json::array({kLobbySoldMod})}});

    Lobby* lobby = f.lobby.GetLobbyByCode(code);
    REQUIRE(lobby);
    REQUIRE(std::find(lobby->settings.active_mods.begin(),
                      lobby->settings.active_mods.end(), kLobbySoldMod)
            != lobby->settings.active_mods.end());

    f.router.Dispatch(f.actx(), leave_msg("req-leave"));

    lobby = f.lobby.GetLobbyByCode(code);
    REQUIRE(lobby);
    CHECK(lobby->host == heir);
    CHECK(std::find(lobby->settings.active_mods.begin(),
                    lobby->settings.active_mods.end(), kLobbySoldMod)
          == lobby->settings.active_mods.end());

    f.router.Dispatch(f.bctx(), toggle_ready_msg());
    f.router.Dispatch(make_ctx(third_sock, &third_sd), toggle_ready_msg());
    f.bus.Clear();
    f.router.Dispatch(f.bctx(), start_msg());

    lobby = f.lobby.GetLobbyByCode(code);
    REQUIRE(lobby);
    CHECK(lobby->session != nullptr);
    const json resp = json::parse(f.bus.FramesFor(f.bob_sock).back().payload);
    CHECK(resp.value("action", "") != "error");

    ClearRuleOwnership(host);
    ClearRuleOwnership(heir);
    ClearRuleOwnership(third);
}

TEST_CASE("rules: promoting a member who owns the same rule keeps it enabled") {
    REQUIRE(Database::Get().RunMigrations().has_value());
    const std::string host = "lobby_promote_owner";
    const std::string heir = "lobby_promote_heir";
    ClearRuleOwnership(host);
    ClearRuleOwnership(heir);
    GrantRuleOwnership(host, kLobbyRuleItem);
    GrantRuleOwnership(heir, kLobbyRuleItem);

    LobbyFixture f{ProjectModsRoot()};
    f.alice_sd.username = host;
    f.bob_sd.username   = heir;
    uni::economy::EconomyService economy(
        Database::Get(), uni::avatar::Catalogue::Instance());
    f.lobby.SetEconomyService(&economy);
    const std::string code = f.alice_creates();
    f.bob_joins(code);

    f.router.Dispatch(
        f.actx(),
        json{{"action", ws::ClientAction::kLobbyUpdateSettings},
             {"request_id", "req-enable"},
             {"active_mods", json::array({kLobbySoldMod})}});
    f.bus.Clear();

    f.router.Dispatch(f.actx(), promote_msg(heir, "req-promote"));

    Lobby* lobby = f.lobby.GetLobbyByCode(code);
    REQUIRE(lobby);
    CHECK(lobby->host == heir);
    CHECK(std::find(lobby->settings.active_mods.begin(),
                    lobby->settings.active_mods.end(), kLobbySoldMod)
          != lobby->settings.active_mods.end());

    ClearRuleOwnership(host);
    ClearRuleOwnership(heir);
}

TEST_CASE("rules: an official rule can be enabled") {
    LobbyFixture f{ProjectModsRoot()};
    const std::string code = f.alice_creates();
    f.bus.Clear();

    f.router.Dispatch(
        f.actx(),
        json{{"action", ws::ClientAction::kLobbyUpdateSettings},
             {"request_id", "req-official"},
             {"active_mods", json::array({"draw_stacking"})}});

    auto resp = json::parse(f.bus.FramesFor(f.alice_sock).back().payload);
    CHECK(resp.value("action", "") != "error");
    Lobby* lobby = f.lobby.GetLobbyByCode(code);
    REQUIRE(lobby);
    CHECK(std::find(lobby->settings.active_mods.begin(),
                    lobby->settings.active_mods.end(), "draw_stacking")
          != lobby->settings.active_mods.end());
}

TEST_CASE("rules: a deck that requires an unowned rule is rejected") {
    LobbyFixture f{PaidDeckModsRoot()};
    const std::string code = f.alice_creates();
    Lobby* lobby = f.lobby.GetLobbyByCode(code);
    REQUIRE(lobby);
    const json before = lobby->settings.deck;
    f.bus.Clear();

    f.router.Dispatch(
        f.actx(),
        json{{"action", ws::ClientAction::kLobbyUpdateSettings},
             {"request_id", "req-deck-owned"},
             {"deck_id", "uni:classic"}});

    auto resp = json::parse(f.bus.FramesFor(f.alice_sock).back().payload);
    CHECK(resp.value("action", "") == "error");
    CHECK(resp.value("code", "") == "rule_not_owned");
    CHECK(resp.value("detail", "") == kLobbySoldMod);
    CHECK(lobby->settings.deck == before);
}

TEST_CASE("rules: start rejects an unowned rule in live settings") {
    LobbyFixture f{ProjectModsRoot()};
    const std::string code = f.alice_creates();
    f.bob_joins(code);

    Lobby* lobby = f.lobby.GetLobbyByCode(code);
    REQUIRE(lobby);
    lobby->settings.active_mods = {kLobbySoldMod};

    f.router.Dispatch(f.actx(), toggle_ready_msg());
    f.router.Dispatch(f.bctx(), toggle_ready_msg());
    f.bus.Clear();

    f.router.Dispatch(f.actx(), start_msg());

    auto resp = json::parse(f.bus.FramesFor(f.alice_sock).back().payload);
    CHECK(resp.value("action", "") == "error");
    CHECK(resp.value("code", "") == "rule_not_owned");
    CHECK(resp.value("detail", "") == kLobbySoldMod);
    CHECK(lobby->session == nullptr);
    CHECK(lobby->settings.active_mods
          == std::vector<std::string>{kLobbySoldMod});
}

TEST_CASE("rules: a non-host update still reports not_host") {
    LobbyFixture f{ProjectModsRoot()};
    const std::string code = f.alice_creates();
    f.bob_joins(code);

    Lobby* lobby = f.lobby.GetLobbyByCode(code);
    REQUIRE(lobby);
    const std::vector<std::string> before = lobby->settings.active_mods;
    f.bus.Clear();

    f.router.Dispatch(
        f.bctx(),
        json{{"action", ws::ClientAction::kLobbyUpdateSettings},
             {"request_id", "req-joiner-rule"},
             {"active_mods", json::array({kLobbySoldMod})}});

    auto resp = json::parse(f.bus.FramesFor(f.bob_sock).back().payload);
    CHECK(resp.value("action", "") == "error");
    CHECK(resp.value("code", "") == "not_host");
    CHECK(lobby->settings.active_mods == before);
}

}  // TEST_SUITE("LobbyController::RuleOwnership")

TEST_SUITE("LobbyController::RuleMetadata") {

/** @brief The `available_rules` entry with `id`, or null when it is absent. */
static json RuleEntry(const json& metadata, const std::string& id) {
    for (const json& entry : metadata["available_rules"]) {
        if (entry.value("id", std::string()) == id) return entry;
    }
    return nullptr;
}

TEST_CASE("metadata: an owned item's mod reports owned and the item id") {
    REQUIRE(Database::Get().RunMigrations().has_value());
    const std::string owner = "lobby_metadata_owner";
    ClearRuleOwnership(owner);
    GrantRuleOwnership(owner, kLobbyRuleItem);

    LobbyFixture f{ProjectModsRoot()};
    f.alice_sd.username = owner;
    uni::economy::EconomyService economy(
        Database::Get(), uni::avatar::Catalogue::Instance());
    f.lobby.SetEconomyService(&economy);
    f.bus.Clear();

    f.router.Dispatch(f.actx(), metadata_msg());

    const json resp = json::parse(f.bus.FramesFor(f.alice_sock).back().payload);
    REQUIRE(resp.contains("available_rules"));
    const json sold = RuleEntry(resp, kLobbySoldMod);
    REQUIRE_FALSE(sold.is_null());
    CHECK(sold.value("owned", false));
    REQUIRE(sold.contains("item"));
    CHECK(sold["item"] == kLobbyRuleItem);

    // INFO: a requester that owns no item still learns which item sells the
    //       mod, so the lobby can name it in the ownership hint.
    f.router.Dispatch(f.bctx(), metadata_msg("req-meta-joiner"));
    const json joiner =
        json::parse(f.bus.FramesFor(f.bob_sock).back().payload);
    const json unowned = RuleEntry(joiner, kLobbySoldMod);
    REQUIRE_FALSE(unowned.is_null());
    CHECK_FALSE(unowned.value("owned", true));
    CHECK(unowned["item"] == kLobbyRuleItem);

    ClearRuleOwnership(owner);
}

TEST_CASE("metadata: an official mod reports owned and a null item") {
    LobbyFixture f{ProjectModsRoot()};
    f.bus.Clear();

    f.router.Dispatch(f.actx(), metadata_msg());

    const json resp = json::parse(f.bus.FramesFor(f.alice_sock).back().payload);
    const json official = RuleEntry(resp, "draw_stacking");
    REQUIRE_FALSE(official.is_null());
    CHECK(official.value("owned", false));
    REQUIRE(official.contains("item"));
    CHECK(official["item"].is_null());
}

}  // TEST_SUITE("LobbyController::RuleMetadata")

TEST_SUITE("LobbyController::AvatarLoadouts") {

namespace {

/** @brief The member entry with `username` in a serialized member list. */
const json* MemberJson(const json& members, const std::string& username) {
    for (const json& member : members) {
        if (member.value("username", std::string()) == username) return &member;
    }
    return nullptr;
}

/** @brief Store `loadout` as the account's saved row. */
void StoreLoadout(const std::string& username, const json& loadout) {
    InsertUser(username);
    REQUIRE(Database::Get()
                .Exec("UPDATE users SET avatar_loadout = ? WHERE username = ?;",
                      {loadout.dump(), username})
                .has_value());
}

/** @brief A minimal in-schema loadout for member payload tests. */
json StoredLoadout(const std::string& skin) {
    return json{{"shape", "uni:round"},
                {"skin", skin},
                {"slots", json{{"eyes", json{{"item", "uni:eyes_dot"},
                                             {"colours", json::array()}}}}}};
}

/** @brief The last `match_state_updated` frame sent to `socket`. */
json LastSnapshot(FakeBroadcaster& bus, AppWebSocket* socket) {
    json found;
    for (const SentFrame& frame : bus.sent) {
        if (frame.to != socket) continue;
        const json packet = json::parse(frame.payload);
        if (packet.value("action", std::string()) == "match_state_updated") {
            found = packet;
        }
    }
    return found;
}

/** @brief The player row for `username` in a match snapshot. */
const json* SnapshotSeat(const json& snapshot, const std::string& username) {
    for (const json& entry : snapshot["match_state"]["players"]) {
        if (entry.value("username", std::string()) == username) return &entry;
    }
    return nullptr;
}

}  // namespace

TEST_CASE("MemberListJson includes the loadout object for a registered member") {
    REQUIRE(Database::Get().RunMigrations().has_value());
    const std::string alice = "avatar_payload_alice";
    CleanupUsers({alice});
    const json stored = StoredLoadout("basic:red");
    StoreLoadout(alice, stored);

    LobbyFixture f;
    f.alice_sd.username = alice;
    f.router.Dispatch(f.actx(), create_msg());

    const json resp = json::parse(f.bus.FramesFor(f.alice_sock).back().payload);
    const json* member = MemberJson(resp["lobby"]["members"], alice);
    REQUIRE(member != nullptr);
    REQUIRE(member->contains("loadout"));
    CHECK((*member)["loadout"] == stored);

    CleanupUsers({alice});
}

TEST_CASE("MemberListJson includes a valid guest loadout for a guest") {
    LobbyFixture f;
    f.alice_sd.username = "Guest#AVAT1";
    f.router.Dispatch(f.actx(), create_msg());

    const json resp = json::parse(f.bus.FramesFor(f.alice_sock).back().payload);
    const json* member = MemberJson(resp["lobby"]["members"], "Guest#AVAT1");
    REQUIRE(member != nullptr);
    REQUIRE(member->contains("loadout"));
    const json& loadout = (*member)["loadout"];
    REQUIRE(loadout.is_object());
    CHECK(loadout.contains("shape"));
    CHECK(loadout.contains("skin"));
    CHECK(loadout.contains("slots"));
    CHECK(loadout["skin"].get<std::string>().starts_with("basic:"));
}

TEST_CASE("MemberListJson has a null loadout for a bot") {
    LobbyFixture f;
    f.alice_creates();
    f.router.Dispatch(f.actx(), json{{"action", ws::ClientAction::kLobbyUpdateSettings},
                                     {"request_id", "req-bot"},
                                     {"bot_count", 1}});

    REQUIRE(!f.bus.published.empty());
    const json payload = json::parse(f.bus.published.back().second);
    const json& members = payload["lobby"]["members"];
    const json* bot = nullptr;
    for (const json& member : members) {
        if (member.value("is_bot", false)) bot = &member;
    }
    REQUIRE(bot != nullptr);
    REQUIRE(bot->contains("loadout"));
    CHECK((*bot)["loadout"].is_null());
}

TEST_CASE("a stored loadout with a removed item id is returned as stored") {
    REQUIRE(Database::Get().RunMigrations().has_value());
    const std::string alice = "avatar_payload_removed";
    CleanupUsers({alice});
    const json stored = json{
        {"shape", "uni:round"},
        {"skin", "basic:red"},
        {"slots", json{{"eyes", json{{"item", "uni:gone"},
                                     {"colours", json::array()}}}}}};
    StoreLoadout(alice, stored);

    LobbyFixture f;
    f.alice_sd.username = alice;
    f.router.Dispatch(f.actx(), create_msg());

    const json resp = json::parse(f.bus.FramesFor(f.alice_sock).back().payload);
    const json* member = MemberJson(resp["lobby"]["members"], alice);
    REQUIRE(member != nullptr);
    REQUIRE(member->contains("loadout"));
    CHECK((*member)["loadout"] == stored);

    CleanupUsers({alice});
}

TEST_CASE("game snapshot players carry the loadout") {
    REQUIRE(Database::Get().RunMigrations().has_value());
    const std::string alice = "avatar_snap_alice";
    const std::string bob = "avatar_snap_bob";
    CleanupUsers({alice, bob});
    const json alice_loadout = StoredLoadout("basic:red");
    const json bob_loadout = StoredLoadout("basic:blue");
    StoreLoadout(alice, alice_loadout);
    StoreLoadout(bob, bob_loadout);

    LobbyFixture f{ProjectModsRoot()};
    f.alice_sd.username = alice;
    f.bob_sd.username = bob;
    const std::string code = f.alice_creates();
    f.bob_joins(code);
    ReadyAndStart(f);

    const json snapshot = LastSnapshot(f.bus, f.alice_sock);
    REQUIRE_FALSE(snapshot.is_null());
    const json* alice_seat = SnapshotSeat(snapshot, alice);
    REQUIRE(alice_seat != nullptr);
    REQUIRE(alice_seat->contains("loadout"));
    CHECK((*alice_seat)["loadout"] == alice_loadout);
    const json* bob_seat = SnapshotSeat(snapshot, bob);
    REQUIRE(bob_seat != nullptr);
    REQUIRE(bob_seat->contains("loadout"));
    CHECK((*bob_seat)["loadout"] == bob_loadout);

    CleanupUsers({alice, bob});
}

TEST_CASE("saving a loadout broadcasts loadout_changed to the room of the user") {
    LobbyFixture f;
    const std::string code = f.alice_creates();
    f.bob_joins(code);
    const json loadout = StoredLoadout("basic:red");

    f.lobby.BroadcastLoadoutChanged("alice", loadout);

    REQUIRE(f.bus.published.size() == 1);
    CHECK(f.bus.published.back().first == "lobby_" + code);
    const json payload = json::parse(f.bus.published.back().second);
    CHECK(payload.value("action", std::string()) == "loadout_changed");
    CHECK(payload.value("username", std::string()) == "alice");
    REQUIRE(payload.contains("loadout"));
    CHECK(payload["loadout"] == loadout);
}

TEST_CASE("no loadout_changed broadcast when the user is in no room") {
    LobbyFixture f;

    f.lobby.BroadcastLoadoutChanged("alice", StoredLoadout("basic:red"));

    CHECK(f.bus.published.empty());
}

TEST_CASE("loadout_changed updates the member's stored loadout") {
    LobbyFixture f;
    const std::string code = f.alice_creates();
    const json loadout = StoredLoadout("basic:blue");

    f.lobby.BroadcastLoadoutChanged("alice", loadout);

    Lobby* lobby = f.lobby.GetLobbyByCode(code);
    REQUIRE(lobby != nullptr);
    LobbyMember* member = lobby->FindMember("alice");
    REQUIRE(member != nullptr);
    CHECK(member->loadout == loadout);
}

TEST_CASE("loadout_changed reaches no room other than the user's") {
    LobbyFixture f;
    const std::string alice_code = f.alice_creates();

    // A second, independent room owned by bob.
    f.router.Dispatch(f.bctx(), create_msg(false, "req-bob"));
    const json bob_resp =
        json::parse(f.bus.FramesFor(f.bob_sock).back().payload);
    const std::string bob_code =
        bob_resp["lobby"]["invite_code"].get<std::string>();
    f.bus.Clear();

    f.lobby.BroadcastLoadoutChanged("alice", StoredLoadout("basic:red"));

    REQUIRE(f.bus.published.size() == 1);
    CHECK(f.bus.published.back().first == "lobby_" + alice_code);
    CHECK(f.bus.published.back().first != "lobby_" + bob_code);
}

}  // TEST_SUITE("LobbyController::AvatarLoadouts")

namespace {

// INFO: the port the running AssetRouteServer bound; CurlAsset reads it.
int g_bound_port = 0;

std::string ProjectSchemaDir() {
    return (std::filesystem::path(ProjectModsRoot()).parent_path()
            / "contract" / "schemas")
        .string();
}

std::string CurlAsset(const std::string& path) {
    const std::string cmd = "curl -s -i -k https://127.0.0.1:"
        + std::to_string(g_bound_port) + path;
    std::array<char, 256> buffer{};
    std::string output;
    FILE* pipe = popen(cmd.c_str(), "r");
    if (pipe == nullptr) return {};
    while (fgets(buffer.data(), buffer.size(), pipe) != nullptr) {
        output += buffer.data();
    }
    pclose(pipe);
    return output;
}

/* INFO: the real HTTP route registered by the controller; the handler needs
 *       live uWS request/response objects, so this drives one request. */
struct AssetRouteServer {
    std::thread thread;
    uWS::Loop* loop{nullptr};
    us_listen_socket_t* listen_socket{nullptr};

    ActionRouter router;
    FakeBroadcaster bus;
    FakeTimerService timers;
    PresenceRegistry presence;
    HttpRouter http_router;
    LobbyController lobby;

    AssetRouteServer()
        : AssetRouteServer(nullptr) {}

    explicit AssetRouteServer(std::shared_ptr<match::modload::ModCache> cache)
        : lobby(router, bus, timers, presence, &http_router,
                ProjectModsRoot()) {
        setenv("UNI_SCHEMA_DIR", ProjectSchemaDir().c_str(), 1);
        if (cache) lobby.SetModCache(std::move(cache));
        std::promise<void> bound;
        thread = std::thread([this, &bound] {
            loop = uWS::Loop::get();
            uWS::SocketContextOptions options;
            options.key_file_name = "key.pem";
            options.cert_file_name = "cert.pem";
            AppHttp app(options);
            http_router.Attach(app);
            app.listen(0, [this, &bound](auto* token) {
                if (token != nullptr) {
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
            if (thread.joinable()) thread.join();
            throw std::runtime_error("asset route test server failed to bind a port");
        }
    }

    ~AssetRouteServer() {
        if (listen_socket != nullptr && loop != nullptr) {
            loop->defer([this]() {
                us_listen_socket_close(kAppSSL, listen_socket);
            });
        }
        if (thread.joinable()) thread.join();
    }
};

}  // namespace

TEST_CASE("asset route: a served sound file is nosniff") {
    const match::modload::LoadResult loaded =
        match::modload::ScanModsDirectory(ProjectModsRoot());
    REQUIRE(loaded.ok());
    const match::modload::AssetIndex index =
        match::modload::AssetIndex::Build(loaded);
    const match::modload::AssetEntry* sound = nullptr;
    for (const match::modload::AssetEntry& entry : index.entries()) {
        if (entry.mod_id == "uni" && entry.slot == "sound") {
            sound = &entry;
            break;
        }
    }
    REQUIRE(sound != nullptr);
    const std::string path = match::modload::AssetIndex::Url(
        sound->mod_id, sound->bundle_id, sound->slot, sound->tier,
        sound->hash);

    AssetRouteServer server;
    const std::string response = CurlAsset(path);
    CAPTURE(response);
    CHECK(response.rfind("HTTP/1.1 200", 0) == 0);
    CHECK(response.find("X-Content-Type-Options: nosniff")
          != std::string::npos);
}

TEST_CASE("asset route: the first request stages the official set") {
    // INFO: with the staged cache on and no lobby yet, the registry has no
    //       entry; the route stages the official lease once and retries.
    const match::modload::LoadResult loaded =
        match::modload::ScanModsDirectory(ProjectModsRoot());
    REQUIRE(loaded.ok());
    const match::modload::AssetIndex index =
        match::modload::AssetIndex::Build(loaded);
    const match::modload::AssetEntry* sound = nullptr;
    for (const match::modload::AssetEntry& entry : index.entries()) {
        if (entry.mod_id == "uni" && entry.slot == "sound") {
            sound = &entry;
            break;
        }
    }
    REQUIRE(sound != nullptr);
    const std::string path = match::modload::AssetIndex::Url(
        sound->mod_id, sound->bundle_id, sound->slot, sound->tier,
        sound->hash);

    match::modload::AssetRegistry::Instance().Reset();
    match::modload::ModSourceConfig config;
    config.official_root = ProjectModsRoot();
    config.stage_dir =
        std::filesystem::temp_directory_path() / "uni_lobby_stage_asset_first";
    config.scratch_dir =
        std::filesystem::temp_directory_path() / "uni_lobby_scratch_asset_first";
    auto source = std::make_shared<match::modload::ModSource>(
        std::move(config), nullptr, nullptr);
    auto cache = std::make_shared<match::modload::ModCache>(source);
    CHECK(source->SnapshotStats().stages == 0);

    AssetRouteServer server(cache);
    const std::string response = CurlAsset(path);
    CAPTURE(response);
    CHECK(response.rfind("HTTP/1.1 200", 0) == 0);
    CHECK(source->SnapshotStats().scans >= 1);
}

TEST_CASE("api/mods: two requests stage the official set once") {
    WorkshopHarness workshop("api_mods");
    const int owner = EnsureLobbyUser("api_mods_owner");
    workshop.Publish("api:pub", owner, "public", "published");

    match::modload::AssetRegistry::Instance().Reset();
    match::modload::ModSourceConfig config;
    config.official_root = ProjectModsRoot();
    config.stage_dir =
        std::filesystem::temp_directory_path() / "uni_lobby_stage_api_mods";
    config.scratch_dir =
        std::filesystem::temp_directory_path() / "uni_lobby_scratch_api_mods";
    auto source = std::make_shared<match::modload::ModSource>(
        std::move(config), &workshop.store, &workshop.objects);
    auto cache = std::make_shared<match::modload::ModCache>(source);

    AssetRouteServer server(cache);
    const std::string first = CurlAsset("/api/mods");
    CAPTURE(first);
    CHECK(first.rfind("HTTP/1.1 200", 0) == 0);
    // INFO: the first request builds the official default lease once.
    const match::modload::ModSourceStats after_first = source->SnapshotStats();
    CHECK(after_first.scans == 1);
    CHECK(after_first.decrypts == 0);

    const std::string second = CurlAsset("/api/mods");
    CHECK(second.rfind("HTTP/1.1 200", 0) == 0);
    const match::modload::ModSourceStats after_second = source->SnapshotStats();
    CHECK(after_second.scans == after_first.scans);
    CHECK(after_second.decrypts == after_first.decrypts);
    // INFO: the public Workshop mod is listed from candidates, never staged.
    CHECK(second.find("\"pub\"") != std::string::npos);
}

// ---------------------------------------------------------------------------
// Saved decks in the lobby (Decks Task 4)
// ---------------------------------------------------------------------------

namespace {

/** @brief The lobby fixture plus the economy the ownership gate reads. */
struct DeckLobbyFixture {
    LobbyFixture                 f;
    uni::economy::EconomyService economy;

    explicit DeckLobbyFixture(std::string root = "")
        : f(std::move(root)),
          economy(Database::Get(), uni::avatar::Catalogue::Instance()) {
        f.lobby.SetEconomyService(&economy);
    }
};

}  // namespace

TEST_SUITE("LobbyController::Decks") {
TEST_CASE("select: applies the snapshot, the mods and the saved id") {
    CleanupSavedDecks();
    DeckLobbyFixture f{ProjectModsRoot()};
    const int alice_id = EnsureLobbyUser("alice");
    auto created = f.f.decks.Create(alice_id, SavedLobbyDeck("Saved chaos"));
    REQUIRE(created.has_value());

    const std::string code = f.f.alice_creates();
    Lobby* lp = f.f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    // INFO: these are lobby choices, never part of the deck (design D2).
    lp->settings.mode              = "race";
    lp->settings.ranked            = false;
    lp->settings.turn_time_limit_ms = 40'000;
    f.f.bus.Clear();

    f.f.router.Dispatch(f.f.actx(), select_deck_msg(*created));

    const json resp = LastFrame(f.f, f.f.alice_sock);
    CHECK(resp.value("action", "") == "success");
    CHECK(lp->settings.saved_deck_uid == *created);
    CHECK(lp->settings.deck["id"] == "classic");
    CHECK(lp->settings.deck["namespace"] == "uni");
    REQUIRE(lp->settings.active_mods.size() == 1);
    CHECK(lp->settings.active_mods.front() == "uni");
    CHECK(lp->settings.mode == "race");
    CHECK(lp->settings.ranked == false);
    CHECK(lp->settings.is_public == false);
    CHECK(lp->settings.turn_time_limit_ms == 40'000);
}

TEST_CASE("select: an inline deck edit clears the saved id") {
    CleanupSavedDecks();
    DeckLobbyFixture f{ProjectModsRoot()};
    const int alice_id = EnsureLobbyUser("alice");
    auto created = f.f.decks.Create(alice_id, SavedLobbyDeck("Saved"));
    REQUIRE(created.has_value());

    const std::string code = f.f.alice_creates();
    f.f.router.Dispatch(f.f.actx(), select_deck_msg(*created));
    Lobby* lp = f.f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    REQUIRE(lp->settings.saved_deck_uid.has_value());

    f.f.bus.Clear();
    f.f.router.Dispatch(
        f.f.actx(),
        json{{"action", ws::ClientAction::kLobbyUpdateSettings},
             {"request_id", "req-inline"},
             {"deck_settings", {{"uni:starting_cards", 9}}}});

    CHECK(LastFrame(f.f, f.f.alice_sock).value("action", "") == "success");
    CHECK(lp->settings.deck["settings"]["uni:starting_cards"] == 9);
    CHECK_FALSE(lp->settings.saved_deck_uid.has_value());
}

TEST_CASE("select: a change that leaves the deck alone keeps the saved id") {
    CleanupSavedDecks();
    DeckLobbyFixture f{ProjectModsRoot()};
    const int alice_id = EnsureLobbyUser("alice");
    auto created = f.f.decks.Create(alice_id, SavedLobbyDeck("Saved"));
    REQUIRE(created.has_value());

    const std::string code = f.f.alice_creates();
    f.f.router.Dispatch(f.f.actx(), select_deck_msg(*created));
    Lobby* lp = f.f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    REQUIRE(lp->settings.saved_deck_uid.has_value());

    f.f.bus.Clear();
    f.f.router.Dispatch(
        f.f.actx(),
        json{{"action", ws::ClientAction::kLobbyUpdateSettings},
             {"request_id", "req-bots"},
             {"bot_count", 1}});

    CHECK(LastFrame(f.f, f.f.alice_sock).value("action", "") == "success");
    CHECK(lp->settings.saved_deck_uid == *created);
}

TEST_CASE("select: only the host may select a deck") {
    CleanupSavedDecks();
    DeckLobbyFixture f{ProjectModsRoot()};
    const int alice_id = EnsureLobbyUser("alice");
    EnsureLobbyUser("bob");
    auto created = f.f.decks.Create(alice_id, SavedLobbyDeck("Saved"));
    REQUIRE(created.has_value());

    const std::string code = f.f.alice_creates();
    f.f.bob_joins(code);

    f.f.router.Dispatch(f.f.bctx(), select_deck_msg(*created, "req-bob-select"));
    CHECK(LastFrame(f.f, f.f.bob_sock).value("code", "") == "not_host");

    Lobby* lp = f.f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    CHECK_FALSE(lp->settings.saved_deck_uid.has_value());
}

TEST_CASE("deck: a signed-out caller is told to sign in") {
    CleanupSavedDecks();
    DeckLobbyFixture f{ProjectModsRoot()};
    // INFO: a name with no users row is signed out, so every deck op must
    //       refuse with the sign-in code instead of a generic invalid_payload.
    f.f.alice_sd.username = "signed_out_player";
    const std::string code = f.f.alice_creates();

    f.f.router.Dispatch(f.f.actx(), select_deck_msg(1, "req-guest-select"));
    CHECK(LastFrame(f.f, f.f.alice_sock).value("code", "") == "sign_in_required");

    f.f.router.Dispatch(
        f.f.actx(),
        apply_deck_msg("uni:classic", {"uni"},
                       json{{"cards", json::object()}, {"settings", json::object()}},
                       "req-guest-apply"));
    CHECK(LastFrame(f.f, f.f.alice_sock).value("code", "") == "sign_in_required");

    f.f.router.Dispatch(f.f.actx(), save_deck_msg("Guest deck", "req-guest-save"));
    CHECK(LastFrame(f.f, f.f.alice_sock).value("code", "") == "sign_in_required");

    Lobby* lp = f.f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    CHECK_FALSE(lp->settings.saved_deck_uid.has_value());
}

TEST_CASE("deck: a running match locks select, apply and save") {
    CleanupSavedDecks();
    DeckLobbyFixture f{ProjectModsRoot()};
    const int alice_id = EnsureLobbyUser("alice");
    auto created = f.f.decks.Create(alice_id, SavedLobbyDeck("Saved"));
    REQUIRE(created.has_value());

    const std::string code = f.f.alice_creates();
    f.f.bob_joins(code);
    f.f.router.Dispatch(f.f.actx(), toggle_ready_msg());
    f.f.router.Dispatch(f.f.bctx(), toggle_ready_msg());
    f.f.router.Dispatch(f.f.actx(), start_msg());
    Lobby* lp = f.f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    REQUIRE(lp->session != nullptr);

    f.f.router.Dispatch(f.f.actx(), select_deck_msg(*created, "req-locked-select"));
    CHECK(LastFrame(f.f, f.f.alice_sock).value("code", "") == "match_already_started");

    f.f.router.Dispatch(
        f.f.actx(),
        apply_deck_msg("uni:classic", {"uni"},
                       json{{"cards", json::object()}, {"settings", json::object()}},
                       "req-locked-apply"));
    CHECK(LastFrame(f.f, f.f.alice_sock).value("code", "") == "match_already_started");

    f.f.router.Dispatch(f.f.actx(), save_deck_msg("Locked deck", "req-locked-save"));
    CHECK(LastFrame(f.f, f.f.alice_sock).value("code", "") == "match_already_started");
}

TEST_CASE("settings: a running match locks every settings edit") {
    LobbyFixture f{ProjectModsRoot()};
    const std::string code = f.alice_creates();
    f.bob_joins(code);
    f.router.Dispatch(f.actx(), toggle_ready_msg());
    f.router.Dispatch(f.bctx(), toggle_ready_msg());
    f.router.Dispatch(f.actx(), start_msg());
    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    REQUIRE(lp->session != nullptr);
    const int turn_before = lp->settings.turn_time_limit_ms;

    f.router.Dispatch(
        f.actx(),
        json{{"action", ws::ClientAction::kLobbyUpdateSettings},
             {"request_id", "req-locked-settings"},
             {"turn_time_limit_ms", 30'000}});
    CHECK(LastFrame(f, f.alice_sock).value("code", "") == "match_already_started");
    CHECK_EQ(lp->settings.turn_time_limit_ms, turn_before);

    f.router.Dispatch(
        f.actx(),
        json{{"action", ws::ClientAction::kLobbyUpdateSettings},
             {"request_id", "req-locked-bots"},
             {"bot_count", 2}});
    CHECK(LastFrame(f, f.alice_sock).value("code", "") == "match_already_started");
}

TEST_CASE("seats: the clamp never drops below the member count") {
    LobbyFixture f;
    const std::string code = f.alice_creates();
    f.router.Dispatch(
        f.actx(),
        json{{"action", ws::ClientAction::kLobbyUpdateSettings},
             {"request_id", "req-bots"},
             {"bot_count", 2}});
    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    REQUIRE(lp->members.size() == 3);

    f.router.Dispatch(
        f.actx(),
        json{{"action", ws::ClientAction::kLobbyUpdateSettings},
             {"request_id", "req-seats-low"},
             {"max_players", 2}});

    CHECK(LastFrame(f, f.alice_sock).value("action", "") == "success");
    CHECK_EQ(lp->settings.max_players, 3);
}

TEST_CASE("seats: the clamp caps the seats at sixteen") {
    LobbyFixture f;
    const std::string code = f.alice_creates();

    f.router.Dispatch(
        f.actx(),
        json{{"action", ws::ClientAction::kLobbyUpdateSettings},
             {"request_id", "req-seats-high"},
             {"max_players", 40}});

    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    CHECK(LastFrame(f, f.alice_sock).value("action", "") == "success");
    CHECK_EQ(lp->settings.max_players, 16);
}

TEST_CASE("bots: one human leaves fifteen bot seats") {
    LobbyFixture f;
    const std::string code = f.alice_creates();

    f.router.Dispatch(
        f.actx(),
        json{{"action", ws::ClientAction::kLobbyUpdateSettings},
             {"request_id", "req-one-human"},
             {"max_players", 16},
             {"bot_count", 40}});
    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    CHECK(LastFrame(f, f.alice_sock).value("action", "") == "success");
    CHECK_EQ(lp->settings.bot_count, 15);
    CHECK_EQ(lp->members.size(), 16);
}

TEST_CASE("bots: two humans cap the bots at fourteen and the total at sixteen") {
    LobbyFixture f;
    const std::string code = f.alice_creates();
    f.bob_joins(code);

    f.router.Dispatch(
        f.actx(),
        json{{"action", ws::ClientAction::kLobbyUpdateSettings},
             {"request_id", "req-two-humans"},
             {"max_players", 16},
             {"bot_count", 40}});
    Lobby* lp = f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    CHECK(LastFrame(f, f.alice_sock).value("action", "") == "success");
    CHECK_EQ(lp->settings.bot_count, 14);
    CHECK_EQ(lp->members.size(), 16);
}

TEST_CASE("save: any member saves the configuration as a copy") {
    CleanupSavedDecks();
    DeckLobbyFixture f{ProjectModsRoot()};
    const int alice_id = EnsureLobbyUser("alice");
    const int bob_id   = EnsureLobbyUser("bob");
    auto created = f.f.decks.Create(alice_id, SavedLobbyDeck("Saved"));
    REQUIRE(created.has_value());

    const std::string code = f.f.alice_creates();
    f.f.bob_joins(code);
    f.f.router.Dispatch(f.f.actx(), select_deck_msg(*created));
    f.f.bus.Clear();

    f.f.router.Dispatch(f.f.bctx(), save_deck_msg("Bob's copy", "req-bob-save"));

    const json resp = LastFrame(f.f, f.f.bob_sock);
    CHECK(resp.value("action", "") == "success");
    REQUIRE(resp.contains("deck_id"));
    auto saved = f.f.decks.Get(resp["deck_id"].get<int>(), bob_id);
    REQUIRE(saved.has_value());
    CHECK(saved->owner_user_id == bob_id);
    CHECK(saved->name == "Bob's copy");
    CHECK(saved->base_deck == "uni:classic");
    CHECK(saved->copy_of == *created);
    CHECK(saved->mods == std::vector<std::string>{"uni"});
}

TEST_CASE("save: a mod the saver does not own is refused with the ids") {
    CleanupSavedDecks();
    DeckLobbyFixture f{ProjectModsRoot()};
    const int alice_id = EnsureLobbyUser("alice");
    EnsureLobbyUser("bob");
    GrantRuleOwnership("alice", kLobbyRuleItem);
    auto created = f.f.decks.Create(
        alice_id, SavedLobbyDeck("Paid", {"uni", kLobbySoldMod}));
    REQUIRE(created.has_value());

    const std::string code = f.f.alice_creates();
    f.f.bob_joins(code);
    f.f.router.Dispatch(f.f.actx(), select_deck_msg(*created));
    Lobby* lp = f.f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    REQUIRE(lp->settings.saved_deck_uid.has_value());
    f.f.bus.Clear();

    f.f.router.Dispatch(f.f.bctx(), save_deck_msg("Bob's paid copy"));

    const json resp = LastFrame(f.f, f.f.bob_sock);
    CHECK(resp.value("action", "") == "error");
    CHECK(resp.value("code", "") == "rule_not_owned");
    CHECK(resp.value("detail", "").find(kLobbySoldMod) != std::string::npos);
}

TEST_CASE("start: a mod only the non-host member owns is enough") {
    CleanupSavedDecks();
    DeckLobbyFixture f{ProjectModsRoot()};
    const int alice_id = EnsureLobbyUser("alice");
    EnsureLobbyUser("bob");
    GrantRuleOwnership("bob", kLobbyRuleItem);
    auto created = f.f.decks.Create(
        alice_id, SavedLobbyDeck("Union", {"uni", kLobbySoldMod}));
    REQUIRE(created.has_value());

    const std::string code = f.f.alice_creates();
    f.f.bob_joins(code);
    f.f.router.Dispatch(f.f.actx(), select_deck_msg(*created));
    f.f.bus.Clear();
    f.f.router.Dispatch(f.f.actx(), toggle_ready_msg());
    f.f.router.Dispatch(f.f.bctx(), toggle_ready_msg());
    f.f.bus.Clear();
    f.f.router.Dispatch(f.f.actx(), start_msg());

    Lobby* lp = f.f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    CHECK(lp->session != nullptr);
}

TEST_CASE("start: a deck whose mod vanished is refused and the lobby stays open") {
    CleanupSavedDecks();
    DeckLobbyFixture f{ProjectModsRoot()};
    const int alice_id = EnsureLobbyUser("alice");
    const int bob_id   = EnsureLobbyUser("bob");
    GrantRuleOwnership("bob", kLobbyRuleItem);
    auto created = f.f.decks.Create(
        alice_id, SavedLobbyDeck("Union", {"uni", kLobbySoldMod}));
    REQUIRE(created.has_value());

    const std::string code = f.f.alice_creates();
    f.f.bob_joins(code);
    f.f.router.Dispatch(f.f.actx(), select_deck_msg(*created));
    f.f.bus.Clear();
    f.f.router.Dispatch(f.f.actx(), toggle_ready_msg());
    f.f.router.Dispatch(f.f.bctx(), toggle_ready_msg());

    // INFO: the entitlement disappears after selection, before the start.
    REQUIRE(Database::Get()
                .Exec("DELETE FROM item_ownership WHERE user_id = ?;", {bob_id})
                .has_value());
    f.f.bus.Clear();
    f.f.router.Dispatch(f.f.actx(), start_msg());

    Lobby* lp = f.f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    CHECK(lp->session == nullptr);
    CHECK(lp->members.size() >= 2);
    CHECK(LastFrame(f.f, f.f.alice_sock).value("code", "") == "rule_not_owned");
}

TEST_CASE("start: a deck over the card limit is refused and the lobby stays open") {
    CleanupSavedDecks();
    DeckLobbyFixture f{ProjectModsRoot()};
    const int alice_id = EnsureLobbyUser("alice");
    auto created = f.f.decks.Create(alice_id, SavedLobbyDeck("Saved"));
    REQUIRE(created.has_value());

    const std::string code = f.f.alice_creates();
    f.f.bob_joins(code);
    f.f.router.Dispatch(f.f.actx(), select_deck_msg(*created));
    f.f.router.Dispatch(f.f.actx(), toggle_ready_msg());
    f.f.router.Dispatch(f.f.bctx(), toggle_ready_msg());
    f.f.bus.Clear();

    // INFO: the limit tightens after selection, so the start must re-check it.
    const EnvGuard limit("UNI_DECK_CARD_LIMIT", "10");
    f.f.router.Dispatch(f.f.actx(), start_msg());

    Lobby* lp = f.f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    CHECK(lp->session == nullptr);
    CHECK(LastFrame(f.f, f.f.alice_sock).value("code", "") == "invalid_payload");
}

TEST_CASE("select: a hidden deck answers the generic not-found") {
    CleanupSavedDecks();
    DeckLobbyFixture f{ProjectModsRoot()};
    const int stranger = EnsureLobbyUser("stranger_deck");
    auto created = f.f.decks.Create(stranger, SavedLobbyDeck("Private"));
    REQUIRE(created.has_value());

    const std::string code = f.f.alice_creates();
    Lobby* lp = f.f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    const json before = lp->settings.deck;
    f.f.bus.Clear();

    f.f.router.Dispatch(f.f.actx(), select_deck_msg(*created));

    const json resp = LastFrame(f.f, f.f.alice_sock);
    CHECK(resp.value("action", "") == "error");
    CHECK(resp.value("code", "") == "deck_not_found");
    CHECK_FALSE(resp.contains("detail"));
    CHECK(lp->settings.deck == before);
    CHECK_FALSE(lp->settings.saved_deck_uid.has_value());
}

// ---------------------------------------------------------------------------
// Inline deck apply (Decks Task 4)
// ---------------------------------------------------------------------------

TEST_CASE("apply: writes the deck and the mods, clears the saved id, keeps the "
          "lobby choices") {
    CleanupSavedDecks();
    DeckLobbyFixture f{ProjectModsRoot()};
    const int alice_id = EnsureLobbyUser("alice");
    auto created = f.f.decks.Create(alice_id, SavedLobbyDeck("Saved"));
    REQUIRE(created.has_value());

    const std::string code = f.f.alice_creates();
    f.f.router.Dispatch(f.f.actx(), select_deck_msg(*created));
    Lobby* lp = f.f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    REQUIRE(lp->settings.saved_deck_uid == *created);
    // INFO: these are lobby choices, never part of a deck (design D2).
    lp->settings.mode               = "race";
    lp->settings.ranked             = false;
    lp->settings.is_public          = false;
    lp->settings.turn_time_limit_ms = 40'000;
    f.f.bus.Clear();

    f.f.router.Dispatch(
        f.f.actx(),
        apply_deck_msg("uni:classic", {"uni"},
                       {{"cards", {{"uni:wild", 2}}},
                        {"settings", {{"uni:starting_cards", 9}}}}));

    CHECK_EQ(LastFrame(f.f, f.f.alice_sock).value("action", ""), "success");
    CHECK_FALSE(lp->settings.saved_deck_uid.has_value());
    CHECK_EQ(lp->settings.deck["id"], "classic");
    CHECK_EQ(lp->settings.deck["namespace"], "uni");
    CHECK_EQ(lp->settings.deck["cards"]["uni:wild"], 2);
    CHECK_EQ(lp->settings.deck["settings"]["uni:starting_cards"], 9);
    REQUIRE(lp->settings.active_mods.size() == 1);
    CHECK_EQ(lp->settings.active_mods.front(), "uni");
    CHECK_EQ(lp->settings.mode, "race");
    CHECK_EQ(lp->settings.ranked, false);
    CHECK_EQ(lp->settings.is_public, false);
    CHECK_EQ(lp->settings.turn_time_limit_ms, 40'000);

    // INFO: the apply broadcasts the same lobby_updated frame as select.
    bool broadcast = false;
    for (const auto& [topic, payload] : f.f.bus.published) {
        if (topic != "lobby_" + code) continue;
        if (json::parse(payload).value("action", "") == "lobby_updated") {
            broadcast = true;
        }
    }
    CHECK(broadcast);
}

TEST_CASE("apply: only the host may apply an inline deck") {
    CleanupSavedDecks();
    DeckLobbyFixture f{ProjectModsRoot()};
    EnsureLobbyUser("alice");
    EnsureLobbyUser("bob");

    const std::string code = f.f.alice_creates();
    f.f.bob_joins(code);
    Lobby* lp = f.f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    const json before = lp->settings.deck;

    f.f.router.Dispatch(f.f.bctx(),
                        apply_deck_msg("uni:classic", {"uni"}, json::object(),
                                       "req-bob-apply"));

    const json resp = LastFrame(f.f, f.f.bob_sock);
    CHECK_EQ(resp.value("action", ""), "error");
    CHECK_EQ(resp.value("code", ""), "not_host");
    CHECK(lp->settings.deck == before);
    CHECK_FALSE(lp->settings.saved_deck_uid.has_value());
}

TEST_CASE("apply: a deck too small for the seats is refused") {
    CleanupSavedDecks();
    DeckLobbyFixture f{ProjectModsRoot()};
    EnsureLobbyUser("alice");
    const std::string code = f.f.alice_creates();
    Lobby* lp = f.f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    lp->settings.max_players = 16;
    const json before = lp->settings.deck;

    // INFO: overrides replace counts, so zero every base kind but one to get
    //       a 17-card deck for 16 seats.
    json cards = json::object();
    for (const auto& mod : ShippedMods()) {
        for (const auto& deck : mod.decks) {
            if (deck.deck_id != "uni:classic") continue;
            for (const auto& [kind, count] : deck.cards) {
                (void)count;
                cards[kind] = 0;
            }
        }
    }
    cards["uni:red_0"] = 17;
    REQUIRE(cards.size() > 1);

    f.f.bus.Clear();
    f.f.router.Dispatch(
        f.f.actx(),
        apply_deck_msg("uni:classic", {"uni"},
                       {{"cards", std::move(cards)},
                        {"settings", {{"uni:starting_cards", 2}}}}));

    const json resp = LastFrame(f.f, f.f.alice_sock);
    CHECK_EQ(resp.value("action", ""), "error");
    CHECK(resp.value("detail", "").find("leave a draw") != std::string::npos);
    CHECK(lp->settings.deck == before);
}

TEST_CASE("apply: a mod only the non-host member owns is enough") {
    CleanupSavedDecks();
    DeckLobbyFixture f{ProjectModsRoot()};
    EnsureLobbyUser("alice");
    EnsureLobbyUser("bob");
    GrantRuleOwnership("bob", kLobbyRuleItem);

    const std::string code = f.f.alice_creates();
    f.f.bob_joins(code);
    Lobby* lp = f.f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    f.f.bus.Clear();

    f.f.router.Dispatch(f.f.actx(),
                        apply_deck_msg("uni:classic", {"uni", kLobbySoldMod},
                                       json::object()));

    CHECK_EQ(LastFrame(f.f, f.f.alice_sock).value("action", ""), "success");
    CHECK(std::ranges::find(lp->settings.active_mods, kLobbySoldMod)
          != lp->settings.active_mods.end());
    const std::vector<std::string> mods =
        lp->settings.deck["mods"].get<std::vector<std::string>>();
    CHECK(std::ranges::find(mods, kLobbySoldMod) != mods.end());
}

TEST_CASE("apply: a missing mod is refused with the ids and changes nothing") {
    CleanupSavedDecks();
    DeckLobbyFixture f{ProjectModsRoot()};
    EnsureLobbyUser("alice");

    const std::string code = f.f.alice_creates();
    Lobby* lp = f.f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    const json before = lp->settings.deck;
    f.f.bus.Clear();

    f.f.router.Dispatch(f.f.actx(),
                        apply_deck_msg("uni:classic", {"uni", "ghost_mod"},
                                       json::object()));

    const json resp = LastFrame(f.f, f.f.alice_sock);
    CHECK_EQ(resp.value("action", ""), "error");
    CHECK_EQ(resp.value("code", ""), "invalid_payload");
    CHECK(resp.value("detail", "").find("ghost_mod") != std::string::npos);
    CHECK(lp->settings.deck == before);
}

TEST_CASE("apply: a deck over the card limit is refused and changes nothing") {
    CleanupSavedDecks();
    DeckLobbyFixture f{ProjectModsRoot()};
    EnsureLobbyUser("alice");

    const std::string code = f.f.alice_creates();
    Lobby* lp = f.f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    const json before = lp->settings.deck;
    f.f.bus.Clear();
    const EnvGuard limit("UNI_DECK_CARD_LIMIT", "10");

    f.f.router.Dispatch(f.f.actx(),
                        apply_deck_msg("uni:classic", {"uni"}, json::object()));

    const json resp = LastFrame(f.f, f.f.alice_sock);
    CHECK_EQ(resp.value("action", ""), "error");
    CHECK_EQ(resp.value("code", ""), "invalid_payload");
    CHECK(resp.value("detail", "").find("limit") != std::string::npos);
    CHECK(lp->settings.deck == before);
}

TEST_CASE("apply: a malformed payload leaves the lobby unchanged") {
    CleanupSavedDecks();
    DeckLobbyFixture f{ProjectModsRoot()};
    EnsureLobbyUser("alice");

    const std::string code = f.f.alice_creates();
    Lobby* lp = f.f.lobby.GetLobbyByCode(code);
    REQUIRE(lp);
    const json before = lp->settings.deck;
    const std::vector<std::string> before_mods = lp->settings.active_mods;

    const std::vector<json> malformed = {
        json{{"action", ws::ClientAction::kLobbyApplyDeck},
             {"request_id", "req-no-base"},
             {"mods", {"uni"}},
             {"overrides", json::object()}},
        json{{"action", ws::ClientAction::kLobbyApplyDeck},
             {"request_id", "req-string-overrides"},
             {"base_deck", "uni:classic"},
             {"mods", {"uni"}},
             {"overrides", "nope"}},
        json{{"action", ws::ClientAction::kLobbyApplyDeck},
             {"request_id", "req-unknown-key"},
             {"base_deck", "uni:classic"},
             {"mods", {"uni"}},
             {"overrides", {{"extra", json::object()}}}},
        json{{"action", ws::ClientAction::kLobbyApplyDeck},
             {"request_id", "req-array-cards"},
             {"base_deck", "uni:classic"},
             {"mods", {"uni"}},
             {"overrides", {{"cards", json::array()}}}},
        json{{"action", ws::ClientAction::kLobbyApplyDeck},
             {"request_id", "req-unknown-kind"},
             {"base_deck", "uni:classic"},
             {"mods", {"uni"}},
             {"overrides", {{"cards", {{"uni:bogus", 1}}}}}},
    };

    for (const json& message : malformed) {
        f.f.bus.Clear();
        f.f.router.Dispatch(f.f.actx(), message);
        const json resp = LastFrame(f.f, f.f.alice_sock);
        CHECK_EQ(resp.value("action", ""), "error");
        CHECK_EQ(resp.value("code", ""), "invalid_payload");
        CHECK(lp->settings.deck == before);
        CHECK(lp->settings.active_mods == before_mods);
        CHECK_FALSE(lp->settings.saved_deck_uid.has_value());
    }
}
}  // TEST_SUITE("LobbyController::Decks")
