#include <doctest/doctest.h>

#include <common/base64.hpp>
#include <database.hpp>
#include <match/modload/asset_index.hpp>
#include <match/modload/mod_loader.hpp>
#include <match/modload/mod_source.hpp>
#include <workshop/bundle.hpp>
#include <workshop/object_store.hpp>
#include <workshop/workshop_store.hpp>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

#include <unistd.h>

/**
 * @file mod_source_test.cpp
 * @brief Source seam, content-addressed staging, leases and the tier 3 cache.
 */

namespace fs = std::filesystem;
using match::modload::AssetIndex;
using match::modload::AssetRegistry;
using match::modload::ModCache;
using match::modload::ModCandidate;
using match::modload::ModSource;
using match::modload::ModSourceConfig;
using match::modload::StageKey;

namespace {

constexpr long kDeadPid = 4194304;  // beyond the default pid_max: never alive

/** @brief A scratch directory removed by the destructor. */
struct TempDir {
    fs::path path;

    explicit TempDir(const std::string& name) {
        static std::atomic<int> counter{0};
        path = fs::temp_directory_path()
            / ("uni_mod_source_" + name + "_" + std::to_string(::getpid()) + "_"
               + std::to_string(counter++));
        std::error_code error;
        fs::remove_all(path, error);
        fs::create_directories(path, error);
    }

    ~TempDir() {
        std::error_code error;
        fs::remove_all(path, error);
    }

    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
};

std::string ManifestJson(const std::string& local) {
    return nlohmann::json{{"format_version", "1.0.0"},
                          {"mod",
                           {{"identifier", local},
                            {"name", local},
                            {"version", "1.0.0"}}}}
        .dump();
}

void WriteOfficialMod(const fs::path& root, const std::string& local) {
    fs::create_directories(root / local);
    std::ofstream(root / local / "mod.json") << ManifestJson(local);
}

std::string B64(const std::string& text) {
    return Base64::Encode(
        std::vector<std::uint8_t>(text.begin(), text.end()));
}

std::string BundleBody(const std::string& mod_id, const std::string& version) {
    const std::string local = mod_id.substr(mod_id.find(':') + 1);
    nlohmann::json files;
    files["mod.json"] = B64(ManifestJson(local));
    return nlohmann::json{{"format_version", "1.0.0"},
                          {"mod_id", mod_id},
                          {"version", version},
                          {"files", files}}
        .dump();
}

int EnsureUser(const std::string& name) {
    auto insert = Database::Get().Exec(
        "INSERT OR IGNORE INTO users (username, pass_hash, salt, email) "
        "VALUES (?, 'h', 's', ?);",
        {name, name + "@example.test"});
    REQUIRE(insert.has_value());
    auto row = Database::Get().QueryOne(
        "SELECT id FROM users WHERE username = ?;", {name});
    REQUIRE(row.has_value());
    REQUIRE(row.value().has_value());
    return row.value()->Get<int>("id");
}

ModSourceConfig SourceConfig(const fs::path& official, const fs::path& stage,
                             const fs::path& scratch) {
    ModSourceConfig config;
    config.official_root = official;
    config.stage_dir = stage;
    config.scratch_dir = scratch;
    return config;
}

/** @brief True when `candidates` holds the mod with this registry id. */
bool HasCandidate(const std::vector<ModCandidate>& candidates,
                  const std::string& id) {
    for (const ModCandidate& candidate : candidates) {
        if (candidate.id == id) return true;
    }
    return false;
}

/** @brief A workshop registry plus its object store on a temp root. */
struct Workshop {
    TempDir root{"workshop"};
    std::vector<std::uint8_t> key = std::vector<std::uint8_t>(32, 0x51);
    workshop::WorkshopStore store{Database::Get(), {}};
    workshop::WorkshopObjectStore objects{root.path / "objects", key};

    Workshop() {
        REQUIRE(Database::Get().RunMigrations().has_value());
        // INFO: other cases in this binary share the DB; a leftover public row
        //       could win the local-id match and break the fixture.
        (void)Database::Get().Exec("DELETE FROM workshop_mods;");
        (void)Database::Get().Exec("DELETE FROM workshop_versions;");
        (void)Database::Get().Exec("DELETE FROM workshop_access;");
        (void)Database::Get().Exec("DELETE FROM workshop_entitlements;");
    }

    workshop::WorkshopMod Publish(const std::string& mod_id, int owner,
                                  const std::string& visibility,
                                  const std::string& status) {
        const std::string version = "1.0.0";
        auto stored = objects.Put(mod_id, owner, version,
                                  BundleBody(mod_id, version));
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
        return mod;
    }
};

}  // namespace

TEST_CASE("mod source: the stage key uses the pre-scan source hash") {
    ModCandidate official;
    official.id = "alpha";
    official.local_id = "alpha";
    official.origin = "official";
    official.folder_hash = "aaaa";

    ModCandidate workshop;
    workshop.id = "author:cards";
    workshop.local_id = "cards";
    workshop.origin = "workshop";
    workshop.bundle_hash = "bbbb";

    const std::string key = StageKey({official, workshop});
    CHECK(key == "alpha@aaaa;author:cards@bbbb");

    ModCandidate newer = workshop;
    newer.bundle_hash = "cccc";
    CHECK(StageKey({newer}) != StageKey({workshop}));

    // Order of the input does not matter; duplicates collapse.
    CHECK(StageKey({workshop, official}) == key);
    CHECK(StageKey({official, official, workshop}) == key);
}

TEST_CASE("mod source: an official set is staged through symlinks") {
    AssetRegistry::Instance().Reset();
    TempDir official{"official"};
    TempDir stage{"stage"};
    TempDir scratch{"scratch"};
    WriteOfficialMod(official.path, "alpha");

    auto source = std::make_shared<ModSource>(
        SourceConfig(official.path, stage.path, scratch.path), nullptr, nullptr);
    ModCache cache(source);
    auto lease = cache.Acquire({}, {"alpha"});
    REQUIRE(lease.has_value());
    REQUIRE(*lease);
    CHECK(fs::is_symlink((*lease)->root / "alpha"));
    CHECK(fs::exists((*lease)->root / "alpha" / "mod.json"));
    CHECK((*lease)->persistent);
    CHECK(source->SnapshotStats().stages == 0);  // no copy, only linking
}

TEST_CASE("mod source: a public mod is extracted once and reused") {
    AssetRegistry::Instance().Reset();
    TempDir official{"official"};
    TempDir stage{"stage"};
    TempDir scratch{"scratch"};
    Workshop workshop;
    const int owner = EnsureUser("source_pub_owner");
    workshop.Publish("pub:cards", owner, "public", "published");

    auto source = std::make_shared<ModSource>(
        SourceConfig(official.path, stage.path, scratch.path), &workshop.store,
        &workshop.objects);
    ModCache cache(source);
    const workshop::WorkshopViewer viewer{owner, "source_pub_owner"};
    {
        auto lease = cache.Acquire(viewer, {"cards"});
        REQUIRE(lease.has_value());
        REQUIRE(*lease);
        CHECK(fs::exists((*lease)->root / "cards" / "mod.json"));
        CHECK((*lease)->persistent);
        CHECK(source->SnapshotStats().stages == 1);
        CHECK(source->SnapshotStats().decrypts == 1);
    }
    // The tier 3 entry died, but the content-addressed folder is immutable.
    auto lease = cache.Acquire(viewer, {"cards"});
    REQUIRE(lease.has_value());
    CHECK(source->SnapshotStats().stages == 1);
    CHECK(source->SnapshotStats().decrypts == 1);
}

TEST_CASE("mod source: two concurrent lobbies stage one time") {
    AssetRegistry::Instance().Reset();
    TempDir official{"official"};
    TempDir stage{"stage"};
    TempDir scratch{"scratch"};
    Workshop workshop;
    const int owner = EnsureUser("source_race_owner");
    workshop.Publish("race:cards", owner, "public", "published");

    auto source = std::make_shared<ModSource>(
        SourceConfig(official.path, stage.path, scratch.path), &workshop.store,
        &workshop.objects);
    ModCache cache(source);
    const workshop::WorkshopViewer viewer{owner, "source_race_owner"};

    match::modload::StagingLease first;
    match::modload::StagingLease second;
    std::thread a([&] { first = *cache.Acquire(viewer, {"cards"}); });
    std::thread b([&] { second = *cache.Acquire(viewer, {"cards"}); });
    a.join();
    b.join();
    REQUIRE(first);
    REQUIRE(second);
    CHECK(first.get() == second.get());
    CHECK(source->SnapshotStats().stages == 1);
    CHECK(source->SnapshotStats().decrypts == 1);
}

TEST_CASE("mod source: a private mod of another owner is not staged") {
    AssetRegistry::Instance().Reset();
    TempDir official{"official"};
    TempDir stage{"stage"};
    TempDir scratch{"scratch"};
    Workshop workshop;
    const int owner = EnsureUser("source_priv_owner");
    EnsureUser("source_priv_other");
    workshop.Publish("priv:secret", owner, "private", "draft");

    auto source = std::make_shared<ModSource>(
        SourceConfig(official.path, stage.path, scratch.path), &workshop.store,
        &workshop.objects);
    ModCache cache(source);
    const workshop::WorkshopViewer other{EnsureUser("source_priv_other"),
                                         "source_priv_other"};
    auto lease = cache.Acquire(other, {"secret"});
    REQUIRE(lease.has_value());
    CHECK_FALSE(fs::exists((*lease)->root / "secret"));
    CHECK((*lease)->loaded.mods.empty());
}

TEST_CASE("mod source: a broken bundle drops only that mod") {
    AssetRegistry::Instance().Reset();
    TempDir official{"official"};
    TempDir stage{"stage"};
    TempDir scratch{"scratch"};
    Workshop workshop;
    const int owner = EnsureUser("source_broken_owner");
    workshop.Publish("ok:good", owner, "public", "published");

    workshop::WorkshopMod broken;
    broken.mod_id = "bad:cards";
    broken.owner_user_id = owner;
    broken.origin = "workshop";
    broken.visibility = "public";
    broken.status = "published";
    broken.version = "1.0.0";
    broken.bundle_hash = std::string(64, 'f');
    broken.bundle_bytes = 1;
    broken.storage_key = "workshop/bad:cards/0/1.0.0/missing";
    REQUIRE(workshop.store.Upsert(broken).has_value());

    auto source = std::make_shared<ModSource>(
        SourceConfig(official.path, stage.path, scratch.path), &workshop.store,
        &workshop.objects);
    ModCache cache(source);
    const workshop::WorkshopViewer viewer{owner, "source_broken_owner"};
    auto lease = cache.Acquire(viewer, {"ok:good", "bad:cards"});
    REQUIRE(lease.has_value());
    CHECK(fs::exists((*lease)->root / "good" / "mod.json"));
    CHECK((*lease)->loaded.mods.size() == 1);
    CHECK(source->SnapshotStats().stages == 1);
    CHECK(source->SnapshotStats().decrypts == 2);
}

TEST_CASE("mod source: a generation bump rebuilds the registry view") {
    AssetRegistry::Instance().Reset();
    TempDir official{"official"};
    TempDir stage{"stage"};
    TempDir scratch{"scratch"};
    Workshop workshop;
    const int owner = EnsureUser("source_gen_owner");
    workshop.Publish("gen:one", owner, "public", "published");

    auto source = std::make_shared<ModSource>(
        SourceConfig(official.path, stage.path, scratch.path), &workshop.store,
        &workshop.objects);
    ModCache cache(source);
    const workshop::WorkshopViewer viewer{owner, "source_gen_owner"};
    CHECK(HasCandidate(source->List(viewer), "gen:one"));
    CHECK_FALSE(HasCandidate(source->List(viewer), "gen:two"));

    workshop.Publish("gen:two", owner, "public", "published");
    // INFO: the same generation serves the cached view; a write bumps it.
    CHECK_FALSE(HasCandidate(source->List(viewer), "gen:two"));

    cache.BumpGeneration();
    CHECK(cache.Generation() == 1);
    CHECK(HasCandidate(source->List(viewer), "gen:two"));
}

TEST_CASE("mod source: a non-public root dies with its last lease") {
    AssetRegistry::Instance().Reset();
    TempDir official{"official"};
    TempDir stage{"stage"};
    TempDir scratch{"scratch"};
    Workshop workshop;
    const int owner = EnsureUser("source_lease_owner");
    workshop.Publish("lease:secret", owner, "private", "draft");

    auto source = std::make_shared<ModSource>(
        SourceConfig(official.path, stage.path, scratch.path), &workshop.store,
        &workshop.objects);
    ModCache cache(source);
    const workshop::WorkshopViewer viewer{owner, "source_lease_owner"};
    fs::path staged_root;
    {
        auto lease = cache.Acquire(viewer, {"secret"});
        REQUIRE(lease.has_value());
        CHECK_FALSE((*lease)->persistent);
        staged_root = (*lease)->stage_root;
        CHECK(fs::is_directory(staged_root));
        CHECK(fs::exists((*lease)->root / "secret" / "mod.json"));
    }
    CHECK_FALSE(fs::exists(staged_root));

    // A second lobby stages it again: the ephemeral copy is gone.
    auto again = cache.Acquire(viewer, {"secret"});
    REQUIRE(again.has_value());
    CHECK(source->SnapshotStats().decrypts == 2);
}

TEST_CASE("mod source: the sweeper removes a dead process root") {
    AssetRegistry::Instance().Reset();
    TempDir official{"official"};
    TempDir stage{"stage"};
    TempDir scratch{"scratch"};
    const fs::path stale = scratch.path
        / ("uni-workshop-" + std::to_string(kDeadPid));
    fs::create_directories(stale / "staged");
    std::ofstream(stale / "staged" / "left.txt") << "x";

    auto source = std::make_shared<ModSource>(
        SourceConfig(official.path, stage.path, scratch.path), nullptr, nullptr);
    CHECK_FALSE(fs::exists(stale));
}

TEST_CASE("mod source: the sweeper drops a staged copy no row points to") {
    AssetRegistry::Instance().Reset();
    TempDir official{"official"};
    TempDir stage{"stage"};
    TempDir scratch{"scratch"};
    Workshop workshop;
    const fs::path orphan = stage.path / "cards" / "1.0.0" / std::string(64, 'a');
    fs::create_directories(orphan);
    std::ofstream(orphan / "mod.json") << ManifestJson("cards");

    auto source = std::make_shared<ModSource>(
        SourceConfig(official.path, stage.path, scratch.path), &workshop.store,
        &workshop.objects);
    CHECK_FALSE(fs::exists(orphan));
}

TEST_CASE("mod source: the stage cap drops the least recent copy") {
    AssetRegistry::Instance().Reset();
    TempDir official{"official"};
    TempDir stage{"stage"};
    TempDir scratch{"scratch"};
    Workshop workshop;
    const int owner = EnsureUser("source_cap_owner");
    workshop.Publish("cap:one", owner, "public", "published");
    workshop.Publish("cap:two", owner, "public", "published");

    auto source = std::make_shared<ModSource>(
        SourceConfig(official.path, stage.path, scratch.path), &workshop.store,
        &workshop.objects);
    ModCache cache(source);
    const workshop::WorkshopViewer viewer{owner, "source_cap_owner"};
    {
        auto first = cache.Acquire(viewer, {"one"});
        auto second = cache.Acquire(viewer, {"two"});
        REQUIRE(first.has_value());
        REQUIRE(second.has_value());
    }
    REQUIRE(fs::is_directory(stage.path / "one"));
    REQUIRE(fs::is_directory(stage.path / "two"));
    ModSourceConfig config =
        SourceConfig(official.path, stage.path, scratch.path);
    config.stage_cap_bytes = 1;  // forces the cap pass
    ModSource tight(std::move(config), &workshop.store, &workshop.objects);
    CHECK_FALSE(fs::exists(stage.path / "one"));
    CHECK_FALSE(fs::exists(stage.path / "two"));
}

TEST_CASE("asset registry: resolves only while the set is alive") {
    AssetRegistry::Instance().Reset();
    TempDir root{"assets"};
    fs::create_directories(root.path / "artmod" / "kinds");
    fs::create_directories(root.path / "artmod" / "assets" / "bomb");
    std::ofstream(root.path / "artmod" / "mod.json")
        << ManifestJson("artmod");
    std::ofstream(root.path / "artmod" / "kinds" / "bomb.json")
        << R"({"format_version":"1.0.0","kind":{"identifier":"artmod:bomb",)"
           R"("face":{"kind":"image","art":"bomb"}}})";
    std::ofstream(root.path / "artmod" / "assets" / "bomb" / "index.json")
        << R"({"id":"bomb","card":"bomb","slots":{"art":[)"
           R"({"tier":"high","file":"art.png"}]}})";
    std::ofstream(root.path / "artmod" / "assets" / "bomb" / "art.png")
        << "PNGDATA";

    const match::modload::LoadResult loaded =
        match::modload::ScanModsDirectory(root.path.string());
    REQUIRE(loaded.ok());
    auto set = std::make_shared<const match::modload::StagedSet>(
        match::modload::StagedSet{{}, {}, {}, AssetIndex::Build(loaded), true});
    AssetRegistry::Instance().Add(set);
    REQUIRE(AssetRegistry::Instance().Size() == 1);

    const std::string hash = match::modload::ShortContentHash("PNGDATA");
    const auto resolved = AssetRegistry::Instance().Resolve(
        "artmod", "bomb", "art", "high", hash);
    REQUIRE(resolved.has_value());
    CHECK(resolved->content_type == "image/png");

    set.reset();
    CHECK_FALSE(AssetRegistry::Instance().Resolve("artmod", "bomb", "art",
                                                  "high", hash)
                    .has_value());
    CHECK(AssetRegistry::Instance().Size() == 0);
}
