#include <doctest/doctest.h>

#include <avatar/catalogue.hpp>
#include <avatar/rules.hpp>
#include <common/crypto_hash.hpp>
#include <controllers/content_controller.hpp>
#include <content/content_store.hpp>
#include <content/content_boot.hpp>
#include <http_router.hpp>
#include <websocket_context.hpp>
#include <App.h>

#include <array>
#include <cstdio>
#include <filesystem>
#include <future>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <thread>

#include <nlohmann/json.hpp>

/**
 * @file content_controller_test.cpp
 * @brief The public content routes, driven over a real TLS uWS server with
 *        curl, like `economy_controller_test.cpp`.
 */

namespace fs = std::filesystem;
using nlohmann::json;

namespace {

constexpr int kContentTestPort = 49171;

fs::path ProjectRoot() {
    fs::path path(__FILE__);
    while (!path.empty()) {
        std::error_code error;
        if (fs::is_directory(path / "contract" / "schemas", error)) return path;
        const fs::path parent = path.parent_path();
        if (parent == path) break;
        path = parent;
    }
    return {};
}

std::string RepoDir() { return (ProjectRoot() / "avatar" / "catalogue").string(); }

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

/** @brief One curl call; `extra` holds flags such as `-I` or `-H '...'`. */
HttpReply Curl(const std::string& method, const std::string& path,
               const std::string& extra = "") {
    std::string command = "curl -s -i -k " + extra + " -X " + method + " 'https://127.0.0.1:"
                          + std::to_string(kContentTestPort) + path + "'";
    if (extra.find("-I") != std::string::npos) {
        command = "curl -s -k " + extra + " 'https://127.0.0.1:"
                  + std::to_string(kContentTestPort) + path + "'";
    }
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

std::string Header(const HttpReply& reply, const std::string& name) {
    const auto it = reply.headers.find(name);
    return it == reply.headers.end() ? std::string() : it->second;
}

/** @brief A live server exposing the ContentController routes. */
struct ContentTestServer {
    fs::path store_root;
    std::thread server_thread;
    uWS::Loop* loop{nullptr};
    us_listen_socket_t* listen_socket{nullptr};

    explicit ContentTestServer(const std::string& name)
        : store_root(fs::temp_directory_path() / ("uni_content_ctrl_" + name)) {
        fs::remove_all(store_root);
        uni::content::LoadActiveOrFallback(store_root.string(), RepoDir());

        std::promise<void> bound;
        server_thread = std::thread([this, &bound] {
            loop = uWS::Loop::get();
            uWS::SocketContextOptions options;
            options.key_file_name = "key.pem";
            options.cert_file_name = "cert.pem";

            HttpRouter router;
            uni::content::ContentStore store(store_root);
            ContentController controller(router, store);
            AppHttp app(options);
            router.Attach(app);
            app.listen(kContentTestPort, [this, &bound](auto* token) {
                if (token) listen_socket = token;
                bound.set_value();
            });
            app.run();
        });
        bound.get_future().wait();
    }

    ~ContentTestServer() {
        if (listen_socket && loop) {
            loop->defer([this]() { us_listen_socket_close(kAppSSL, listen_socket); });
        }
        if (server_thread.joinable()) server_thread.join();
        std::error_code error;
        fs::remove_all(store_root, error);
        uni::avatar::Catalogue::LoadGlobal(RepoDir());
        uni::avatar::RuleCatalogue::LoadGlobal(RepoDir());
    }

    ContentTestServer(const ContentTestServer&) = delete;
    ContentTestServer& operator=(const ContentTestServer&) = delete;
};

}  // namespace

TEST_CASE("content controller: the catalogue route serves the booted bundle") {
    ContentTestServer server("catalogue");
    const HttpReply reply = Curl("GET", "/content/catalogue");

    REQUIRE(reply.status == 200);
    CHECK(Header(reply, "content-type") == "application/json");
    CHECK(Header(reply, "cache-control") == "no-cache");
    CHECK(Header(reply, "etag").starts_with("\"cv-0-"));

    const json body = json::parse(reply.body);
    CHECK(body["content_version"] == 0);
    CHECK(body["schema"] == 1);
    CHECK(body["server_time"].get<long long>() > 1700000000LL);
    CHECK(body["catalogue"].contains("items"));
    CHECK(body["catalogue"].contains("curation"));
    CHECK(body["rules"].contains("official"));
    CHECK(body["rules"]["items"].is_array());
}

TEST_CASE("content controller: If-None-Match answers 304 without a body") {
    ContentTestServer server("etag");
    const HttpReply first = Curl("GET", "/content/catalogue");
    const std::string etag = Header(first, "etag");
    REQUIRE_FALSE(etag.empty());

    const HttpReply second =
        Curl("GET", "/content/catalogue", "-H 'If-None-Match: " + etag + "'");
    CHECK(second.status == 304);
    CHECK(second.body.empty());
    CHECK(Header(second, "etag") == etag);

    const HttpReply stale =
        Curl("GET", "/content/catalogue", "-H 'If-None-Match: \"cv-9-old\"'");
    CHECK(stale.status == 200);
}

namespace {

std::string PngBytes() {
    return std::string("\x89PNG\r\n\x1a\n", 8) + std::string(64, 'p');
}

}  // namespace

TEST_CASE("content controller: an asset is served immutable with its hash as etag") {
    ContentTestServer server("asset");
    uni::content::ContentStore store(server.store_root);
    const std::string sha256 = store.PutAsset(PngBytes());

    const HttpReply reply = Curl("GET", "/content/a/" + sha256 + ".png");
    REQUIRE(reply.status == 200);
    CHECK(Header(reply, "content-type") == "image/png");
    CHECK(Header(reply, "cache-control") == "public, max-age=31536000, immutable");
    CHECK(Header(reply, "etag") == "\"" + sha256 + "\"");
    CHECK(reply.body == PngBytes());

    const HttpReply cached = Curl("GET", "/content/a/" + sha256 + ".png",
                                  "-H 'If-None-Match: \"" + sha256 + "\"'");
    CHECK(cached.status == 304);
}

TEST_CASE("content controller: HEAD describes the asset without a body") {
    ContentTestServer server("head");
    uni::content::ContentStore store(server.store_root);
    const std::string sha256 = store.PutAsset(PngBytes());

    const HttpReply reply = Curl("HEAD", "/content/a/" + sha256 + ".png", "-I");
    CHECK(reply.status == 200);
    CHECK(Header(reply, "content-length") == std::to_string(PngBytes().size()));
    CHECK(reply.body.empty());

    CHECK(Curl("HEAD", "/content/a/" + std::string(64, 'f') + ".png", "-I").status == 404);
}

TEST_CASE("content controller: unknown or malformed asset names are 404") {
    ContentTestServer server("asset404");
    uni::content::ContentStore store(server.store_root);
    const std::string sha256 = store.PutAsset(PngBytes());

    CHECK(Curl("GET", "/content/a/" + std::string(64, 'f') + ".png").status == 404);
    CHECK(Curl("GET", "/content/a/" + sha256).status == 404);
    CHECK(Curl("GET", "/content/a/" + sha256 + ".jpg").status == 404);
    CHECK(Curl("GET", "/content/a/short.png").status == 404);
    CHECK(Curl("GET", "/content/a/..%2F..%2Fetc%2Fpasswd").status == 404);
    CHECK(Curl("GET", "/content/a/" + sha256 + ".PNG").status == 404);
}
