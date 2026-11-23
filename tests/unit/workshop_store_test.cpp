#include <doctest/doctest.h>

#include <workshop/workshop_store.hpp>

#include <database.hpp>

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

}  // namespace

TEST_CASE("workshop store: official mods are always usable") {
    Reset();
    workshop::WorkshopStore store(Db(), {"uni:classic"});
    workshop::WorkshopViewer viewer{InsertUser("official_user"), "official_user"};
    CHECK(store.CanUse(viewer, "uni:classic"));
    CHECK(store.IsOfficial("uni:classic"));
}

TEST_CASE("workshop store: owner and private visibility") {
    Reset();
    workshop::WorkshopStore store(Db(), {});
    const int owner = InsertUser("owner_a");
    const int other = InsertUser("other_a");
    REQUIRE(store.Upsert(Mod("a:mod", owner, "private", "draft")).has_value());

    CHECK(store.CanUse({owner, "owner_a"}, "a:mod"));
    CHECK_FALSE(store.CanUse({other, "other_a"}, "a:mod"));
}

TEST_CASE("workshop store: public requires published status") {
    Reset();
    workshop::WorkshopStore store(Db(), {});
    const int owner = InsertUser("owner_b");
    const int other = InsertUser("other_b");
    REQUIRE(store.Upsert(Mod("b:mod", owner, "public", "draft")).has_value());
    CHECK_FALSE(store.CanUse({other, "other_b"}, "b:mod"));

    REQUIRE(store.SetStatus("b:mod", "published").has_value());
    CHECK(store.CanUse({other, "other_b"}, "b:mod"));

    REQUIRE(store.SetStatus("b:mod", "blocked").has_value());
    CHECK_FALSE(store.CanUse({other, "other_b"}, "b:mod"));
}

TEST_CASE("workshop store: whitelist membership") {
    Reset();
    workshop::WorkshopStore store(Db(), {});
    const int owner = InsertUser("owner_c");
    const int invited = InsertUser("invited_c");
    const int stranger = InsertUser("stranger_c");
    REQUIRE(store.Upsert(Mod("c:mod", owner, "whitelist", "published")).has_value());
    REQUIRE(store.SetAccess("c:mod", owner, {invited}).has_value());

    CHECK(store.CanUse({invited, "invited_c"}, "c:mod"));
    CHECK_FALSE(store.CanUse({stranger, "stranger_c"}, "c:mod"));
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

    CHECK(store.CanUse({friend_id, "friend_d"}, "d:mod"));
    CHECK_FALSE(store.CanUse({stranger, "stranger_d"}, "d:mod"));
}

TEST_CASE("workshop store: entitlement is required when flagged") {
    Reset();
    workshop::WorkshopStore store(Db(), {});
    const int owner = InsertUser("owner_e");
    const int buyer = InsertUser("buyer_e");
    REQUIRE(store
                .Upsert(Mod("e:mod", owner, "public", "published", true))
                .has_value());
    CHECK_FALSE(store.CanUse({buyer, "buyer_e"}, "e:mod"));

    REQUIRE(store.GrantEntitlement(buyer, "e:mod", "purchase", "req-1").has_value());
    CHECK(store.CanUse({buyer, "buyer_e"}, "e:mod"));
    CHECK(store.IsEntitled(buyer, "e:mod"));
}

TEST_CASE("workshop store: list hides what the viewer cannot use") {
    Reset();
    workshop::WorkshopStore store(Db(), {});
    const int owner = InsertUser("owner_f");
    const int viewer = InsertUser("viewer_f");
    REQUIRE(store.Upsert(Mod("f:private", owner, "private", "published")).has_value());
    REQUIRE(store.Upsert(Mod("f:public", owner, "public", "published")).has_value());
    REQUIRE(store.Upsert(Mod("f:draft", owner, "public", "draft")).has_value());

    const auto listed = store.ListFor({viewer, "viewer_f"});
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
}
