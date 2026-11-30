#include <doctest/doctest.h>

#include <workshop/moderation.hpp>

#include <set>

TEST_SUITE("WorkshopModeration") {
TEST_CASE("operator allowlist: an empty value names nobody") {
    CHECK(workshop::ParseOperatorUserIds("").empty());
    CHECK(workshop::ParseOperatorUserIds("   ").empty());
    CHECK(workshop::ParseOperatorUserIds(",").empty());
    CHECK(workshop::ParseOperatorUserIds(" , , ").empty());
}

TEST_CASE("operator allowlist: one id") {
    CHECK(workshop::ParseOperatorUserIds("42") == std::set<int>{42});
    CHECK(workshop::ParseOperatorUserIds(" 42 ") == std::set<int>{42});
}

TEST_CASE("operator allowlist: several ids with whitespace") {
    CHECK(workshop::ParseOperatorUserIds("7, 13 ,21") ==
          std::set<int>{7, 13, 21});
}

TEST_CASE("operator allowlist: junk is skipped") {
    CHECK(workshop::ParseOperatorUserIds("5,abc,-3,, 9") == std::set<int>{5, 9});
    CHECK(workshop::ParseOperatorUserIds("1.5,3x") == std::set<int>{});
}

TEST_CASE("operator allowlist: duplicates collapse") {
    CHECK(workshop::ParseOperatorUserIds("4,4, 4") == std::set<int>{4});
}
}  // TEST_SUITE
