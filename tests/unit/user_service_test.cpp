#include <doctest/doctest.h>

#include <database.hpp>
#include <services/user_service.hpp>

#include <string>
#include <vector>

namespace {

// INFO: every row this file inserts shares the `lookup_test_` prefix, so the
//       prefix searches below cannot see another test file's accounts.
void CleanupRows() {
    auto result = Database::Get().Exec("DELETE FROM users WHERE username LIKE 'lookup_test_%';");
    REQUIRE(result.has_value());
}

void InsertUser(const std::string& username) {
    auto insert = Database::Get().Exec(
        "INSERT OR IGNORE INTO users (username, pass_hash, salt, email) VALUES (?, 'h', 's', ?);",
        {username, username + "@lookup.test"});
    REQUIRE(insert.has_value());
}

struct LookupFixture {
    LookupFixture() {
        REQUIRE(Database::Get().RunMigrations().has_value());
        CleanupRows();
        for (const char* name : {"lookup_test_alice", "lookup_test_bob", "lookup_test_bobby",
                                 "lookup_test_Bob_2", "lookup_test_b_b"}) {
            InsertUser(name);
        }
    }
    ~LookupFixture() { CleanupRows(); }
};

/** @brief True when `names` holds `wanted`. */
bool Holds(const std::vector<std::string>& names, const std::string& wanted) {
    for (const std::string& name : names) {
        if (name == wanted) return true;
    }
    return false;
}

}  // namespace

TEST_SUITE("UserService") {

TEST_CASE("SearchUsernames: one character and an empty query never reach the table") {
    LookupFixture f;
    UserService svc;

    CHECK(svc.SearchUsernames("l", 8, "").value().empty());
    CHECK(svc.SearchUsernames("", 8, "").value().empty());
    CHECK(svc.SearchUsernames("   ", 8, "").value().empty());
    CHECK_FALSE(svc.SearchUsernames("lo", 8, "").value().empty());
}

TEST_CASE("SearchUsernames: matches a prefix case-insensitively") {
    LookupFixture f;
    UserService svc;

    for (const char* query : {"lookup_test_bob", "LOOKUP_TEST_BOB", "Lookup_Test_Bob"}) {
        auto found = svc.SearchUsernames(query, 8, "");
        REQUIRE(found.has_value());
        CHECK(Holds(*found, "lookup_test_bob"));
        CHECK(Holds(*found, "lookup_test_bobby"));
    }
}

TEST_CASE("SearchUsernames: an uppercase tail does not cut the range short") {
    LookupFixture f;
    UserService svc;

    // INFO: 'Z' folds to 'z' but its byte increment lands on '['; folding the
    //       query first is what keeps "bob" and "bobby" inside the bound.
    auto found = svc.SearchUsernames("lookup_test_BOB", 8, "");
    REQUIRE(found.has_value());
    CHECK(Holds(*found, "lookup_test_bob"));
    CHECK(Holds(*found, "lookup_test_bobby"));
    CHECK(Holds(*found, "lookup_test_Bob_2"));
}

TEST_CASE("SearchUsernames: prefix only, so a middle fragment matches nothing") {
    LookupFixture f;
    UserService svc;

    CHECK(svc.SearchUsernames("test_alice", 8, "").value().empty());
    CHECK(svc.SearchUsernames("alice", 8, "").value().empty());
}

TEST_CASE("SearchUsernames: a query that matches nobody is an empty list, not an error") {
    LookupFixture f;
    UserService svc;

    auto found = svc.SearchUsernames("lookup_test_zzz", 8, "");
    REQUIRE(found.has_value());
    CHECK(found->empty());
}

TEST_CASE("SearchUsernames: LIKE wildcards and non-username characters are literal") {
    LookupFixture f;
    UserService svc;

    CHECK(svc.SearchUsernames("%", 8, "").value().empty());
    CHECK(svc.SearchUsernames("lookup_test_%", 8, "").value().empty());
    CHECK(svc.SearchUsernames("lookup_test_ al", 8, "").value().empty());
    CHECK(svc.SearchUsernames("lookup_test_al!", 8, "").value().empty());

    // INFO: '_' is a username character, never a single-character wildcard.
    auto underscore = svc.SearchUsernames("lookup_test_b_b", 8, "");
    REQUIRE(underscore.has_value());
    CHECK(underscore->size() == 1);
    CHECK(underscore->at(0) == "lookup_test_b_b");
}

TEST_CASE("SearchUsernames: the caller is not offered to itself") {
    LookupFixture f;
    UserService svc;

    auto found = svc.SearchUsernames("lookup_test_bob", 8, "lookup_test_bob");
    REQUIRE(found.has_value());
    CHECK_FALSE(Holds(*found, "lookup_test_bob"));
    CHECK(Holds(*found, "lookup_test_bobby"));
    CHECK(Holds(*found, "lookup_test_Bob_2"));
}

TEST_CASE("SearchUsernames: the limit defaults, clamps and caps") {
    LookupFixture f;
    for (int i = 0; i < 25; ++i) {
        InsertUser("lookup_test_cap_" + std::to_string(i));
    }
    UserService svc;

    CHECK(svc.SearchUsernames("lookup_test_cap_", 100, "")->size() ==
          static_cast<std::size_t>(UserService::kMaxLimit));
    CHECK(svc.SearchUsernames("lookup_test_cap_", 0, "")->size() ==
          static_cast<std::size_t>(UserService::kDefaultLimit));
    CHECK(svc.SearchUsernames("lookup_test_cap_", -3, "")->size() ==
          static_cast<std::size_t>(UserService::kDefaultLimit));
    CHECK(svc.SearchUsernames("lookup_test_cap_", 3, "")->size() == static_cast<std::size_t>(3));
}

TEST_CASE("SearchUsernames: an over-long query returns an empty list") {
    LookupFixture f;
    UserService svc;

    const std::string too_long(33, 'a');
    CHECK(svc.SearchUsernames(too_long, 8, "").value().empty());
}

TEST_CASE("SearchUsernames: the query plan seeks the NOCASE index") {
    LookupFixture f;

    // INFO: mirrors the service statement; a regression to LIKE, substring or
    //       a missing collation shows up here as a scan.
    auto plan = Database::Get().Query(
        "EXPLAIN QUERY PLAN SELECT username FROM users "
        "WHERE username >= ? COLLATE NOCASE AND username < ? COLLATE NOCASE "
        "AND username <> ? "
        "ORDER BY username COLLATE NOCASE LIMIT ?;",
        {std::string("lookup_test_"), std::string("lookup_test`"), std::string(), 8});
    REQUIRE(plan.has_value());

    std::string details;
    for (const DbRow& row : *plan) details += row.GetOr<std::string>("detail", "") + "\n";
    CHECK(details.find("idx_users_username_nocase") != std::string::npos);
    CHECK(details.find("SEARCH") != std::string::npos);
}

}  // TEST_SUITE
