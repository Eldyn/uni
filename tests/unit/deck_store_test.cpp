#include <doctest/doctest.h>

#include <database.hpp>
#include <decks/deck_store.hpp>
#include <nlohmann/json.hpp>

#include <string>
#include <vector>

namespace {

using uni::decks::DeckFilter;
using uni::decks::DeckRow;
using uni::decks::DeckStore;

// INFO: fixed ids keep the cleanup exact across test files that share the
//       in-memory database.
constexpr int kOwner    = 900101;
constexpr int kFriend   = 900102;
constexpr int kStranger = 900103;

void CleanupRows() {
    Database& db = Database::Get();
    (void)db.Exec("DELETE FROM cash_ledger WHERE user_id IN (?, ?, ?);",
                  {kOwner, kFriend, kStranger});
    (void)db.Exec("DELETE FROM user_decks WHERE owner_user_id IN (?, ?, ?);",
                  {kOwner, kFriend, kStranger});
    (void)db.Exec("DELETE FROM user_deck_slots WHERE user_id IN (?, ?, ?);",
                  {kOwner, kFriend, kStranger});
    (void)db.Exec("DELETE FROM friends WHERE user_a LIKE 'deck_test_%' "
                  "OR user_b LIKE 'deck_test_%';");
    (void)db.Exec("DELETE FROM users WHERE id IN (?, ?, ?);",
                  {kOwner, kFriend, kStranger});
}

void InsertUser(int id, const std::string& username, int cash_balance = 0) {
    auto inserted = Database::Get().Exec(
        "INSERT INTO users (id, username, pass_hash, salt, email, cash_balance) "
        "VALUES (?, ?, 'hash', 'salt', ?, ?);",
        {id, username, username + "@deck.test", cash_balance});
    REQUIRE(inserted.has_value());
}

void InsertFriendship(const std::string& a, const std::string& b,
                      const std::string& status, bool reversed = false) {
    auto inserted = Database::Get().Exec(
        "INSERT INTO friends (user_a, user_b, status) VALUES (?, ?, ?);",
        reversed ? std::vector<DbValue>{b, a, status}
                 : std::vector<DbValue>{a, b, status});
    REQUIRE(inserted.has_value());
}

DeckRow MakeDeck(const std::string& name = "Chaos Classic") {
    DeckRow deck;
    deck.name        = name;
    deck.description = "Seven-zero stack with a small hand.";
    deck.visibility  = "private";
    deck.base_deck   = "uni:classic";
    deck.mods        = {"seven_zero", "uni"};
    deck.overrides   = {{"cards", {{"uni:seven", 4}}},
                        {"settings", {{"uni:starting_cards", 9}}}};
    return deck;
}

struct DeckFixture {
    DeckFixture() {
        REQUIRE(Database::Get().RunMigrations().has_value());
        CleanupRows();
        InsertUser(kOwner, "deck_test_owner", 1000);
        InsertUser(kFriend, "deck_test_friend");
        InsertUser(kStranger, "deck_test_stranger");
    }
    ~DeckFixture() { CleanupRows(); }
};

}  // namespace

TEST_SUITE("DeckStore") {

TEST_CASE("slots: three by default and the fourth create is rejected") {
    DeckFixture fixture;
    DeckStore store;

    CHECK(store.Slots(kOwner).value() == uni::decks::kDefaultDeckSlots);
    CHECK(store.Used(kOwner).value() == 0);

    for (int i = 0; i < 3; ++i) {
        auto created = store.Create(kOwner, MakeDeck("Deck " + std::to_string(i)));
        REQUIRE(created.has_value());
    }
    CHECK(store.Used(kOwner).value() == 3);

    auto fourth = store.Create(kOwner, MakeDeck("Deck 4"));
    REQUIRE_FALSE(fourth.has_value());
    CHECK(fourth.error().code == Error::Code::kConflict);
}

TEST_CASE("slots: unlock raises the count to five and is idempotent") {
    DeckFixture fixture;
    DeckStore store;

    auto first = store.UnlockSlot(kOwner, "unlock-1");
    REQUIRE(first.has_value());
    CHECK(first->status == uni::decks::SlotUnlockStatus::kOk);
    CHECK(first->slots == 4);
    CHECK(first->price == 100);
    CHECK(first->charged == 100);
    CHECK(first->balance == 900);
    CHECK_FALSE(first->replayed);
    CHECK(store.Slots(kOwner).value() == 4);

    auto replay = store.UnlockSlot(kOwner, "unlock-1");
    REQUIRE(replay.has_value());
    CHECK(replay->status == uni::decks::SlotUnlockStatus::kOk);
    CHECK(replay->slots == 4);
    CHECK(replay->price == 100);
    CHECK(replay->charged == 0);
    CHECK(replay->balance == 900);
    CHECK(replay->replayed);

    auto second = store.UnlockSlot(kOwner, "unlock-2");
    REQUIRE(second.has_value());
    CHECK(second->status == uni::decks::SlotUnlockStatus::kOk);
    CHECK(second->slots == 5);
    CHECK(second->price == 200);
    CHECK(second->charged == 200);
    CHECK(second->balance == 700);

    auto ledger = Database::Get().Query(
        "SELECT amount, source, ref FROM cash_ledger WHERE user_id = ? "
        "ORDER BY id;",
        {kOwner});
    REQUIRE(ledger.has_value());
    REQUIRE(ledger->size() == 2);
    CHECK((*ledger)[0].Get<int>("amount") == -100);
    CHECK((*ledger)[0].Get<std::string>("source") == "deck_slot");
    CHECK((*ledger)[0].Get<std::string>("ref") == "unlock-1");
    CHECK((*ledger)[1].Get<int>("amount") == -200);
    CHECK((*ledger)[1].Get<std::string>("ref") == "unlock-2");

    auto sixth = store.UnlockSlot(kOwner, "unlock-3");
    REQUIRE(sixth.has_value());
    CHECK(sixth->status == uni::decks::SlotUnlockStatus::kMaxSlots);
    CHECK(sixth->slots == 5);
    CHECK(sixth->charged == 0);
    CHECK(sixth->balance == 700);

    for (int i = 0; i < 5; ++i) {
        REQUIRE(store.Create(kOwner, MakeDeck("Deck " + std::to_string(i))).has_value());
    }
    auto overflow = store.Create(kOwner, MakeDeck("Deck 6"));
    REQUIRE_FALSE(overflow.has_value());
    CHECK(overflow.error().code == Error::Code::kConflict);
}

TEST_CASE("slots: an unlock with too few Blanks adds no slot and charges nothing") {
    DeckFixture fixture;
    DeckStore store;
    REQUIRE(Database::Get()
                .Exec("UPDATE users SET cash_balance = 50 WHERE id = ?;", {kOwner})
                .has_value());

    auto poor = store.UnlockSlot(kOwner, "unlock-poor");
    REQUIRE(poor.has_value());
    CHECK(poor->status == uni::decks::SlotUnlockStatus::kInsufficient);
    CHECK(poor->slots == uni::decks::kDefaultDeckSlots);
    CHECK(poor->price == 100);
    CHECK(poor->charged == 0);
    CHECK(poor->balance == 50);
    CHECK(store.Slots(kOwner).value() == uni::decks::kDefaultDeckSlots);

    auto ledger = Database::Get().QueryOne(
        "SELECT COUNT(*) AS rows FROM cash_ledger WHERE user_id = ?;", {kOwner});
    REQUIRE(ledger.has_value());
    REQUIRE(ledger->has_value());
    CHECK((*ledger)->Get<int>("rows") == 0);
}

TEST_CASE("slots: unlock rejects an empty request id") {
    DeckFixture fixture;
    DeckStore store;

    auto result = store.UnlockSlot(kOwner, "");
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().code == Error::Code::kInvalidInput);
    CHECK(store.Slots(kOwner).value() == uni::decks::kDefaultDeckSlots);
}

TEST_CASE("slots: delete frees the slot and keeps the unlock") {
    DeckFixture fixture;
    DeckStore store;

    auto first = store.Create(kOwner, MakeDeck("One"));
    REQUIRE(first.has_value());
    REQUIRE(store.Create(kOwner, MakeDeck("Two")).has_value());
    REQUIRE(store.Create(kOwner, MakeDeck("Three")).has_value());

    REQUIRE(store.Delete(kOwner, *first).has_value());
    CHECK(store.Used(kOwner).value() == 2);
    CHECK(store.Create(kOwner, MakeDeck("Four")).has_value());
    CHECK(store.Used(kOwner).value() == 3);

    REQUIRE(store.UnlockSlot(kOwner, "unlock-delete").has_value());
    CHECK(store.Slots(kOwner).value() == 4);
}

TEST_CASE("create: mods and overrides round-trip through the JSON columns") {
    DeckFixture fixture;
    DeckStore store;

    DeckRow deck = MakeDeck();
    deck.mods = {"uni", "seven_zero", "uni"};

    auto created = store.Create(kOwner, deck);
    REQUIRE(created.has_value());

    auto stored = store.Get(*created, kOwner);
    REQUIRE(stored.has_value());
    CHECK(stored->mods == std::vector<std::string>{"seven_zero", "uni"});

    const nlohmann::json expected = {
        {"cards", {{"uni:seven", 4}}},
        {"settings", {{"uni:starting_cards", 9}}},
    };
    CHECK(stored->overrides == expected);
    CHECK(stored->description == deck.description);
    CHECK(stored->base_deck == "uni:classic");
    CHECK(stored->visibility == "private");
    CHECK(stored->share_code == std::nullopt);
    CHECK(stored->copy_of == std::nullopt);
    CHECK(stored->created_s > 0);
    CHECK(stored->updated_s == stored->created_s);
}

TEST_CASE("create: an empty override is stored with both sub-objects") {
    DeckFixture fixture;
    DeckStore store;

    DeckRow deck = MakeDeck();
    deck.overrides = nlohmann::json::object();

    auto created = store.Create(kOwner, deck);
    REQUIRE(created.has_value());
    auto stored = store.Get(*created, kOwner);
    REQUIRE(stored.has_value());
    CHECK(stored->overrides ==
          nlohmann::json{{"cards", nlohmann::json::object()},
                         {"settings", nlohmann::json::object()}});
}

TEST_CASE("create: a zero card count is kept as a removal override") {
    DeckFixture fixture;
    DeckStore store;

    DeckRow deck = MakeDeck();
    deck.overrides = {{"cards", {{"uni:wild", 0}}},
                      {"settings", nlohmann::json::object()}};

    auto created = store.Create(kOwner, deck);
    REQUIRE(created.has_value());
    auto stored = store.Get(*created, kOwner);
    REQUIRE(stored.has_value());
    CHECK(stored->overrides["cards"]["uni:wild"] == 0);
}

TEST_CASE("create: name and description are stripped and length-checked") {
    DeckFixture fixture;
    DeckStore store;

    DeckRow deck = MakeDeck("  Chaos\nClassic\t ");
    deck.description = " line one\nline two\x01 ";
    auto created = store.Create(kOwner, deck);
    REQUIRE(created.has_value());
    auto stored = store.Get(*created, kOwner);
    REQUIRE(stored.has_value());
    CHECK(stored->name == "ChaosClassic");
    CHECK(stored->description == "line oneline two");

    CHECK_FALSE(store.Create(kOwner, MakeDeck("")).has_value());
    CHECK(store.Create(kOwner, MakeDeck("")).error().code ==
          Error::Code::kInvalidInput);
    CHECK_FALSE(store.Create(kOwner, MakeDeck(std::string(65, 'a'))).has_value());

    DeckRow long_description = MakeDeck();
    long_description.description = std::string(501, 'a');
    CHECK(store.Create(kOwner, long_description).error().code ==
          Error::Code::kInvalidInput);
}

TEST_CASE("create: validates visibility, base deck, mods and overrides") {
    DeckFixture fixture;
    DeckStore store;

    DeckRow bad_visibility = MakeDeck();
    bad_visibility.visibility = "secret";
    CHECK(store.Create(kOwner, bad_visibility).error().code ==
          Error::Code::kInvalidInput);

    DeckRow bad_base = MakeDeck();
    bad_base.base_deck = "classic";
    CHECK(store.Create(kOwner, bad_base).error().code ==
          Error::Code::kInvalidInput);

    DeckRow no_mods = MakeDeck();
    no_mods.mods.clear();
    CHECK(store.Create(kOwner, no_mods).error().code ==
          Error::Code::kInvalidInput);

    DeckRow bad_mod = MakeDeck();
    bad_mod.mods = {"Not A Mod"};
    CHECK(store.Create(kOwner, bad_mod).error().code ==
          Error::Code::kInvalidInput);

    DeckRow negative = MakeDeck();
    negative.overrides = {{"cards", {{"uni:seven", -1}}},
                          {"settings", nlohmann::json::object()}};
    CHECK(store.Create(kOwner, negative).error().code ==
          Error::Code::kInvalidInput);

    DeckRow unknown_key = MakeDeck();
    unknown_key.overrides = {{"rules", nlohmann::json::object()}};
    CHECK(store.Create(kOwner, unknown_key).error().code ==
          Error::Code::kInvalidInput);
}

TEST_CASE("visibility: private, friends and public follow the viewer") {
    DeckFixture fixture;
    DeckStore store;

    DeckRow private_deck = MakeDeck("Private One");
    DeckRow friends_deck = MakeDeck("Friends One");
    friends_deck.visibility = "friends";
    DeckRow public_deck = MakeDeck("Public One");
    public_deck.visibility = "public";

    auto private_id = store.Create(kOwner, private_deck);
    auto friends_id = store.Create(kOwner, friends_deck);
    auto public_id  = store.Create(kOwner, public_deck);
    REQUIRE(private_id.has_value());
    REQUIRE(friends_id.has_value());
    REQUIRE(public_id.has_value());

    CHECK(store.Get(*private_id, kStranger).error().code == Error::Code::kNotFound);
    CHECK(store.Get(*friends_id, kStranger).error().code == Error::Code::kNotFound);
    CHECK(store.Get(*public_id, kStranger).has_value());
    CHECK(store.Get(*private_id, kOwner).has_value());

    auto stranger_list = store.ListFor(kStranger);
    REQUIRE(stranger_list.has_value());
    REQUIRE(stranger_list->size() == 1);
    CHECK(stranger_list->front().id == *public_id);

    InsertFriendship("deck_test_friend", "deck_test_owner", "accepted");
    auto friend_list = store.ListFor(kFriend);
    REQUIRE(friend_list.has_value());
    CHECK(friend_list->size() == 2);
    CHECK(store.Get(*friends_id, kFriend).has_value());

    auto owner_list = store.ListFor(kOwner);
    REQUIRE(owner_list.has_value());
    CHECK(owner_list->size() == 3);
}

TEST_CASE("visibility: an accepted friendship counts in either direction") {
    DeckFixture fixture;
    DeckStore store;

    DeckRow friends_deck = MakeDeck("Friends One");
    friends_deck.visibility = "friends";
    auto deck_id = store.Create(kOwner, friends_deck);
    REQUIRE(deck_id.has_value());

    InsertFriendship("deck_test_owner", "deck_test_friend", "accepted", true);
    CHECK(store.Get(*deck_id, kFriend).has_value());
}

TEST_CASE("visibility: a pending request grants nothing") {
    DeckFixture fixture;
    DeckStore store;

    DeckRow friends_deck = MakeDeck("Friends One");
    friends_deck.visibility = "friends";
    auto deck_id = store.Create(kOwner, friends_deck);
    REQUIRE(deck_id.has_value());

    InsertFriendship("deck_test_friend", "deck_test_owner", "pending");
    CHECK(store.Get(*deck_id, kFriend).error().code == Error::Code::kNotFound);
    auto listed = store.ListFor(kFriend);
    REQUIRE(listed.has_value());
    CHECK(listed->empty());
}

TEST_CASE("list: filters by visibility, owner and query") {
    DeckFixture fixture;
    DeckStore store;

    DeckRow private_deck = MakeDeck("Private One");
    DeckRow friends_deck = MakeDeck("Friends One");
    friends_deck.visibility = "friends";
    DeckRow public_deck = MakeDeck("Public One");
    public_deck.visibility = "public";
    REQUIRE(store.Create(kOwner, private_deck).has_value());
    REQUIRE(store.Create(kOwner, friends_deck).has_value());
    REQUIRE(store.Create(kOwner, public_deck).has_value());

    InsertFriendship("deck_test_friend", "deck_test_owner", "accepted");

    DeckFilter public_only;
    public_only.visibility = "public";
    auto public_rows = store.ListFor(kFriend, public_only);
    REQUIRE(public_rows.has_value());
    REQUIRE(public_rows->size() == 1);
    CHECK(public_rows->front().name == "Public One");

    DeckFilter own_only;
    own_only.owner = kOwner;
    auto own_rows = store.ListFor(kStranger, own_only);
    REQUIRE(own_rows.has_value());
    REQUIRE(own_rows->size() == 1);
    CHECK(own_rows->front().name == "Public One");

    DeckFilter by_name;
    by_name.query = "one";
    auto queried = store.ListFor(kOwner, by_name);
    REQUIRE(queried.has_value());
    CHECK(queried->size() == 3);

    DeckFilter bad_visibility;
    bad_visibility.visibility = "secret";
    CHECK_FALSE(store.ListFor(kOwner, bad_visibility).has_value());
}

TEST_CASE("list: a page slices the filtered rows and the count ignores the slice") {
    DeckFixture fixture;
    DeckStore store;

    for (int index = 0; index < 500; ++index) {
        auto inserted = Database::Get().Exec(
            "INSERT INTO user_decks (owner_user_id, name, description, visibility, "
            "base_deck, mods, overrides, created_s, updated_s) "
            "VALUES (?, ?, '', 'public', 'uni:classic', '[]', '{}', ?, ?);",
            {kOwner, "page deck " + std::to_string(index), 1000 + index, 1000 + index});
        REQUIRE(inserted.has_value());
    }

    DeckFilter page;
    page.limit  = 50;
    page.offset = 450;
    const std::uint64_t statements_before = Database::Get().StatementsRunForTests();
    auto rows = store.ListFor(kStranger, page);
    auto total = store.CountFor(kStranger, page);
    CHECK(Database::Get().StatementsRunForTests() - statements_before == 2);
    REQUIRE(rows.has_value());
    REQUIRE(rows->size() == 50);
    CHECK(rows->front().name == "page deck 49");
    CHECK(rows->back().name == "page deck 0");
    CHECK(rows->front().owner_username == "deck_test_owner");

    REQUIRE(total.has_value());
    CHECK(*total == 500);

    page.offset = 500;
    auto past_end = store.ListFor(kStranger, page);
    REQUIRE(past_end.has_value());
    CHECK(past_end->empty());
}

TEST_CASE("list: scope separates own, friends and public decks") {
    DeckFixture fixture;
    DeckStore store;

    DeckRow own_deck = MakeDeck("Scope Own");
    DeckRow friends_deck = MakeDeck("Scope Friends");
    friends_deck.visibility = "friends";
    DeckRow public_deck = MakeDeck("Scope Public");
    public_deck.visibility = "public";
    REQUIRE(store.Create(kOwner, own_deck).has_value());
    REQUIRE(store.Create(kOwner, friends_deck).has_value());
    REQUIRE(store.Create(kOwner, public_deck).has_value());
    InsertFriendship("deck_test_friend", "deck_test_owner", "accepted");

    auto names_for = [&](int viewer, const std::string& scope) {
        DeckFilter filter;
        filter.scope = scope;
        auto rows = store.ListFor(viewer, filter);
        REQUIRE(rows.has_value());
        auto total = store.CountFor(viewer, filter);
        REQUIRE(total.has_value());
        CHECK(*total == static_cast<int>(rows->size()));
        std::vector<std::string> names;
        for (const DeckRow& row : *rows) names.push_back(row.name);
        return names;
    };

    CHECK(names_for(kOwner, "own").size() == 3);
    CHECK(names_for(kOwner, "friends").empty());
    CHECK(names_for(kFriend, "own").empty());
    CHECK(names_for(kFriend, "friends") == std::vector<std::string>{"Scope Friends"});
    CHECK(names_for(kFriend, "public") == std::vector<std::string>{"Scope Public"});
    CHECK(names_for(kStranger, "friends").empty());
}

TEST_CASE("list: a scope filter costs one statement for the page and one for the count") {
    DeckFixture fixture;
    DeckStore store;

    DeckRow friends_deck = MakeDeck("Scope Friends");
    friends_deck.visibility = "friends";
    REQUIRE(store.Create(kOwner, friends_deck).has_value());
    InsertFriendship("deck_test_friend", "deck_test_owner", "accepted");

    DeckFilter friends_only;
    friends_only.scope = "friends";

    const std::uint64_t before_page = Database::Get().StatementsRunForTests();
    auto rows = store.ListFor(kFriend, friends_only);
    CHECK(Database::Get().StatementsRunForTests() - before_page == 1);
    REQUIRE(rows.has_value());
    REQUIRE(rows->size() == 1);
    CHECK(rows->front().name == "Scope Friends");

    const std::uint64_t before_count = Database::Get().StatementsRunForTests();
    auto total = store.CountFor(kFriend, friends_only);
    CHECK(Database::Get().StatementsRunForTests() - before_count == 1);
    REQUIRE(total.has_value());
    CHECK(*total == 1);
}

TEST_CASE("list: a bad page bound or scope is invalid input, never a clamp") {
    DeckFixture fixture;
    DeckStore store;

    DeckFilter zero_limit;
    zero_limit.limit = 0;
    CHECK(store.ListFor(kOwner, zero_limit).error().code == Error::Code::kInvalidInput);

    DeckFilter huge_limit;
    huge_limit.limit = 101;
    CHECK(store.ListFor(kOwner, huge_limit).error().code == Error::Code::kInvalidInput);

    DeckFilter negative_offset;
    negative_offset.offset = -1;
    CHECK(store.ListFor(kOwner, negative_offset).error().code == Error::Code::kInvalidInput);
    CHECK(store.CountFor(kOwner, negative_offset).error().code == Error::Code::kInvalidInput);

    DeckFilter unknown_scope;
    unknown_scope.scope = "everyone";
    CHECK(store.ListFor(kOwner, unknown_scope).error().code == Error::Code::kInvalidInput);
}

TEST_CASE("get: Find sees a deck that Get hides") {
    DeckFixture fixture;
    DeckStore store;

    auto deck_id = store.Create(kOwner, MakeDeck());
    REQUIRE(deck_id.has_value());

    CHECK(store.Find(*deck_id).has_value());
    CHECK(store.Find(424242).has_value() == false);
    CHECK(store.Get(424242, kOwner).error().code == Error::Code::kNotFound);
    CHECK(store.Get(*deck_id, kStranger).error().code == Error::Code::kNotFound);
}

TEST_CASE("update: a non-owner gets NotFound and the deck is unchanged") {
    DeckFixture fixture;
    DeckStore store;

    auto deck_id = store.Create(kOwner, MakeDeck("Original"));
    REQUIRE(deck_id.has_value());

    DeckRow changed = MakeDeck("Renamed");
    auto denied = store.Update(kStranger, *deck_id, changed);
    REQUIRE_FALSE(denied.has_value());
    CHECK(denied.error().code == Error::Code::kNotFound);

    auto stored = store.Get(*deck_id, kOwner);
    REQUIRE(stored.has_value());
    CHECK(stored->name == "Original");

    auto missing = store.Update(kOwner, 424242, changed);
    REQUIRE_FALSE(missing.has_value());
    CHECK(missing.error().code == Error::Code::kNotFound);
}

TEST_CASE("update: replaces the editable fields and keeps copy_of") {
    DeckFixture fixture;
    DeckStore store;

    DeckRow original = MakeDeck("Original");
    original.copy_of = 777;
    auto deck_id = store.Create(kOwner, original);
    REQUIRE(deck_id.has_value());

    DeckRow changed = MakeDeck("Renamed");
    changed.visibility = "public";
    changed.overrides = {{"cards", {{"uni:wild", 2}}},
                         {"settings", nlohmann::json::object()}};
    REQUIRE(store.Update(kOwner, *deck_id, changed).has_value());

    auto stored = store.Get(*deck_id, kOwner);
    REQUIRE(stored.has_value());
    CHECK(stored->name == "Renamed");
    CHECK(stored->visibility == "public");
    CHECK(stored->overrides["cards"]["uni:wild"] == 2);
    CHECK(stored->copy_of == 777);
    CHECK(stored->created_s <= stored->updated_s);
}

TEST_CASE("delete: a non-owner gets NotFound and the deck survives") {
    DeckFixture fixture;
    DeckStore store;

    auto deck_id = store.Create(kOwner, MakeDeck());
    REQUIRE(deck_id.has_value());

    auto denied = store.Delete(kStranger, *deck_id);
    REQUIRE_FALSE(denied.has_value());
    CHECK(denied.error().code == Error::Code::kNotFound);
    CHECK(store.Get(*deck_id, kOwner).has_value());

    REQUIRE(store.Delete(kOwner, *deck_id).has_value());
    CHECK(store.Get(*deck_id, kOwner).error().code == Error::Code::kNotFound);
    CHECK(store.Find(*deck_id) == std::nullopt);
}

TEST_CASE("set visibility: only the owner may change it") {
    DeckFixture fixture;
    DeckStore store;

    auto deck_id = store.Create(kOwner, MakeDeck());
    REQUIRE(deck_id.has_value());

    auto denied = store.SetVisibility(kStranger, *deck_id, "public");
    REQUIRE_FALSE(denied.has_value());
    CHECK(denied.error().code == Error::Code::kNotFound);
    CHECK(store.Get(*deck_id, kStranger).error().code == Error::Code::kNotFound);

    REQUIRE(store.SetVisibility(kOwner, *deck_id, "public").has_value());
    CHECK(store.Get(*deck_id, kStranger).has_value());

    auto bad_value = store.SetVisibility(kOwner, *deck_id, "secret");
    REQUIRE_FALSE(bad_value.has_value());
    CHECK(bad_value.error().code == Error::Code::kInvalidInput);
}

TEST_CASE("share: mint returns a stable unambiguous eight character code") {
    DeckFixture fixture;
    DeckStore store;

    auto deck_id = store.Create(kOwner, MakeDeck());
    REQUIRE(deck_id.has_value());

    auto minted = store.MintShareCode(kOwner, *deck_id);
    REQUIRE(minted.has_value());
    CHECK(minted->size() == 8);
    for (const char c : *minted) {
        CHECK(std::string("23456789ABCDEFGHJKLMNPQRSTUVWXYZ")
                  .find(c) != std::string::npos);
        CHECK(std::string("01ILO").find(c) == std::string::npos);
    }

    auto again = store.MintShareCode(kOwner, *deck_id);
    REQUIRE(again.has_value());
    CHECK(*again == *minted);

    auto found = store.FindByShareCode(*minted);
    REQUIRE(found.has_value());
    CHECK(found->id == *deck_id);
    CHECK(found->share_code == *minted);

    CHECK(store.FindByShareCode("").has_value() == false);
    CHECK(store.FindByShareCode("ZZZZZZZZ").has_value() == false);
}

TEST_CASE("share: a code bypasses visibility for the lookup") {
    DeckFixture fixture;
    DeckStore store;

    auto deck_id = store.Create(kOwner, MakeDeck());
    REQUIRE(deck_id.has_value());
    auto code = store.MintShareCode(kOwner, *deck_id);
    REQUIRE(code.has_value());

    CHECK(store.Get(*deck_id, kStranger).error().code == Error::Code::kNotFound);
    CHECK(store.FindByShareCode(*code).has_value());
}

TEST_CASE("share: codes are unique across decks") {
    DeckFixture fixture;
    DeckStore store;

    REQUIRE(store.UnlockSlot(kOwner, "share-1").has_value());
    REQUIRE(store.UnlockSlot(kOwner, "share-2").has_value());

    std::vector<std::string> codes;
    for (int i = 0; i < 5; ++i) {
        auto deck_id = store.Create(kOwner, MakeDeck("Deck " + std::to_string(i)));
        REQUIRE(deck_id.has_value());
        auto code = store.MintShareCode(kOwner, *deck_id);
        REQUIRE(code.has_value());
        codes.push_back(*code);
    }
    for (std::size_t i = 0; i < codes.size(); ++i) {
        for (std::size_t j = i + 1; j < codes.size(); ++j) CHECK(codes[i] != codes[j]);
    }
}

TEST_CASE("share: revoke stops the lookup and mint issues a new code") {
    DeckFixture fixture;
    DeckStore store;

    auto deck_id = store.Create(kOwner, MakeDeck());
    REQUIRE(deck_id.has_value());
    auto first = store.MintShareCode(kOwner, *deck_id);
    REQUIRE(first.has_value());

    REQUIRE(store.RevokeShareCode(kOwner, *deck_id).has_value());
    CHECK(store.FindByShareCode(*first).has_value() == false);

    auto stored = store.Get(*deck_id, kOwner);
    REQUIRE(stored.has_value());
    CHECK(stored->share_code == std::nullopt);

    auto second = store.MintShareCode(kOwner, *deck_id);
    REQUIRE(second.has_value());
    CHECK(*second != *first);
}

TEST_CASE("share: a non-owner cannot mint or revoke") {
    DeckFixture fixture;
    DeckStore store;

    auto deck_id = store.Create(kOwner, MakeDeck());
    REQUIRE(deck_id.has_value());

    auto denied_mint = store.MintShareCode(kStranger, *deck_id);
    REQUIRE_FALSE(denied_mint.has_value());
    CHECK(denied_mint.error().code == Error::Code::kNotFound);
    CHECK(store.Find(*deck_id)->share_code == std::nullopt);

    auto denied_revoke = store.RevokeShareCode(kStranger, *deck_id);
    REQUIRE_FALSE(denied_revoke.has_value());
    CHECK(denied_revoke.error().code == Error::Code::kNotFound);

    CHECK(store.RevokeShareCode(kOwner, 424242).error().code ==
          Error::Code::kNotFound);
    CHECK(store.MintShareCode(kOwner, 424242).error().code ==
          Error::Code::kNotFound);
}

}  // TEST_SUITE
