#include <doctest/doctest.h>

#include <workshop/workshop_store.hpp>

#include <database.hpp>

#include "txn_window_support.hpp"

#include <string>
#include <vector>

namespace {

Database& Db() { return Database::Get(); }

void Reset() {
    REQUIRE(Db().RunMigrations().has_value());
    (void)Db().Exec("DELETE FROM workshop_mods;");
    (void)Db().Exec("DELETE FROM workshop_versions;");
    (void)Db().Exec("DELETE FROM workshop_access;");
    (void)Db().Exec("DELETE FROM workshop_entitlements;");
}

int InsertUser(const std::string& name) {
    auto insert = Db().Exec(
        "INSERT INTO users (username, pass_hash, salt, email) VALUES (?, 'h', 's', ?);",
        {name, name + "@example.com"});
    REQUIRE(insert.has_value());
    auto row = Db().QueryOne("SELECT id FROM users WHERE username = ?;", {name});
    REQUIRE(row.has_value());
    REQUIRE(row.value().has_value());
    return row.value()->Get<int>("id");
}

workshop::WorkshopMod Mod(const std::string& id, int owner,
                          const std::string& visibility,
                          const std::string& status,
                          bool entitlement_required = false) {
    workshop::WorkshopMod mod;
    mod.mod_id = id;
    mod.owner_user_id = owner;
    mod.origin = "workshop";
    mod.visibility = visibility;
    mod.status = status;
    mod.version = "1.0.0";
    mod.bundle_hash = std::string(64, 'a');
    mod.bundle_bytes = 10;
    mod.storage_key = "workshop/" + id + "/" + std::to_string(owner) + "/key";
    mod.entitlement_required = entitlement_required;
    return mod;
}

/** The view gate reads a loaded row, the way every route does. */
bool CanView(workshop::WorkshopStore& store, int user_id,
             const std::string& username, const std::string& mod_id) {
    const auto row = store.Get(mod_id);
    REQUIRE(row.has_value());
    return store.CanView({user_id, username}, *row);
}

}  // namespace

TEST_CASE("workshop store: official mods are always usable") {
    Reset();
    workshop::WorkshopStore store(Db(), {"uni:classic"});
    workshop::WorkshopViewer viewer{InsertUser("official_user"), "official_user"};
    workshop::WorkshopMod official;
    official.mod_id = "uni:classic";
    official.visibility = "private";
    official.status = "draft";
    CHECK(store.CanView(viewer, official));
    CHECK(store.IsOfficial("uni:classic"));
}

TEST_CASE("workshop store: owner and private visibility") {
    Reset();
    workshop::WorkshopStore store(Db(), {});
    const int owner = InsertUser("owner_a");
    const int other = InsertUser("other_a");
    REQUIRE(store.Upsert(Mod("a:mod", owner, "private", "draft")).has_value());

    CHECK(CanView(store, owner, "owner_a", "a:mod"));
    CHECK_FALSE(CanView(store, other, "other_a", "a:mod"));
}

TEST_CASE("workshop store: public requires published status") {
    Reset();
    workshop::WorkshopStore store(Db(), {});
    const int owner = InsertUser("owner_b");
    const int other = InsertUser("other_b");
    REQUIRE(store.Upsert(Mod("b:mod", owner, "public", "draft")).has_value());
    CHECK_FALSE(CanView(store, other, "other_b", "b:mod"));

    REQUIRE(store.SetStatus("b:mod", "published").has_value());
    CHECK(CanView(store, other, "other_b", "b:mod"));

    REQUIRE(store.SetStatus("b:mod", "blocked").has_value());
    CHECK_FALSE(CanView(store, other, "other_b", "b:mod"));
}

TEST_CASE("workshop store: whitelist membership") {
    Reset();
    workshop::WorkshopStore store(Db(), {});
    const int owner = InsertUser("owner_c");
    const int invited = InsertUser("invited_c");
    const int stranger = InsertUser("stranger_c");
    REQUIRE(store.Upsert(Mod("c:mod", owner, "whitelist", "published")).has_value());
    REQUIRE(store.SetAccess("c:mod", owner, {invited}).has_value());

    CHECK(CanView(store, invited, "invited_c", "c:mod"));
    CHECK_FALSE(CanView(store, stranger, "stranger_c", "c:mod"));
}

TEST_CASE("workshop store: friends-only visibility") {
    Reset();
    workshop::WorkshopStore store(Db(), {});
    const int owner = InsertUser("owner_d");
    const int friend_id = InsertUser("friend_d");
    const int stranger = InsertUser("stranger_d");
    REQUIRE(store.Upsert(Mod("d:mod", owner, "friends", "published")).has_value());
    REQUIRE(Db()
                .Exec("INSERT INTO friends (user_a, user_b, status) VALUES (?, ?, "
                      "'accepted');",
                      {"owner_d", "friend_d"})
                .has_value());

    CHECK(CanView(store, friend_id, "friend_d", "d:mod"));
    CHECK_FALSE(CanView(store, stranger, "stranger_d", "d:mod"));
}

TEST_CASE("workshop store: a locked item is browsable but not usable") {
    Reset();
    workshop::WorkshopStore store(Db(), {});
    const int owner = InsertUser("owner_e");
    const int player = InsertUser("player_e");
    REQUIRE(store
                .Upsert(Mod("e:mod", owner, "public", "published", true))
                .has_value());

    // INFO: the item page must draw while locked, so the view gate stays open.
    CHECK(CanView(store, player, "player_e", "e:mod"));
    const auto visible = store.ListVisible({player, "player_e"});
    REQUIRE(visible.size() == 1);
    CHECK_FALSE(visible.front().owned);
    CHECK(visible.front().players == 0);
    // INFO: the staging path reads this set, so a deck cannot name it yet.
    CHECK(store.ListUsable({player, "player_e"}).empty());
}

TEST_CASE("workshop store: a free grant is idempotent and unlocks the mod") {
    Reset();
    workshop::WorkshopStore store(Db(), {});
    const int owner = InsertUser("owner_g");
    const int player = InsertUser("player_g");
    const int other = InsertUser("other_g");
    REQUIRE(store
                .Upsert(Mod("g:mod", owner, "public", "published", true))
                .has_value());

    REQUIRE(store.GrantFree(player, "g:mod").has_value());
    const auto usable = store.ListUsable({player, "player_g"});
    REQUIRE(usable.size() == 1);
    CHECK(usable.front().owned);
    CHECK(usable.front().players == 1);
    CHECK(store.Players("g:mod") == 1);
    CHECK(store.IsEntitled(player, "g:mod"));

    // INFO: a second Get writes no row and adds no player.
    REQUIRE(store.GrantFree(player, "g:mod").has_value());
    CHECK(store.Players("g:mod") == 1);

    // INFO: the grant ref carries the player id, so another player is not
    //       swallowed by the UNIQUE(source, ref) index over the same mod.
    REQUIRE(store.GrantFree(other, "g:mod").has_value());
    CHECK(store.Players("g:mod") == 2);
    CHECK(store.IsEntitled(other, "g:mod"));
    auto counted = Db().QueryOne(
        "SELECT COUNT(*) AS c FROM workshop_entitlements WHERE mod_id = 'g:mod';");
    REQUIRE(counted.has_value());
    CHECK(counted->value().Get<int>("c") == 2);
}

TEST_CASE("workshop store: players counts distinct users per mod") {
    Reset();
    workshop::WorkshopStore store(Db(), {});
    const int owner = InsertUser("owner_p");
    const int first = InsertUser("first_p");
    const int second = InsertUser("second_p");
    REQUIRE(store.Upsert(Mod("p:one", owner, "public", "published", true)).has_value());
    REQUIRE(store.Upsert(Mod("p:two", owner, "public", "published", true)).has_value());

    REQUIRE(store.GrantFree(first, "p:one").has_value());
    REQUIRE(store.GrantFree(second, "p:one").has_value());
    REQUIRE(store.GrantFree(first, "p:two").has_value());
    CHECK(store.Players("p:one") == 2);
    CHECK(store.Players("p:two") == 1);
    CHECK(store.Players("p:none") == 0);
}

TEST_CASE("workshop store: list hides what the viewer cannot use") {
    Reset();
    workshop::WorkshopStore store(Db(), {});
    const int owner = InsertUser("owner_f");
    const int viewer = InsertUser("viewer_f");
    REQUIRE(store.Upsert(Mod("f:private", owner, "private", "published")).has_value());
    REQUIRE(store.Upsert(Mod("f:public", owner, "public", "published")).has_value());
    REQUIRE(store.Upsert(Mod("f:draft", owner, "public", "draft")).has_value());

    const auto listed = store.ListUsable({viewer, "viewer_f"});
    bool has_private = false;
    bool has_public = false;
    bool has_draft = false;
    for (const auto& mod : listed) {
        has_private = has_private || mod.mod_id == "f:private";
        has_public = has_public || mod.mod_id == "f:public";
        has_draft = has_draft || mod.mod_id == "f:draft";
    }
    CHECK_FALSE(has_private);
    CHECK(has_public);
    CHECK_FALSE(has_draft);

    // INFO: the browse view hides the same rows; the difference is only the
    //       entitlement filter applied to the staging set above.
    const auto visible = store.ListVisible({viewer, "viewer_f"});
    bool browsable_private = false;
    bool browsable_public = false;
    bool browsable_draft = false;
    for (const auto& mod : visible) {
        browsable_private = browsable_private || mod.mod_id == "f:private";
        browsable_public = browsable_public || mod.mod_id == "f:public";
        browsable_draft = browsable_draft || mod.mod_id == "f:draft";
    }
    CHECK_FALSE(browsable_private);
    CHECK(browsable_public);
    CHECK_FALSE(browsable_draft);
}

TEST_CASE("workshop store: the quota counts every retained version") {
    Reset();
    workshop::WorkshopStore store(Db(), {});
    const int owner = InsertUser("owner_quota");

    auto first = Mod("q:mod", owner, "private", "draft");
    REQUIRE(store.Upsert(first).has_value());
    auto second = first;
    second.version = "1.0.1";
    second.bundle_hash = std::string(64, 'b');
    second.bundle_bytes = 25;
    REQUIRE(store.Upsert(second).has_value());

    // INFO: both versions are objects on disk, so both count against the quota.
    CHECK(store.OwnerBytes(owner) == 35);
}

TEST_CASE("workshop store: delete removes the retained versions") {
    Reset();
    workshop::WorkshopStore store(Db(), {});
    const int owner = InsertUser("owner_delete");

    auto mod = Mod("d:mod", owner, "private", "draft");
    REQUIRE(store.Upsert(mod).has_value());
    auto next = mod;
    next.version = "1.0.1";
    next.bundle_hash = std::string(64, 'c');
    REQUIRE(store.Upsert(next).has_value());

    REQUIRE(store.Delete("d:mod", owner).has_value());

    auto rows = Db().QueryOne(
        "SELECT COUNT(*) AS c FROM workshop_versions WHERE mod_id = 'd:mod';");
    REQUIRE(rows.has_value());
    REQUIRE(rows->has_value());
    CHECK(rows->value().Get<int>("c") == 0);
    CHECK(store.OwnerBytes(owner) == 0);
}

TEST_CASE("workshop store: a guard never nests inside Upsert") {
    Reset();
    workshop::WorkshopStore store(Db(), {});
    const int owner = InsertUser("owner_txn_upsert");
    InsertUser("bystander_txn_upsert");

    workshop::WorkshopMod mod = Mod("txn:upsert", owner, "private", "draft");
    txn_window::ExpectNoRefusedGuard("bystander_txn_upsert", [&](int index) {
        mod.version = "1.0." + std::to_string(index);
        CHECK(store.Upsert(mod).has_value());
    });
}

TEST_CASE("workshop store: a guard never nests inside SetAccess") {
    Reset();
    workshop::WorkshopStore store(Db(), {});
    const int owner = InsertUser("owner_txn_access");
    const int invited = InsertUser("invited_txn_access");
    InsertUser("bystander_txn_access");
    REQUIRE(store.Upsert(Mod("txn:access", owner, "whitelist", "published"))
                .has_value());

    txn_window::ExpectNoRefusedGuard("bystander_txn_access", [&](int) {
        CHECK(store.SetAccess("txn:access", owner, {owner, invited})
                  .has_value());
    });
}

TEST_CASE("workshop store: a guard never nests inside Delete") {
    Reset();
    workshop::WorkshopStore store(Db(), {});
    const int owner = InsertUser("owner_txn_delete");
    InsertUser("bystander_txn_delete");

    txn_window::ExpectNoRefusedGuard("bystander_txn_delete", [&](int index) {
        const std::string mod_id = "txn:delete:" + std::to_string(index);
        REQUIRE(store.Upsert(Mod(mod_id, owner, "private", "draft"))
                    .has_value());
        CHECK(store.Delete(mod_id, owner).has_value());
    });
}

TEST_CASE("workshop store: a guard never nests inside RollbackTo") {
    Reset();
    workshop::WorkshopStore store(Db(), {});
    const int owner = InsertUser("owner_txn_rollback");
    InsertUser("bystander_txn_rollback");

    workshop::WorkshopMod first = Mod("txn:rollback", owner, "private", "draft");
    workshop::WorkshopMod second = first;
    second.version = "1.0.1";
    second.bundle_hash = std::string(64, 'b');

    txn_window::ExpectNoRefusedGuard("bystander_txn_rollback", [&](int) {
        REQUIRE(store.Upsert(first).has_value());
        REQUIRE(store.Upsert(second).has_value());
        CHECK(store.RollbackTo("txn:rollback", "1.0.0", "", {}).has_value());
    });
}

TEST_CASE("workshop store: a new version refreshes the derived identity") {
    Reset();
    workshop::WorkshopStore store(Db(), {});
    const int owner = InsertUser("owner_identity_version");

    workshop::WorkshopMod first = Mod("id:rename", owner, "private", "draft");
    first.identity.name = "Old Name";
    first.identity.summary = "Old summary";
    first.identity.description_md = "Old text";
    first.identity.credits = "Old credits";
    first.identity.capsule_hash = std::string(64, 'a');
    first.identity.gallery_hashes = {std::string(64, 'b')};
    first.identity.tags = {"keep"};
    first.identity.needs_identity = false;
    REQUIRE(store.Upsert(first).has_value());

    workshop::WorkshopMod second = first;
    second.version = "1.1.0";
    second.bundle_hash = std::string(64, 'c');
    second.identity.name = "New Name";
    second.identity.summary = "New summary";
    second.identity.description_md = "New text";
    second.identity.credits = "New credits";
    second.identity.capsule_hash = std::string(64, 'd');
    second.identity.gallery_hashes.clear();
    second.identity.tags = {"replaced"};
    second.identity.needs_identity = true;
    REQUIRE(store.Upsert(second).has_value());

    const auto row = store.Get("id:rename");
    REQUIRE(row.has_value());
    CHECK(row->version == "1.1.0");
    CHECK(row->identity.name == "New Name");
    CHECK(row->identity.summary == "New summary");
    CHECK(row->identity.description_md == "New text");
    CHECK(row->identity.credits == "New credits");
    CHECK(row->identity.capsule_hash == std::string(64, 'd'));
    CHECK(row->identity.gallery_hashes.empty());
    CHECK(row->identity.needs_identity);
    // INFO: tags have no bundle source, so an upload leaves them alone.
    CHECK(row->identity.tags == std::vector<std::string>{"keep"});
}

TEST_CASE("workshop store: a rollback moves the art hashes with the version") {
    Reset();
    workshop::WorkshopStore store(Db(), {});
    const int owner = InsertUser("owner_rollback_art");

    workshop::WorkshopMod first = Mod("roll:art", owner, "private", "draft");
    first.identity.capsule_hash = std::string(64, 'a');
    first.identity.gallery_hashes = {std::string(64, 'b'), std::string(64, 'c')};
    REQUIRE(store.Upsert(first).has_value());

    workshop::WorkshopMod second = first;
    second.version = "1.0.1";
    second.bundle_hash = std::string(64, 'd');
    second.identity.capsule_hash = std::string(64, 'e');
    second.identity.gallery_hashes.clear();
    REQUIRE(store.Upsert(second).has_value());

    REQUIRE(store.RollbackTo("roll:art", "1.0.0", first.identity.capsule_hash,
                             first.identity.gallery_hashes)
                .has_value());
    const auto row = store.Get("roll:art");
    REQUIRE(row.has_value());
    CHECK(row->version == "1.0.0");
    CHECK(row->identity.capsule_hash == std::string(64, 'a'));
    CHECK(row->identity.gallery_hashes ==
          std::vector<std::string>{std::string(64, 'b'), std::string(64, 'c')});
}
