#include <doctest/doctest.h>
#include <database.hpp>
#include <algorithm>

TEST_SUITE("Database") {

TEST_CASE("migrations: user_version advances to latest") {
    auto applied = Database::Get().RunMigrations();
    REQUIRE(applied.has_value());

    auto ver = Database::Get().QueryOne("PRAGMA user_version;", {});
    REQUIRE(ver.has_value());
    REQUIRE(ver->has_value());
    CHECK(ver.value()->Get<int>("user_version") == 23);
}

TEST_CASE("migrations: v13 adds users.avatar_loadout as a nullable text column") {
    auto applied = Database::Get().RunMigrations();
    REQUIRE(applied.has_value());

    auto cols = Database::Get().Query("PRAGMA table_info(users);", {});
    REQUIRE(cols.has_value());

    bool found = false;
    for (const auto& row : *cols) {
        if (row.Get<std::string>("name") != "avatar_loadout") continue;
        found = true;
        CHECK(row.Get<std::string>("type") == "TEXT");
        CHECK(row.Get<int>("notnull") == 0);
    }
    CHECK(found);
}

TEST_CASE("migrations: expected tables exist") {
    auto applied = Database::Get().RunMigrations();
    REQUIRE(applied.has_value());

    auto rows = Database::Get().Query(
        "SELECT name FROM sqlite_master WHERE type = 'table' AND name = ?;",
        {std::string("users")});
    REQUIRE(rows.has_value());
    CHECK(rows->size() == 1);

    rows = Database::Get().Query(
        "SELECT name FROM sqlite_master WHERE type = 'table' AND name = ?;",
        {std::string("player_stats")});
    REQUIRE(rows.has_value());
    CHECK(rows->size() == 1);

    rows = Database::Get().Query(
        "SELECT name FROM sqlite_master WHERE type = 'table' AND name = ?;",
        {std::string("match_history")});
    REQUIRE(rows.has_value());
    CHECK(rows->size() == 1);

    rows = Database::Get().Query(
        "SELECT name FROM sqlite_master WHERE type = 'table' AND name = ?;",
        {std::string("email_verification_codes")});
    REQUIRE(rows.has_value());
    CHECK(rows->size() == 1);

    rows = Database::Get().Query(
        "SELECT name FROM sqlite_master WHERE type = 'table' AND name = ?;",
        {std::string("email_send_log")});
    REQUIRE(rows.has_value());
    CHECK(rows->size() == 1);

    rows = Database::Get().Query(
        "SELECT name FROM sqlite_master WHERE type = 'table' AND name = ?;",
        {std::string("password_reset_tokens")});
    REQUIRE(rows.has_value());
    CHECK(rows->size() == 1);

    rows = Database::Get().Query(
        "SELECT name FROM sqlite_master WHERE type = 'table' AND name = ?;",
        {std::string("workshop_audit")});
    REQUIRE(rows.has_value());
    CHECK(rows->size() == 1);
}

TEST_CASE("migrations: v2 renamed cards_played_colorswitch to cards_played_jolly") {
    auto applied = Database::Get().RunMigrations();
    REQUIRE(applied.has_value());

    auto rows = Database::Get().Query("PRAGMA table_info(player_stats);", {});
    REQUIRE(rows.has_value());

    bool has_jolly = false;
    bool has_colorswitch = false;
    for (const auto& row : *rows) {
        std::string name = row.Get<std::string>("name");
        if (name == "cards_played_jolly") has_jolly = true;
        if (name == "cards_played_colorswitch") has_colorswitch = true;
    }
    CHECK(has_jolly);
    CHECK_FALSE(has_colorswitch);
}

TEST_CASE("migrations: v7 creates password_reset_tokens with a unique token index") {
    auto applied = Database::Get().RunMigrations();
    REQUIRE(applied.has_value());

    auto cols = Database::Get().Query("PRAGMA table_info(password_reset_tokens);", {});
    REQUIRE(cols.has_value());
    std::vector<std::string> names;
    for (const auto& row : *cols) names.push_back(row.Get<std::string>("name"));
    CHECK(std::find(names.begin(), names.end(), "user_id") != names.end());
    CHECK(std::find(names.begin(), names.end(), "token_hash") != names.end());
    CHECK(std::find(names.begin(), names.end(), "expires_at") != names.end());
    CHECK(std::find(names.begin(), names.end(), "created_at") != names.end());

    auto idx = Database::Get().QueryOne(
        "SELECT name FROM sqlite_master WHERE type = 'index' AND name = ?;",
        {std::string("idx_password_reset_tokens_hash")});
    REQUIRE(idx.has_value());
    REQUIRE(idx->has_value());
}

TEST_CASE("migrations: re-running RunMigrations is a no-op") {
    auto before = Database::Get().QueryOne("PRAGMA user_version;", {});
    REQUIRE(before.has_value());
    REQUIRE(before->has_value());
    int before_version = before.value()->Get<int>("user_version");

    auto result = Database::Get().RunMigrations();
    CHECK(result.has_value());

    auto after = Database::Get().QueryOne("PRAGMA user_version;", {});
    REQUIRE(after.has_value());
    REQUIRE(after->has_value());
    CHECK(after.value()->Get<int>("user_version") == before_version);
}

TEST_CASE("TransactionGuard: begins successfully") {
    TransactionGuard tx(Database::Get());
    CHECK(tx.Ok());
    auto commit = tx.Commit();
    CHECK(commit.has_value());
}

TEST_CASE("TransactionGuard: rollback on scope exit without Commit") {
    auto drop = Database::Get().Exec("DROP TABLE IF EXISTS test_db_scratch;");
    REQUIRE(drop.has_value());
    auto create = Database::Get().Exec(
        "CREATE TABLE test_db_scratch (id INTEGER PRIMARY KEY, val TEXT);");
    REQUIRE(create.has_value());

    {
        TransactionGuard tx(Database::Get());
        REQUIRE(tx.Ok());
        auto write = Database::Get().Exec(
            "INSERT INTO test_db_scratch (id, val) VALUES (1, 'rolled_back');");
        REQUIRE(write.has_value());
    }

    auto rows = Database::Get().Query("SELECT * FROM test_db_scratch;", {});
    REQUIRE(rows.has_value());
    CHECK(rows->empty());

    auto cleanup = Database::Get().Exec("DROP TABLE IF EXISTS test_db_scratch;");
    CHECK(cleanup.has_value());
}

TEST_CASE("TransactionGuard: commit persists the write") {
    auto drop = Database::Get().Exec("DROP TABLE IF EXISTS test_db_scratch;");
    REQUIRE(drop.has_value());
    auto create = Database::Get().Exec(
        "CREATE TABLE test_db_scratch (id INTEGER PRIMARY KEY, val TEXT);");
    REQUIRE(create.has_value());

    {
        TransactionGuard tx(Database::Get());
        REQUIRE(tx.Ok());
        auto write = Database::Get().Exec(
            "INSERT INTO test_db_scratch (id, val) VALUES (1, 'committed');");
        REQUIRE(write.has_value());
        auto commit = tx.Commit();
        CHECK(commit.has_value());
    }

    auto rows = Database::Get().Query("SELECT * FROM test_db_scratch;", {});
    REQUIRE(rows.has_value());
    REQUIRE(rows->size() == 1);
    CHECK(rows->at(0).Get<std::string>("val") == "committed");

    auto cleanup = Database::Get().Exec("DROP TABLE IF EXISTS test_db_scratch;");
    CHECK(cleanup.has_value());
}

TEST_CASE("TransactionGuard: nested BEGIN fails and Ok() reflects it") {
    TransactionGuard outer(Database::Get());
    REQUIRE(outer.Ok());

    TransactionGuard inner(Database::Get());
    CHECK_FALSE(inner.Ok());
    CHECK(inner.GetError().code == Error::Code::kDatabaseFailure);

    auto commit = inner.Commit();
    CHECK_FALSE(commit.has_value());

    auto outer_commit = outer.Commit();
    CHECK(outer_commit.has_value());
}

TEST_CASE("database: migration 14 adds the economy tables") {
    auto applied = Database::Get().RunMigrations();
    REQUIRE(applied.has_value());

    auto ver = Database::Get().QueryOne("PRAGMA user_version;", {});
    REQUIRE(ver.has_value());
    REQUIRE(ver->has_value());
    CHECK(ver.value()->Get<int>("user_version") == 23);

    auto cols = Database::Get().Query("PRAGMA table_info(users);", {});
    REQUIRE(cols.has_value());
    bool found_cash_balance = false;
    for (const auto& row : *cols) {
        if (row.Get<std::string>("name") != "cash_balance") continue;
        found_cash_balance = true;
        CHECK(row.Get<std::string>("type") == "INTEGER");
        CHECK(row.Get<int>("notnull") == 1);
        CHECK(row.GetOr<std::string>("dflt_value", "") == "0");
    }
    CHECK(found_cash_balance);

    for (const char* table : {"cash_ledger", "item_ownership"}) {
        auto rows = Database::Get().Query(
            "SELECT name FROM sqlite_master WHERE type = 'table' AND name = ?;",
            {std::string(table)});
        REQUIRE(rows.has_value());
        CHECK(rows->size() == 1);
    }

    auto insert_user = Database::Get().Exec(
        "INSERT INTO users (username, pass_hash, salt, email) VALUES (?, ?, ?, ?);",
        {std::string("migration14_user"), std::string("hash"), std::string("salt"),
         std::string("migration14@example.test")});
    REQUIRE(insert_user.has_value());

    auto user = Database::Get().QueryOne(
        "SELECT id FROM users WHERE username = ?;", {std::string("migration14_user")});
    REQUIRE(user.has_value());
    REQUIRE(user->has_value());
    const int user_id = user.value()->Get<int>("id");

    auto first = Database::Get().Exec(
        "INSERT INTO cash_ledger (user_id, amount, source, ref, created_at) "
        "VALUES (?, ?, ?, ?, ?);",
        {user_id, 20, std::string("match_base"), std::string("migration14-match"), 0});
    REQUIRE(first.has_value());

    auto duplicate = Database::Get().Exec(
        "INSERT INTO cash_ledger (user_id, amount, source, ref, created_at) "
        "VALUES (?, ?, ?, ?, ?);",
        {user_id, 20, std::string("match_base"), std::string("migration14-match"), 0});
    CHECK_FALSE(duplicate.has_value());
}

TEST_CASE("database: migration 15 adds the shop tables and ownership index") {
    auto applied = Database::Get().RunMigrations();
    REQUIRE(applied.has_value());

    auto ver = Database::Get().QueryOne("PRAGMA user_version;", {});
    REQUIRE(ver.has_value());
    REQUIRE(ver->has_value());
    CHECK(ver.value()->Get<int>("user_version") == 23);

    for (const char* table : {"wishlist", "user_cosmetics"}) {
        auto rows = Database::Get().Query(
            "SELECT name FROM sqlite_master WHERE type = 'table' AND name = ?;",
            {std::string(table)});
        REQUIRE(rows.has_value());
        CHECK(rows->size() == 1);
    }

    auto index = Database::Get().Query(
        "SELECT name FROM sqlite_master WHERE type = 'index' AND name = ?;",
        {std::string("idx_item_ownership_purchased")});
    REQUIRE(index.has_value());
    CHECK(index->size() == 1);
}

TEST_CASE("database: migration 17 adds the workshop upload idempotency table") {
    auto applied = Database::Get().RunMigrations();
    REQUIRE(applied.has_value());

    auto rows = Database::Get().Query(
        "SELECT name FROM sqlite_master WHERE type = 'table' AND name = ?;",
        {std::string("workshop_uploads")});
    REQUIRE(rows.has_value());
    CHECK(rows->size() == 1);

    auto cols = Database::Get().Query("PRAGMA table_info(workshop_uploads);", {});
    REQUIRE(cols.has_value());
    bool has_request_id = false;
    for (const auto& row : *cols) {
        if (row.Get<std::string>("name") == "request_id") has_request_id = true;
    }
    CHECK(has_request_id);
}

TEST_CASE("database: migration 21 adds the workshop audit table") {
    auto applied = Database::Get().RunMigrations();
    REQUIRE(applied.has_value());

    auto cols = Database::Get().Query("PRAGMA table_info(workshop_audit);", {});
    REQUIRE(cols.has_value());
    std::vector<std::string> names;
    for (const auto& row : *cols) names.push_back(row.Get<std::string>("name"));
    for (const char* expected :
         {"id", "at_s", "actor_user_id", "action", "mod_id", "version", "reason"}) {
        CHECK(std::find(names.begin(), names.end(), expected) != names.end());
    }
    auto index = Database::Get().Query(
        "SELECT name FROM sqlite_master WHERE type = 'index' AND name = ?;",
        {std::string("idx_workshop_audit_mod")});
    REQUIRE(index.has_value());
    CHECK(index->size() == 1);
}

TEST_CASE("database: migration 19 drops the user_deck_slots receipt columns") {
    Database& db = Database::Get();

    // INFO: rebuild the v18 table shape so the upgrade runs against live rows
    REQUIRE(db.Exec("DROP TABLE IF EXISTS user_deck_slots;").has_value());
    REQUIRE(db.Exec("CREATE TABLE user_deck_slots ("
                    "user_id INTEGER PRIMARY KEY, "
                    "slots INTEGER NOT NULL DEFAULT 3, "
                    "last_price INTEGER NOT NULL DEFAULT 0, "
                    "last_request_id TEXT);")
                    .has_value());
    REQUIRE(db.Exec("INSERT INTO user_deck_slots "
                    "(user_id, slots, last_price, last_request_id) "
                    "VALUES (?, ?, ?, ?);",
                    {910001, 5, 120, std::string("req-a")})
                    .has_value());
    REQUIRE(db.Exec("INSERT INTO user_deck_slots (user_id, slots) VALUES (?, ?);",
                    {910002, 3})
                    .has_value());
    // INFO: rewinding below v20 replays v20 and v22, so take their columns off
    //       first.
    for (const char* column :
         {"name", "summary", "description_md", "author_user_id", "credits",
          "capsule_hash", "gallery_hashes", "tags", "needs_identity",
          "published_version", "published_bundle_hash", "published_bundle_bytes",
          "published_name", "published_summary", "published_description_md",
          "published_credits", "published_capsule_hash",
          "published_gallery_hashes", "published_needs_identity"}) {
        const std::string drop =
            std::string("ALTER TABLE workshop_mods DROP COLUMN ") + column + ";";
        REQUIRE(db.Exec(drop.c_str()).has_value());
    }
    // INFO: a row in the v19 shape proves the new columns take their defaults
    //       and the author seed fills existing data, not only a fresh table.
    REQUIRE(db.Exec(
        "INSERT OR REPLACE INTO workshop_mods (mod_id, owner_user_id, origin, "
        "visibility, status, version, bundle_hash, bundle_bytes, storage_key, "
        "created_s, updated_s) VALUES (?, ?, 'workshop', 'private', 'draft', "
        "'1.0.0', ?, 10, 'k', 0, 0);",
        {std::string("migration20:populated"), 910020, std::string(64, 'c')})
        .has_value());
    REQUIRE(db.Exec("PRAGMA user_version = 18;").has_value());

    auto applied = db.RunMigrations();
    REQUIRE(applied.has_value());

    auto ver = db.QueryOne("PRAGMA user_version;", {});
    REQUIRE(ver.has_value());
    REQUIRE(ver->has_value());
    CHECK(ver.value()->Get<int>("user_version") == 23);

    auto seeded = db.QueryOne(
        "SELECT author_user_id, gallery_hashes, tags, needs_identity, name "
        "FROM workshop_mods WHERE mod_id = ?;",
        {std::string("migration20:populated")});
    REQUIRE(seeded.has_value());
    REQUIRE(seeded->has_value());
    CHECK(seeded->value().Get<int>("author_user_id") == 910020);
    CHECK(seeded->value().Get<std::string>("gallery_hashes") == "[]");
    CHECK(seeded->value().Get<std::string>("tags") == "[]");
    CHECK(seeded->value().Get<int>("needs_identity") == 0);
    CHECK(seeded->value().GetOr<std::string>("name", "null") == "null");

    auto cols = db.Query("PRAGMA table_info(user_deck_slots);", {});
    REQUIRE(cols.has_value());
    std::vector<std::string> names;
    for (const auto& row : *cols) names.push_back(row.Get<std::string>("name"));
    CHECK(std::find(names.begin(), names.end(), "user_id") != names.end());
    CHECK(std::find(names.begin(), names.end(), "slots") != names.end());
    CHECK(std::find(names.begin(), names.end(), "last_price") == names.end());
    CHECK(std::find(names.begin(), names.end(), "last_request_id") == names.end());

    auto five = db.QueryOne("SELECT slots FROM user_deck_slots WHERE user_id = ?;",
                            {910001});
    REQUIRE(five.has_value());
    REQUIRE(five->has_value());
    CHECK(five.value()->Get<int>("slots") == 5);

    auto three = db.QueryOne("SELECT slots FROM user_deck_slots WHERE user_id = ?;",
                             {910002});
    REQUIRE(three.has_value());
    REQUIRE(three->has_value());
    CHECK(three.value()->Get<int>("slots") == 3);

    auto inserted = db.Exec("INSERT INTO user_deck_slots (user_id, slots) VALUES (?, ?);",
                            {910003, 3});
    CHECK(inserted.has_value());

    auto cleanup = db.Exec("DELETE FROM user_deck_slots WHERE user_id IN (?, ?, ?);",
                           {910001, 910002, 910003});
    CHECK(cleanup.has_value());
    auto row_cleanup = db.Exec("DELETE FROM workshop_mods WHERE mod_id = ?;",
                               {std::string("migration20:populated")});
    CHECK(row_cleanup.has_value());
}

TEST_CASE("DbRow: Get/GetOr/Has round-trip through a real query") {
    auto drop = Database::Get().Exec("DROP TABLE IF EXISTS test_db_scratch;");
    REQUIRE(drop.has_value());
    auto create = Database::Get().Exec(
        "CREATE TABLE test_db_scratch (id INTEGER PRIMARY KEY, val TEXT, note TEXT);");
    REQUIRE(create.has_value());
    auto insert = Database::Get().Exec(
        "INSERT INTO test_db_scratch (id, val, note) VALUES (1, 'hello', NULL);");
    REQUIRE(insert.has_value());

    auto row = Database::Get().QueryOne(
        "SELECT * FROM test_db_scratch WHERE id = ?;", {1});
    REQUIRE(row.has_value());
    REQUIRE(row->has_value());

    const DbRow& r = **row;
    CHECK(r.Has("id"));
    CHECK(r.Has("val"));
    CHECK(r.Has("note"));
    CHECK_FALSE(r.Has("nonexistent"));

    CHECK(r.Get<int>("id") == 1);
    CHECK(r.Get<std::string>("val") == "hello");

    CHECK(r.GetOr<std::string>("note", "fallback") == "fallback");
    CHECK(r.GetOr<std::string>("val", "fallback") == "hello");
    CHECK(r.GetOr<std::string>("missing", "fallback") == "fallback");

    auto cleanup = Database::Get().Exec("DROP TABLE IF EXISTS test_db_scratch;");
    CHECK(cleanup.has_value());
}

}  // TEST_SUITE
