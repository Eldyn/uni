#include <doctest/doctest.h>

#include <common/base64.hpp>
#include <common/env.hpp>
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
#include <iostream>
#include <memory>
#include <optional>
#include <sstream>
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
using match::modload::ResetStageBudgetWorkForTests;
using match::modload::StageBudgetWorkForTests;
using match::modload::StageKey;

namespace {

constexpr long kDeadPid = 4194304;  // beyond the default pid_max: never alive

/** @brief Redirects `std::cout` for the guard's lifetime and keeps the text. */
struct LogCapture {
    LogCapture() : previous(std::cout.rdbuf(buffer.rdbuf())) {}
    ~LogCapture() { std::cout.rdbuf(previous); }

    std::string Text() const { return buffer.str(); }

    std::ostringstream buffer;
    std::streambuf*    previous;
};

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

/** @brief Capture `std::cout` for the lifetime of the object (WARN checks). */
class CaptureLog {
   public:
    CaptureLog() : previous_(std::cout.rdbuf(buffer_.rdbuf())) {}
    ~CaptureLog() { std::cout.rdbuf(previous_); }
    CaptureLog(const CaptureLog&) = delete;
    CaptureLog& operator=(const CaptureLog&) = delete;

    std::string Text() const { return buffer_.str(); }

   private:
    std::stringstream buffer_;
    std::streambuf* previous_;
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

TEST_CASE("mod source: the stage budget clamps and warns when it is off") {
    LogCapture log;

    Env::SetEnv("UNI_WORKSHOP_STAGE_MB", "-1");
    CHECK_EQ(match::modload::StageCapBytesFromMb(
                 Env::GetInt64("UNI_WORKSHOP_STAGE_MB", 512)), 0u);
    CHECK(log.Text().find("UNI_WORKSHOP_STAGE_MB=-1") != std::string::npos);
    CHECK(log.Text().find("stage budget off") != std::string::npos);

    Env::SetEnv("UNI_WORKSHOP_STAGE_MB", "0");
    CHECK_EQ(match::modload::StageCapBytesFromMb(
                 Env::GetInt64("UNI_WORKSHOP_STAGE_MB", 512)), 0u);

    Env::SetEnv("UNI_WORKSHOP_STAGE_MB", "2147483648");
    CHECK_EQ(match::modload::StageCapBytesFromMb(
                 Env::GetInt64("UNI_WORKSHOP_STAGE_MB", 512)),
             static_cast<std::size_t>(match::modload::kMaxStageCapMb) * 1024 *
                 1024);
    CHECK(log.Text().find("ceiling") != std::string::npos);

    Env::SetEnv("UNI_WORKSHOP_STAGE_MB", "512");
    CHECK_EQ(match::modload::StageCapBytesFromMb(
                 Env::GetInt64("UNI_WORKSHOP_STAGE_MB", 512)),
             512u * 1024u * 1024u);

    Env::SetEnv("UNI_WORKSHOP_STAGE_MB", "");
}

TEST_CASE("mod source: the cached stage total follows its deltas") {
    TempDir official{"official"};
    TempDir stage{"stage"};
    TempDir scratch{"scratch"};
    ModSource source(SourceConfig(official.path, stage.path, scratch.path),
                     nullptr, nullptr);
    CHECK(source.CurrentBytes() == 0);

    source.Reset(1000);
    CHECK(source.CurrentBytes() == 1000);
    source.Add(500);
    CHECK(source.CurrentBytes() == 1500);
    source.Replace(500, 200);
    CHECK(source.CurrentBytes() == 1200);
    source.Remove(200);
    CHECK(source.CurrentBytes() == 1000);

    // INFO: a delta larger than the total clamps at zero, never wraps.
    source.Remove(100000);
    CHECK(source.CurrentBytes() == 0);
    source.Reset(10);
    source.Replace(50, 5);
    CHECK(source.CurrentBytes() == 5);
    source.Reset(0);
    source.Add(0);
    CHECK(source.CurrentBytes() == 0);
}

TEST_CASE("mod source: a registry id names its staged folder") {
    CHECK(ModSource::LocalIdOf("author:cards") == "cards");
    CHECK(ModSource::LocalIdOf("cards") == "cards");
    CHECK(ModSource::LocalIdOf("a:b:cards") == "b:cards");
    CHECK(ModSource::LocalIdOf("").empty());
    CHECK(ModSource::LocalIdOf("author:").empty());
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
    // INFO: an id the viewer may not use is a precise error, not an empty set.
    auto lease = cache.Acquire(other, {"secret"});
    REQUIRE_FALSE(lease.has_value());
    CHECK(lease.error().code == Error::Code::kInvalidInput);
    CHECK(lease.error().message.find("secret") != std::string::npos);
    CHECK(source->SnapshotStats().stages == 0);
    CHECK(source->SnapshotStats().decrypts == 0);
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

TEST_CASE("mod source: a private folder dies with its own set") {
    AssetRegistry::Instance().Reset();
    TempDir official{"official"};
    TempDir stage{"stage"};
    TempDir scratch{"scratch"};
    Workshop workshop;
    const int owner = EnsureUser("source_lease_owner");
    workshop.Publish("lease:alpha", owner, "private", "draft");
    workshop.Publish("lease:beta", owner, "private", "draft");

    auto source = std::make_shared<ModSource>(
        SourceConfig(official.path, stage.path, scratch.path), &workshop.store,
        &workshop.objects);
    ModCache cache(source);
    const workshop::WorkshopViewer viewer{owner, "source_lease_owner"};
    auto alpha_result = cache.Acquire(viewer, {"alpha"});
    auto beta_result = cache.Acquire(viewer, {"beta"});
    REQUIRE(alpha_result.has_value());
    REQUIRE(beta_result.has_value());
    auto alpha = std::move(*alpha_result);
    auto beta = std::move(*beta_result);
    CHECK_FALSE(alpha->persistent);
    const fs::path alpha_folder = fs::read_symlink(alpha->root / "alpha");
    const fs::path beta_folder = fs::read_symlink(beta->root / "beta");
    CHECK(fs::is_directory(alpha_folder));
    CHECK(fs::is_directory(beta_folder));

    // INFO: the two sets share a process root; each folder dies with its own
    //       last lease.
    alpha.reset();
    CHECK_FALSE(fs::exists(alpha_folder));
    CHECK(fs::is_directory(beta_folder));

    beta.reset();
    CHECK_FALSE(fs::exists(beta_folder));

    // A second lobby stages it again: the plaintext copy is gone.
    auto again = cache.Acquire(viewer, {"alpha"});
    REQUIRE(again.has_value());
    CHECK(source->SnapshotStats().decrypts == 3);
}

TEST_CASE("mod source: a delete never moves the cached total") {
    AssetRegistry::Instance().Reset();
    TempDir official{"official"};
    TempDir stage{"stage"};
    TempDir scratch{"scratch"};
    Workshop workshop;
    const int owner = EnsureUser("source_del_owner");
    const workshop::WorkshopMod kept =
        workshop.Publish("del:one", owner, "public", "published");
    workshop.Publish("del:priv", owner, "private", "draft");

    auto source = std::make_shared<ModSource>(
        SourceConfig(official.path, stage.path, scratch.path), &workshop.store,
        &workshop.objects);
    ModCache cache(source);
    const workshop::WorkshopViewer viewer{owner, "source_del_owner"};
    std::uintmax_t bytes = 0;
    {
        auto lease = cache.Acquire(viewer, {"one"});
        REQUIRE(lease.has_value());
        bytes = source->StagedCopyBytes("one", "1.0.0", kept.bundle_hash);
    }
    REQUIRE(bytes > 0);
    REQUIRE(source->CurrentBytes() == bytes);

    // INFO: a private copy lives in the process scratch root and dies with
    //       its lease; it never was part of the total.
    {
        auto lease = cache.Acquire(viewer, {"priv"});
        REQUIRE(lease.has_value());
        CHECK_FALSE(fs::is_directory(stage.path / "priv"));
        CHECK(source->CurrentBytes() == bytes);
    }
    CHECK(source->CurrentBytes() == bytes);

    // INFO: a crash leaves a dot-named temp beside the copy; a sweep removes
    //       it and never takes its bytes off the total.
    const fs::path copy = stage.path / "one" / "1.0.0" / kept.bundle_hash;
    const fs::path leftover = copy.parent_path() / ".dead.tmp.1.0";
    fs::create_directories(leftover);
    std::ofstream(leftover / "x") << "0123456789";
    source->Sweep();
    CHECK_FALSE(fs::exists(leftover));
    CHECK(source->CurrentBytes() == bytes);

    // INFO: the row a copy belonged to is gone, so the copy is an orphan; the
    //       boot sweep deletes it and starts the total from what is left.
    (void)Database::Get().Exec("DELETE FROM workshop_mods;");
    (void)Database::Get().Exec("DELETE FROM workshop_versions;");
    TempDir restart_scratch{"scratch_restart"};
    ModSource restarted(
        SourceConfig(official.path, stage.path, restart_scratch.path),
        &workshop.store, &workshop.objects);
    CHECK_FALSE(fs::exists(copy));
    CHECK(restarted.CurrentBytes() == 0);
    CHECK(restarted.MeasureCurrentBytes() == 0);
}

TEST_CASE("mod source: a dot version is never staged") {
    AssetRegistry::Instance().Reset();
    TempDir official{"official"};
    TempDir stage{"stage"};
    TempDir scratch{"scratch"};
    Workshop workshop;
    const int owner = EnsureUser("source_dot_owner");
    workshop::WorkshopMod dot;
    dot.mod_id = "dot:dots";
    dot.owner_user_id = owner;
    dot.origin = "workshop";
    dot.visibility = "private";
    dot.status = "draft";
    dot.version = ".";
    dot.bundle_hash = std::string(64, 'a');
    dot.bundle_bytes = 1;
    dot.storage_key = "workshop/dot:dots/0/./" + dot.bundle_hash;
    REQUIRE(workshop.store.Upsert(dot).has_value());

    auto source = std::make_shared<ModSource>(
        SourceConfig(official.path, stage.path, scratch.path), &workshop.store,
        &workshop.objects);
    ModCache cache(source);
    const workshop::WorkshopViewer viewer{owner, "source_dot_owner"};
    auto lease = cache.Acquire(viewer, {"dots"});
    REQUIRE(lease.has_value());
    CHECK_FALSE(fs::exists((*lease)->root / "dots"));
    CHECK((*lease)->loaded.mods.empty());
    CHECK(source->SnapshotStats().decrypts == 0);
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

TEST_CASE("mod source: the sweeper removes a previous-boot root") {
    AssetRegistry::Instance().Reset();
    TempDir official{"official"};
    TempDir stage{"stage"};
    TempDir scratch{"scratch"};
    // INFO: the pid is alive (ours), but the boot id cannot be: a recycled
    //       pid must not keep another boot's plaintext.
    const fs::path stale = scratch.path
        / ("uni-workshop-deadbeef-" + std::to_string(::getpid()));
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

TEST_CASE("mod source: the stage cap never evicts a current copy") {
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
    config.stage_cap_bytes = 1;  // far below what is staged
    ModSource tight(std::move(config), &workshop.store, &workshop.objects);
    // INFO: deleting a current version only forces an immediate re-decrypt,
    //       so the cap keeps it and logs instead.
    CHECK(fs::is_directory(stage.path / "one"));
    CHECK(fs::is_directory(stage.path / "two"));

    // INFO: 0 turns the budget off, so the boot sweep stays quiet about a
    //       stage it is not capping.
    ModSourceConfig off =
        SourceConfig(official.path, stage.path, scratch.path);
    off.stage_cap_bytes = 0;
    std::string log;
    {
        CaptureLog capture;
        ModSource quiet(std::move(off), &workshop.store, &workshop.objects);
        log = capture.Text();
    }
    CHECK(log.find("over the soft cap") == std::string::npos);
}

TEST_CASE("mod source: measuring counts current copies and deletes nothing") {
    AssetRegistry::Instance().Reset();
    TempDir official{"official"};
    TempDir stage{"stage"};
    TempDir scratch{"scratch"};
    Workshop workshop;
    const int owner = EnsureUser("source_sweep_owner");
    const workshop::WorkshopMod published =
        workshop.Publish("cap:one", owner, "public", "published");

    auto source = std::make_shared<ModSource>(
        SourceConfig(official.path, stage.path, scratch.path), &workshop.store,
        &workshop.objects);
    ModCache cache(source);
    const workshop::WorkshopViewer viewer{owner, "source_sweep_owner"};
    auto lease = cache.Acquire(viewer, {"one"});
    REQUIRE(lease.has_value());

    const fs::path copy =
        stage.path / "one" / "1.0.0" / published.bundle_hash;
    REQUIRE(fs::is_directory(copy));
    const std::uintmax_t current_bytes =
        source->StagedCopyBytes("one", "1.0.0", published.bundle_hash);
    CHECK(current_bytes > 0);
    CHECK(source->MeasureCurrentBytes() == current_bytes);
    CHECK(source->StagedCopyBytes("one", "1.0.0", std::string(64, 'f')) == 0);

    // INFO: a live staging writes a dot-named temp folder beside the target,
    //       and a lobby may still read an old-version folder no row names.
    //       Measuring neither deletes nor counts them.
    const fs::path temporary = copy.parent_path() / ".abc.tmp.1.1";
    fs::create_directories(temporary);
    std::ofstream(temporary / "x") << "0123456789";
    const fs::path orphan = stage.path / "one" / "9.9.9" / std::string(64, 'b');
    fs::create_directories(orphan);
    std::ofstream(orphan / "x") << "0123456789";
    // INFO: the common orphan is a copy whose row moved on, so its meta is
    //       present and its row is simply not current. It is no different.
    const fs::path meta_orphan =
        stage.path / "one" / "9.9.9" / std::string(64, 'c');
    fs::create_directories(meta_orphan);
    std::ofstream(meta_orphan / "x") << "0123456789";
    const fs::path meta_dir = stage.path / ".stage-meta" / "one" / "9.9.9";
    fs::create_directories(meta_dir);
    std::ofstream(meta_dir / (std::string(64, 'c') + ".json"))
        << nlohmann::json{{"mod_id", "cap:one"},
                          {"version", "9.9.9"},
                          {"bundle_hash", std::string(64, 'c')}}
               .dump();

    CHECK(source->MeasureCurrentBytes() == current_bytes);
    CHECK(fs::is_directory(temporary));
    CHECK(fs::is_directory(orphan));
    CHECK(fs::is_directory(meta_orphan));

    // INFO: the boot sweep is what removes the orphans; its scratch dir is
    //       its own, so its teardown cannot unlink the live root.
    TempDir restart_scratch{"scratch_restart"};
    ModSource restarted(
        SourceConfig(official.path, stage.path, restart_scratch.path),
        &workshop.store, &workshop.objects);
    CHECK_FALSE(fs::exists(orphan));
    CHECK_FALSE(fs::exists(meta_orphan));
    CHECK_FALSE(fs::exists(temporary));
    CHECK(fs::is_directory(copy));
}

TEST_CASE("mod source: a staged copy reports the size its staging recorded") {
    AssetRegistry::Instance().Reset();
    TempDir official{"official"};
    TempDir stage{"stage"};
    TempDir scratch{"scratch"};
    Workshop workshop;
    const int owner = EnsureUser("source_size_owner");
    workshop.Publish("cap:size", owner, "public", "published");

    auto source = std::make_shared<ModSource>(
        SourceConfig(official.path, stage.path, scratch.path), &workshop.store,
        &workshop.objects);
    ModCache cache(source);
    const workshop::WorkshopViewer viewer{owner, "source_size_owner"};
    auto lease = cache.Acquire(viewer, {"size"});
    REQUIRE(lease.has_value());

    const std::uintmax_t measured = source->MeasureCurrentBytes();
    REQUIRE(measured > 0);
    // INFO: a live measure reads the running total: no meta open, no row
    //       query and no walk of the copy's files.
    ResetStageBudgetWorkForTests();
    const std::uint64_t before = Database::Get().StatementsRunForTests();
    CHECK(source->MeasureCurrentBytes() == measured);
    CHECK(source->CurrentBytes() == measured);
    CHECK(Database::Get().StatementsRunForTests() - before == 0);
    CHECK(StageBudgetWorkForTests().meta_reads == 0);
    CHECK(StageBudgetWorkForTests().directory_walks == 0);

    // INFO: a file added after the rename is not part of the copy, so the
    //       budget keeps the recorded figure; the write-once folder makes the
    //       record exact.
    const fs::path copy = stage.path / "size" / "1.0.0";
    fs::path only;
    for (const auto& entry : fs::directory_iterator(copy)) {
        if (entry.is_directory()) only = entry.path();
    }
    REQUIRE_FALSE(only.empty());
    std::ofstream(only / "stray.bin") << "0123456789";
    CHECK(source->MeasureCurrentBytes() == measured);
    // INFO: the publish path asks for the copy it replaces; the total answers
    //       it, so no meta file is opened and no folder is walked.
    ResetStageBudgetWorkForTests();
    CHECK(source->StagedCopyBytes("size", "1.0.0", only.filename().string())
          == measured);
    CHECK(StageBudgetWorkForTests().meta_reads == 0);
    CHECK(StageBudgetWorkForTests().directory_walks == 0);
}

TEST_CASE("mod source: the boot sweep fills the cached total") {
    AssetRegistry::Instance().Reset();
    TempDir official{"official"};
    TempDir stage{"stage"};
    TempDir scratch{"scratch"};
    Workshop workshop;
    const int owner = EnsureUser("source_boot_owner");
    const workshop::WorkshopMod published =
        workshop.Publish("boot:one", owner, "public", "published");

    auto source = std::make_shared<ModSource>(
        SourceConfig(official.path, stage.path, scratch.path), &workshop.store,
        &workshop.objects);
    ModCache cache(source);
    const workshop::WorkshopViewer viewer{owner, "source_boot_owner"};
    auto lease = cache.Acquire(viewer, {"one"});
    REQUIRE(lease.has_value());
    const std::uintmax_t bytes = source->StagedCopyBytes(
        "one", "1.0.0", published.bundle_hash);
    REQUIRE(bytes > 0);

    // INFO: a restart cleans first, sums what it kept and resets the running
    //       total, so the first publish after a boot needs no walk.
    TempDir restart_scratch{"scratch_restart"};
    ModSource restarted(
        SourceConfig(official.path, stage.path, restart_scratch.path),
        &workshop.store, &workshop.objects);
    CHECK(restarted.CurrentBytes() == bytes);
}

TEST_CASE("mod source: staging a copy commits its bytes to the total") {
    AssetRegistry::Instance().Reset();
    TempDir official{"official"};
    TempDir stage{"stage"};
    TempDir scratch{"scratch"};
    Workshop workshop;
    const int owner = EnsureUser("source_delta_owner");
    const workshop::WorkshopMod published =
        workshop.Publish("delta:one", owner, "public", "published");

    auto source = std::make_shared<ModSource>(
        SourceConfig(official.path, stage.path, scratch.path), &workshop.store,
        &workshop.objects);
    ModCache cache(source);
    const workshop::WorkshopViewer viewer{owner, "source_delta_owner"};
    CHECK(source->CurrentBytes() == 0);
    {
        auto lease = cache.Acquire(viewer, {"one"});
        REQUIRE(lease.has_value());
    }
    const std::uintmax_t bytes = source->StagedCopyBytes(
        "one", "1.0.0", published.bundle_hash);
    REQUIRE(bytes > 0);
    CHECK(source->CurrentBytes() == bytes);

    // INFO: a boot sweep counts the copy once and a second staging of the same
    //       immutable folder must not count it again.
    TempDir restart_scratch{"scratch_restart"};
    auto restarted = std::make_shared<ModSource>(
        SourceConfig(official.path, stage.path, restart_scratch.path),
        &workshop.store, &workshop.objects);
    ModCache restaged_cache(restarted);
    {
        auto lease = restaged_cache.Acquire(viewer, {"one"});
        REQUIRE(lease.has_value());
    }
    CHECK(restarted->CurrentBytes() == bytes);

    // INFO: a meta write that fails commits no delta; the copy still lands on
    //       disk and the next boot sweep is what reconciles the total.
    const fs::path blocked = stage.path / ".stage-meta" / "delta" / "1.0.0";
    std::error_code error;
    fs::remove_all(blocked, error);
    fs::create_directories(blocked.parent_path(), error);
    std::ofstream(blocked) << "not a directory";
    {
        auto lease = restaged_cache.Acquire(viewer, {"one"});
        REQUIRE(lease.has_value());
    }
    CHECK(restarted->CurrentBytes() == bytes);
}

TEST_CASE("mod source: a copy whose meta predates the size is walked") {
    AssetRegistry::Instance().Reset();
    TempDir official{"official"};
    TempDir stage{"stage"};
    TempDir scratch{"scratch"};
    Workshop workshop;
    const int owner = EnsureUser("source_oldsize_owner");
    const workshop::WorkshopMod published =
        workshop.Publish("cap:old", owner, "public", "published");

    const fs::path copy =
        stage.path / "old" / "1.0.0" / published.bundle_hash;
    REQUIRE(fs::create_directories(copy));
    std::ofstream(copy / "x") << "0123456789";
    const fs::path meta = stage.path / ".stage-meta" / "old" / "1.0.0"
        / (published.bundle_hash + ".json");
    REQUIRE(fs::create_directories(meta.parent_path()));
    const nlohmann::json aged{{"mod_id", "cap:old"},
                              {"version", "1.0.0"},
                              {"bundle_hash", published.bundle_hash}};
    std::ofstream(meta) << aged.dump();

    ModSource source(SourceConfig(official.path, stage.path, scratch.path),
                     &workshop.store, &workshop.objects);
    // INFO: a copy staged before the meta carried a size still counts, so an
    //       upgraded process does not under-report and accept an over-budget
    //       publish. The boot sweep is the one walk that reads it.
    CHECK(source.MeasureCurrentBytes() == 10);
    std::ofstream(copy / "y") << "0123456789";
    CHECK(source.MeasureCurrentBytes() == 10);
    TempDir restart_scratch{"scratch_restart"};
    ModSource restarted(
        SourceConfig(official.path, stage.path, restart_scratch.path),
        &workshop.store, &workshop.objects);
    CHECK(restarted.MeasureCurrentBytes() == 20);

    // INFO: a wrong-typed size is a missing size, never a throw and never a
    //       zero.
    const nlohmann::json wrong_type{{"mod_id", "cap:old"},
                                    {"version", "1.0.0"},
                                    {"bundle_hash", published.bundle_hash},
                                    {"bytes", "lots"}};
    std::ofstream(meta, std::ios::trunc) << wrong_type.dump();
    CHECK_NOTHROW(restarted.MeasureCurrentBytes());
    CHECK(restarted.MeasureCurrentBytes() == 20);
}

TEST_CASE("mod source: the boot sweep checks one row per copy") {
    AssetRegistry::Instance().Reset();
    TempDir official{"official"};
    TempDir stage{"stage"};
    TempDir scratch{"scratch"};
    Workshop workshop;
    const int owner = EnsureUser("source_bootrows_owner");
    workshop.Publish("bootrows:one", owner, "public", "published");

    auto source = std::make_shared<ModSource>(
        SourceConfig(official.path, stage.path, scratch.path), &workshop.store,
        &workshop.objects);
    ModCache cache(source);
    const workshop::WorkshopViewer viewer{owner, "source_bootrows_owner"};
    {
        auto lease = cache.Acquire(viewer, {"one"});
        REQUIRE(lease.has_value());
    }

    TempDir restart_scratch{"scratch_restart"};
    ResetStageBudgetWorkForTests();
    const std::uint64_t before = Database::Get().StatementsRunForTests();
    ModSource restarted(
        SourceConfig(official.path, stage.path, restart_scratch.path),
        &workshop.store, &workshop.objects);
    CHECK(Database::Get().StatementsRunForTests() - before == 1);
    CHECK(StageBudgetWorkForTests().meta_reads == 1);
    CHECK(StageBudgetWorkForTests().directory_walks == 0);
    CHECK(restarted.CurrentBytes() > 0);
}

TEST_CASE("mod source: the boot sweep removes a crashed extract's temp") {
    AssetRegistry::Instance().Reset();
    TempDir official{"official"};
    TempDir stage{"stage"};
    TempDir scratch{"scratch"};
    Workshop workshop;

    auto source = std::make_shared<ModSource>(
        SourceConfig(official.path, stage.path, scratch.path), &workshop.store,
        &workshop.objects);
    // INFO: a kill during ExtractBundle leaves this folder; no writer survives
    //       the boot sweep, so it is a leftover like any orphan.
    const fs::path leftover =
        stage.path / "cards" / "1.0.0" / ".deadbeef.tmp.1.0";
    fs::create_directories(leftover);
    std::ofstream(leftover / "file") << "0123456789";

    CHECK(source->MeasureCurrentBytes() == 0);
    CHECK(fs::is_directory(leftover));

    TempDir restart_scratch{"scratch_restart"};
    ModSource restarted(
        SourceConfig(official.path, stage.path, restart_scratch.path),
        &workshop.store, &workshop.objects);
    CHECK_FALSE(fs::exists(leftover));

    fs::create_directories(leftover);
    std::ofstream(leftover / "file") << "0123456789";
    CHECK(restarted.MeasureCurrentBytes() == 0);
    CHECK(fs::is_directory(leftover));
}

TEST_CASE("mod source: a hand-edited stage meta is not current") {
    AssetRegistry::Instance().Reset();
    TempDir official{"official"};
    TempDir stage{"stage"};
    TempDir scratch{"scratch"};
    Workshop workshop;
    const int owner = EnsureUser("source_badmeta_owner");
    const workshop::WorkshopMod published =
        workshop.Publish("cap:meta", owner, "public", "published");

    auto source = std::make_shared<ModSource>(
        SourceConfig(official.path, stage.path, scratch.path), &workshop.store,
        &workshop.objects);
    ModCache cache(source);
    const workshop::WorkshopViewer viewer{owner, "source_badmeta_owner"};
    auto lease = cache.Acquire(viewer, {"meta"});
    REQUIRE(lease.has_value());
    const std::uintmax_t counted = source->MeasureCurrentBytes();
    REQUIRE(counted > 0);

    // INFO: a hand-edited meta is never opened on the loop path, so a wrong
    //       type cannot throw there; the boot sweep reads it and drops the
    //       copy as not current.
    const fs::path meta = stage.path / ".stage-meta" / "meta" / "1.0.0"
        / (published.bundle_hash + ".json");
    REQUIRE(fs::is_regular_file(meta));
    std::ofstream(meta, std::ios::trunc)
        << R"({"mod_id": 7, "version": [], "bundle_hash": {}})";
    CHECK_NOTHROW(source->MeasureCurrentBytes());
    CHECK(source->MeasureCurrentBytes() == counted);
    {
        TempDir restart_scratch{"scratch_restart"};
        ModSource restarted(
            SourceConfig(official.path, stage.path, restart_scratch.path),
            &workshop.store, &workshop.objects);
        CHECK(restarted.MeasureCurrentBytes() == 0);
    }

    // INFO: a meta missing its keys is the same non-current copy.
    auto again = cache.Acquire(viewer, {"meta"});
    REQUIRE(again.has_value());
    REQUIRE(fs::is_regular_file(meta));
    std::ofstream(meta, std::ios::trunc) << R"({"mod_id": "cap:meta"})";
    TempDir second_scratch{"scratch_restart2"};
    ModSource second(
        SourceConfig(official.path, stage.path, second_scratch.path),
        &workshop.store, &workshop.objects);
    CHECK(second.MeasureCurrentBytes() == 0);
}

TEST_CASE("mod source: a copy renamed in without its meta is not counted") {
    AssetRegistry::Instance().Reset();
    TempDir official{"official"};
    TempDir stage{"stage"};
    TempDir scratch{"scratch"};
    Workshop workshop;
    const int owner = EnsureUser("source_crash_owner");
    const workshop::WorkshopMod published =
        workshop.Publish("crash:one", owner, "public", "published");

    auto source = std::make_shared<ModSource>(
        SourceConfig(official.path, stage.path, scratch.path), &workshop.store,
        &workshop.objects);
    ModCache cache(source);
    const workshop::WorkshopViewer viewer{owner, "source_crash_owner"};
    std::uintmax_t bytes = 0;
    {
        auto lease = cache.Acquire(viewer, {"one"});
        REQUIRE(lease.has_value());
        bytes = source->StagedCopyBytes("one", "1.0.0", published.bundle_hash);
    }
    REQUIRE(bytes > 0);
    REQUIRE(source->CurrentBytes() == bytes);

    // INFO: a stop after the rename and before the meta write leaves a folder
    //       with no record; the total never saw it.
    const fs::path crashed =
        stage.path / "one" / "1.0.0" / std::string(64, 'd');
    fs::create_directories(crashed);
    std::ofstream(crashed / "x") << "0123456789";
    CHECK(source->CurrentBytes() == bytes);
    CHECK(source->MeasureCurrentBytes() == bytes);

    // INFO: the next boot sweep reconciles from the filesystem: no meta names
    //       a current copy, so the folder goes and the total is the walk.
    TempDir restart_scratch{"scratch_restart"};
    ModSource restarted(
        SourceConfig(official.path, stage.path, restart_scratch.path),
        &workshop.store, &workshop.objects);
    CHECK_FALSE(fs::exists(crashed));
    CHECK(restarted.CurrentBytes() == bytes);
}

TEST_CASE("mod source: a stage after the snapshot overshoots the cap") {
    AssetRegistry::Instance().Reset();
    TempDir official{"official"};
    TempDir stage{"stage"};
    TempDir scratch{"scratch"};
    Workshop workshop;
    const int owner = EnsureUser("source_soft_owner");
    const workshop::WorkshopMod first =
        workshop.Publish("soft:one", owner, "public", "published");
    const workshop::WorkshopMod second =
        workshop.Publish("soft:two", owner, "public", "published");

    auto source = std::make_shared<ModSource>(
        SourceConfig(official.path, stage.path, scratch.path), &workshop.store,
        &workshop.objects);
    ModCache cache(source);
    const workshop::WorkshopViewer viewer{owner, "source_soft_owner"};

    // INFO: the snapshot the publish path read, before another stage lands.
    const std::uintmax_t snapshot = source->CurrentBytes();
    {
        auto lease = cache.Acquire(viewer, {"one"});
        REQUIRE(lease.has_value());
    }
    const std::uintmax_t cap = source->CurrentBytes();
    REQUIRE(cap > snapshot);
    CHECK(snapshot + cap <= cap);

    // INFO: the check that saw the empty snapshot lets a second stage in, so
    //       the total ends one acknowledged stage over the cap, never more.
    {
        auto lease = cache.Acquire(viewer, {"two"});
        REQUIRE(lease.has_value());
    }
    const std::uintmax_t incoming = source->StagedCopyBytes(
        "two", "1.0.0", second.bundle_hash);
    REQUIRE(incoming > 0);
    CHECK(source->CurrentBytes() == cap + incoming);
    CHECK(source->CurrentBytes() > cap);
    CHECK(source->CurrentBytes() - cap == incoming);
}

TEST_CASE("mod source: concurrent stages add their sizes once") {
    AssetRegistry::Instance().Reset();
    TempDir official{"official"};
    TempDir stage{"stage"};
    TempDir scratch{"scratch"};
    Workshop workshop;
    const int owner = EnsureUser("source_par_owner");
    const std::vector<std::string> ids{"par:a", "par:b", "par:c", "par:d"};
    std::vector<workshop::WorkshopMod> rows;
    for (const std::string& id : ids) {
        rows.push_back(workshop.Publish(id, owner, "public", "published"));
    }

    auto source = std::make_shared<ModSource>(
        SourceConfig(official.path, stage.path, scratch.path), &workshop.store,
        &workshop.objects);
    ModCache cache(source);
    const workshop::WorkshopViewer viewer{owner, "source_par_owner"};

    std::vector<int> staged(ids.size(), 0);
    std::vector<std::thread> threads;
    threads.reserve(ids.size());
    for (std::size_t i = 0; i < ids.size(); ++i) {
        const std::string local = ModSource::LocalIdOf(ids[i]);
        threads.emplace_back([&cache, &viewer, &staged, local, i] {
            auto lease = cache.Acquire(viewer, {local});
            staged[i] = lease.has_value() ? 1 : 0;
        });
    }
    for (std::thread& thread : threads) thread.join();
    for (int value : staged) REQUIRE(value == 1);

    std::uintmax_t recorded = 0;
    for (const workshop::WorkshopMod& row : rows) {
        recorded += source->StagedCopyBytes(ModSource::LocalIdOf(row.mod_id),
                                            row.version, row.bundle_hash);
    }
    REQUIRE(recorded > 0);
    CHECK(source->CurrentBytes() == recorded);

    TempDir restart_scratch{"scratch_restart"};
    ModSource restarted(
        SourceConfig(official.path, stage.path, restart_scratch.path),
        &workshop.store, &workshop.objects);
    CHECK(restarted.CurrentBytes() == recorded);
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

TEST_CASE("asset registry: two live sets keep the earlier entry resolvable") {
    AssetRegistry::Instance().Reset();
    TempDir root{"assets_shared"};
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
    const AssetIndex index = AssetIndex::Build(loaded);
    auto first = std::make_shared<const match::modload::StagedSet>(
        match::modload::StagedSet{{}, {}, {}, index, true});
    auto second = std::make_shared<const match::modload::StagedSet>(
        match::modload::StagedSet{{}, {}, {}, index, true});
    AssetRegistry::Instance().Add(first);
    AssetRegistry::Instance().Add(second);
    REQUIRE(AssetRegistry::Instance().Size() == 1);

    const std::string hash = match::modload::ShortContentHash("PNGDATA");
    second.reset();
    // INFO: the later registration must not shadow the entry whose set lives.
    CHECK(AssetRegistry::Instance().Resolve("artmod", "bomb", "art", "high",
                                            hash)
              .has_value());
    first.reset();
    CHECK_FALSE(AssetRegistry::Instance().Resolve("artmod", "bomb", "art",
                                                  "high", hash)
                    .has_value());
}

TEST_CASE("mod source: one mod staged under two keys is extracted once") {
    AssetRegistry::Instance().Reset();
    TempDir official{"official"};
    TempDir stage{"stage"};
    TempDir scratch{"scratch"};
    Workshop workshop;
    const int owner = EnsureUser("source_race_key_owner");
    workshop.Publish("keys:one", owner, "public", "published");
    workshop.Publish("keys:two", owner, "public", "published");

    auto source = std::make_shared<ModSource>(
        SourceConfig(official.path, stage.path, scratch.path), &workshop.store,
        &workshop.objects);
    const workshop::WorkshopViewer viewer{owner, "source_race_key_owner"};
    const auto single = source->SelectUnion({viewer}, "", {"one"}).candidates;
    const auto pair = source->SelectUnion({viewer}, "", {"one", "two"}).candidates;
    REQUIRE(single.size() == 1);
    REQUIRE(pair.size() == 2);

    std::optional<match::modload::StagedSet> first;
    std::optional<match::modload::StagedSet> second;
    std::thread a([&] {
        auto staged = source->Stage(single);
        if (staged) first = std::move(*staged);
    });
    std::thread b([&] {
        auto staged = source->Stage(pair);
        if (staged) second = std::move(*staged);
    });
    a.join();
    b.join();
    REQUIRE(first.has_value());
    REQUIRE(second.has_value());
    CHECK(fs::exists(first->root / "one" / "mod.json"));
    CHECK(fs::exists(second->root / "one" / "mod.json"));
    CHECK(fs::exists(second->root / "two" / "mod.json"));
    // INFO: one decrypt for the shared mod, one for the extra mod, no
    //       duplicate extract of the shared folder.
    CHECK(source->SnapshotStats().decrypts == 2);
    CHECK(source->SnapshotStats().stages == 2);
}

TEST_CASE("mod source: the host's version wins a local-id conflict") {
    AssetRegistry::Instance().Reset();
    TempDir official{"official"};
    TempDir stage{"stage"};
    TempDir scratch{"scratch"};
    Workshop workshop;
    const int first_owner = EnsureUser("source_conflict_a");
    const int second_owner = EnsureUser("source_conflict_b");
    workshop.Publish("alpha:cards", first_owner, "public", "published");
    workshop.Publish("beta:cards", second_owner, "public", "published");
    REQUIRE(Database::Get()
                .Exec("UPDATE workshop_mods SET updated_s = 100 "
                      "WHERE mod_id = 'alpha:cards';")
                .has_value());
    REQUIRE(Database::Get()
                .Exec("UPDATE workshop_mods SET updated_s = 200 "
                      "WHERE mod_id = 'beta:cards';")
                .has_value());

    auto source = std::make_shared<ModSource>(
        SourceConfig(official.path, stage.path, scratch.path), &workshop.store,
        &workshop.objects);
    const workshop::WorkshopViewer first{first_owner, "source_conflict_a"};
    const workshop::WorkshopViewer second{second_owner, "source_conflict_b"};
    const std::vector<workshop::WorkshopViewer> both{first, second};

    auto host_first = source->SelectUnion(both, "source_conflict_a", {"cards"});
    REQUIRE(host_first.candidates.size() == 1);
    CHECK(host_first.candidates[0].id == "alpha:cards");

    auto host_second = source->SelectUnion(both, "source_conflict_b", {"cards"});
    REQUIRE(host_second.candidates.size() == 1);
    CHECK(host_second.candidates[0].id == "beta:cards");

    // INFO: with no host in the union, the newest row wins.
    auto neutral = source->SelectUnion(both, "", {"cards"});
    REQUIRE(neutral.candidates.size() == 1);
    CHECK(neutral.candidates[0].id == "beta:cards");
}

TEST_CASE("mod source: a staging hit rewrites its metadata") {
    AssetRegistry::Instance().Reset();
    TempDir official{"official"};
    TempDir stage{"stage"};
    TempDir scratch{"scratch"};
    Workshop workshop;
    const int owner = EnsureUser("source_meta_owner");
    workshop.Publish("meta:one", owner, "public", "published");

    auto source = std::make_shared<ModSource>(
        SourceConfig(official.path, stage.path, scratch.path), &workshop.store,
        &workshop.objects);
    ModCache cache(source);
    const workshop::WorkshopViewer viewer{owner, "source_meta_owner"};
    std::filesystem::path meta;
    {
        auto lease = cache.Acquire(viewer, {"one"});
        REQUIRE(lease.has_value());
        REQUIRE((*lease)->candidates.size() == 1);
        const ModCandidate& candidate = (*lease)->candidates.front();
        meta = stage.path / ".stage-meta" / "one" / candidate.version
            / (candidate.bundle_hash + ".json");
        REQUIRE(fs::exists(meta));
    }
    // INFO: a boot sweep keeps a current folder only when its metadata says
    //       which row it belongs to, so a cache hit must restore it.
    fs::remove(meta);
    auto again = cache.Acquire(viewer, {"one"});
    REQUIRE(again.has_value());
    CHECK(fs::exists(meta));
    CHECK(source->SnapshotStats().decrypts == 1);
}

TEST_CASE("mod source: the registry view is keyed by username") {
    AssetRegistry::Instance().Reset();
    TempDir official{"official"};
    TempDir stage{"stage"};
    TempDir scratch{"scratch"};
    Workshop workshop;
    const int owner = EnsureUser("source_friend_owner");
    const int viewer = EnsureUser("source_friend_viewer");
    workshop.Publish("friend:cards", owner, "friends", "published");
    REQUIRE(Database::Get()
                .Exec("INSERT OR REPLACE INTO friends (user_a, user_b, status) "
                      "VALUES (?, ?, 'accepted');",
                      {"source_friend_owner", "source_friend_viewer"})
                .has_value());

    auto source = std::make_shared<ModSource>(
        SourceConfig(official.path, stage.path, scratch.path), &workshop.store,
        &workshop.objects);
    // INFO: friends resolve by username, so two viewers with one id must not
    //       share a cached registry view.
    CHECK(HasCandidate(source->List({viewer, "source_friend_viewer"}),
                       "friend:cards"));
    CHECK_FALSE(HasCandidate(source->List({viewer, "someone_else"}),
                             "friend:cards"));
}

TEST_CASE("mod source: an unavailable id is reported, not dropped") {
    AssetRegistry::Instance().Reset();
    TempDir official{"official"};
    TempDir stage{"stage"};
    TempDir scratch{"scratch"};
    Workshop workshop;
    const int owner = EnsureUser("source_missing_owner");
    workshop.Publish("ok:cards", owner, "public", "published");

    auto source = std::make_shared<ModSource>(
        SourceConfig(official.path, stage.path, scratch.path), &workshop.store,
        &workshop.objects);
    ModCache cache(source);
    const workshop::WorkshopViewer viewer{owner, "source_missing_owner"};
    auto lease = cache.Acquire(viewer, {"cards", "nothere"});
    REQUIRE_FALSE(lease.has_value());
    CHECK(lease.error().code == Error::Code::kInvalidInput);
    CHECK(lease.error().message.find("nothere") != std::string::npos);
}

TEST_CASE("mod source: official content always wins a local-id collision") {
    AssetRegistry::Instance().Reset();
    TempDir official{"official"};
    TempDir stage{"stage"};
    TempDir scratch{"scratch"};
    WriteOfficialMod(official.path, "uni");
    Workshop workshop;
    const int owner = EnsureUser("source_collision_owner");
    workshop.Publish("author:uni", owner, "public", "published");

    auto source = std::make_shared<ModSource>(
        SourceConfig(official.path, stage.path, scratch.path), &workshop.store,
        &workshop.objects);
    const workshop::WorkshopViewer viewer{owner, "source_collision_owner"};

    auto by_local = source->SelectUnion({viewer}, "", {"uni"});
    REQUIRE(by_local.candidates.size() == 1);
    CHECK(by_local.candidates[0].origin == "official");
    CHECK(by_local.candidates[0].id == "uni");

    // INFO: even an explicitly named bundle id may not shadow the shipped mod.
    auto by_bundle = source->SelectUnion({viewer}, "", {"author:uni"});
    REQUIRE(by_bundle.candidates.size() == 1);
    CHECK(by_bundle.candidates[0].origin == "official");

    // INFO: an official-only acquisition never sees the Workshop candidate.
    auto only = source->SelectUnion({viewer}, "", {"author:uni"}, true);
    CHECK(only.candidates.empty());
    REQUIRE(only.missing.size() == 1);
    CHECK(only.missing[0] == "author:uni");

    const auto catalog = source->Catalog({viewer});
    REQUIRE(catalog.size() == 1);
    CHECK(catalog[0].local_id == "uni");
    CHECK(catalog[0].origin == "official");
}

TEST_CASE("mod source: the official lease never stages a workshop collision") {
    AssetRegistry::Instance().Reset();
    TempDir official{"official"};
    TempDir stage{"stage"};
    TempDir scratch{"scratch"};
    WriteOfficialMod(official.path, "uni");
    Workshop workshop;
    const int owner = EnsureUser("source_collision_lease");
    workshop.Publish("author:uni", owner, "public", "published");

    auto source = std::make_shared<ModSource>(
        SourceConfig(official.path, stage.path, scratch.path), &workshop.store,
        &workshop.objects);
    ModCache cache(source);
    auto lease = cache.AcquireUnion({}, "", source->OfficialIds(), true);
    REQUIRE(lease.has_value());
    REQUIRE((*lease)->loaded.mods.size() == 1);
    const fs::path linked = fs::read_symlink((*lease)->root / "uni");
    CHECK(linked == fs::absolute(official.path / "uni"));
    CHECK(source->SnapshotStats().decrypts == 0);
}

TEST_CASE("mod source: concurrent release and re-stage keep the folder") {
    AssetRegistry::Instance().Reset();
    TempDir official{"official"};
    TempDir stage{"stage"};
    TempDir scratch{"scratch"};
    WriteOfficialMod(official.path, "alpha");
    Workshop workshop;
    const int owner = EnsureUser("source_teardown_owner");
    workshop.Publish("teardown:priv", owner, "private", "draft");

    auto source = std::make_shared<ModSource>(
        SourceConfig(official.path, stage.path, scratch.path), &workshop.store,
        &workshop.objects);
    ModCache cache(source);
    const workshop::WorkshopViewer viewer{owner, "source_teardown_owner"};

    std::atomic<int> acquire_failures{0};
    std::atomic<int> dangling{0};
    auto worker = [&] {
        for (int i = 0; i < 40; ++i) {
            std::vector<std::string> required{"priv"};
            if (i % 2 != 0) required.push_back("alpha");
            auto lease = cache.Acquire(viewer, required);
            if (!lease) {
                ++acquire_failures;
                continue;
            }
            // INFO: a lease always carries its plaintext; a release that beats
            //       a re-stage must never delete the successor's folder.
            if (!fs::exists((*lease)->root / "priv" / "mod.json")) {
                ++dangling;
            }
        }
    };
    std::thread first(worker);
    std::thread second(worker);
    std::thread third(worker);
    first.join();
    second.join();
    third.join();
    CAPTURE(acquire_failures.load());
    CAPTURE(dangling.load());
    CHECK(acquire_failures == 0);
    CHECK(dangling == 0);
    CHECK(source->SnapshotStats().decrypts >= 1);
}
