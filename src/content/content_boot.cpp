#include "content/content_boot.hpp"

#include "avatar/catalogue.hpp"
#include "avatar/rules.hpp"
#include "common/crypto_hash.hpp"
#include "common/env.hpp"
#include "content/content_store.hpp"
#include "logger.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace uni::content {

namespace {

namespace fs = std::filesystem;
using nlohmann::json;

constexpr const char* kDefaultContentDir = "content";
constexpr const char* kDefaultRepoDir = "avatar/catalogue";
constexpr std::size_t kEtagHashChars = 12;

struct LiveStorage {
    LiveContent content;
    bool loaded = false;
};

LiveStorage& Storage() {
    static LiveStorage storage;
    return storage;
}

std::string MakeEtag(std::int64_t version, const std::string& catalogue_json,
                     const std::string& rules_json) {
    const std::string hash = Sha256Hex(catalogue_json + "\n" + rules_json);
    return "\"cv-" + std::to_string(version) + "-" + hash.substr(0, kEtagHashChars)
           + "\"";
}

LiveContent MakeLive(std::int64_t version, const std::string& source,
                     const json& bundle) {
    LiveContent live;
    live.content_version = version;
    live.source = source;
    live.catalogue_json = bundle["catalogue"].dump();
    live.rules_json = bundle["rules"].dump();
    live.etag = MakeEtag(version, live.catalogue_json, live.rules_json);
    return live;
}

/** @brief Try one stored version; installs it and returns true on success. */
bool TryStoredVersion(ContentStore& store, std::int64_t version,
                      const std::string& source) {
    try {
        ValidatedBundle validated = store.LoadValidated(version);
        const json bundle = json::parse(store.ReadBundleText(version));
        avatar::Catalogue::LoadGlobalFrom(std::move(validated.catalogue));
        avatar::RuleCatalogue::LoadGlobalFrom(std::move(validated.rules));
        Storage().content = MakeLive(version, source, bundle);
        Storage().loaded = true;
        if (store.LastGood() != version) store.MarkLastGood(version);
        Logger::Info("[Content] serving content version " + std::to_string(version)
                     + " (" + source + ")");
        return true;
    } catch (const std::exception& error) {
        Logger::Error("[Content] version " + std::to_string(version) + " (" + source
                      + ") failed validation: " + error.what());
        return false;
    }
}

}  // namespace

void LoadActiveOrFallback() {
    LoadActiveOrFallback(Env::Get("UNI_CONTENT_DIR", kDefaultContentDir),
                         Env::Get("UNI_AVATAR_CATALOGUE", kDefaultRepoDir));
}

void LoadActiveOrFallback(const std::string& content_dir,
                          const std::string& repo_dir) {
    std::error_code error;
    if (fs::is_directory(content_dir, error)) {
        ContentStore store{fs::path(content_dir)};
        const std::optional<std::int64_t> active = store.Active();
        const std::optional<std::int64_t> last_good = store.LastGood();
        if (active.has_value() && TryStoredVersion(store, *active, "active")) return;
        if (last_good.has_value() && last_good != active
            && TryStoredVersion(store, *last_good, "last_good")) {
            return;
        }
        if (active.has_value() || last_good.has_value()) {
            Logger::Warn("[Content] no stored version loaded, using the repo tree");
        }
    } else {
        Logger::Info("[Content] no content store at '" + content_dir
                     + "', using the repo tree");
    }

    avatar::Catalogue::LoadGlobal(repo_dir);
    avatar::RuleCatalogue::LoadGlobal(repo_dir);
    const json bundle = BuildBundleFromDirectory(repo_dir, 0);
    Storage().content = MakeLive(0, "repo", bundle);
    Storage().loaded = true;
}

const LiveContent& Live() {
    if (!Storage().loaded) {
        throw std::runtime_error("content: Live() called before LoadActiveOrFallback()");
    }
    return Storage().content;
}

}  // namespace uni::content
