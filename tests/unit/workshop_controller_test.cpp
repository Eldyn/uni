#include <doctest/doctest.h>

#include <App.h>
#include <common/base64.hpp>
#include <common/crypto.hpp>
#include <common/crypto_hash.hpp>
#include <controllers/workshop_controller.hpp>
#include <database.hpp>
#include <http_router.hpp>
#include <match/modload/mod_source.hpp>
#include <services/auth_service.hpp>
#include <websocket_context.hpp>
#include "workshop_png_support.hpp"
#include <workshop/object_store.hpp>
#include <workshop/workshop_store.hpp>

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <future>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <unistd.h>
#include <vector>

#include <nlohmann/json.hpp>

/**
 * The Workshop routes, driven over a real TLS uWS server with curl.
 */

namespace fs = std::filesystem;
using nlohmann::json;
using match::modload::ResetStageBudgetWorkForTests;
using match::modload::StageBudgetWorkForTests;

namespace {

// INFO: the port the running WorkshopTestServer bound; Curl reads it.
int g_bound_port = 0;

struct HttpReply {
    int status = 0;
    std::multimap<std::string, std::string> headers;
    std::string body;
};

std::string Exec(const std::string& command) {
    std::array<char, 4096> buffer;
    std::string result;
    std::unique_ptr<FILE, int (*)(FILE*)> pipe(popen(command.c_str(), "r"), pclose);
    if (!pipe) throw std::runtime_error("popen() failed");
    size_t read = 0;
    while ((read = fread(buffer.data(), 1, buffer.size(), pipe.get())) > 0) {
        result.append(buffer.data(), read);
    }
    return result;
}

HttpReply Curl(const std::string& method, const std::string& path,
               const std::string& extra = "") {
    const std::string command =
        "curl -s -i -k " + extra + " -X " + method +
        " 'https://127.0.0.1:" + std::to_string(g_bound_port) + path + "'";
    const std::string output = Exec(command);

    HttpReply reply;
    std::size_t cursor = 0;
    bool in_headers = true;
    while (in_headers && cursor < output.size()) {
        const std::size_t end = output.find("\r\n", cursor);
        if (end == std::string::npos) break;
        const std::string line = output.substr(cursor, end - cursor);
        cursor = end + 2;
        if (line.empty()) {
            if (reply.status == 100) {
                reply.status = 0;
                continue;
            }
            in_headers = false;
        } else if (line.starts_with("HTTP/")) {
            reply.status = std::stoi(line.substr(line.find(' ') + 1, 3));
        } else if (const auto colon = line.find(": "); colon != std::string::npos) {
            std::string name = line.substr(0, colon);
            for (char& c : name) c = static_cast<char>(std::tolower(c));
            reply.headers.insert({name, line.substr(colon + 2)});
        }
    }
    reply.body = output.substr(cursor);
    return reply;
}

std::string TempBodyFile(const std::string& name, const std::string& bytes) {
    const fs::path path =
        fs::temp_directory_path() / ("uni_workshop_body_" + name);
    std::ofstream(path, std::ios::binary | std::ios::trunc) << bytes;
    return path.string();
}

std::string KeyB64() {
    std::vector<std::uint8_t> key(32, 0x42);
    return Base64::Encode(key);
}

std::string B64(const std::string& text) {
    return Base64::Encode(std::vector<std::uint8_t>(text.begin(), text.end()));
}

/** A minimal valid bundle for `mod_id`. */
std::string BundleBody(const std::string& mod_id, const std::string& version,
                       std::size_t filler_bytes = 0) {
    // The manifest keeps the bare local id; the bundle adds the namespace.
    const std::string local = mod_id.substr(mod_id.find(':') + 1);
    const std::string manifest =
        json{{"mod", {{"identifier", local}}}}.dump();
    json files;
    files["mod.json"] = B64(manifest);
    if (filler_bytes > 0) {
        files["notes.txt"] = B64(std::string(filler_bytes, 'x'));
    }
    json document;
    document["format_version"] = "1.0.0";
    document["mod_id"] = mod_id;
    document["version"] = version;
    document["files"] = files;
    return document.dump();
}

/** A bundle with a manifest name and extra files (path -> bytes). */
std::string BundleBodyWithArt(const std::string& mod_id, const std::string& version,
                              const std::string& display_name,
                              const std::map<std::string, std::string>& extra,
                              const std::vector<std::string>& tags = {}) {
    const std::string local = mod_id.substr(mod_id.find(':') + 1);
    const std::string manifest =
        json{{"mod", {{"identifier", local},
                      {"name", display_name},
                      {"description", "A pack for tests."},
                      {"tags", tags},
                      {"author", "bundle claims to be someone else"}}}}.dump();
    json files;
    files["mod.json"] = B64(manifest);
    for (const auto& [path, bytes] : extra) files[path] = B64(bytes);
    json document;
    document["format_version"] = "1.0.0";
    document["mod_id"] = mod_id;
    document["version"] = version;
    document["files"] = files;
    return document.dump();
}

/** The decoded byte total the stage budget counts for a bundle. */
std::uintmax_t DecodedSize(const std::string& mod_id, std::size_t filler_bytes) {
    const std::string local = mod_id.substr(mod_id.find(':') + 1);
    const std::string manifest =
        json{{"mod", {{"identifier", local}}}}.dump();
    return static_cast<std::uintmax_t>(manifest.size() + filler_bytes);
}

struct TestUser {
    std::string username;
    std::string cookies;
};

std::string UniqueName(const std::string& base) {
    static std::atomic<int> counter{0};
    return base + "_" + std::to_string(getpid()) + "_" +
           std::to_string(counter++);
}

TestUser RegisterUser(const std::string& base) {
    const std::string name = UniqueName(base);
    AuthService auth;
    REQUIRE(auth.Register(name, name + "@example.com", "password123").has_value());
    auto verified = Database::Get().Exec(
        "UPDATE users SET email_verified = 1 WHERE username = ?;", {name});
    REQUIRE(verified.has_value());
    auto token = AuthService::IssueToken(name);
    REQUIRE(token.has_value());
    return {name, "auth_token=" + *token + "; ws_token=" + *token};
}

std::string CookieHeader(const TestUser& user) {
    return "-H 'Cookie: " + user.cookies + "' ";
}

/** The database id of a registered user. */
int UserIdOf(const TestUser& user) {
    auto row = Database::Get().QueryOne(
        "SELECT id FROM users WHERE username = ?;", {user.username});
    REQUIRE(row.has_value());
    REQUIRE(row.value().has_value());
    return row.value()->Get<int>("id");
}

/** The stored status of one mod row. */
std::string StatusOf(const std::string& mod_id) {
    auto row = Database::Get().QueryOne(
        "SELECT status FROM workshop_mods WHERE mod_id = ?;", {mod_id});
    REQUIRE(row.has_value());
    REQUIRE(row.value().has_value());
    return row.value()->Get<std::string>("status");
}

/** How many audit rows one mod has. */
int AuditCount(const std::string& mod_id) {
    auto row = Database::Get().QueryOne(
        "SELECT COUNT(*) AS n FROM workshop_audit WHERE mod_id = ?;", {mod_id});
    REQUIRE(row.has_value());
    REQUIRE(row.value().has_value());
    return row.value()->Get<int>("n");
}

/** The newest audit row of one mod, as JSON. */
json LatestAudit(const std::string& mod_id) {
    auto row = Database::Get().QueryOne(
        "SELECT action, reason, actor_user_id, version FROM workshop_audit "
        "WHERE mod_id = ? ORDER BY id DESC LIMIT 1;",
        {mod_id});
    REQUIRE(row.has_value());
    REQUIRE(row.value().has_value());
    const DbRow& found = row.value().value();
    return json{{"action", found.Get<std::string>("action")},
                {"reason", found.Get<std::string>("reason")},
                {"actor_user_id", found.Get<int>("actor_user_id")},
                {"version", found.Get<std::string>("version")}};
}

/** Make the secrets the auth helpers need available before a user exists. */
void EnsureTestEnv() {
    setenv("JWT_SECRET", "test-jwt-secret", 1);
    setenv("PASSWORD_PEPPER", "test-password-pepper", 1);
    REQUIRE(Database::Get().RunMigrations().has_value());
}

/** @brief `name` in ASCII uppercase, to prove matching folds case. */
std::string UpperName(std::string name) {
    for (char& c : name) {
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    }
    return name;
}

/** The bundle hash the registry holds for `mod_id`. */
std::string RegisteredHash(const std::string& mod_id) {
    auto row = Database::Get().QueryOne(
        "SELECT bundle_hash FROM workshop_mods WHERE mod_id = ?;", {mod_id});
    REQUIRE(row.has_value());
    REQUIRE(row.value().has_value());
    return row.value()->Get<std::string>("bundle_hash");
}

/** Flip the current row to the state a persistent copy needs. */
void MarkPersistent(const std::string& mod_id) {
    auto updated = Database::Get().Exec(
        "UPDATE workshop_mods SET visibility = 'public', status = 'published' "
        "WHERE mod_id = ?;",
        {mod_id});
    REQUIRE(updated.has_value());
}

/** True when the object store holds a file under `version`. */
bool HasVersionObject(const fs::path& root, const std::string& version) {
    std::error_code error;
    for (fs::recursive_directory_iterator it(root, error), end; it != end;
         it.increment(error)) {
        if (error) return false;
        if (!it->is_regular_file(error)) continue;
        for (const fs::path& part : it->path()) {
            if (part == version) return true;
        }
    }
    return false;
}

/** A live server exposing the WorkshopController routes. */
struct WorkshopTestServer {
    fs::path root;
    std::thread server_thread;
    uWS::Loop* loop{nullptr};
    us_listen_socket_t* listen_socket{nullptr};
    // INFO: a fixed figure keeps the budget check testable without staging.
    std::atomic<std::uintmax_t> fake_used{0};
    std::atomic<std::uintmax_t> fake_copy{0};
    std::atomic<int> measures{0};
    // INFO: a retire that still sees its copy named as persistent means it ran
    //       before the registry change was visible.
    std::atomic<int> stale_retire{0};
    std::atomic<std::uint64_t> retire_generation{0};
    // INFO: set only by the cached-total mode, which wires a real ModSource.
    std::shared_ptr<match::modload::ModSource> source;

    explicit WorkshopTestServer(const std::string& name, bool enabled = true,
                                std::uint64_t stage_cap = 0,
                                bool cached_measure = false,
                                const std::string& operator_ids = "")
        : root(fs::temp_directory_path() / ("uni_workshop_" + name)) {
        fs::remove_all(root);
        fs::create_directories(root);
        setenv("JWT_SECRET", "test-jwt-secret", 1);
        setenv("PASSWORD_PEPPER", "test-password-pepper", 1);
        setenv("WORKSHOP_BUNDLE_KEY", KeyB64().c_str(), 1);
        setenv("UNI_WORKSHOP_QUOTA_MB", "2", 1);
        setenv("UNI_MOD_REVIEW_TOKEN", "review-token", 1);
        if (operator_ids.empty()) {
            unsetenv("UNI_OPERATOR_USER_IDS");
        } else {
            setenv("UNI_OPERATOR_USER_IDS", operator_ids.c_str(), 1);
        }
        if (enabled) {
            setenv("UNI_WORKSHOP_DIR", root.c_str(), 1);
        } else {
            unsetenv("UNI_WORKSHOP_DIR");
        }
        (void)Database::Get().RunMigrations();

        std::promise<void> bound;
        server_thread = std::thread([this, &bound, stage_cap,
                                     cached_measure] {
            loop = uWS::Loop::get();
            uWS::SocketContextOptions options;
            options.key_file_name = "key.pem";
            options.cert_file_name = "cert.pem";

            HttpRouter router;
            workshop::WorkshopStore store(Database::Get(), {"uni"});
            workshop::WorkshopObjectStore objects(
                root, Crypto::LoadKeyFromEnv("WORKSHOP_BUNDLE_KEY"));
            WorkshopController controller(router, Database::Get(), store, objects);
            if (stage_cap > 0 && cached_measure) {
                match::modload::ModSourceConfig config;
                config.stage_dir = root / "staging";
                config.scratch_dir = root / "scratch";
                source = std::make_shared<match::modload::ModSource>(
                    config, &store, &objects);
                const std::shared_ptr<match::modload::ModSource> wired = source;
                controller.stage_budget = WorkshopController::StageBudget{
                    stage_cap,
                    [this, wired]() {
                        ++measures;
                        return wired->CurrentBytes();
                    },
                    [wired](std::string_view mod_id, std::string_view version,
                            std::string_view hash) {
                        return wired->StagedCopyBytes(
                            match::modload::ModSource::LocalIdOf(mod_id),
                            version, hash);
                    },
                    [this, wired, &store](std::string_view mod_id,
                                          std::string_view version,
                                          std::string_view hash) {
                        const auto row = store.Get(mod_id);
                        const bool named = row && row->version == version
                            && row->bundle_hash == hash;
                        const bool persistent = row
                            && row->visibility == "public"
                            && row->status == "published";
                        if (named && persistent) ++stale_retire;
                        retire_generation.store(wired->Generation());
                        wired->Retire(
                            match::modload::ModSource::LocalIdOf(mod_id),
                            version, hash);
                    },
                    [wired](std::string_view mod_id, std::string_view version,
                            std::string_view hash) {
                        wired->Reclaim(
                            match::modload::ModSource::LocalIdOf(mod_id),
                            version, hash);
                    }};
                controller.on_write = [wired] { wired->BumpGeneration(); };
            } else if (stage_cap > 0) {
                controller.stage_budget = WorkshopController::StageBudget{
                    stage_cap,
                    [this]() {
                        ++measures;
                        return fake_used.load();
                    },
                    [this](std::string_view, std::string_view,
                           std::string_view) {
                        return fake_copy.load();
                    }};
            }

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
            throw std::runtime_error("workshop test server failed to bind a port");
        }
    }

    ~WorkshopTestServer() {
        if (listen_socket && loop) {
            loop->defer([this]() { us_listen_socket_close(kAppSSL, listen_socket); });
        }
        if (server_thread.joinable()) server_thread.join();
        std::error_code error;
        fs::remove_all(root, error);
    }

    WorkshopTestServer(const WorkshopTestServer&) = delete;
    WorkshopTestServer& operator=(const WorkshopTestServer&) = delete;
};

HttpReply Upload(const TestUser& user, const std::string& body,
                 const std::string& request_id, const std::string& path = "") {
    const std::string file = TempBodyFile(request_id, body);
    return Curl("POST", "/workshop/mods" + path,
                CookieHeader(user) + "-H 'X-Request-Id: " + request_id +
                    "' --data-binary @" + file);
}

HttpReply SmallPost(const TestUser& user, const std::string& path,
                    const std::string& body, const std::string& extra = "") {
    const std::string file = TempBodyFile("small", body);
    return Curl("POST", path,
                CookieHeader(user) + extra + " --data-binary @" + file);
}

HttpReply BarePost(const std::string& path, const std::string& body,
                   const std::string& extra) {
    const std::string file = TempBodyFile("bare", body);
    return Curl("POST", path, extra + " --data-binary @" + file);
}

/** The free Get: a POST with no body. */
HttpReply Acquire(const TestUser& user, const std::string& mod_id) {
    return Curl("POST", "/workshop/mods/" + mod_id + "/acquire",
                CookieHeader(user));
}

/** Publish `mod_id` and flag it as needing an entitlement. */
void PublishLocked(const std::string& mod_id) {
    REQUIRE(Database::Get()
                .Exec("UPDATE workshop_mods SET visibility = 'public', "
                      "status = 'published', entitlement_required = 1 "
                      "WHERE mod_id = ?;",
                      {mod_id})
                .has_value());
}

/** An owner's public visibility change, which lands a row in review. */
HttpReply MakePublic(const TestUser& owner, const std::string& mod_id) {
    return SmallPost(owner, "/workshop/mods/" + mod_id + "/visibility",
                     json{{"visibility", "public"}}.dump());
}

const std::string kScriptAuth =
    "-H 'Authorization: Bearer review-token' "
    "-H 'Content-Type: application/json'";

/** A script-route call: the review token and a JSON body, no session. */
HttpReply ScriptPost(const std::string& path, const json& body) {
    return BarePost(path, body.dump(), kScriptAuth);
}

/** A new version of an existing mod. */
HttpReply PutVersion(const TestUser& owner, const std::string& mod_id,
                     const std::string& version, const std::string& request_id) {
    const std::string file =
        TempBodyFile(request_id, BundleBody(mod_id, version));
    return Curl("PUT", "/workshop/mods/" + mod_id,
                CookieHeader(owner) + "-H 'X-Request-Id: " + request_id +
                    "' --data-binary @" + file);
}

HttpReply SetVisibilityTo(const TestUser& owner, const std::string& mod_id,
                          const std::string& visibility) {
    return SmallPost(owner, "/workshop/mods/" + mod_id + "/visibility",
                     json{{"visibility", visibility}}.dump());
}

HttpReply Approve(const TestUser& operator_user, const std::string& mod_id) {
    return Curl("POST", "/workshop/moderation/items/" + mod_id + "/approve",
                CookieHeader(operator_user));
}

/** True when the review queue the operator reads lists `mod_id`. */
bool QueueHas(const TestUser& operator_user, const std::string& mod_id) {
    const HttpReply queue =
        Curl("GET", "/workshop/moderation/queue", CookieHeader(operator_user));
    REQUIRE(queue.status == 200);
    const json queue_body = json::parse(queue.body);
    for (const json& item : queue_body.at("items")) {
        if (item["mod_id"] == mod_id) return true;
    }
    return false;
}

/** The list item for `mod_id`, or a null json when the list omits it. */
json ListedItem(const json& list_body, const std::string& mod_id) {
    for (const json& item : list_body["items"]) {
        if (item["mod_id"] == mod_id) return item;
    }
    return json();
}

/** Stage `local_ids` from `server` and answer the cached total. */
std::uintmax_t StageMods(WorkshopTestServer& server,
                         const std::string& username,
                         const std::vector<std::string>& local_ids) {
    REQUIRE(server.source != nullptr);
    match::modload::ModCache cache(server.source);
    auto lease = cache.AcquireForUsername(username, local_ids);
    REQUIRE(lease.has_value());
    return server.source->CurrentBytes();
}

/**
 * A fresh process's total over the same stage folder.
 *
 * The walk mirrors the folder first, because a boot sweep deletes the orphans
 * it finds and the fixture must not change under the test.
 */
std::uintmax_t FreshWalk(const fs::path& stage, const fs::path& scratch) {
    std::error_code error;
    fs::remove_all(scratch, error);
    fs::create_directories(scratch, error);
    const fs::path mirror = scratch / "stage";
    if (fs::is_directory(stage, error)) {
        fs::copy(stage, mirror,
                 fs::copy_options::recursive | fs::copy_options::copy_symlinks,
                 error);
        REQUIRE_FALSE(error);
    }
    workshop::WorkshopStore store(Database::Get(), {"uni"});
    match::modload::ModSourceConfig config;
    config.stage_dir = mirror;
    config.scratch_dir = scratch / "run";
    match::modload::ModSource fresh(config, &store, nullptr);
    return fresh.CurrentBytes();
}

}  // namespace

TEST_CASE("workshop: disabled answers 404") {
    WorkshopTestServer server("disabled", false);
    const HttpReply reply = Curl("GET", "/workshop/mods");
    CHECK(reply.status == 404);
    CHECK(json::parse(reply.body)["error"] == "disabled");
}

TEST_CASE("workshop: a guest cannot upload") {
    WorkshopTestServer server("guest");
    AuthService auth;
    auto guest = auth.CreateGuestSession();
    REQUIRE(guest.has_value());
    const std::string file = TempBodyFile("guest", BundleBody("guest:mod", "1.0.0"));
    const HttpReply reply = Curl(
        "POST", "/workshop/mods",
        "-H 'Cookie: ws_token=" + guest->token +
            "' -H 'X-Request-Id: guest-1' --data-binary @" + file);
    CHECK(reply.status == 403);
}

TEST_CASE("workshop: an anonymous GET redirects to the root") {
    WorkshopTestServer server("anon");
    const HttpReply list = Curl("GET", "/workshop/mods");
    CHECK(list.status == 302);
    const auto location = list.headers.find("location");
    REQUIRE(location != list.headers.end());
    CHECK(location->second == "/");

    const HttpReply detail = Curl("GET", "/workshop/mods/author:mod");
    CHECK(detail.status == 302);

    // A write keeps the JSON 401; a followed redirect would look like success.
    const HttpReply write = Curl(
        "POST", "/workshop/mods", "-H 'X-Request-Id: anon-1' -d '{}'");
    CHECK(write.status == 401);
}

TEST_CASE("workshop: upload, replay and private detail") {
    WorkshopTestServer server("upload");
    const TestUser owner = RegisterUser("owner");
    const TestUser other = RegisterUser("other");
    const std::string body = BundleBody("author:mod", "1.0.0");

    const HttpReply created = Upload(owner, body, "req-1");
    REQUIRE(created.status == 201);
    const json created_body = json::parse(created.body);
    CHECK(created_body["mod_id"] == "author:mod");
    CHECK(created_body["version"] == "1.0.0");
    CHECK(created_body["visibility"] == "private");
    CHECK(created_body["status"] == "draft");
    CHECK(created_body["owned"] == true);

    const HttpReply replay = Upload(owner, body, "req-1");
    CHECK(replay.status == 200);
    CHECK(json::parse(replay.body)["replayed"] == true);

    const HttpReply own = Curl("GET", "/workshop/mods/author:mod",
                               CookieHeader(owner));
    REQUIRE(own.status == 200);
    const json own_body = json::parse(own.body);
    CHECK(own_body["versions"].size() == 1);
    CHECK(own_body["owner"] == owner.username);
    CHECK(own_body["usernames"].is_array());

    const HttpReply stranger = Curl("GET", "/workshop/mods/author:mod",
                                    CookieHeader(other));
    CHECK(stranger.status == 404);
}

TEST_CASE("workshop: an official id is rejected") {
    WorkshopTestServer server("official");
    const TestUser owner = RegisterUser("official");
    // INFO: official ids are bare; a bundle id carries the publisher, so the
    //       guard must compare the local half or `author:uni` would shadow the
    //       shipped `uni` mod.
    const HttpReply reply =
        Upload(owner, BundleBody("author:uni", "1.0.0"), "req-official");
    CHECK(reply.status == 409);
    CHECK(reply.body.find("official_id") != std::string::npos);

    // A different local id under the same publisher is accepted.
    const HttpReply allowed =
        Upload(owner, BundleBody("author:classic", "1.0.0"), "req-not-official");
    CHECK(allowed.status == 201);
}

TEST_CASE("workshop: public needs review, then other users can read") {
    WorkshopTestServer server("public");
    const TestUser owner = RegisterUser("pubowner");
    const TestUser other = RegisterUser("pubother");
    REQUIRE(Upload(owner, BundleBody("author:public", "1.0.0"), "req-pub").status == 201);

    const HttpReply visibility = SmallPost(
        owner, "/workshop/mods/author:public/visibility",
        json{{"visibility", "public"}}.dump());
    REQUIRE(visibility.status == 200);

    const HttpReply draft = Curl("GET", "/workshop/mods/author:public",
                                 CookieHeader(other));
    CHECK(draft.status == 404);

    const HttpReply review = BarePost(
        "/internal/mods/author:public/review",
        json{{"status", "published"}}.dump(),
        "-H 'Authorization: Bearer review-token' "
        "-H 'Content-Type: application/json'");
    REQUIRE(review.status == 200);

    const HttpReply published = Curl("GET", "/workshop/mods/author:public",
                                     CookieHeader(other));
    REQUIRE(published.status == 200);
    CHECK(json::parse(published.body)["status"] == "published");

    const HttpReply blocked = BarePost(
        "/internal/mods/author:public/review",
        json{{"status", "blocked"}, {"reason", "test block"}}.dump(),
        "-H 'Authorization: Bearer review-token' "
        "-H 'Content-Type: application/json'");
    REQUIRE(blocked.status == 200);
    const HttpReply hidden = Curl("GET", "/workshop/mods/author:public",
                                  CookieHeader(other));
    CHECK(hidden.status == 404);
}

TEST_CASE("workshop: acquire grants the free entitlement once") {
    WorkshopTestServer server("acquire");
    const TestUser owner = RegisterUser("acqowner");
    const TestUser player = RegisterUser("acqplayer");
    const TestUser other = RegisterUser("acqother");
    REQUIRE(Upload(owner, BundleBody("author:free", "1.0.0"), "acq-1").status
            == 201);
    PublishLocked("author:free");

    // INFO: a locked public item still opens, so its page can offer Get.
    const HttpReply locked =
        Curl("GET", "/workshop/mods/author:free", CookieHeader(player));
    REQUIRE(locked.status == 200);
    CHECK(json::parse(locked.body)["owned"] == false);
    CHECK(json::parse(locked.body)["players"] == 0);
    CHECK_FALSE(json::parse(locked.body).contains("price"));

    const HttpReply first = Acquire(player, "author:free");
    REQUIRE(first.status == 200);
    const json first_body = json::parse(first.body);
    CHECK(first_body["schema"] == 2);
    CHECK(first_body["mod_id"] == "author:free");
    CHECK(first_body["owned"] == true);
    CHECK(first_body["players"] == 1);
    CHECK_FALSE(first_body.contains("price"));

    // INFO: a second Get writes nothing and answers the same body.
    const HttpReply second = Acquire(player, "author:free");
    REQUIRE(second.status == 200);
    CHECK(second.body == first.body);

    const auto rows = Database::Get().QueryOne(
        "SELECT COUNT(*) AS c FROM workshop_entitlements "
        "WHERE mod_id = 'author:free';");
    REQUIRE(rows.has_value());
    CHECK(rows->value().Get<int>("c") == 1);

    // INFO: owned flips in both reads, and players is the distinct count.
    const HttpReply list = Curl("GET", "/workshop/mods", CookieHeader(player));
    REQUIRE(list.status == 200);
    json row;
    const json list_body = json::parse(list.body);
    for (const json& item : list_body.at("items")) {
        if (item["mod_id"] == "author:free") row = item;
    }
    REQUIRE(row.is_object());
    CHECK(row["owned"] == true);
    CHECK(row["players"] == 1);

    const HttpReply detail =
        Curl("GET", "/workshop/mods/author:free", CookieHeader(player));
    REQUIRE(detail.status == 200);
    CHECK(json::parse(detail.body)["owned"] == true);
    CHECK(json::parse(detail.body)["players"] == 1);

    // INFO: another player's Get is a second row over the same mod.
    const HttpReply third_party = Acquire(other, "author:free");
    REQUIRE(third_party.status == 200);
    CHECK(json::parse(third_party.body)["players"] == 2);
    const HttpReply after =
        Curl("GET", "/workshop/mods/author:free", CookieHeader(player));
    REQUIRE(after.status == 200);
    CHECK(json::parse(after.body)["players"] == 2);
}

TEST_CASE("workshop: acquire refuses a signed-out caller and a hidden item") {
    WorkshopTestServer server("acquire_guard");
    const TestUser owner = RegisterUser("acqgowner");
    const TestUser player = RegisterUser("acqgplayer");
    REQUIRE(Upload(owner, BundleBody("author:hidden", "1.0.0"), "acqg-1").status
            == 201);

    // INFO: a write keeps its JSON 401, as every other Workshop write does.
    CHECK(Curl("POST", "/workshop/mods/author:hidden/acquire").status == 401);
    // INFO: a private draft answers exactly what a missing id answers.
    CHECK(Acquire(player, "author:hidden").status == 404);
    CHECK(Acquire(player, "author:missing").status == 404);

    // Public but still in review: no published copy to grant.
    REQUIRE(SmallPost(owner, "/workshop/mods/author:hidden/visibility",
                      json{{"visibility", "public"}}.dump())
                .status == 200);
    CHECK(Acquire(player, "author:hidden").status == 404);

    // Published, then taken down: the grant is refused and writes no row.
    REQUIRE(BarePost("/internal/mods/author:hidden/review",
                     json{{"status", "published"}}.dump(),
                     "-H 'Authorization: Bearer review-token' "
                     "-H 'Content-Type: application/json'")
                .status == 200);
    REQUIRE(BarePost("/internal/mods/author:hidden/review",
                     json{{"status", "blocked"}, {"reason", "test block"}}.dump(),
                     "-H 'Authorization: Bearer review-token' "
                     "-H 'Content-Type: application/json'")
                .status == 200);
    CHECK(Acquire(player, "author:hidden").status == 404);
    const auto rows = Database::Get().QueryOne(
        "SELECT COUNT(*) AS c FROM workshop_entitlements "
        "WHERE mod_id = 'author:hidden';");
    REQUIRE(rows.has_value());
    CHECK(rows->value().Get<int>("c") == 0);
}

TEST_CASE("workshop: whitelist admits only the listed usernames") {
    WorkshopTestServer server("whitelist");
    const TestUser owner = RegisterUser("wlowner");
    const TestUser allowed = RegisterUser("wlallowed");
    const TestUser denied = RegisterUser("wldenied");
    REQUIRE(Upload(owner, BundleBody("author:whitelist", "1.0.0"), "req-wl").status == 201);
    REQUIRE(SmallPost(owner, "/workshop/mods/author:whitelist/visibility",
                      json{{"visibility", "whitelist"}}.dump()).status == 200);

    const HttpReply written = SmallPost(
        owner, "/workshop/mods/author:whitelist/access",
        json{{"usernames", json::array({allowed.username})}}.dump());
    REQUIRE(written.status == 200);
    CHECK(json::parse(written.body)["usernames"]
          == json::array({allowed.username}));

    CHECK(Curl("GET", "/workshop/mods/author:whitelist",
               CookieHeader(allowed)).status == 200);
    CHECK(Curl("GET", "/workshop/mods/author:whitelist",
               CookieHeader(denied)).status == 404);

    const HttpReply own = Curl("GET", "/workshop/mods/author:whitelist",
                               CookieHeader(owner));
    REQUIRE(own.status == 200);
    const json own_body = json::parse(own.body);
    REQUIRE(own_body["usernames"].is_array());
    CHECK(own_body["usernames"] == json::array({allowed.username}));
    CHECK_FALSE(own_body.contains("user_ids"));

    // INFO: a player who holds access reads the mod but never the whitelist.
    const HttpReply player = Curl("GET", "/workshop/mods/author:whitelist",
                                  CookieHeader(allowed));
    REQUIRE(player.status == 200);
    CHECK_FALSE(json::parse(player.body).contains("usernames"));

    // INFO: the id-keyed payload is gone; only names are accepted.
    const HttpReply legacy = SmallPost(
        owner, "/workshop/mods/author:whitelist/access",
        R"({"user_ids":[1]})");
    CHECK(legacy.status == 400);
    CHECK(json::parse(legacy.body)["error"] == "bad_json");
}

TEST_CASE("workshop: an unknown username rejects the whole whitelist write") {
    WorkshopTestServer server("whitelist_unknown");
    const TestUser owner = RegisterUser("wlunk");
    const TestUser allowed = RegisterUser("wlunkallowed");
    REQUIRE(Upload(owner, BundleBody("author:unknown", "1.0.0"), "req-unk")
                .status == 201);
    REQUIRE(SmallPost(owner, "/workshop/mods/author:unknown/visibility",
                      json{{"visibility", "whitelist"}}.dump()).status == 200);
    REQUIRE(SmallPost(owner, "/workshop/mods/author:unknown/access",
                      json{{"usernames", json::array({allowed.username})}}.dump())
                .status == 200);
    const std::string missing = UniqueName("no_such_user");

    const HttpReply rejected = SmallPost(
        owner, "/workshop/mods/author:unknown/access",
        json{{"usernames", json::array({allowed.username, missing})}}.dump());
    REQUIRE(rejected.status == 400);
    const json rejected_body = json::parse(rejected.body);
    CHECK(rejected_body["error"] == "user_not_found");
    // INFO: the detail names the account and carries no id.
    CHECK(rejected_body["detail"].get<std::string>().find(missing)
          != std::string::npos);

    // INFO: nothing was written, so the earlier grant still stands.
    CHECK(Curl("GET", "/workshop/mods/author:unknown",
               CookieHeader(allowed)).status == 200);
    const HttpReply own = Curl("GET", "/workshop/mods/author:unknown",
                               CookieHeader(owner));
    REQUIRE(own.status == 200);
    CHECK(json::parse(own.body)["usernames"]
          == json::array({allowed.username}));
}

TEST_CASE("workshop: a whitelist collapses duplicates and holds its cap") {
    WorkshopTestServer server("whitelist_cap");
    const TestUser owner = RegisterUser("wlcap");
    const TestUser allowed = RegisterUser("wlcapallowed");
    // INFO: the cap test needs a full page of entries under the small-body
    //       limit, so the account gets a short unique name.
    const std::string short_name =
        "wc" + std::to_string(static_cast<unsigned>(getpid()) % 10000);
    REQUIRE(Database::Get()
                .Exec("UPDATE users SET username = ? WHERE username = ?;",
                      {short_name, allowed.username})
                .has_value());
    REQUIRE(Upload(owner, BundleBody("author:cap", "1.0.0"), "req-cap")
                .status == 201);

    // INFO: a case variant of the same account is one grant, under the stored
    //       spelling, and a full page of repeats still passes the cap.
    json repeated = json::array();
    for (int i = 0; i < 511; ++i) repeated.push_back(short_name);
    repeated.push_back(UpperName(short_name));
    const HttpReply collapsed = SmallPost(
        owner, "/workshop/mods/author:cap/access",
        json{{"usernames", repeated}}.dump());
    REQUIRE(collapsed.status == 200);
    CHECK(json::parse(collapsed.body)["usernames"]
          == json::array({short_name}));

    json over = json::array();
    for (int i = 0; i < 513; ++i) over.push_back(short_name);
    const HttpReply too_many = SmallPost(
        owner, "/workshop/mods/author:cap/access",
        json{{"usernames", over}}.dump());
    CHECK(too_many.status == 400);
    CHECK(json::parse(too_many.body)["error"] == "too_many");
}

TEST_CASE("workshop: a renamed account resolves by its current username") {
    WorkshopTestServer server("whitelist_rename");
    const TestUser owner = RegisterUser("wlren");
    const TestUser invited = RegisterUser("wlreninvited");
    REQUIRE(Upload(owner, BundleBody("author:rename", "1.0.0"), "req-ren")
                .status == 201);
    REQUIRE(SmallPost(owner, "/workshop/mods/author:rename/access",
                      json{{"usernames", json::array({invited.username})}}.dump())
                .status == 200);

    const std::string renamed = UniqueName("wlrenmoved");
    auto moved = Database::Get().Exec(
        "UPDATE users SET username = ? WHERE username = ?;",
        {renamed, invited.username});
    REQUIRE(moved.has_value());

    // INFO: the stored id still answers; the reply shows the current name.
    const HttpReply own = Curl("GET", "/workshop/mods/author:rename",
                               CookieHeader(owner));
    REQUIRE(own.status == 200);
    CHECK(json::parse(own.body)["usernames"] == json::array({renamed}));

    // INFO: the name that no longer exists is rejected like any unknown one.
    const HttpReply stale = SmallPost(
        owner, "/workshop/mods/author:rename/access",
        json{{"usernames", json::array({invited.username})}}.dump());
    CHECK(stale.status == 400);
    CHECK(json::parse(stale.body)["error"] == "user_not_found");

    const HttpReply fresh = SmallPost(
        owner, "/workshop/mods/author:rename/access",
        json{{"usernames", json::array({renamed})}}.dump());
    CHECK(fresh.status == 200);
}

TEST_CASE("workshop: a deleted account leaves the owner reply") {
    WorkshopTestServer server("whitelist_deleted");
    const TestUser owner = RegisterUser("wldel");
    const TestUser invited = RegisterUser("wldelinvited");
    REQUIRE(Upload(owner, BundleBody("author:deleted", "1.0.0"), "req-del")
                .status == 201);
    REQUIRE(SmallPost(owner, "/workshop/mods/author:deleted/access",
                      json{{"usernames", json::array({invited.username})}}.dump())
                .status == 200);

    auto removed = Database::Get().Exec(
        "DELETE FROM users WHERE username = ?;", {invited.username});
    REQUIRE(removed.has_value());

    // INFO: the access row keeps the id, but no row can name it, so the reply
    //       drops it instead of leaking a sequential id.
    const HttpReply own = Curl("GET", "/workshop/mods/author:deleted",
                               CookieHeader(owner));
    REQUIRE(own.status == 200);
    CHECK(json::parse(own.body)["usernames"].empty());

    const HttpReply again = SmallPost(
        owner, "/workshop/mods/author:deleted/access",
        json{{"usernames", json::array({invited.username})}}.dump());
    CHECK(again.status == 400);
    CHECK(json::parse(again.body)["error"] == "user_not_found");
}

TEST_CASE("workshop: a non-owner cannot update or delete") {
    WorkshopTestServer server("owner");
    const TestUser owner = RegisterUser("own");
    const TestUser other = RegisterUser("notown");
    REQUIRE(Upload(owner, BundleBody("author:owned", "1.0.0"), "req-own").status == 201);

    const std::string second = BundleBody("author:owned", "1.1.0");
    const std::string file = TempBodyFile("second", second);
    const HttpReply update = Curl(
        "PUT", "/workshop/mods/author:owned",
        CookieHeader(other) + "-H 'X-Request-Id: req-second' --data-binary @" + file);
    CHECK(update.status == 404);

    const HttpReply removed =
        Curl("DELETE", "/workshop/mods/author:owned", CookieHeader(other));
    CHECK(removed.status == 404);
}

TEST_CASE("workshop: quota rejects the second large upload") {
    WorkshopTestServer server("quota");
    const TestUser owner = RegisterUser("quota");
    const std::string large = BundleBody("author:large", "1.0.0", 800 * 1024);
    CHECK(large.size() > 1024 * 1024);
    const HttpReply first = Upload(owner, large, "req-large-1");
    REQUIRE(first.status == 201);
    const HttpReply second =
        Upload(owner, BundleBody("author:large2", "1.0.0", 800 * 1024),
               "req-large-2");
    CHECK(second.status == 413);
}

TEST_CASE("workshop: a version over the stage budget is rejected") {
    WorkshopTestServer server("stagecap", true, 1024 * 1024);
    const TestUser owner = RegisterUser("stagecap");
    REQUIRE(Upload(owner, BundleBody("author:big", "1.0.0"), "req-big-1").status
            == 201);

    server.fake_used = 1024 * 1024;
    const std::string second = BundleBody("author:big", "1.1.0", 100 * 1024);
    const std::string file = TempBodyFile("stagecap", second);
    const HttpReply reply = Curl(
        "PUT", "/workshop/mods/author:big",
        CookieHeader(owner) + "-H 'X-Request-Id: req-big-2' --data-binary @" + file);
    REQUIRE(reply.status == 413);
    const json body = json::parse(reply.body);
    CHECK(body["error"] == "quota");
    CHECK(body["detail"].get<std::string>().find("stage") != std::string::npos);

    const HttpReply detail = Curl("GET", "/workshop/mods/author:big",
                                  CookieHeader(owner));
    REQUIRE(detail.status == 200);
    CHECK(json::parse(detail.body)["version"] == "1.0.0");
    CHECK_FALSE(HasVersionObject(server.root, "1.1.0"));
    CHECK(server.measures >= 1);
}

TEST_CASE("workshop: a version inside the stage budget is stored") {
    WorkshopTestServer server("stagepass", true, 1024 * 1024);
    const TestUser owner = RegisterUser("stagepass");
    REQUIRE(Upload(owner, BundleBody("author:room", "1.0.0"), "req-room-1").status
            == 201);

    const std::string second = BundleBody("author:room", "1.1.0", 100 * 1024);
    const std::string file = TempBodyFile("stagepass", second);
    const HttpReply reply = Curl(
        "PUT", "/workshop/mods/author:room",
        CookieHeader(owner) + "-H 'X-Request-Id: req-room-2' --data-binary @" + file);
    REQUIRE(reply.status == 200);

    const HttpReply detail = Curl("GET", "/workshop/mods/author:room",
                                  CookieHeader(owner));
    REQUIRE(detail.status == 200);
    CHECK(json::parse(detail.body)["version"] == "1.1.0");
    CHECK(server.measures >= 1);
}

TEST_CASE("workshop: a replaced copy frees its stage bytes") {
    WorkshopTestServer server("stagesub", true, 1024 * 1024);
    const TestUser owner = RegisterUser("stagesub");
    const std::uintmax_t replaced = DecodedSize("author:swap", 200 * 1024);
    REQUIRE(Upload(owner, BundleBody("author:swap", "1.0.0", 200 * 1024),
                   "req-swap-1").status == 201);

    // INFO: the budget is full and the copy this publish replaces holds most
    //       of it, so the small new version still fits.
    server.fake_used = 1024 * 1024;
    server.fake_copy = replaced;
    const std::string second = BundleBody("author:swap", "1.1.0");
    const std::string file = TempBodyFile("stagesub", second);
    const HttpReply reply = Curl(
        "PUT", "/workshop/mods/author:swap",
        CookieHeader(owner) + "-H 'X-Request-Id: req-swap-2' --data-binary @" + file);
    CHECK(reply.status == 200);
    CHECK(json::parse(reply.body)["version"] == "1.1.0");
}

TEST_CASE("workshop: the stage budget boundary is exact") {
    constexpr std::uintmax_t kCap = 64 * 1024;
    WorkshopTestServer server("stageedge", true, kCap);
    const TestUser owner = RegisterUser("stageedge");
    const std::string id = "author:edge";
    const std::size_t filler = 1024;
    const std::uintmax_t incoming = DecodedSize(id, filler);
    REQUIRE(incoming < kCap);

    // INFO: the first copy fills the budget to its last byte.
    server.fake_used = kCap - incoming;
    const HttpReply fits = Upload(owner, BundleBody(id, "1.0.0", filler),
                                  "req-edge-1");
    CHECK(fits.status == 201);

    // INFO: used - replaced + incoming == cap fits, so the bytes of the copy
    //       this publish replaces are credited, not only the new ones.
    server.fake_copy = incoming;
    server.fake_used = kCap;
    const std::string second = BundleBody(id, "1.1.0", filler);
    const std::string at_file = TempBodyFile("stageedge", second);
    const HttpReply at_cap = Curl(
        "PUT", "/workshop/mods/author:edge",
        CookieHeader(owner) + "-H 'X-Request-Id: req-edge-2' --data-binary @"
            + at_file);
    CHECK(at_cap.status == 200);

    server.fake_used = kCap + 1;
    const std::string third = BundleBody(id, "1.2.0", filler);
    const std::string over_file = TempBodyFile("stageedge", third);
    const HttpReply over = Curl(
        "PUT", "/workshop/mods/author:edge",
        CookieHeader(owner) + "-H 'X-Request-Id: req-edge-3' --data-binary @"
            + over_file);
    CHECK(over.status == 413);
}

TEST_CASE("workshop: the budget reads the cached stage total") {
    constexpr std::uintmax_t kCap = 256 * 1024;
    WorkshopTestServer server("stagecached", true, kCap, true);
    REQUIRE(server.source != nullptr);
    const TestUser owner = RegisterUser("stagecached");
    const std::size_t filler = 1024;
    // INFO: two ids of the same length, so the second bundle is one byte more.
    const std::uintmax_t incoming = DecodedSize("author:fa", filler);
    const std::uintmax_t over = DecodedSize("author:fb", filler + 1);
    REQUIRE(over == incoming + 1);
    const std::size_t pad_filler = static_cast<std::size_t>(
        kCap - incoming - DecodedSize("author:pad", 0));

    REQUIRE(Upload(owner, BundleBody("author:pad", "1.0.0", pad_filler),
                   "req-cached-1").status == 201);
    // INFO: only a public, published row keeps a staged copy.
    MarkPersistent("author:pad");
    const std::uintmax_t staged = StageMods(server, owner.username, {"pad"});
    REQUIRE(staged == kCap - incoming);

    // INFO: exactly the ceiling fits, and the request opened no meta file and
    //       walked no folder.
    ResetStageBudgetWorkForTests();
    const HttpReply fits = Upload(owner, BundleBody("author:fa", "1.0.0", filler),
                                  "req-cached-2");
    CHECK(fits.status == 201);
    CHECK(StageBudgetWorkForTests().meta_reads == 0);
    CHECK(StageBudgetWorkForTests().directory_walks == 0);

    // INFO: one byte over the ceiling rejects with the unchanged 413 shape.
    ResetStageBudgetWorkForTests();
    const HttpReply refused = Upload(
        owner, BundleBody("author:fb", "1.0.0", filler + 1), "req-cached-3");
    REQUIRE(refused.status == 413);
    CHECK(json::parse(refused.body)["error"] == "quota");
    CHECK(json::parse(refused.body)["detail"].get<std::string>().find("stage")
          != std::string::npos);
    CHECK(StageBudgetWorkForTests().meta_reads == 0);
    CHECK(StageBudgetWorkForTests().directory_walks == 0);
}

TEST_CASE("workshop: a replaced copy stops counting at the stage total") {
    WorkshopTestServer server("stagedrift", true, 1024 * 1024, true);
    const TestUser owner = RegisterUser("stagedrift");
    REQUIRE(Upload(owner, BundleBody("author:drift", "1.0.0"), "req-drift-1")
                .status == 201);
    MarkPersistent("author:drift");
    const std::uintmax_t staged = StageMods(server, owner.username, {"drift"});
    REQUIRE(staged > 0);
    CHECK(FreshWalk(server.root / "staging", server.root / "fresh") == staged);

    const std::string file = TempBodyFile("drift", BundleBody("author:drift", "1.1.0"));
    const HttpReply second = Curl(
        "PUT", "/workshop/mods/author:drift",
        CookieHeader(owner) + "-H 'X-Request-Id: req-drift-2' --data-binary @"
            + file);
    REQUIRE(second.status == 200);
    // INFO: v1 stopped being current at the commit, so the total drops it at
    //       once instead of carrying it until the next boot.
    CHECK(server.source->CurrentBytes() == 0);
    CHECK(FreshWalk(server.root / "staging", server.root / "fresh") == 0);
}

TEST_CASE("workshop: a deleted mod stops counting at the stage total") {
    WorkshopTestServer server("stagedelete", true, 1024 * 1024, true);
    const TestUser owner = RegisterUser("stagedelete");
    REQUIRE(Upload(owner, BundleBody("author:gone", "1.0.0"), "req-gone-1")
                .status == 201);
    MarkPersistent("author:gone");
    REQUIRE(StageMods(server, owner.username, {"gone"}) > 0);

    const HttpReply removed =
        Curl("DELETE", "/workshop/mods/author:gone", CookieHeader(owner));
    REQUIRE(removed.status == 200);
    CHECK(server.source->CurrentBytes() == 0);
    CHECK(FreshWalk(server.root / "staging", server.root / "fresh") == 0);
}

TEST_CASE("workshop: an unpublished copy stops counting at the stage total") {
    WorkshopTestServer server("stagehide", true, 1024 * 1024, true);
    const TestUser owner = RegisterUser("stagehide");
    REQUIRE(Upload(owner, BundleBody("author:hide", "1.0.0"), "req-hide-1")
                .status == 201);
    MarkPersistent("author:hide");
    REQUIRE(StageMods(server, owner.username, {"hide"}) > 0);

    const HttpReply hidden = SmallPost(
        owner, "/workshop/mods/author:hide/visibility", R"({"visibility":"private"})");
    REQUIRE(hidden.status == 200);
    CHECK(server.source->CurrentBytes() == 0);
    CHECK(FreshWalk(server.root / "staging", server.root / "fresh") == 0);
}

TEST_CASE("workshop: a review decides whether the copy counts") {
    WorkshopTestServer server("stagereview", true, 1024 * 1024, true);
    const TestUser owner = RegisterUser("stagereview");
    REQUIRE(Upload(owner, BundleBody("author:rev", "1.0.0"), "req-rev-1").status
            == 201);
    MarkPersistent("author:rev");
    const std::uintmax_t staged = StageMods(server, owner.username, {"rev"});
    REQUIRE(staged > 0);
    CHECK(FreshWalk(server.root / "staging", server.root / "fresh") == staged);

    const std::uint64_t before = server.source->Generation();
    const HttpReply blocked = SmallPost(
        owner, "/internal/mods/author:rev/review",
        R"({"status":"blocked","reason":"test block"})",
        " -H 'Authorization: Bearer review-token'");
    REQUIRE(blocked.status == 200);
    // INFO: the copy is retired only after the registry change is visible.
    CHECK(server.stale_retire == 0);
    CHECK(server.retire_generation > before);
    CHECK(server.source->CurrentBytes() == 0);
    CHECK(FreshWalk(server.root / "staging", server.root / "fresh") == 0);

    // INFO: publishing it again names the copy that is still on disk. A blocked
    //       item goes back to draft first, so approve is the only publish step.
    const HttpReply reopened = SmallPost(
        owner, "/internal/mods/author:rev/review",
        R"({"status":"draft","reason":"test reopen"})",
        " -H 'Authorization: Bearer review-token'");
    REQUIRE(reopened.status == 200);
    const HttpReply restored = SmallPost(
        owner, "/internal/mods/author:rev/review", R"({"status":"published"})",
        " -H 'Authorization: Bearer review-token'");
    REQUIRE(restored.status == 200);
    CHECK(server.source->CurrentBytes() == staged);
    CHECK(FreshWalk(server.root / "staging", server.root / "fresh") == staged);
}

TEST_CASE("workshop: a rollback counts the version it points at") {
    WorkshopTestServer server("stagerollback", true, 1024 * 1024, true);
    const TestUser owner = RegisterUser("stagerollback");
    const std::string id = "author:roll";
    REQUIRE(Upload(owner, BundleBody(id, "1.0.0"), "req-roll-1").status == 201);
    MarkPersistent(id);
    const std::uintmax_t first = StageMods(server, owner.username, {"roll"});
    REQUIRE(first > 0);

    const std::string file = TempBodyFile("roll", BundleBody(id, "1.1.0"));
    const HttpReply second = Curl(
        "PUT", "/workshop/mods/author:roll",
        CookieHeader(owner) + "-H 'X-Request-Id: req-roll-2' --data-binary @"
            + file);
    REQUIRE(second.status == 200);
    CHECK(server.source->CurrentBytes() == 0);
    MarkPersistent(id);
    const std::uintmax_t moved = StageMods(server, owner.username, {"roll"});
    REQUIRE(moved > 0);
    const std::string second_hash = RegisteredHash(id);

    const std::uint64_t before = server.source->Generation();
    const HttpReply rolled = SmallPost(
        owner, "/internal/mods/author:roll/rollback",
        R"({"version":"1.0.0","reason":"test rollback"})",
        " -H 'Authorization: Bearer review-token'");
    REQUIRE(rolled.status == 200);
    CHECK(server.stale_retire == 0);
    CHECK(server.retire_generation > before);
    CHECK(server.source->StagedCopyBytes("roll", "1.1.0", second_hash) == 0);
    // INFO: a rollback serves other bytes, so the item waits in review; the
    //       approve path publishes it and names the older copy again.
    CHECK(StatusOf(id) == "draft");
    REQUIRE(SmallPost(owner, "/internal/mods/author:roll/review",
                      R"({"status":"published"})",
                      " -H 'Authorization: Bearer review-token'")
                .status == 200);
    // INFO: v1 still sits on disk, so the rollback counts it again.
    CHECK(server.source->CurrentBytes() == first);
    CHECK(FreshWalk(server.root / "staging", server.root / "fresh") == first);
}

TEST_CASE("workshop: an identical re-upload drops its copy") {
    WorkshopTestServer server("stagesame", true, 1024 * 1024, true);
    const TestUser owner = RegisterUser("stagesame");
    REQUIRE(Upload(owner, BundleBody("author:same", "1.0.0"), "req-same-1")
                .status == 201);
    MarkPersistent("author:same");
    REQUIRE(StageMods(server, owner.username, {"same"}) > 0);

    const std::string file =
        TempBodyFile("same", BundleBody("author:same", "1.0.0"));
    const std::uint64_t before = server.source->Generation();
    const HttpReply again = Curl(
        "PUT", "/workshop/mods/author:same",
        CookieHeader(owner) + "-H 'X-Request-Id: req-same-2' --data-binary @"
            + file);
    REQUIRE(again.status == 200);
    // INFO: the row goes back to draft even though the bytes did not change.
    CHECK(server.stale_retire == 0);
    CHECK(server.retire_generation > before);
    CHECK(server.source->CurrentBytes() == 0);
    CHECK(FreshWalk(server.root / "staging", server.root / "fresh") == 0);
}

TEST_CASE("workshop: delete withdraws the mod") {
    WorkshopTestServer server("delete");
    const TestUser owner = RegisterUser("delowner");
    REQUIRE(Upload(owner, BundleBody("author:delete", "1.0.0"), "req-del").status == 201);
    const HttpReply removed =
        Curl("DELETE", "/workshop/mods/author:delete", CookieHeader(owner));
    REQUIRE(removed.status == 200);
    CHECK(Curl("GET", "/workshop/mods/author:delete",
               CookieHeader(owner)).status == 404);
}

TEST_CASE("workshop: list reply is schema 2 with identity and art urls") {
    WorkshopTestServer server("identity_list");
    (void)Database::Get().Exec("DELETE FROM workshop_mods;");
    const TestUser owner = RegisterUser("idowner");
    const TestUser other = RegisterUser("idother");
    const std::string capsule = workshop_test::MakePng(160, 90, 12);
    const std::string shot = workshop_test::MakePng(320, 180, 20);

    const HttpReply created = Upload(
        owner,
        BundleBodyWithArt("author:arty", "1.0.0", "Arty Pack",
                          {{"workshop/capsule.png", capsule},
                           {"workshop/gallery/01.png", shot}}),
        "id-1");
    REQUIRE(created.status == 201);
    const json created_body = json::parse(created.body);
    CHECK(created_body["name"] == "Arty Pack");

    const HttpReply bare = Upload(
        owner, BundleBody("author:plain", "1.0.0"), "id-2");
    REQUIRE(bare.status == 201);

    const HttpReply list = Curl("GET", "/workshop/mods", CookieHeader(owner));
    REQUIRE(list.status == 200);
    const json body = json::parse(list.body);
    CHECK(body["schema"] == 2);
    CHECK(body["total"] == 2);
    CHECK(body["page"] == 1);
    CHECK(body["page_size"] == 2);
    REQUIRE(body["items"].is_array());
    CHECK_FALSE(body.contains("mods"));

    json arty;
    json plain;
    for (const json& item : body["items"]) {
        if (item["mod_id"] == "author:arty") arty = item;
        if (item["mod_id"] == "author:plain") plain = item;
    }
    REQUIRE(arty.is_object());
    CHECK(arty["name"] == "Arty Pack");
    CHECK(arty["summary"] == "A pack for tests.");
    // INFO: the shown author is the account, never the bundle string.
    CHECK(arty["author"]["username"] == owner.username);
    CHECK(arty["credits"] == "bundle claims to be someone else");
    CHECK(arty["tags"].is_array());
    CHECK(arty["capsule_url"].get<std::string>().starts_with("/workshop/mods/author:arty/art/"));
    CHECK(arty["needs_identity"] == false);
    CHECK(arty["version"] == "1.0.0");

    // INFO: no manifest name and no capsule: the id and the generated capsule show.
    REQUIRE(plain.is_object());
    CHECK(plain["name"] == "author:plain");
    CHECK(plain["capsule_url"].is_null());
    CHECK(plain["credits"].is_null());
    CHECK(plain["needs_identity"] == true);

    const HttpReply item = Curl("GET", "/workshop/mods/author:arty", CookieHeader(owner));
    REQUIRE(item.status == 200);
    const json item_body = json::parse(item.body);
    CHECK(item_body["description_md"] == "A pack for tests.");
    REQUIRE(item_body["gallery_urls"].size() == 1);
    CHECK(item_body["versions"].size() == 1);

    // INFO: the art route serves the bundle bytes to the owner and hides them
    //       from a user who may not see a private mod.
    const std::string capsule_url = arty["capsule_url"].get<std::string>();
    const HttpReply art = Curl("GET", capsule_url, CookieHeader(owner));
    CHECK(art.status == 200);
    CHECK(art.headers.find("content-type")->second == "image/png");
    CHECK(art.body == capsule);
    CHECK(Curl("GET", capsule_url, CookieHeader(other)).status == 404);
    // INFO: a hash the row does not name is not served, whatever the bundle holds.
    CHECK(Curl("GET", "/workshop/mods/author:arty/art/" + std::string(64, '0'),
               CookieHeader(owner)).status == 404);
}

TEST_CASE("workshop: bad art is refused before anything is stored") {
    WorkshopTestServer server("identity_art");
    const TestUser owner = RegisterUser("badart");
    const HttpReply wrong = Upload(
        owner,
        BundleBodyWithArt("author:badart", "1.0.0", "Bad Art",
                          {{"workshop/capsule.png", workshop_test::MakePng(160, 80, 8)}}),
        "bad-1");
    CHECK(wrong.status == 422);
    const json wrong_body = json::parse(wrong.body);
    CHECK(wrong_body["error"] == "invalid_art");
    CHECK(wrong_body["detail"].get<std::string>().starts_with("workshop/capsule.png: wrong_size"));
    CHECK(Curl("GET", "/workshop/mods/author:badart", CookieHeader(owner)).status == 404);
    // INFO: a refused picture must leave no object, not even the directory the
    //       object store would create on a write.
    CHECK_FALSE(fs::exists(server.root / "workshop"));
    std::size_t entries = 0;
    std::error_code walk_error;
    for (fs::recursive_directory_iterator it(server.root, walk_error), end;
         !walk_error && it != end; it.increment(walk_error)) {
        ++entries;
    }
    CHECK_FALSE(walk_error);
    CHECK(entries == 0);
}

TEST_CASE("workshop: list filters and sorts on the server and reports tag facets") {
    WorkshopTestServer server("list_params");
    (void)Database::Get().Exec("DELETE FROM workshop_mods;");
    const TestUser owner = RegisterUser("listowner");
    const TestUser viewer = RegisterUser("listviewer");
    const auto publish = [&](const std::string& id, const std::string& name,
                             const std::vector<std::string>& tags, bool is_public) {
        REQUIRE(Upload(owner, BundleBodyWithArt(id, "1.0.0", name, {}, tags), id).status ==
                201);
        if (!is_public) return;
        REQUIRE(SmallPost(owner, "/workshop/mods/" + id + "/visibility",
                          json{{"visibility", "public"}}.dump()).status == 200);
        // INFO: a public upload waits for review; only a published row lists.
        REQUIRE(BarePost("/internal/mods/" + id + "/review",
                         json{{"status", "published"}}.dump(),
                         "-H 'Authorization: Bearer review-token' "
                         "-H 'Content-Type: application/json'").status == 200);
    };
    publish("author:gamma", "Gamma Pack", {"art"}, true);
    publish("author:alpha", "Alpha Pack", {"cards", "chaos"}, true);
    publish("author:beta", "Beta Pack", {"cards"}, true);
    publish("author:draft", "Draft Pack", {"cards"}, false);

    const auto ids = [](const json& body) {
        std::vector<std::string> out;
        for (const json& item : body["items"]) out.push_back(item["mod_id"]);
        return out;
    };
    const auto get = [&](const TestUser& who, const std::string& query) {
        const HttpReply reply = Curl("GET", "/workshop/mods" + query, CookieHeader(who));
        REQUIRE(reply.status == 200);
        return json::parse(reply.body);
    };
    using Ids = std::vector<std::string>;

    // INFO: sort=name is alphabetical; a stranger sees no draft.
    const json by_name = get(viewer, "?scope=browse&sort=name");
    CHECK(ids(by_name) == Ids{"author:alpha", "author:beta", "author:gamma"});
    CHECK(by_name["total"] == 3);

    CHECK(ids(get(viewer, "?scope=browse&sort=name&tag=cards")) ==
          Ids{"author:alpha", "author:beta"});
    CHECK(ids(get(viewer, "?scope=browse&q=GAMMA")) == Ids{"author:gamma"});
    // INFO: the search also reads the author username and the tags.
    CHECK(get(viewer, "?scope=browse&q=listowner")["total"] == 3);
    CHECK(ids(get(viewer, "?scope=browse&q=chaos")) == Ids{"author:alpha"});
    CHECK(get(viewer, "?scope=browse&tag=nope")["items"].empty());

    // INFO: facets count the whole scope, before tag and search narrow it.
    const json facets = get(viewer, "?scope=browse&tag=art")["facets"]["tags"];
    REQUIRE(facets.size() == 3);
    CHECK(facets[0]["tag"] == "cards");
    CHECK(facets[0]["count"] == 2);

    // INFO: Your files lists every own row, any status; browse hides the draft.
    CHECK(get(owner, "?scope=mine")["total"] == 4);
    CHECK(get(owner, "?scope=browse")["total"] == 3);
    CHECK(get(viewer, "?scope=mine")["total"] == 0);

    // INFO: no params keeps the old reply; an unknown sort is refused.
    CHECK(get(owner, "")["total"] == 4);
    CHECK(Curl("GET", "/workshop/mods?sort=random", CookieHeader(viewer)).status == 400);
}

TEST_CASE("workshop: browse pages with a stable order and reports total") {
    WorkshopTestServer server("list_paging");
    (void)Database::Get().Exec("DELETE FROM workshop_mods;");
    const TestUser owner = RegisterUser("pageowner");
    const TestUser viewer = RegisterUser("pageviewer");
    // INFO: five public published rows, ids a..e, named so `name` order is a..e.
    const std::vector<std::string> letters = {"a", "b", "c", "d", "e"};
    for (const std::string& letter : letters) {
        const std::string id = "author:page" + letter;
        REQUIRE(Upload(owner, BundleBodyWithArt(id, "1.0.0", "Page " + letter, {}, {"cards"}), id)
                    .status == 201);
        REQUIRE(SmallPost(owner, "/workshop/mods/" + id + "/visibility",
                          json{{"visibility", "public"}}.dump()).status == 200);
        REQUIRE(BarePost("/internal/mods/" + id + "/review",
                         json{{"status", "published"}}.dump(),
                         "-H 'Authorization: Bearer review-token' "
                         "-H 'Content-Type: application/json'").status == 200);
    }
    const auto get = [&](const std::string& query) {
        const HttpReply reply = Curl("GET", "/workshop/mods" + query, CookieHeader(viewer));
        REQUIRE(reply.status == 200);
        return json::parse(reply.body);
    };
    const auto ids = [](const json& body) {
        std::vector<std::string> out;
        for (const json& item : body["items"]) out.push_back(item["mod_id"]);
        return out;
    };
    using Ids = std::vector<std::string>;

    const json first = get("?scope=browse&sort=name&page=1&page_size=2");
    CHECK(ids(first) == Ids{"author:pagea", "author:pageb"});
    CHECK(first["total"] == 5);
    CHECK(first["page"] == 1);
    CHECK(first["page_size"] == 2);
    CHECK(ids(get("?scope=browse&sort=name&page=2&page_size=2")) ==
          Ids{"author:pagec", "author:paged"});
    CHECK(ids(get("?scope=browse&sort=name&page=3&page_size=2")) == Ids{"author:pagee"});

    // INFO: a page past the end answers with the last page and says which.
    const json past = get("?scope=browse&sort=name&page=99&page_size=2");
    CHECK(past["page"] == 3);
    CHECK(ids(past) == Ids{"author:pagee"});

    // INFO: the filters keep working under paging: total is the matched count.
    const json tagged = get("?scope=browse&tag=cards&sort=name&page_size=2");
    CHECK(tagged["total"] == 5);
    CHECK(get("?scope=browse&tag=nope&page_size=2")["total"] == 0);

    // INFO: the server cuts a size above 48; a bad number is refused.
    CHECK(get("?scope=browse&page_size=500")["page_size"] == 48);
    CHECK(Curl("GET", "/workshop/mods?page=0", CookieHeader(viewer)).status == 400);
    CHECK(Curl("GET", "/workshop/mods?page_size=x", CookieHeader(viewer)).status == 400);

    // INFO: no page param keeps the old reply, every row on page one.
    const json whole = get("?scope=browse");
    CHECK(whole["page"] == 1);
    CHECK(whole["items"].size() == 5);
}

TEST_CASE("workshop: popular ranks by grants inside the range, players by all time") {
    WorkshopTestServer server("list_popular");
    (void)Database::Get().Exec("DELETE FROM workshop_mods;");
    (void)Database::Get().Exec("DELETE FROM workshop_entitlements;");
    const TestUser owner = RegisterUser("popowner");
    const TestUser viewer = RegisterUser("popviewer");
    for (const std::string id : {"author:popold", "author:popnew", "author:popnone"}) {
        REQUIRE(Upload(owner, BundleBodyWithArt(id, "1.0.0", id, {}, {}), id).status == 201);
        REQUIRE(SmallPost(owner, "/workshop/mods/" + id + "/visibility",
                          json{{"visibility", "public"}}.dump()).status == 200);
        REQUIRE(BarePost("/internal/mods/" + id + "/review",
                         json{{"status", "published"}}.dump(),
                         "-H 'Authorization: Bearer review-token' "
                         "-H 'Content-Type: application/json'").status == 200);
    }
    const auto now = static_cast<int>(std::time(nullptr));
    const int day = 24 * 60 * 60;
    int ref = 0;
    const auto grant = [&](const std::string& id, int age_days) {
        REQUIRE(Database::Get().Exec(
                    "INSERT INTO workshop_entitlements (user_id, mod_id, source, ref, "
                    "granted_s) VALUES (?, ?, 'free', ?, ?);",
                    {900000 + ref, id, "pop-" + std::to_string(ref), now - age_days * day})
                    .has_value());
        ++ref;
    };
    // INFO: popold has three grants, all 20 days old; popnew has one, a day old.
    grant("author:popold", 20);
    grant("author:popold", 20);
    grant("author:popold", 20);
    grant("author:popnew", 1);

    const auto order = [&](const std::string& query) {
        const HttpReply reply = Curl("GET", "/workshop/mods" + query, CookieHeader(viewer));
        REQUIRE(reply.status == 200);
        std::vector<std::string> out;
        const json body = json::parse(reply.body);
        for (const json& item : body.at("items")) out.push_back(item["mod_id"]);
        return out;
    };
    using Ids = std::vector<std::string>;

    // INFO: the week sees only popnew's grant. 20 days is inside a month, so
    //       popold's three grants count there and popold leads.
    CHECK(order("?scope=browse&sort=popular&range=week") ==
          Ids{"author:popnew", "author:popold", "author:popnone"});
    CHECK(order("?scope=browse&sort=popular&range=month") ==
          Ids{"author:popold", "author:popnew", "author:popnone"});
    CHECK(order("?scope=browse&sort=popular&range=all") ==
          Ids{"author:popold", "author:popnew", "author:popnone"});
    // INFO: no range on `popular` means the week; `players` ignores the range.
    CHECK(order("?scope=browse&sort=popular") == order("?scope=browse&sort=popular&range=week"));
    CHECK(order("?scope=browse&sort=players&range=week") ==
          Ids{"author:popold", "author:popnew", "author:popnone"});
    CHECK(Curl("GET", "/workshop/mods?sort=popular&range=year", CookieHeader(viewer)).status ==
          400);
}

TEST_CASE("workshop: browse paging keeps one order when timestamps tie") {
    WorkshopTestServer server("list_tiebreak");
    (void)Database::Get().Exec("DELETE FROM workshop_mods;");
    const TestUser owner = RegisterUser("tieowner");
    const TestUser viewer = RegisterUser("tieviewer");
    for (const std::string& letter : {"a", "b", "c", "d"}) {
        const std::string id = "author:tie" + letter;
        REQUIRE(Upload(owner, BundleBodyWithArt(id, "1.0.0", "Tie " + letter, {}, {}), id)
                    .status == 201);
        REQUIRE(SmallPost(owner, "/workshop/mods/" + id + "/visibility",
                          json{{"visibility", "public"}}.dump()).status == 200);
        REQUIRE(BarePost("/internal/mods/" + id + "/review",
                         json{{"status", "published"}}.dump(),
                         "-H 'Authorization: Bearer review-token' "
                         "-H 'Content-Type: application/json'").status == 200);
    }
    // INFO: one update second for every row: the sort alone cannot order them,
    //       so the id breaks the tie and two pages never repeat or skip a row.
    REQUIRE(Database::Get().Exec("UPDATE workshop_mods SET updated_s = 1700000000;").has_value());
    const auto ids = [&](const std::string& query) {
        const HttpReply reply = Curl("GET", "/workshop/mods" + query, CookieHeader(viewer));
        REQUIRE(reply.status == 200);
        std::vector<std::string> out;
        const json body = json::parse(reply.body);
        for (const json& item : body.at("items")) out.push_back(item["mod_id"]);
        return out;
    };
    using Ids = std::vector<std::string>;
    CHECK(ids("?scope=browse&sort=updated&page=1&page_size=2") ==
          Ids{"author:tiea", "author:tieb"});
    CHECK(ids("?scope=browse&sort=updated&page=2&page_size=2") ==
          Ids{"author:tiec", "author:tied"});
}

TEST_CASE("workshop: an empty list still reports a page size") {
    WorkshopTestServer server("empty_list");
    (void)Database::Get().Exec("DELETE FROM workshop_mods;");
    const TestUser user = RegisterUser("emptylist");
    const HttpReply list = Curl("GET", "/workshop/mods", CookieHeader(user));
    REQUIRE(list.status == 200);
    const json body = json::parse(list.body);
    CHECK(body["total"] == 0);
    CHECK(body["page"] == 1);
    CHECK(body["page_size"] == 1);
    REQUIRE(body["items"].is_array());
    CHECK(body["items"].empty());
}

TEST_CASE("workshop: the art route refuses a bad hash and an anonymous call") {
    WorkshopTestServer server("art_guard");
    const TestUser owner = RegisterUser("artguard");
    const std::string capsule = workshop_test::MakePng(160, 90, 9);
    REQUIRE(Upload(owner,
                   BundleBodyWithArt("author:guard", "1.0.0", "Guard",
                                     {{"workshop/capsule.png", capsule}}),
                   "guard-1")
                .status == 201);
    const std::string hash = Sha256Hex(capsule);
    const std::string url = "/workshop/mods/author:guard/art/" + hash;

    // INFO: a GET without a session is a page load, like every other GET.
    CHECK(Curl("GET", url).status == 302);
    // INFO: a short hash, a non-hex 64-character hash, and a traversal attempt
    //       in either segment all answer 404 without reaching a file.
    CHECK(Curl("GET", "/workshop/mods/author:guard/art/" + std::string(63, 'a'),
               CookieHeader(owner)).status == 404);
    CHECK(Curl("GET", "/workshop/mods/author:guard/art/" + std::string(64, 'z'),
               CookieHeader(owner)).status == 404);
    CHECK(Curl("GET", "/workshop/mods/%2e%2e/art/" + hash,
               CookieHeader(owner)).status == 404);
    CHECK(Curl("GET", "/workshop/mods/author:guard/art/%2e%2e%2f%2e%2e",
               CookieHeader(owner)).status == 404);
}

TEST_CASE("workshop: art follows visibility, not entitlement") {
    WorkshopTestServer server("art_gate");
    const TestUser owner = RegisterUser("artgateowner");
    const TestUser invited = RegisterUser("artgateinvited");
    const TestUser stranger = RegisterUser("artgatestranger");
    const std::string capsule = workshop_test::MakePng(160, 90, 9);
    REQUIRE(Upload(owner,
                   BundleBodyWithArt("author:gate", "1.0.0", "Gate",
                                     {{"workshop/capsule.png", capsule}}),
                   "gate-1")
                .status == 201);
    const std::string url =
        "/workshop/mods/author:gate/art/" + Sha256Hex(capsule);

    REQUIRE(SmallPost(owner, "/workshop/mods/author:gate/visibility",
                      R"({"visibility":"whitelist"})")
                .status == 200);
    auto row = Database::Get().QueryOne(
        "SELECT id FROM users WHERE username = ?;", {invited.username});
    REQUIRE(row.has_value());
    REQUIRE(row->has_value());
    const int invited_id = row->value().Get<int>("id");
    REQUIRE(SmallPost(owner, "/workshop/mods/author:gate/access",
                      json{{"usernames", json::array({invited.username})}}.dump())
                .status == 200);

    CHECK(Curl("GET", url, CookieHeader(owner)).status == 200);
    CHECK(Curl("GET", url, CookieHeader(invited)).status == 200);
    CHECK(Curl("GET", url, CookieHeader(stranger)).status == 404);

    // INFO: public and published is enough for the picture while the mod is
    //       locked: the browse grid and the item page draw it before the Get.
    REQUIRE(Database::Get()
                .Exec("UPDATE workshop_mods SET visibility = 'public', "
                      "status = 'published', entitlement_required = 1 "
                      "WHERE mod_id = 'author:gate';")
                .has_value());
    CHECK(Curl("GET", url, CookieHeader(invited)).status == 200);
    CHECK(Curl("GET", url, CookieHeader(stranger)).status == 200);
    REQUIRE(Database::Get()
                .Exec("INSERT OR IGNORE INTO workshop_entitlements "
                      "(user_id, mod_id, source, ref, granted_s) "
                      "VALUES (?, 'author:gate', 'test', 'r', 0);",
                      {invited_id})
                .has_value());
    CHECK(Curl("GET", url, CookieHeader(invited)).status == 200);

    // INFO: a blocked mod is closed to every viewer, the owner included.
    REQUIRE(Database::Get()
                .Exec("UPDATE workshop_mods SET status = 'blocked' "
                      "WHERE mod_id = 'author:gate';")
                .has_value());
    CHECK(Curl("GET", url, CookieHeader(owner)).status == 404);
    CHECK(Curl("GET", url, CookieHeader(invited)).status == 404);
}

TEST_CASE("workshop: art is cached, answers 304 and is never re-parsed") {
    WorkshopTestServer server("art_cache");
    const TestUser owner = RegisterUser("artcache");
    const std::string capsule = workshop_test::MakePng(160, 90, 7);
    const std::string shot = workshop_test::MakePng(320, 180, 20);
    const std::string other_shot = workshop_test::MakePng(320, 180, 8);
    REQUIRE(Upload(owner,
                   BundleBodyWithArt("author:cache", "1.0.0", "Cache",
                                     {{"workshop/capsule.png", capsule},
                                      {"workshop/gallery/01.png", shot},
                                      {"workshop/gallery/02.png", other_shot}}),
                   "cache-1")
                .status == 201);
    const std::string hash = Sha256Hex(capsule);
    const std::string url = "/workshop/mods/author:cache/art/" + hash;
    const std::string gallery_url =
        "/workshop/mods/author:cache/art/" + Sha256Hex(shot);

    const HttpReply art = Curl("GET", url, CookieHeader(owner));
    REQUIRE(art.status == 200);
    CHECK(art.body == capsule);
    CHECK(art.headers.find("content-type")->second == "image/png");
    CHECK(art.headers.find("x-content-type-options")->second == "nosniff");
    const auto etag = art.headers.find("etag");
    REQUIRE(etag != art.headers.end());
    CHECK(etag->second == "\"" + hash + "\"");
    const auto cache = art.headers.find("cache-control");
    REQUIRE(cache != art.headers.end());
    CHECK(cache->second.find("immutable") != std::string::npos);

    // INFO: a gallery hash the row names is served like the capsule.
    const HttpReply gallery = Curl("GET", gallery_url, CookieHeader(owner));
    REQUIRE(gallery.status == 200);
    CHECK(gallery.body == shot);

    // INFO: the ETag is the content hash, so a matching If-None-Match answers
    //       304 with no body.
    const HttpReply unchanged = Curl(
        "GET", url,
        CookieHeader(owner) + "-H 'If-None-Match: \"" + hash + "\"' ");
    CHECK(unchanged.status == 304);
    CHECK(unchanged.body.empty());

    // INFO: remove the stored bundle. A second request for the same hash still
    //       answers 200 from the cache, so the route parsed the bundle once.
    std::error_code error;
    fs::remove_all(server.root / "workshop", error);
    REQUIRE_FALSE(error);
    const HttpReply cached = Curl("GET", url, CookieHeader(owner));
    CHECK(cached.status == 200);
    CHECK(cached.body == capsule);
    // INFO: a gallery hash that was never requested needs the gone bundle.
    CHECK(Curl("GET", "/workshop/mods/author:cache/art/" + Sha256Hex(other_shot),
               CookieHeader(owner)).status == 404);
}

TEST_CASE("workshop: a new version replaces art and a rollback restores it") {
    WorkshopTestServer server("art_version");
    const TestUser owner = RegisterUser("artversion");
    const std::string first = workshop_test::MakePng(160, 90, 7);
    const std::string second = workshop_test::MakePng(160, 90, 11);
    REQUIRE(Upload(owner,
                   BundleBodyWithArt("author:version", "1.0.0", "Version",
                                     {{"workshop/capsule.png", first}}),
                   "version-1")
                .status == 201);
    const std::string first_url =
        "/workshop/mods/author:version/art/" + Sha256Hex(first);
    REQUIRE(Curl("GET", first_url, CookieHeader(owner)).status == 200);

    const std::string file = TempBodyFile(
        "version-2", BundleBodyWithArt("author:version", "1.1.0", "Version",
                                       {{"workshop/capsule.png", second}}));
    const HttpReply put = Curl(
        "PUT", "/workshop/mods/author:version",
        CookieHeader(owner) +
            "-H 'X-Request-Id: version-2' --data-binary @" + file);
    REQUIRE(put.status == 200);
    const std::string second_url =
        "/workshop/mods/author:version/art/" + Sha256Hex(second);
    // INFO: the old hash is not named any more, so it is a 404.
    CHECK(Curl("GET", first_url, CookieHeader(owner)).status == 404);
    const HttpReply current = Curl("GET", second_url, CookieHeader(owner));
    REQUIRE(current.status == 200);
    CHECK(current.body == second);

    const HttpReply rolled = SmallPost(
        owner, "/internal/mods/author:version/rollback",
        R"({"version":"1.0.0","reason":"test rollback"})",
        " -H 'Authorization: Bearer review-token'");
    REQUIRE(rolled.status == 200);
    const HttpReply restored = Curl("GET", first_url, CookieHeader(owner));
    REQUIRE(restored.status == 200);
    CHECK(restored.body == first);
    CHECK(Curl("GET", second_url, CookieHeader(owner)).status == 404);
}

TEST_CASE("workshop moderation: a non-operator gets 404 on every route") {
    EnsureTestEnv();
    const TestUser moderator = RegisterUser("modgateop");
    WorkshopTestServer server("modgate", true, 0, false,
                              std::to_string(UserIdOf(moderator)));
    const TestUser owner = RegisterUser("modgateowner");
    const TestUser other = RegisterUser("modgateother");
    REQUIRE(Upload(owner, BundleBody("author:modgate", "1.0.0"), "req-gate").status
            == 201);
    REQUIRE(MakePublic(owner, "author:modgate").status == 200);

    const std::string base = "/workshop/moderation/items/author:modgate";
    CHECK(Curl("GET", "/workshop/moderation/queue", CookieHeader(other)).status
          == 404);
    CHECK(Curl("GET", base, CookieHeader(other)).status == 404);
    CHECK(Curl("POST", base + "/approve", CookieHeader(other)).status == 404);
    CHECK(SmallPost(other, base + "/reject", json{{"reason", "no"}}.dump()).status
          == 404);
    CHECK(SmallPost(other, base + "/takedown", json{{"reason", "no"}}.dump()).status
          == 404);
    // INFO: an anonymous caller learns nothing either: no redirect, no 401.
    CHECK(Curl("GET", "/workshop/moderation/queue").status == 404);

    // INFO: the same routes answer the allowlisted operator, so the 404s above
    //       are the gate and not a missing route.
    const HttpReply queue =
        Curl("GET", "/workshop/moderation/queue", CookieHeader(moderator));
    REQUIRE(queue.status == 200);
    const json body = json::parse(queue.body);
    REQUIRE(body["items"].is_array());
    bool found = false;
    for (const json& item : body["items"]) {
        if (item["mod_id"] == "author:modgate") found = true;
    }
    CHECK(found);
}

TEST_CASE("workshop moderation: approve publishes, reaches players and audits once") {
    EnsureTestEnv();
    const TestUser moderator = RegisterUser("modop");
    const int operator_id = UserIdOf(moderator);
    WorkshopTestServer server("modapprove", true, 0, false,
                              std::to_string(operator_id));
    const TestUser owner = RegisterUser("modowner");
    const TestUser player = RegisterUser("modplayer");
    const std::string capsule = workshop_test::MakePng(160, 90, 12);
    REQUIRE(Upload(owner,
                   BundleBodyWithArt("author:approve", "1.0.0", "Approve Me",
                                     {{"workshop/capsule.png", capsule}}),
                   "req-approve").status == 201);
    REQUIRE(MakePublic(owner, "author:approve").status == 200);

    // INFO: before approve, a public item is a draft and no player sees it.
    CHECK(Curl("GET", "/workshop/mods/author:approve", CookieHeader(player)).status
          == 404);

    const HttpReply queue =
        Curl("GET", "/workshop/moderation/queue", CookieHeader(moderator));
    REQUIRE(queue.status == 200);
    const json queue_body = json::parse(queue.body);
    json row;
    for (const json& item : queue_body["items"]) {
        if (item["mod_id"] == "author:approve") row = item;
    }
    REQUIRE(row.is_object());
    CHECK(row["name"] == "Approve Me");
    CHECK(row["author"]["username"] == owner.username);
    CHECK(row["version"] == "1.0.0");
    CHECK(row["updated_s"].get<int>() > 0);
    CHECK(row["update"] == false);

    const HttpReply preview = Curl(
        "GET", "/workshop/moderation/items/author:approve", CookieHeader(moderator));
    REQUIRE(preview.status == 200);
    const json shown = json::parse(preview.body);
    CHECK(shown["name"] == "Approve Me");
    CHECK(shown["description_md"] == "A pack for tests.");
    CHECK(shown["bundle_bytes"].get<int>() > 0);
    CHECK(shown["art"]["available"] == true);
    REQUIRE(shown["versions"].is_array());
    CHECK(shown["versions"].size() == 1);
    CHECK_FALSE(shown.contains("actor_user_id"));
    // INFO: the operator can fetch the art of a draft the public cannot see.
    const std::string capsule_url =
        shown["art"]["capsule_url"].get<std::string>();
    const HttpReply art = Curl("GET", capsule_url, CookieHeader(moderator));
    REQUIRE(art.status == 200);
    CHECK(art.body == capsule);
    CHECK(Curl("GET", capsule_url, CookieHeader(player)).status == 404);

    const HttpReply approved = Curl(
        "POST", "/workshop/moderation/items/author:approve/approve",
        CookieHeader(moderator));
    REQUIRE(approved.status == 200);
    CHECK(json::parse(approved.body)["status"] == "published");
    CHECK(StatusOf("author:approve") == "published");
    const HttpReply visible =
        Curl("GET", "/workshop/mods/author:approve", CookieHeader(player));
    REQUIRE(visible.status == 200);
    CHECK(json::parse(visible.body)["status"] == "published");

    REQUIRE(AuditCount("author:approve") == 1);
    const json audit = LatestAudit("author:approve");
    CHECK(audit["action"] == "approve");
    CHECK(audit["actor_user_id"] == operator_id);
    CHECK(audit["version"] == "1.0.0");
    CHECK(audit["reason"] == "");

    // INFO: approve is not repeatable; a second call changes nothing.
    CHECK(Curl("POST", "/workshop/moderation/items/author:approve/approve",
               CookieHeader(moderator)).status == 409);
    CHECK(AuditCount("author:approve") == 1);
}

TEST_CASE("workshop moderation: reject needs a reason and only the owner sees it") {
    EnsureTestEnv();
    const TestUser moderator = RegisterUser("modrejectop");
    WorkshopTestServer server("modreject", true, 0, false,
                              std::to_string(UserIdOf(moderator)));
    const TestUser owner = RegisterUser("modrejectowner");
    const TestUser player = RegisterUser("modrejectplayer");
    REQUIRE(Upload(owner, BundleBody("author:reject", "1.0.0"), "req-reject").status
            == 201);
    REQUIRE(MakePublic(owner, "author:reject").status == 200);
    const std::string base = "/workshop/moderation/items/author:reject";

    const json rejected{{"reason", "the capsule is a screenshot"}};
    // INFO: no reason, then a blank one: both refuse and write nothing.
    CHECK(SmallPost(moderator, base + "/reject", "{}").status == 400);
    CHECK(SmallPost(moderator, base + "/reject", json{{"reason", "   "}}.dump())
              .status == 400);
    CHECK(StatusOf("author:reject") == "draft");
    CHECK(AuditCount("author:reject") == 0);

    const HttpReply refused =
        SmallPost(moderator, base + "/reject", rejected.dump());
    REQUIRE(refused.status == 200);
    CHECK(json::parse(refused.body)["status"] == "rejected");
    CHECK(StatusOf("author:reject") == "rejected");
    REQUIRE(AuditCount("author:reject") == 1);
    const json audit = LatestAudit("author:reject");
    CHECK(audit["action"] == "reject");
    CHECK(audit["reason"] == "the capsule is a screenshot");

    // INFO: the owner reads the reason on their own detail; nobody else does,
    //       and no other viewer sees the item at all.
    const HttpReply own = Curl("GET", "/workshop/mods/author:reject",
                               CookieHeader(owner));
    REQUIRE(own.status == 200);
    const json own_body = json::parse(own.body);
    CHECK(own_body["status"] == "rejected");
    REQUIRE(own_body["moderation"].is_object());
    CHECK(own_body["moderation"]["action"] == "reject");
    CHECK(own_body["moderation"]["reason"] == "the capsule is a screenshot");
    CHECK_FALSE(own_body["moderation"].contains("actor_user_id"));
    CHECK(Curl("GET", "/workshop/mods/author:reject", CookieHeader(player)).status
          == 404);

    // INFO: a rejected item is no longer in the queue.
    const HttpReply queue =
        Curl("GET", "/workshop/moderation/queue", CookieHeader(moderator));
    REQUIRE(queue.status == 200);
    const json queue_body = json::parse(queue.body);
    for (const json& item : queue_body.at("items")) {
        CHECK(item["mod_id"] != "author:reject");
    }
}

TEST_CASE("workshop moderation: a new version of an approved item returns to review") {
    EnsureTestEnv();
    const TestUser moderator = RegisterUser("modversionop");
    WorkshopTestServer server("modversion", true, 0, false,
                              std::to_string(UserIdOf(moderator)));
    const TestUser owner = RegisterUser("modversionowner");
    const TestUser player = RegisterUser("modversionplayer");
    REQUIRE(Upload(owner, BundleBody("author:revise", "1.0.0"), "req-revise-1").status
            == 201);
    REQUIRE(MakePublic(owner, "author:revise").status == 200);
    REQUIRE(Curl("POST", "/workshop/moderation/items/author:revise/approve",
                CookieHeader(moderator)).status == 200);
    REQUIRE(StatusOf("author:revise") == "published");
    REQUIRE(Curl("GET", "/workshop/mods/author:revise", CookieHeader(player)).status
            == 200);

    const std::string file =
        TempBodyFile("revise-2", BundleBody("author:revise", "1.1.0"));
    const HttpReply put = Curl(
        "PUT", "/workshop/mods/author:revise",
        CookieHeader(owner) + "-H 'X-Request-Id: req-revise-2' --data-binary @"
        + file);
    REQUIRE(put.status == 200);
    // INFO: the new bytes are not live until a second approve; the approved
    //       copy keeps serving players meanwhile.
    CHECK(StatusOf("author:revise") == "draft");
    const HttpReply served =
        Curl("GET", "/workshop/mods/author:revise", CookieHeader(player));
    REQUIRE(served.status == 200);
    CHECK(json::parse(served.body)["version"] == "1.0.0");

    const HttpReply preview = Curl(
        "GET", "/workshop/moderation/items/author:revise", CookieHeader(moderator));
    REQUIRE(preview.status == 200);
    const json shown = json::parse(preview.body);
    REQUIRE(shown["versions"].size() == 2);
    CHECK(shown["version"] == "1.1.0");

    REQUIRE(Curl("POST", "/workshop/moderation/items/author:revise/approve",
                CookieHeader(moderator)).status == 200);
    CHECK(StatusOf("author:revise") == "published");
    CHECK(Curl("GET", "/workshop/mods/author:revise", CookieHeader(player)).status
          == 200);
    REQUIRE(AuditCount("author:revise") == 2);
    const json audit = LatestAudit("author:revise");
    CHECK(audit["action"] == "approve");
    CHECK(audit["version"] == "1.1.0");
}

TEST_CASE("workshop moderation: takedown hides a published item and needs a reason") {
    EnsureTestEnv();
    const TestUser moderator = RegisterUser("modtakedownop");
    WorkshopTestServer server("modtakedown", true, 0, false,
                              std::to_string(UserIdOf(moderator)));
    const TestUser owner = RegisterUser("modtakedownowner");
    const TestUser player = RegisterUser("modtakedownplayer");
    REQUIRE(Upload(owner, BundleBody("author:taken", "1.0.0"), "req-taken").status
            == 201);
    REQUIRE(MakePublic(owner, "author:taken").status == 200);
    REQUIRE(Curl("POST", "/workshop/moderation/items/author:taken/approve",
                CookieHeader(moderator)).status == 200);

    const std::string base = "/workshop/moderation/items/author:taken";
    CHECK(SmallPost(moderator, base + "/takedown", "{}").status == 400);
    CHECK(StatusOf("author:taken") == "published");

    const HttpReply gone =
        SmallPost(moderator, base + "/takedown",
                  json{{"reason", "the bundle carries a stolen deck"}}.dump());
    REQUIRE(gone.status == 200);
    CHECK(json::parse(gone.body)["status"] == "taken_down");
    CHECK(StatusOf("author:taken") == "taken_down");
    CHECK(Curl("GET", "/workshop/mods/author:taken", CookieHeader(player)).status
          == 404);
    // INFO: the owner still sees the item and why it went down.
    const HttpReply own =
        Curl("GET", "/workshop/mods/author:taken", CookieHeader(owner));
    REQUIRE(own.status == 200);
    CHECK(json::parse(own.body)["moderation"]["reason"]
          == "the bundle carries a stolen deck");

    REQUIRE(AuditCount("author:taken") == 2);
    const json audit = LatestAudit("author:taken");
    CHECK(audit["action"] == "takedown");
    CHECK(audit["reason"] == "the bundle carries a stolen deck");
}

TEST_CASE("workshop moderation: a failed audit write rolls back the status change") {
    EnsureTestEnv();
    const TestUser moderator = RegisterUser("modatomicop");
    WorkshopTestServer server("modatomic", true, 0, false,
                              std::to_string(UserIdOf(moderator)));
    const TestUser owner = RegisterUser("modatomicowner");
    const TestUser player = RegisterUser("modatomicplayer");
    REQUIRE(Upload(owner, BundleBody("author:atomic", "1.0.0"), "req-atomic").status
            == 201);
    REQUIRE(MakePublic(owner, "author:atomic").status == 200);

    const std::string approve =
        "/workshop/moderation/items/author:atomic/approve";
    REQUIRE(Database::Get()
                .Exec("CREATE TRIGGER fail_audit_insert BEFORE INSERT ON "
                      "workshop_audit BEGIN SELECT RAISE(ABORT, 'audit is down'); "
                      "END;")
                .has_value());
    const HttpReply failed =
        Curl("POST", approve, CookieHeader(moderator));
    (void)Database::Get().Exec("DROP TRIGGER IF EXISTS fail_audit_insert;");

    // INFO: the status change and its audit row share one commit, so a failed
    //       audit row leaves the item in review.
    CHECK(failed.status == 500);
    CHECK(StatusOf("author:atomic") == "draft");
    CHECK(AuditCount("author:atomic") == 0);
    CHECK(Curl("GET", "/workshop/mods/author:atomic", CookieHeader(player)).status
          == 404);

    REQUIRE(Curl("POST", approve, CookieHeader(moderator)).status == 200);
    CHECK(StatusOf("author:atomic") == "published");
    CHECK(AuditCount("author:atomic") == 1);
}

TEST_CASE("workshop moderation: a private round trip does not skip review") {
    EnsureTestEnv();
    const TestUser moderator = RegisterUser("modtripop");
    WorkshopTestServer server("modtrip", true, 0, false,
                              std::to_string(UserIdOf(moderator)));
    const TestUser owner = RegisterUser("modtripowner");
    const TestUser player = RegisterUser("modtripplayer");

    // INFO: private and whitelist both keep unreviewed bytes off the queue, so
    //       both are a route round the review when the status survives them.
    for (const std::string hidden : {"private", "whitelist"}) {
        const std::string id = "author:trip" + hidden;
        REQUIRE(Upload(owner, BundleBody(id, "1.0.0"), "trip-1-" + hidden).status
                == 201);
        REQUIRE(MakePublic(owner, id).status == 200);
        REQUIRE(Approve(moderator, id).status == 200);
        REQUIRE(Curl("GET", "/workshop/mods/" + id, CookieHeader(player)).status
                == 200);

        REQUIRE(SetVisibilityTo(owner, id, hidden).status == 200);
        // INFO: v1 is approved, so it keeps its status while it is hidden.
        CHECK(StatusOf(id) == "published");
        REQUIRE(PutVersion(owner, id, "1.1.0", "trip-2-" + hidden).status == 200);
        CHECK(StatusOf(id) == "draft");

        REQUIRE(SetVisibilityTo(owner, id, "public").status == 200);
        CHECK(StatusOf(id) == "draft");
        // INFO: the re-shown row still serves its approved v1 copy, so the
        //       unreviewed v2 is not what a player reads.
        const HttpReply served =
            Curl("GET", "/workshop/mods/" + id, CookieHeader(player));
        REQUIRE(served.status == 200);
        CHECK(json::parse(served.body)["version"] == "1.0.0");
        CHECK(AuditCount(id) == 1);
        CHECK(QueueHas(moderator, id));

        REQUIRE(Approve(moderator, id).status == 200);
        CHECK(StatusOf(id) == "published");
        CHECK(AuditCount(id) == 2);
        CHECK(LatestAudit(id)["version"] == "1.1.0");
    }
}

TEST_CASE("workshop moderation: every token route write is audited with actor 0") {
    EnsureTestEnv();
    const TestUser moderator = RegisterUser("modaliasop");
    WorkshopTestServer server("modalias", true, 0, false,
                              std::to_string(UserIdOf(moderator)));
    const TestUser owner = RegisterUser("modaliasowner");
    const std::string id = "author:alias";
    const std::string review = "/internal/mods/" + id + "/review";
    const std::string rollback = "/internal/mods/" + id + "/rollback";
    REQUIRE(Upload(owner, BundleBody(id, "1.0.0"), "alias-1").status == 201);
    const std::string first_hash = RegisteredHash(id);
    REQUIRE(MakePublic(owner, id).status == 200);

    // INFO: a signed-in operator is not the token: the route stays closed.
    CHECK(SmallPost(moderator, review, R"({"status":"published"})").status
          == 401);

    REQUIRE(ScriptPost(review, json{{"status", "published"}}).status == 200);
    REQUIRE(AuditCount(id) == 1);
    CHECK(LatestAudit(id)["action"] == "approve");
    CHECK(LatestAudit(id)["actor_user_id"] == 0);

    // INFO: blocked and draft need a reason, and a refused write leaves the
    //       status and the audit log alone.
    CHECK(ScriptPost(review, json{{"status", "blocked"}}).status == 400);
    CHECK(ScriptPost(review, json{{"status", "blocked"}, {"reason", 7}}).status
          == 400);
    CHECK(ScriptPost(review, json{{"status", "rejected"}, {"reason", "x"}}).status
          == 400);
    CHECK(StatusOf(id) == "published");
    CHECK(AuditCount(id) == 1);

    REQUIRE(ScriptPost(review, json{{"status", "blocked"}, {"reason", "abuse"}})
                .status == 200);
    CHECK(StatusOf(id) == "blocked");
    REQUIRE(AuditCount(id) == 2);
    CHECK(LatestAudit(id)["action"] == "block");
    CHECK(LatestAudit(id)["reason"] == "abuse");
    CHECK(LatestAudit(id)["actor_user_id"] == 0);

    CHECK(ScriptPost(review, json{{"status", "draft"}}).status == 400);
    REQUIRE(ScriptPost(review, json{{"status", "draft"}, {"reason", "cleared"}})
                .status == 200);
    CHECK(StatusOf(id) == "draft");
    REQUIRE(AuditCount(id) == 3);
    CHECK(LatestAudit(id)["action"] == "revert");

    REQUIRE(ScriptPost(review, json{{"status", "published"}}).status == 200);
    REQUIRE(PutVersion(owner, id, "1.1.0", "alias-2").status == 200);
    REQUIRE(RegisteredHash(id) != first_hash);
    const int audits_before_rollback = AuditCount(id);

    // INFO: a rollback moves the served bytes, so it needs a reason, writes an
    //       audit row and puts the item back in review.
    CHECK(ScriptPost(rollback, json{{"version", "1.0.0"}}).status == 400);
    CHECK(RegisteredHash(id) != first_hash);
    CHECK(AuditCount(id) == audits_before_rollback);
    REQUIRE(ScriptPost(rollback,
                       json{{"version", "1.0.0"}, {"reason", "bad 1.1.0"}})
                .status == 200);
    CHECK(RegisteredHash(id) == first_hash);
    CHECK(StatusOf(id) == "draft");
    REQUIRE(AuditCount(id) == audits_before_rollback + 1);
    CHECK(LatestAudit(id)["action"] == "rollback");
    CHECK(LatestAudit(id)["actor_user_id"] == 0);
    CHECK(LatestAudit(id)["version"] == "1.0.0");
}

TEST_CASE("workshop moderation: an operator reads only items that are in review") {
    EnsureTestEnv();
    const TestUser moderator = RegisterUser("modscopeop");
    WorkshopTestServer server("modscope", true, 0, false,
                              std::to_string(UserIdOf(moderator)));
    const TestUser owner = RegisterUser("modscopeowner");
    const std::string capsule = workshop_test::MakePng(160, 90, 21);
    const std::string id = "author:scope";
    const std::string item = "/workshop/moderation/items/" + id;
    const std::string art = "/workshop/mods/" + id + "/art/" + Sha256Hex(capsule);
    REQUIRE(Upload(owner,
                   BundleBodyWithArt(id, "1.0.0", "Scope",
                                     {{"workshop/capsule.png", capsule}}),
                   "scope-1")
                .status == 201);

    // INFO: private, then whitelist: neither is reviewable, so both read as
    //       a missing item, and the art stays closed to the operator.
    CHECK(Curl("GET", item, CookieHeader(moderator)).status == 404);
    CHECK(Curl("GET", art, CookieHeader(moderator)).status == 404);
    REQUIRE(SetVisibilityTo(owner, id, "whitelist").status == 200);
    CHECK(Curl("GET", item, CookieHeader(moderator)).status == 404);
    CHECK(Curl("GET", art, CookieHeader(moderator)).status == 404);

    REQUIRE(MakePublic(owner, id).status == 200);
    CHECK(Curl("GET", item, CookieHeader(moderator)).status == 200);
    CHECK(Curl("GET", art, CookieHeader(moderator)).status == 200);

    // INFO: a blocked item is closed again, and so is a private one.
    REQUIRE(ScriptPost("/internal/mods/" + id + "/review",
                       json{{"status", "blocked"}, {"reason", "abuse"}})
                .status == 200);
    CHECK(Curl("GET", item, CookieHeader(moderator)).status == 404);
    CHECK(Curl("GET", art, CookieHeader(moderator)).status == 404);
    REQUIRE(ScriptPost("/internal/mods/" + id + "/review",
                       json{{"status", "draft"}, {"reason", "cleared"}})
                .status == 200);
    REQUIRE(SetVisibilityTo(owner, id, "private").status == 200);
    CHECK(Curl("GET", item, CookieHeader(moderator)).status == 404);
    CHECK(Curl("GET", art, CookieHeader(moderator)).status == 404);
    CHECK(Curl("GET", art, CookieHeader(owner)).status == 200);
}

TEST_CASE("workshop moderation: an operator cannot approve their own item") {
    EnsureTestEnv();
    const TestUser first = RegisterUser("modselffirst");
    const TestUser second = RegisterUser("modselfsecond");
    WorkshopTestServer server(
        "modself", true, 0, false,
        std::to_string(UserIdOf(first)) + "," + std::to_string(UserIdOf(second)));
    const std::string id = "author:self";
    REQUIRE(Upload(first, BundleBody(id, "1.0.0"), "self-1").status == 201);
    REQUIRE(MakePublic(first, id).status == 200);

    CHECK(Approve(first, id).status == 409);
    CHECK(StatusOf(id) == "draft");
    CHECK(AuditCount(id) == 0);

    // INFO: another operator may; the owner still reads the item in review.
    REQUIRE(Approve(second, id).status == 200);
    CHECK(StatusOf(id) == "published");
    CHECK(LatestAudit(id)["actor_user_id"] == UserIdOf(second));
}

TEST_CASE("workshop moderation: a taken-down item is not usable on a whitelist") {
    EnsureTestEnv();
    const TestUser moderator = RegisterUser("modwlop");
    WorkshopTestServer server("modwl", true, 0, false,
                              std::to_string(UserIdOf(moderator)));
    const TestUser owner = RegisterUser("modwlowner");
    const TestUser invited = RegisterUser("modwlinvited");
    const std::string id = "author:wl";
    REQUIRE(Upload(owner, BundleBody(id, "1.0.0"), "wl-1").status == 201);
    REQUIRE(MakePublic(owner, id).status == 200);
    REQUIRE(Approve(moderator, id).status == 200);
    REQUIRE(SmallPost(moderator, "/workshop/moderation/items/" + id + "/takedown",
                      json{{"reason", "stolen art"}}.dump())
                .status == 200);

    REQUIRE(SmallPost(owner, "/workshop/mods/" + id + "/access",
                      json{{"usernames", json::array({invited.username})}}.dump())
                .status == 200);
    REQUIRE(SetVisibilityTo(owner, id, "whitelist").status == 200);
    CHECK(StatusOf(id) == "taken_down");
    CHECK(Curl("GET", "/workshop/mods/" + id, CookieHeader(invited)).status == 404);
    CHECK(Curl("GET", "/workshop/mods/" + id, CookieHeader(owner)).status == 200);
}

TEST_CASE("workshop moderation: an upload does not clear a block") {
    EnsureTestEnv();
    const TestUser moderator = RegisterUser("modblockop");
    WorkshopTestServer server("modblock", true, 0, false,
                              std::to_string(UserIdOf(moderator)));
    const TestUser owner = RegisterUser("modblockowner");
    const std::string id = "author:block";
    REQUIRE(Upload(owner, BundleBody(id, "1.0.0"), "block-1").status == 201);
    REQUIRE(MakePublic(owner, id).status == 200);
    REQUIRE(ScriptPost("/internal/mods/" + id + "/review",
                       json{{"status", "blocked"}, {"reason", "abuse"}})
                .status == 200);

    REQUIRE(PutVersion(owner, id, "1.1.0", "block-2").status == 200);
    CHECK(StatusOf(id) == "blocked");
    CHECK_FALSE(QueueHas(moderator, id));

    // INFO: the same holds for a block on a private item.
    REQUIRE(SetVisibilityTo(owner, id, "private").status == 200);
    REQUIRE(PutVersion(owner, id, "1.2.0", "block-3").status == 200);
    CHECK(StatusOf(id) == "blocked");
}

TEST_CASE("workshop moderation: reason and page bounds hold") {
    EnsureTestEnv();
    const TestUser moderator = RegisterUser("modboundop");
    WorkshopTestServer server("modbound", true, 0, false,
                              std::to_string(UserIdOf(moderator)));
    const TestUser owner = RegisterUser("modboundowner");
    const std::string id = "author:bound";
    REQUIRE(Upload(owner, BundleBody(id, "1.0.0"), "bound-1").status == 201);
    REQUIRE(MakePublic(owner, id).status == 200);
    const std::string reject = "/workshop/moderation/items/" + id + "/reject";

    CHECK(SmallPost(moderator, reject,
                    json{{"reason", std::string(501, 'x')}}.dump())
              .status == 400);
    CHECK(SmallPost(moderator, reject, json{{"reason", 12}}.dump()).status == 400);
    CHECK(StatusOf(id) == "draft");
    CHECK(AuditCount(id) == 0);

    const std::string queue = "/workshop/moderation/queue";
    CHECK(Curl("GET", queue + "?page=0", CookieHeader(moderator)).status == 400);
    CHECK(Curl("GET", queue + "?page_size=0", CookieHeader(moderator)).status
          == 400);
    CHECK(Curl("GET", queue + "?page=2147483647", CookieHeader(moderator)).status
          == 400);
    CHECK(Curl("GET", queue + "?page=99999999999", CookieHeader(moderator)).status
          == 400);
    const HttpReply wide =
        Curl("GET", queue + "?page_size=1000", CookieHeader(moderator));
    REQUIRE(wide.status == 200);
    CHECK(json::parse(wide.body)["page_size"] == 100);
}

TEST_CASE("workshop moderation: a disabled Workshop is a bare 404 to non-operators") {
    EnsureTestEnv();
    const TestUser moderator = RegisterUser("moddisop");
    WorkshopTestServer server("moddis", false, 0, false,
                              std::to_string(UserIdOf(moderator)));
    const TestUser other = RegisterUser("moddisother");
    const std::string queue = "/workshop/moderation/queue";

    const HttpReply stranger = Curl("GET", queue, CookieHeader(other));
    CHECK(stranger.status == 404);
    CHECK(stranger.body.empty());
    const HttpReply anonymous = Curl("GET", queue);
    CHECK(anonymous.status == 404);
    CHECK(anonymous.body.empty());
    // INFO: an operator may learn that the Workshop is off.
    const HttpReply operator_reply = Curl("GET", queue, CookieHeader(moderator));
    CHECK(operator_reply.status == 404);
    CHECK(operator_reply.body.find("disabled") != std::string::npos);
}

TEST_CASE("workshop: an approved version stays live while the next waits") {
    EnsureTestEnv();
    const TestUser moderator = RegisterUser("pvmoderator");
    WorkshopTestServer server("published_version", true, 1024 * 1024, true,
                              std::to_string(UserIdOf(moderator)));
    const TestUser owner = RegisterUser("pvowner");
    const TestUser other = RegisterUser("pvother");
    const std::string id = "author:stay";

    const std::string first = workshop_test::MakePng(160, 90, 7);
    const std::string first_shot = workshop_test::MakePng(320, 180, 20);
    const std::string second = workshop_test::MakePng(160, 90, 11);
    const std::string second_shot = workshop_test::MakePng(320, 180, 21);
    const std::string third = workshop_test::MakePng(160, 90, 13);
    const std::string first_url =
        "/workshop/mods/" + id + "/art/" + Sha256Hex(first);
    const std::string first_shot_url =
        "/workshop/mods/" + id + "/art/" + Sha256Hex(first_shot);
    const std::string second_url =
        "/workshop/mods/" + id + "/art/" + Sha256Hex(second);
    const std::string third_url =
        "/workshop/mods/" + id + "/art/" + Sha256Hex(third);

    const std::string body1 = BundleBodyWithArt(
        id, "1.0.0", "Stay One",
        {{"workshop/capsule.png", first},
         {"workshop/gallery/01.png", first_shot}});
    REQUIRE(Upload(owner, body1, "pv-1").status == 201);
    REQUIRE(SmallPost(owner, "/workshop/mods/" + id + "/visibility",
                      R"({"visibility":"public"})")
                .status == 200);
    REQUIRE(Approve(moderator, id).status == 200);

    // INFO: v1 is the approved copy, so a player reads it everywhere.
    const json listed_v1 =
        ListedItem(json::parse(Curl("GET", "/workshop/mods",
                                    CookieHeader(other)).body), id);
    REQUIRE_FALSE(listed_v1.is_null());
    CHECK(listed_v1["version"] == "1.0.0");
    CHECK(listed_v1["name"] == "Stay One");
    CHECK(listed_v1["bundle_bytes"] == static_cast<int>(body1.size()));
    const HttpReply art_v1 = Curl("GET", first_url, CookieHeader(other));
    REQUIRE(art_v1.status == 200);
    CHECK(art_v1.body == first);
    REQUIRE(StageMods(server, other.username, {"stay"}) > 0);
    CHECK(HasVersionObject(server.root / "staging", "1.0.0"));

    // INFO: v2 waits in review while v1 keeps serving players, bytes included.
    const std::string body2 = BundleBodyWithArt(
        id, "1.1.0", "Stay Two",
        {{"workshop/capsule.png", second},
         {"workshop/gallery/01.png", second_shot}});
    const std::string file2 = TempBodyFile("pv-2", body2);
    REQUIRE(Curl("PUT", "/workshop/mods/" + id,
                 CookieHeader(owner) +
                     "-H 'X-Request-Id: pv-2' --data-binary @" + file2)
                .status == 200);

    const json listed_draft =
        ListedItem(json::parse(Curl("GET", "/workshop/mods",
                                    CookieHeader(other)).body), id);
    REQUIRE_FALSE(listed_draft.is_null());
    CHECK(listed_draft["version"] == "1.0.0");
    CHECK(listed_draft["name"] == "Stay One");
    CHECK(listed_draft["bundle_bytes"] == static_cast<int>(body1.size()));
    CHECK(listed_draft["capsule_url"] == first_url);

    const HttpReply detail_draft =
        Curl("GET", "/workshop/mods/" + id, CookieHeader(other));
    REQUIRE(detail_draft.status == 200);
    const json detail_draft_body = json::parse(detail_draft.body);
    CHECK(detail_draft_body["version"] == "1.0.0");
    CHECK(detail_draft_body["name"] == "Stay One");
    REQUIRE(detail_draft_body["gallery_urls"].size() == 1);
    CHECK(detail_draft_body["gallery_urls"][0] == first_shot_url);

    const HttpReply art_draft = Curl("GET", first_url, CookieHeader(other));
    REQUIRE(art_draft.status == 200);
    CHECK(art_draft.body == first);
    const HttpReply shot_draft =
        Curl("GET", first_shot_url, CookieHeader(other));
    REQUIRE(shot_draft.status == 200);
    CHECK(shot_draft.body == first_shot);
    // INFO: the draft's pictures never reach a player.
    CHECK(Curl("GET", second_url, CookieHeader(other)).status == 404);
    // INFO: the staged bundle a player gets is still v1.
    CHECK(HasVersionObject(server.root / "staging", "1.0.0"));
    CHECK_FALSE(HasVersionObject(server.root / "staging", "1.1.0"));

    // INFO: the owner reads the draft and learns which version players see.
    const json owner_draft = json::parse(
        Curl("GET", "/workshop/mods/" + id, CookieHeader(owner)).body);
    CHECK(owner_draft["version"] == "1.1.0");
    CHECK(owner_draft["name"] == "Stay Two");
    CHECK(owner_draft["published_version"] == "1.0.0");

    // INFO: approval swaps the served copy in one step.
    REQUIRE(Approve(moderator, id).status == 200);
    const json listed_v2 =
        ListedItem(json::parse(Curl("GET", "/workshop/mods",
                                    CookieHeader(other)).body), id);
    REQUIRE_FALSE(listed_v2.is_null());
    CHECK(listed_v2["version"] == "1.1.0");
    CHECK(listed_v2["name"] == "Stay Two");
    CHECK(listed_v2["bundle_bytes"] == static_cast<int>(body2.size()));
    const HttpReply art_v2 = Curl("GET", second_url, CookieHeader(other));
    REQUIRE(art_v2.status == 200);
    CHECK(art_v2.body == second);
    CHECK(Curl("GET", first_url, CookieHeader(other)).status == 404);

    // INFO: a rollback of a published item moves the served copy with it.
    REQUIRE(SmallPost(owner, "/internal/mods/" + id + "/rollback",
                      R"({"version":"1.0.0","reason":"test rollback"})",
                      " -H 'Authorization: Bearer review-token'")
                .status == 200);
    const json rolled =
        ListedItem(json::parse(Curl("GET", "/workshop/mods",
                                    CookieHeader(other)).body), id);
    REQUIRE_FALSE(rolled.is_null());
    CHECK(rolled["version"] == "1.0.0");
    CHECK(rolled["name"] == "Stay One");
    CHECK(rolled["bundle_bytes"] == static_cast<int>(body1.size()));
    const HttpReply art_rolled = Curl("GET", first_url, CookieHeader(other));
    REQUIRE(art_rolled.status == 200);
    CHECK(art_rolled.body == first);

    // INFO: a later upload waits; the rolled-back copy keeps serving.
    const std::string body3 = BundleBodyWithArt(
        id, "1.2.0", "Stay Three", {{"workshop/capsule.png", third}});
    const std::string file3 = TempBodyFile("pv-3", body3);
    REQUIRE(Curl("PUT", "/workshop/mods/" + id,
                 CookieHeader(owner) +
                     "-H 'X-Request-Id: pv-3' --data-binary @" + file3)
                .status == 200);
    const json listed_v3_waiting =
        ListedItem(json::parse(Curl("GET", "/workshop/mods",
                                    CookieHeader(other)).body), id);
    REQUIRE_FALSE(listed_v3_waiting.is_null());
    CHECK(listed_v3_waiting["version"] == "1.0.0");
    CHECK(listed_v3_waiting["name"] == "Stay One");
    CHECK(Curl("GET", third_url, CookieHeader(other)).status == 404);

    // INFO: a rejection leaves the approved copy in place.
    REQUIRE(SmallPost(moderator, "/workshop/moderation/items/" + id + "/reject",
                      json{{"reason", "test reject"}}.dump())
                .status == 200);
    const json rejected =
        ListedItem(json::parse(Curl("GET", "/workshop/mods",
                                    CookieHeader(other)).body), id);
    REQUIRE_FALSE(rejected.is_null());
    CHECK(rejected["version"] == "1.0.0");
    const HttpReply art_rejected = Curl("GET", first_url, CookieHeader(other));
    REQUIRE(art_rejected.status == 200);
    CHECK(art_rejected.body == first);
    const json owner_rejected = json::parse(
        Curl("GET", "/workshop/mods/" + id, CookieHeader(owner)).body);
    CHECK(owner_rejected["version"] == "1.2.0");
    CHECK(owner_rejected["published_version"] == "1.0.0");

    // INFO: a takedown clears the publication, so players get nothing. The
    //       owner still sees the item in their list, detail and art.
    // INFO: takedown needs a published item, so the rejected upload goes
    //       through review first.
    const std::string file3b = TempBodyFile("pv-3b", body3);
    REQUIRE(Curl("PUT", "/workshop/mods/" + id,
                 CookieHeader(owner) +
                     "-H 'X-Request-Id: pv-3b' --data-binary @" + file3b)
                .status == 200);
    REQUIRE(Approve(moderator, id).status == 200);
    REQUIRE(SmallPost(moderator,
                      "/workshop/moderation/items/" + id + "/takedown",
                      json{{"reason", "test takedown"}}.dump())
                .status == 200);
    CHECK(Curl("GET", "/workshop/mods/" + id, CookieHeader(other)).status
          == 404);
    CHECK(Curl("GET", first_url, CookieHeader(other)).status == 404);
    CHECK(ListedItem(json::parse(Curl("GET", "/workshop/mods",
                                      CookieHeader(other)).body), id)
              .is_null());
    const HttpReply owner_taken =
        Curl("GET", "/workshop/mods/" + id, CookieHeader(owner));
    REQUIRE(owner_taken.status == 200);
    const json owner_taken_body = json::parse(owner_taken.body);
    CHECK(owner_taken_body["status"] == "taken_down");
    CHECK(owner_taken_body["version"] == "1.2.0");
    CHECK_FALSE(owner_taken_body.contains("published_version"));
    const json owner_list_taken = ListedItem(
        json::parse(Curl("GET", "/workshop/mods", CookieHeader(owner)).body),
        id);
    REQUIRE_FALSE(owner_list_taken.is_null());
    CHECK(owner_list_taken["status"] == "taken_down");
    const HttpReply owner_art = Curl("GET", third_url, CookieHeader(owner));
    REQUIRE(owner_art.status == 200);
    CHECK(owner_art.body == third);
}
