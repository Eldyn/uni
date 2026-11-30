#include <doctest/doctest.h>

#include <common/base64.hpp>
#include <common/crypto_hash.hpp>
#include <database.hpp>
#include <workshop/art.hpp>
#include <workshop/identity.hpp>
#include <workshop/object_store.hpp>
#include <workshop/workshop_store.hpp>

#include "workshop_png_support.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

/**
 * Workshop identity: art checks, bundle defaults, the migration columns and
 * the boot backfill, including a row whose bundle is gone.
 */

namespace fs = std::filesystem;
using nlohmann::json;
using workshop_test::MakePng;

namespace {

constexpr int kOwnerId = 7;

workshop::Bundle BundleWith(std::vector<workshop::BundleFile> files,
                            const std::string& manifest_mod = R"({"identifier":"pack"})") {
    files.insert(files.begin(),
                 workshop::BundleFile{"mod.json", "{\"mod\":" + manifest_mod + "}"});
    return workshop::Bundle{"author:pack", "1.0.0", std::move(files)};
}

workshop::BundleFile Capsule(const std::string& png) {
    return {workshop::kCapsulePath, png};
}

workshop::BundleFile Gallery(int number, const std::string& png) {
    const std::string name = (number < 10 ? "0" : "") + std::to_string(number);
    return {std::string(workshop::kGalleryPrefix) + name + ".png", png};
}

std::string BundleDocument(const workshop::Bundle& bundle) {
    json files = json::object();
    for (const workshop::BundleFile& file : bundle.files) {
        files[file.path] = Base64::Encode(
            std::vector<std::uint8_t>(file.bytes.begin(), file.bytes.end()));
    }
    return json{{"format_version", "1.0.0"},
                {"mod_id", bundle.mod_id},
                {"version", bundle.version},
                {"files", files}}.dump();
}

void ResetRows() {
    REQUIRE(Database::Get().RunMigrations().has_value());
    (void)Database::Get().Exec("DELETE FROM workshop_mods;");
    (void)Database::Get().Exec("DELETE FROM workshop_versions;");
}

void InsertPendingRow(workshop::WorkshopStore& store, const std::string& mod_id,
                      const std::string& hash) {
    workshop::WorkshopMod mod;
    mod.mod_id = mod_id;
    mod.owner_user_id = kOwnerId;
    mod.origin = "workshop";
    mod.visibility = "private";
    mod.status = "draft";
    mod.version = "1.0.0";
    mod.bundle_hash = hash;
    mod.bundle_bytes = 10;
    mod.storage_key = "k";
    REQUIRE(store.Upsert(mod).has_value());
}

struct Scratch {
    fs::path path;
    explicit Scratch(const std::string& name)
        : path(fs::temp_directory_path() / ("uni_workshop_identity_" + name)) {
        fs::remove_all(path);
        fs::create_directories(path);
    }
    ~Scratch() {
        std::error_code error;
        fs::remove_all(path, error);
    }
};

}  // namespace

TEST_CASE("workshop art: a pixel capsule and gallery pass") {
    const std::string capsule = MakePng(160, 90, 12);
    const std::string shot = MakePng(320, 180, 32);
    const auto art = workshop::ValidateBundleArt(
        BundleWith({Capsule(capsule), Gallery(2, shot), Gallery(1, MakePng(320, 180, 8))}));
    REQUIRE(art.has_value());
    CHECK(art->capsule_hash == Sha256Hex(capsule));
    REQUIRE(art->gallery_hashes.size() == 2);
    // INFO: file name order, not bundle order: 01 comes before 02.
    CHECK(art->gallery_hashes[1] == Sha256Hex(shot));
}

TEST_CASE("workshop art: a palette PNG is counted by index") {
    CHECK(workshop::ValidateBundleArt(
              BundleWith({Capsule(MakePng(160, 90, 16, true))})).has_value());
    const auto many = workshop::ValidateBundleArt(
        BundleWith({Capsule(MakePng(160, 90, 40, true))}));
    REQUIRE_FALSE(many.has_value());
    CHECK(many.error().message.find("too_many_colours") != std::string::npos);
}

TEST_CASE("workshop art: a bundle with no art is valid and has no hashes") {
    const auto art = workshop::ValidateBundleArt(BundleWith({}));
    REQUIRE(art.has_value());
    CHECK(art->capsule_hash.empty());
    CHECK(art->gallery_hashes.empty());
}

TEST_CASE("workshop art: a file over 64 KB is too large") {
    const auto art = workshop::ValidateBundleArt(BundleWith(
        {Capsule(MakePng(160, 90, 8, false, workshop::kMaxArtBytes))}));
    REQUIRE_FALSE(art.has_value());
    CHECK(art.error().message.find("workshop/capsule.png: too_large") == 0);
}

TEST_CASE("workshop art: the wrong ratio is refused") {
    const auto capsule = workshop::ValidateBundleArt(
        BundleWith({Capsule(MakePng(160, 80, 8))}));
    REQUIRE_FALSE(capsule.has_value());
    CHECK(capsule.error().message.find("wrong_size") != std::string::npos);
    // INFO: a gallery image is 320 x 180, so a capsule-sized one fails there.
    const auto gallery = workshop::ValidateBundleArt(
        BundleWith({Gallery(1, MakePng(160, 90, 8))}));
    REQUIRE_FALSE(gallery.has_value());
    CHECK(gallery.error().message.find("wrong_size") != std::string::npos);
}

TEST_CASE("workshop art: seven gallery images are too many") {
    std::vector<workshop::BundleFile> files;
    const std::string shot = MakePng(320, 180, 8);
    for (int number = 1; number <= 7; ++number) files.push_back(Gallery(number, shot));
    const auto art = workshop::ValidateBundleArt(BundleWith(std::move(files)));
    REQUIRE_FALSE(art.has_value());
    CHECK(art.error().message.find("too_many_images") != std::string::npos);
}

TEST_CASE("workshop art: more than 32 colours is refused, 32 passes") {
    CHECK(workshop::ValidateBundleArt(
              BundleWith({Capsule(MakePng(160, 90, 32))})).has_value());
    const auto art = workshop::ValidateBundleArt(
        BundleWith({Capsule(MakePng(160, 90, 33))}));
    REQUIRE_FALSE(art.has_value());
    CHECK(art.error().message.find("too_many_colours") != std::string::npos);
}

TEST_CASE("workshop art: animated and non-PNG files are refused") {
    const auto animated = workshop::ValidateBundleArt(
        BundleWith({Capsule(MakePng(160, 90, 8, false, 0, true))}));
    REQUIRE_FALSE(animated.has_value());
    CHECK(animated.error().message.find("animated") != std::string::npos);
    const auto text = workshop::ValidateBundleArt(
        BundleWith({Capsule("not a png at all")}));
    REQUIRE_FALSE(text.has_value());
    CHECK(text.error().message.find("bad_png") != std::string::npos);
}

TEST_CASE("workshop identity: the manifest gives name, summary, credits") {
    const std::string long_text(300, 'd');
    const json manifest{{"identifier", "pack"},
                        {"name", "Bomb Pack"},
                        {"description", long_text},
                        {"author", "Bomb art by X"}};
    const workshop::Bundle bundle = BundleWith({}, manifest.dump());
    const auto identity = workshop::IdentityFromBundle(bundle, {});
    CHECK(identity.name == "Bomb Pack");
    CHECK(identity.summary.size() == workshop::kMaxSummaryChars);
    CHECK(identity.description_md == long_text);
    CHECK(identity.credits == "Bomb art by X");
    // INFO: no capsule in the bundle: the generated one shows, so the owner is told.
    CHECK(identity.needs_identity);
}

TEST_CASE("workshop identity: manifest tags are trimmed, lowered, deduped and capped") {
    const json manifest{{"identifier", "pack"},
                        {"tags", json::array({" Cards ", "cards", "Chaos", 7, "",
                                              std::string(40, 'x'), "a", "b", "c", "d",
                                              "e", "f", "g"})}};
    const workshop::Bundle bundle = BundleWith({}, manifest.dump());
    const auto identity = workshop::IdentityFromBundle(bundle, {});
    REQUIRE(identity.tags.size() == workshop::kMaxTags);
    CHECK(identity.tags[0] == "cards");
    CHECK(identity.tags[1] == "chaos");
    // INFO: a tag over the length cap is dropped, never cut.
    CHECK(std::find(identity.tags.begin(), identity.tags.end(), std::string(40, 'x')) ==
          identity.tags.end());

    const workshop::Bundle bare = BundleWith({});
    CHECK(workshop::IdentityFromBundle(bare, {}).tags.empty());
}

TEST_CASE("workshop identity: a short or missing name falls back to the id") {
    const workshop::Bundle short_name =
        BundleWith({}, R"({"identifier":"pack","name":"ab"})");
    CHECK(workshop::IdentityFromBundle(short_name, {}).name == "author:pack");
    const workshop::Bundle none = BundleWith({});
    const auto identity = workshop::IdentityFromBundle(none, {});
    CHECK(identity.name == "author:pack");
    CHECK(identity.credits.empty());
}

TEST_CASE("workshop identity: a manifest name equal to the id is still a name") {
    const workshop::Bundle bundle = BundleWith(
        {Capsule(MakePng(160, 90, 8))},
        R"({"identifier":"pack","name":"author:pack"})");
    const auto art = workshop::ValidateBundleArt(bundle);
    REQUIRE(art.has_value());
    const auto identity = workshop::IdentityFromBundle(bundle, *art);
    CHECK(identity.name == "author:pack");
    CHECK_FALSE(identity.needs_identity);
}

TEST_CASE("workshop identity: a name is cut at 48 characters on a boundary") {
    std::string name;
    for (int i = 0; i < 60; ++i) name += "é";  // two bytes each
    const workshop::Bundle bundle = BundleWith(
        {}, json{{"identifier", "pack"}, {"name", name}}.dump());
    const auto identity = workshop::IdentityFromBundle(bundle, {});
    CHECK(identity.name.size() == workshop::kMaxNameChars * 2);
    CHECK(identity.name.substr(0, 2) == "é");
}

TEST_CASE("workshop identity: migration 20 adds the identity columns") {
    REQUIRE(Database::Get().RunMigrations().has_value());
    auto columns = Database::Get().Query("PRAGMA table_info(workshop_mods);", {});
    REQUIRE(columns.has_value());
    std::vector<std::string> names;
    for (const DbRow& row : *columns) {
        const std::string name = row.Get<std::string>("name");
        names.push_back(name);
        if (name == "gallery_hashes" || name == "tags") {
            CHECK(row.Get<int>("notnull") == 1);
            CHECK(row.Get<std::string>("dflt_value") == "'[]'");
        }
        if (name == "name") CHECK(row.Get<int>("notnull") == 0);
    }
    for (const char* wanted :
         {"name", "summary", "description_md", "author_user_id", "credits",
          "capsule_hash", "gallery_hashes", "tags", "needs_identity"}) {
        CHECK(std::find(names.begin(), names.end(), wanted) != names.end());
    }
}

TEST_CASE("workshop identity: a row without identity is listed as pending") {
    ResetRows();
    workshop::WorkshopStore store(Database::Get(), {"uni"});
    workshop::WorkshopMod mod;
    mod.mod_id = "author:old";
    mod.owner_user_id = kOwnerId;
    mod.origin = "workshop";
    mod.visibility = "private";
    mod.status = "draft";
    mod.version = "1.0.0";
    mod.bundle_hash = std::string(64, 'a');
    mod.bundle_bytes = 10;
    mod.storage_key = "k";
    REQUIRE(store.Upsert(mod).has_value());

    const auto pending = store.ListPendingIdentity();
    REQUIRE(pending.size() == 1);
    CHECK(pending[0].mod_id == "author:old");
    const auto stored = store.Get("author:old");
    REQUIRE(stored.has_value());
    CHECK(stored->identity.name.empty());
    CHECK(stored->author_user_id == kOwnerId);
}

TEST_CASE("workshop identity: backfill reads bundles and survives a missing one") {
    ResetRows();
    Scratch scratch("backfill");
    const std::vector<std::uint8_t> key(32, 0x42);
    workshop::WorkshopObjectStore objects(scratch.path, key);
    workshop::WorkshopStore store(Database::Get(), {"uni"});

    const std::string capsule = MakePng(160, 90, 10);
    const json manifest{{"identifier", "kept"},
                        {"name", "Kept Pack"},
                        {"description", "Cards that survive."},
                        {"author", "someone else"}};
    workshop::Bundle kept{"author:kept", "1.0.0", {}};
    kept.files = {{"mod.json", json{{"mod", manifest}}.dump()}, Capsule(capsule)};
    const std::string body = BundleDocument(kept);
    const auto stored = objects.Put(kept.mod_id, kOwnerId, kept.version, body);
    REQUIRE(stored.has_value());

    const auto make_row = [&](const std::string& mod_id, const std::string& hash) {
        workshop::WorkshopMod mod;
        mod.mod_id = mod_id;
        mod.owner_user_id = kOwnerId;
        mod.origin = "workshop";
        mod.visibility = "private";
        mod.status = "draft";
        mod.version = "1.0.0";
        mod.bundle_hash = hash;
        mod.bundle_bytes = 10;
        mod.storage_key = "k";
        REQUIRE(store.Upsert(mod).has_value());
    };
    make_row("author:kept", stored->hash);
    // INFO: this row names an object that was never written, as a lost file
    //       or a wrong key would leave it.
    make_row("author:lost", std::string(64, 'b'));

    CHECK(workshop::BackfillIdentity(store, objects) == 2);

    const auto kept_row = store.Get("author:kept");
    REQUIRE(kept_row.has_value());
    CHECK(kept_row->identity.name == "Kept Pack");
    CHECK(kept_row->identity.summary == "Cards that survive.");
    CHECK(kept_row->identity.credits == "someone else");
    CHECK(kept_row->identity.capsule_hash == Sha256Hex(capsule));
    CHECK_FALSE(kept_row->identity.needs_identity);

    const auto lost_row = store.Get("author:lost");
    REQUIRE(lost_row.has_value());
    CHECK(lost_row->identity.name == "author:lost");
    CHECK(lost_row->identity.summary.empty());
    CHECK(lost_row->identity.description_md == workshop::kNoDescription);
    CHECK(lost_row->identity.capsule_hash.empty());
    CHECK(lost_row->identity.credits.empty());
    CHECK(lost_row->identity.needs_identity);

    // INFO: a second boot has nothing left to write, and never overwrites an edit.
    CHECK(store.ListPendingIdentity().empty());
    CHECK(workshop::BackfillIdentity(store, objects) == 0);
}

TEST_CASE("workshop identity: a transient read failure retries next boot") {
    ResetRows();
    Scratch scratch("transient");
    const std::vector<std::uint8_t> key(32, 0x42);
    workshop::WorkshopObjectStore objects(scratch.path, key);
    workshop::WorkshopStore store(Database::Get(), {"uni"});

    const json manifest{{"identifier", "retry"}, {"name", "Retry Pack"}};
    workshop::Bundle bundle{"author:retry", "1.0.0", {}};
    bundle.files = {{"mod.json", json{{"mod", manifest}}.dump()}};
    const std::string body = BundleDocument(bundle);
    const auto stored = objects.Put(bundle.mod_id, kOwnerId, bundle.version, body);
    REQUIRE(stored.has_value());
    InsertPendingRow(store, bundle.mod_id, stored->hash);

    // INFO: the file parses as JSON but is not a stored object, the shape a
    //       truncated or half-written object takes. That is a transient read.
    const fs::path object = scratch.path / "workshop" / bundle.mod_id /
        std::to_string(kOwnerId) / bundle.version /
        (stored->hash + ".bundle.enc");
    {
        std::ofstream out(object, std::ios::binary | std::ios::trunc);
        out << "{}";
    }

    CHECK(workshop::BackfillIdentity(store, objects) == 0);
    const auto pending = store.Get("author:retry");
    REQUIRE(pending.has_value());
    CHECK(pending->identity.name.empty());
    CHECK(store.ListPendingIdentity().size() == 1);

    // INFO: a repaired object lets the next boot finish the row.
    REQUIRE(objects.Put(bundle.mod_id, kOwnerId, bundle.version, body).has_value());
    CHECK(workshop::BackfillIdentity(store, objects) == 1);
    const auto done = store.Get("author:retry");
    REQUIRE(done.has_value());
    CHECK(done->identity.name == "Retry Pack");
}

TEST_CASE("workshop identity: the backfill stops at the per-boot cap") {
    ResetRows();
    Scratch scratch("cap");
    const std::vector<std::uint8_t> key(32, 0x42);
    workshop::WorkshopObjectStore objects(scratch.path, key);
    workshop::WorkshopStore store(Database::Get(), {"uni"});
    for (int i = 0; i < 3; ++i) {
        InsertPendingRow(store, "author:cap" + std::to_string(i),
                         std::string(64, static_cast<char>('a' + i)));
    }

    CHECK(workshop::BackfillIdentity(store, objects, 2) == 2);
    CHECK(store.ListPendingIdentity().size() == 1);
    CHECK(workshop::BackfillIdentity(store, objects, 2) == 1);
    CHECK(store.ListPendingIdentity().empty());
}
