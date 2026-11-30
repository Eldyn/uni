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
    (void)Db().Exec("DELETE FROM workshop_audit;");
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

    REQUIRE(store.Moderate("b:mod", 0, workshop::kActionApprove, "").has_value());
    CHECK(CanView(store, other, "other_b", "b:mod"));

    REQUIRE(store.Moderate("b:mod", workshop::kSystemActor, workshop::kActionBlock,
                           "abuse")
                .has_value());
    CHECK_FALSE(CanView(store, other, "other_b", "b:mod"));
}

TEST_CASE("workshop store: block and revert need a reason and are audited") {
    Reset();
    workshop::WorkshopStore store(Db(), {});
    const int owner = InsertUser("owner_pub");
    REQUIRE(store.Upsert(Mod("p:mod", owner, "public", "draft")).has_value());

    // INFO: no action name reaches `published` except approve.
    CHECK_FALSE(store.Moderate("p:mod", workshop::kSystemActor, "published", "x")
                    .has_value());
    CHECK_FALSE(store.Moderate("p:mod", workshop::kSystemActor,
                               workshop::kActionBlock, " ")
                    .has_value());
    CHECK(store.Get("p:mod")->status == "draft");

    REQUIRE(store.Moderate("p:mod", workshop::kSystemActor, workshop::kActionBlock,
                           "abuse")
                .has_value());
    CHECK(store.Get("p:mod")->status == "blocked");
    const auto blocked = store.LatestModeration("p:mod");
    REQUIRE(blocked.has_value());
    CHECK(blocked->action == "block");
    CHECK(blocked->actor_user_id == workshop::kSystemActor);
    CHECK_FALSE(store.Moderate("p:mod", workshop::kSystemActor,
                               workshop::kActionBlock, "again")
                    .has_value());

    REQUIRE(store.Moderate("p:mod", workshop::kSystemActor,
                           workshop::kActionRevert, "cleared")
                .has_value());
    CHECK(store.Get("p:mod")->status == "draft");
    CHECK(store.LatestModeration("p:mod")->action == "revert");
}

TEST_CASE("workshop store: the reason is capped at 500 bytes") {
    Reset();
    workshop::WorkshopStore store(Db(), {});
    const int owner = InsertUser("owner_cap");
    REQUIRE(store.Upsert(Mod("cap:mod", owner, "public", "draft")).has_value());
    CHECK_FALSE(store.Moderate("cap:mod", 7, workshop::kActionReject,
                               std::string(501, 'x'))
                    .has_value());
    CHECK(store.Get("cap:mod")->status == "draft");
    CHECK(store.Moderate("cap:mod", 7, workshop::kActionReject,
                         std::string(500, 'x'))
              .has_value());
}

TEST_CASE("workshop store: an owner cannot approve their own item") {
    Reset();
    workshop::WorkshopStore store(Db(), {});
    const int owner = InsertUser("owner_self");
    const int other = InsertUser("operator_self");
    REQUIRE(store.Upsert(Mod("self:mod", owner, "public", "draft")).has_value());

    CHECK_FALSE(store.Moderate("self:mod", owner, workshop::kActionApprove, "")
                    .has_value());
    CHECK(store.Get("self:mod")->status == "draft");
    CHECK_FALSE(store.LatestModeration("self:mod").has_value());
    // INFO: the system actor is not an account, so the script route may approve.
    CHECK(store.Moderate("self:mod", other, workshop::kActionApprove, "")
              .has_value());
    CHECK(store.Get("self:mod")->status == "published");
}

TEST_CASE("workshop store: a visibility change never publishes unreviewed bytes") {
    Reset();
    workshop::WorkshopStore store(Db(), {});
    const int owner = InsertUser("owner_vis");
    const int other = InsertUser("other_vis");

    // INFO: a published private row with no approval on record (a legacy row)
    //       waits in draft when it becomes public.
    REQUIRE(store.Upsert(Mod("vis:legacy", owner, "private", "published"))
                .has_value());
    REQUIRE(store.SetVisibility("vis:legacy", owner, "public").has_value());
    CHECK(store.Get("vis:legacy")->status == "draft");
    CHECK_FALSE(CanView(store, other, "other_vis", "vis:legacy"));

    // INFO: with an approval of this version on record, the move keeps it.
    REQUIRE(store.Upsert(Mod("vis:ok", owner, "public", "draft")).has_value());
    REQUIRE(store.Moderate("vis:ok", 0, workshop::kActionApprove, "").has_value());
    REQUIRE(store.SetVisibility("vis:ok", owner, "private").has_value());
    CHECK(store.Get("vis:ok")->status == "published");
    REQUIRE(store.SetVisibility("vis:ok", owner, "public").has_value());
    CHECK(store.Get("vis:ok")->status == "published");

    // INFO: a new version leaves the approval behind, so it needs a new one.
    workshop::WorkshopMod next = Mod("vis:ok", owner, "private", "published");
    next.version = "1.1.0";
    next.bundle_hash = std::string(64, 'b');
    REQUIRE(store.Upsert(next).has_value());
    REQUIRE(store.SetVisibility("vis:ok", owner, "public").has_value());
    CHECK(store.Get("vis:ok")->status == "draft");

    CHECK_FALSE(store.SetVisibility("vis:ok", other, "public").has_value());
}

TEST_CASE("workshop store: a rollback is audited and returns the item to review") {
    Reset();
    workshop::WorkshopStore store(Db(), {});
    const int owner = InsertUser("owner_rb");
    workshop::WorkshopMod first = Mod("rb:mod", owner, "public", "draft");
    workshop::WorkshopMod second = first;
    second.version = "1.0.1";
    second.bundle_hash = std::string(64, 'b');
    REQUIRE(store.Upsert(first).has_value());
    REQUIRE(store.Upsert(second).has_value());
    REQUIRE(store.Moderate("rb:mod", 0, workshop::kActionApprove, "").has_value());

    CHECK_FALSE(store.RollbackTo("rb:mod", "1.0.0", workshop::WorkshopIdentity{}, 0, "  ").has_value());
    CHECK(store.Get("rb:mod")->version == "1.0.1");
    REQUIRE(store.RollbackTo("rb:mod", "1.0.0", workshop::WorkshopIdentity{}, 0,
                            "bad 1.0.1")
                .has_value());
    CHECK(store.Get("rb:mod")->version == "1.0.0");
    CHECK(store.Get("rb:mod")->status == "draft");
    const auto entry = store.LatestModeration("rb:mod");
    REQUIRE(entry.has_value());
    CHECK(entry->action == "rollback");
    CHECK(entry->version == "1.0.0");
    CHECK(entry->reason == "bad 1.0.1");

    // INFO: a blocked item stays blocked across a rollback.
    REQUIRE(store.Moderate("rb:mod", 0, workshop::kActionBlock, "abuse")
                .has_value());
    REQUIRE(store.RollbackTo("rb:mod", "1.0.1", workshop::WorkshopIdentity{}, 0,
                            "again").has_value());
    CHECK(store.Get("rb:mod")->status == "blocked");
}

TEST_CASE("workshop store: rejected and taken-down items are unusable on a whitelist") {
    Reset();
    workshop::WorkshopStore store(Db(), {});
    const int owner = InsertUser("owner_wl");
    const int invited = InsertUser("invited_wl");
    REQUIRE(store.Upsert(Mod("wl:down", owner, "public", "draft")).has_value());
    REQUIRE(store.Upsert(Mod("wl:no", owner, "public", "draft")).has_value());
    REQUIRE(store.Moderate("wl:down", 0, workshop::kActionApprove, "").has_value());
    REQUIRE(store.Moderate("wl:down", 0, workshop::kActionTakedown, "stolen")
                .has_value());
    REQUIRE(store.Moderate("wl:no", 0, workshop::kActionReject, "bad").has_value());

    for (const std::string id : {"wl:down", "wl:no"}) {
        REQUIRE(store.SetVisibility(id, owner, "whitelist").has_value());
        REQUIRE(store.SetAccess(id, owner, {invited}).has_value());
        CHECK_FALSE(CanView(store, invited, "invited_wl", id));
        CHECK(CanView(store, owner, "owner_wl", id));
        for (const auto& mod : store.ListUsable({invited, "invited_wl"})) {
            CHECK(mod.mod_id != id);
        }
    }
}

TEST_CASE("workshop store: a friends draft waits for review") {
    Reset();
    workshop::WorkshopStore store(Db(), {});
    const int owner = InsertUser("owner_fr");
    const int friend_id = InsertUser("friend_fr");
    REQUIRE(Db()
                .Exec("INSERT INTO friends (user_a, user_b, status) VALUES (?, ?, "
                      "'accepted');",
                      {"owner_fr", "friend_fr"})
                .has_value());
    REQUIRE(store.Upsert(Mod("f:mod", owner, "friends", "draft")).has_value());
    CHECK_FALSE(CanView(store, friend_id, "friend_fr", "f:mod"));
    REQUIRE(store.Moderate("f:mod", 0, workshop::kActionApprove, "").has_value());
    CHECK(CanView(store, friend_id, "friend_fr", "f:mod"));
}

TEST_CASE("workshop store: the queue lists only reviewable drafts, oldest first") {
    Reset();
    workshop::WorkshopStore store(Db(), {});
    const int owner = InsertUser("owner_q");
    REQUIRE(store.Upsert(Mod("q:public", owner, "public", "draft")).has_value());
    REQUIRE(store.Upsert(Mod("q:friends", owner, "friends", "draft")).has_value());
    REQUIRE(store.Upsert(Mod("q:private", owner, "private", "draft")).has_value());
    REQUIRE(store.Upsert(Mod("q:live", owner, "public", "published")).has_value());

    const auto queue = store.ListReviewQueue(20, 0);
    REQUIRE(queue.size() == 2);
    bool public_row = false;
    bool friends_row = false;
    for (const workshop::WorkshopMod& mod : queue) {
        if (mod.mod_id == "q:public") public_row = true;
        if (mod.mod_id == "q:friends") friends_row = true;
        CHECK(mod.mod_id != "q:private");
        CHECK(mod.mod_id != "q:live");
    }
    CHECK(public_row);
    CHECK(friends_row);
    CHECK(store.CountReviewQueue() == 2);
    CHECK(store.ListReviewQueue(1, 1).size() == 1);
}

TEST_CASE("workshop store: reject and takedown need a reason and are audited") {
    Reset();
    workshop::WorkshopStore store(Db(), {});
    const int owner = InsertUser("owner_m");
    REQUIRE(store.Upsert(Mod("m:mod", owner, "public", "draft")).has_value());

    CHECK_FALSE(store.Moderate("m:mod", 7, workshop::kActionReject, "  ")
                    .has_value());
    REQUIRE(store.Moderate("m:mod", 7, workshop::kActionReject, "bad art")
                .has_value());
    CHECK(store.Get("m:mod")->status == "rejected");
    const auto rejected = store.LatestModeration("m:mod");
    REQUIRE(rejected.has_value());
    CHECK(rejected->action == "reject");
    CHECK(rejected->reason == "bad art");
    CHECK(rejected->actor_user_id == 7);
    CHECK(rejected->version == "1.0.0");

    // INFO: a rejected item is not published, so a takedown has nothing to do.
    CHECK_FALSE(store.Moderate("m:mod", 7, workshop::kActionTakedown, "gone")
                    .has_value());
    CHECK(store.Get("m:mod")->status == "rejected");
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
        CHECK(store.RollbackTo("txn:rollback", "1.0.0", first.identity)
                  .has_value());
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

    REQUIRE(store.RollbackTo("roll:art", "1.0.0", first.identity).has_value());
    const auto row = store.Get("roll:art");
    REQUIRE(row.has_value());
    CHECK(row->version == "1.0.0");
    CHECK(row->identity.capsule_hash == std::string(64, 'a'));
    CHECK(row->identity.gallery_hashes ==
          std::vector<std::string>{std::string(64, 'b'), std::string(64, 'c')});
}

TEST_CASE("workshop store: a draft keeps the approved copy for players") {
    Reset();
    workshop::WorkshopStore store(Db(), {});
    const int owner = InsertUser("owner_pub_draft");
    const int other = InsertUser("other_pub_draft");
    const workshop::WorkshopViewer player{other, "other_pub_draft"};

    workshop::WorkshopMod first = Mod("g:mod", owner, "public", "draft");
    first.identity.name = "Approved";
    first.identity.summary = "approved summary";
    first.identity.capsule_hash = std::string(64, 'a');
    first.identity.gallery_hashes = {std::string(64, 'b')};
    REQUIRE(store.Upsert(first).has_value());
    REQUIRE(store.Moderate("g:mod", workshop::kSystemActor,
                           workshop::kActionApprove, "")
                .has_value());

    const auto approved = store.Get("g:mod");
    REQUIRE(approved.has_value());
    REQUIRE(approved->published_version == "1.0.0");
    CHECK(approved->published_identity.name == "Approved");

    // INFO: the upload of a new version keeps the approved snapshot, exactly
    //       as the controller does before it writes the row.
    workshop::WorkshopMod second = *approved;
    second.version = "1.1.0";
    second.bundle_hash = std::string(64, 'c');
    second.bundle_bytes = 20;
    second.status = "draft";
    second.identity.name = "Draft";
    second.identity.summary = "draft summary";
    second.identity.capsule_hash = std::string(64, 'd');
    second.identity.gallery_hashes = {std::string(64, 'e')};
    REQUIRE(store.Upsert(second).has_value());

    const auto draft = store.Get("g:mod");
    REQUIRE(draft.has_value());
    CHECK(draft->version == "1.1.0");
    CHECK(draft->published_version == "1.0.0");

    const auto shown = workshop::ResolveForViewer(*draft, player);
    CHECK(shown.version == "1.0.0");
    CHECK(shown.bundle_hash == std::string(64, 'a'));
    CHECK(shown.bundle_bytes == 10);
    CHECK(shown.status == "published");
    CHECK(shown.identity.name == "Approved");
    CHECK(shown.identity.capsule_hash == std::string(64, 'a'));

    const auto own =
        workshop::ResolveForViewer(*draft, {owner, "owner_pub_draft"});
    CHECK(own.version == "1.1.0");
    CHECK(own.identity.name == "Draft");

    CHECK(CanView(store, player.user_id, player.username, "g:mod"));
    const auto listed = store.ListUsable(player);
    REQUIRE(listed.size() == 1);
    CHECK(listed[0].version == "1.0.0");
    CHECK(listed[0].identity.name == "Approved");

    // INFO: a rejection hides the draft and leaves the approved copy serving.
    REQUIRE(store.Moderate("g:mod", workshop::kSystemActor,
                           workshop::kActionReject, "test reject")
                .has_value());
    const auto rejected = store.Get("g:mod");
    REQUIRE(rejected.has_value());
    CHECK(rejected->published_version == "1.0.0");
    CHECK(workshop::ResolveForViewer(*rejected, player).version == "1.0.0");

    // INFO: a takedown clears the publication, so nothing serves to players,
    //       but the owner keeps the row in their own list.
    REQUIRE(store.Moderate("g:mod", workshop::kSystemActor,
                           workshop::kActionTakedown, "test takedown")
                .has_value());
    const auto taken_down = store.Get("g:mod");
    REQUIRE(taken_down.has_value());
    CHECK(taken_down->status == "taken_down");
    CHECK(taken_down->published_version.empty());
    CHECK_FALSE(CanView(store, player.user_id, player.username, "g:mod"));
    CHECK(store.ListUsable(player).empty());
    CHECK(CanView(store, owner, "owner_pub_draft", "g:mod"));
    CHECK(store.ListUsable({owner, "owner_pub_draft"}).size() == 1);

    // INFO: `blocked` stays the hard hide, the owner included.
    REQUIRE(store.Moderate("g:mod", workshop::kSystemActor,
                           workshop::kActionBlock, "test block")
                .has_value());
    CHECK_FALSE(CanView(store, owner, "owner_pub_draft", "g:mod"));
    CHECK(store.ListUsable({owner, "owner_pub_draft"}).empty());
}

TEST_CASE("workshop store: a published rollback moves the approved copy") {
    Reset();
    workshop::WorkshopStore store(Db(), {});
    const int owner = InsertUser("owner_pub_rollback");
    const int other = InsertUser("other_pub_rollback");
    const workshop::WorkshopViewer player{other, "other_pub_rollback"};

    workshop::WorkshopMod first = Mod("g:roll", owner, "public", "draft");
    first.identity.name = "Old";
    first.identity.capsule_hash = std::string(64, 'a');
    REQUIRE(store.Upsert(first).has_value());
    REQUIRE(store.Moderate("g:roll", workshop::kSystemActor,
                           workshop::kActionApprove, "")
                .has_value());

    workshop::WorkshopMod second = *store.Get("g:roll");
    second.version = "1.1.0";
    second.bundle_hash = std::string(64, 'c');
    second.status = "draft";
    second.identity.name = "New";
    second.identity.capsule_hash = std::string(64, 'd');
    REQUIRE(store.Upsert(second).has_value());
    REQUIRE(store.Moderate("g:roll", workshop::kSystemActor,
                           workshop::kActionApprove, "")
                .has_value());
    {
        const auto row = store.Get("g:roll");
        REQUIRE(row.has_value());
        REQUIRE(row->published_version == "1.1.0");
        CHECK(workshop::ResolveForViewer(*row, player).identity.name == "New");
    }

    // INFO: rolling back a published item also moves the approved copy.
    REQUIRE(store.RollbackTo("g:roll", "1.0.0", first.identity).has_value());
    const auto rolled = store.Get("g:roll");
    REQUIRE(rolled.has_value());
    CHECK(rolled->version == "1.0.0");
    CHECK(rolled->published_version == "1.0.0");
    CHECK(rolled->published_bundle_hash == std::string(64, 'a'));
    const auto shown = workshop::ResolveForViewer(*rolled, player);
    CHECK(shown.identity.name == "Old");
    CHECK(shown.identity.capsule_hash == std::string(64, 'a'));
}

TEST_CASE("workshop store: recent players counts only grants inside the range") {
    Reset();
    workshop::WorkshopStore store(Db(), {});
    const int owner = InsertUser("owner_rp");
    const int first = InsertUser("first_rp");
    const int second = InsertUser("second_rp");
    REQUIRE(store.Upsert(Mod("rp:old", owner, "public", "published", true)).has_value());
    REQUIRE(store.Upsert(Mod("rp:new", owner, "public", "published", true)).has_value());
    REQUIRE(store.GrantFree(first, "rp:old").has_value());
    REQUIRE(store.GrantFree(second, "rp:old").has_value());
    REQUIRE(store.GrantFree(first, "rp:new").has_value());
    // INFO: age both grants of rp:old past the cut, keep the one of rp:new.
    REQUIRE(Db().Exec("UPDATE workshop_entitlements SET granted_s = 1000 "
                      "WHERE mod_id = 'rp:old';")
                .has_value());

    const auto gained = store.RecentPlayers(5000);
    CHECK(gained.count("rp:old") == 0);
    REQUIRE(gained.count("rp:new") == 1);
    CHECK(gained.at("rp:new") == 1);
    // INFO: a cut of zero is the whole table, so the old grants count again.
    CHECK(store.RecentPlayers(0).at("rp:old") == 2);
    // INFO: the all-time count the item page shows does not depend on the range.
    CHECK(store.Players("rp:old") == 2);
}

TEST_CASE("workshop store: the popular range query seeks its index, never scans the table") {
    REQUIRE(Db().RunMigrations().has_value());
    const std::string plan_sql = std::string("EXPLAIN QUERY PLAN ") + workshop::kRecentPlayersSql;
    const auto plan = Db().Query(plan_sql.c_str(), {0});
    REQUIRE(plan.has_value());
    std::string detail;
    for (const DbRow& row : *plan) detail += row.Get<std::string>("detail") + "\n";

    // INFO: a range seek on granted_s; a scan of the entitlement table would
    //       read `SCAN workshop_entitlements` without the index name.
    CHECK(detail.find("idx_workshop_entitlements_granted") != std::string::npos);
    CHECK(detail.find("SEARCH") != std::string::npos);
    CHECK(detail.find("SCAN workshop_entitlements USING") == std::string::npos);
    CHECK(detail.find("SCAN workshop_entitlements\n") == std::string::npos);
}
