#include <doctest/doctest.h>

#include <decks/deck_service.hpp>
#include <nlohmann/json.hpp>

#include <match/modload/mod_loader.hpp>

#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace {

/** @brief Locate the shipped `mods/` tree from this file. */
std::string ProjectModsRoot() {
    std::filesystem::path p(__FILE__);
    while (!p.empty()) {
        std::error_code ec;
        if (std::filesystem::is_directory(p / "contract" / "schemas", ec)) {
            return (p / "mods").string();
        }
        std::filesystem::path parent = p.parent_path();
        if (parent == p) break;
        p = parent;
    }
    return "mods";
}

using nlohmann::json;
using match::modload::DeckDef;
using match::modload::LoadedMod;
using match::modload::SettingDecl;
using uni::decks::DeckRow;

match::modload::SettingDecl MakeSetting(const std::string& id, json range) {
    SettingDecl decl;
    decl.id    = id;
    decl.type  = "int";
    decl.range = std::move(range);
    return decl;
}

LoadedMod MakeUniMod() {
    LoadedMod mod;
    mod.manifest.id = "uni";
    mod.manifest.settings.push_back(MakeSetting("starting_cards", {{"min", 2}, {"max", 20}}));

    DeckDef classic;
    classic.id           = "classic";
    classic.namespace_id = "uni";
    classic.deck_id      = "uni:classic";
    classic.name         = "Classic";
    classic.mods         = {"uni"};
    classic.cards        = {{"uni:seven", 4}, {"uni:wild", 2}, {"sz:special", 1}};
    classic.settings     = json::object();
    classic.settings["uni:starting_cards"] = 7;
    classic.deal         = {{"hand_size", 7}, {"order", "sequential"}};
    mod.decks.push_back(classic);
    return mod;
}

LoadedMod MakeSevenZeroMod() {
    LoadedMod mod;
    mod.manifest.id = "seven_zero";
    return mod;
}

DeckRow MakeDeck() {
    DeckRow deck;
    deck.name        = "Chaos Classic";
    deck.description = "Seven-zero stack with a small hand.";
    deck.visibility  = "private";
    deck.base_deck   = "uni:classic";
    deck.mods        = {"uni"};
    deck.overrides   = {{"cards", json::object()}, {"settings", json::object()}};
    return deck;
}

std::vector<LoadedMod> StagedMods() {
    return {MakeUniMod(), MakeSevenZeroMod()};
}

/** @brief Sets `UNI_DECK_CARD_LIMIT` for one test and restores it after. */
struct CardLimitGuard {
    explicit CardLimitGuard(const std::string& value) {
        const char* current = std::getenv("UNI_DECK_CARD_LIMIT");
        if (current != nullptr) previous_ = std::string(current);
        setenv("UNI_DECK_CARD_LIMIT", value.c_str(), 1);
    }
    ~CardLimitGuard() {
        if (previous_.has_value()) {
            setenv("UNI_DECK_CARD_LIMIT", previous_->c_str(), 1);
        } else {
            unsetenv("UNI_DECK_CARD_LIMIT");
        }
    }
    CardLimitGuard(const CardLimitGuard&)            = delete;
    CardLimitGuard& operator=(const CardLimitGuard&) = delete;

private:
    std::optional<std::string> previous_;
};

}  // namespace

TEST_SUITE("DeckService") {

TEST_CASE("resolve: a valid deck produces the ApplyDeckSnapshot shape") {
    DeckRow deck      = MakeDeck();
    deck.mods         = {"seven_zero", "uni"};
    deck.overrides    = {{"cards", {{"uni:seven", 6}}},
                         {"settings", {{"uni:starting_cards", 9}}}};

    auto resolved = uni::decks::Resolve(deck, StagedMods());
    REQUIRE(resolved.has_value());

    CHECK(resolved->active_mods == std::vector<std::string>{"seven_zero", "uni"});
    CHECK(resolved->snapshot["id"] == "classic");
    CHECK(resolved->snapshot["name"] == "Classic");
    CHECK(resolved->snapshot["namespace"] == "uni");
    CHECK(resolved->snapshot["mods"] == json::array({"seven_zero", "uni"}));
    CHECK(resolved->snapshot["cards"]["uni:seven"] == 6);
    CHECK(resolved->snapshot["cards"]["sz:special"] == 1);
    CHECK(resolved->snapshot["settings"]["uni:starting_cards"] == 9);
    CHECK(resolved->snapshot["deal"]["hand_size"] == 7);
    CHECK(resolved->total_cards == 9);
}

TEST_CASE("resolve: an empty override keeps the base deck") {
    auto resolved = uni::decks::Resolve(MakeDeck(), StagedMods());
    REQUIRE(resolved.has_value());
    CHECK(resolved->snapshot["cards"]["uni:seven"] == 4);
    CHECK(resolved->snapshot["cards"]["uni:wild"] == 2);
    CHECK(resolved->snapshot["settings"]["uni:starting_cards"] == 7);
    CHECK(resolved->total_cards == 7);
    CHECK(resolved->active_mods == std::vector<std::string>{"uni"});
}

TEST_CASE("resolve: the bare local base deck id is accepted") {
    DeckRow deck   = MakeDeck();
    deck.base_deck = "classic";
    CHECK(uni::decks::Resolve(deck, StagedMods()).has_value());
}

TEST_CASE("resolve: a missing base deck is NotFound") {
    DeckRow deck   = MakeDeck();
    deck.base_deck = "uni:missing";
    auto resolved  = uni::decks::Resolve(deck, StagedMods());
    REQUIRE_FALSE(resolved.has_value());
    CHECK(resolved.error().code == Error::Code::kNotFound);
}

TEST_CASE("resolve: a mod that is not staged is an error") {
    DeckRow deck = MakeDeck();
    deck.mods    = {"uni", "absent_mod"};
    auto resolved = uni::decks::Resolve(deck, StagedMods());
    REQUIRE_FALSE(resolved.has_value());
    CHECK(resolved.error().code == Error::Code::kInvalidInput);
    CHECK(resolved.error().message.find("absent_mod") != std::string::npos);
}

TEST_CASE("resolve: the mods must include the base deck's own mod") {
    DeckRow deck = MakeDeck();
    deck.mods    = {"seven_zero"};
    auto resolved = uni::decks::Resolve(deck, StagedMods());
    REQUIRE_FALSE(resolved.has_value());
    CHECK(resolved.error().code == Error::Code::kInvalidInput);
    CHECK(resolved.error().message.find("uni") != std::string::npos);
}

TEST_CASE("resolve: an empty mod list is an error") {
    DeckRow deck = MakeDeck();
    deck.mods.clear();
    CHECK(uni::decks::Resolve(deck, StagedMods()).error().code ==
          Error::Code::kInvalidInput);
}

TEST_CASE("resolve: an unknown card kind is an error, never a silent drop") {
    DeckRow deck = MakeDeck();
    deck.overrides = {{"cards", {{"uni:not_a_kind", 1}}},
                      {"settings", json::object()}};
    auto resolved = uni::decks::Resolve(deck, StagedMods());
    REQUIRE_FALSE(resolved.has_value());
    CHECK(resolved.error().code == Error::Code::kInvalidInput);
    CHECK(resolved.error().message.find("uni:not_a_kind") != std::string::npos);
}

TEST_CASE("resolve: a negative or oversized card count is an error") {
    DeckRow negative = MakeDeck();
    negative.overrides = {{"cards", {{"uni:seven", -1}}},
                          {"settings", json::object()}};
    CHECK(uni::decks::Resolve(negative, StagedMods()).error().code ==
          Error::Code::kInvalidInput);

    DeckRow oversized = MakeDeck();
    oversized.overrides = {{"cards", {{"uni:seven", 1025}}},
                           {"settings", json::object()}};
    CHECK(uni::decks::Resolve(oversized, StagedMods()).error().code ==
          Error::Code::kInvalidInput);
}

TEST_CASE("resolve: a zero count removes the kind") {
    DeckRow deck = MakeDeck();
    deck.overrides = {{"cards", {{"uni:wild", 0}}},
                      {"settings", json::object()}};
    auto resolved = uni::decks::Resolve(deck, StagedMods());
    REQUIRE(resolved.has_value());
    CHECK_FALSE(resolved->snapshot["cards"].contains("uni:wild"));
    CHECK(resolved->total_cards == 5);
}

TEST_CASE("resolve: an unknown settings key is an error") {
    DeckRow deck = MakeDeck();
    deck.overrides = {{"cards", json::object()},
                      {"settings", {{"uni:not_declared", 3}}}};
    auto resolved = uni::decks::Resolve(deck, StagedMods());
    REQUIRE_FALSE(resolved.has_value());
    CHECK(resolved.error().code == Error::Code::kInvalidInput);
    CHECK(resolved.error().message.find("uni:not_declared") != std::string::npos);
}

TEST_CASE("resolve: a setting outside its declared range is an error") {
    DeckRow high = MakeDeck();
    high.overrides = {{"cards", json::object()},
                      {"settings", {{"uni:starting_cards", 25}}}};
    CHECK(uni::decks::Resolve(high, StagedMods()).error().code ==
          Error::Code::kInvalidInput);

    DeckRow low = MakeDeck();
    low.overrides = {{"cards", json::object()},
                     {"settings", {{"uni:starting_cards", 1}}}};
    CHECK(uni::decks::Resolve(low, StagedMods()).error().code ==
          Error::Code::kInvalidInput);
}

TEST_CASE("resolve: a non-integer setting is an error") {
    DeckRow deck = MakeDeck();
    deck.overrides = {{"cards", json::object()},
                      {"settings", {{"uni:starting_cards", "nine"}}}};
    CHECK(uni::decks::Resolve(deck, StagedMods()).error().code ==
          Error::Code::kInvalidInput);
}

TEST_CASE("resolve: the total card limit comes from UNI_DECK_CARD_LIMIT") {
    CardLimitGuard guard("3");
    CHECK(uni::decks::DeckCardLimit() == 3);
    auto too_many = uni::decks::Resolve(MakeDeck(), StagedMods());
    REQUIRE_FALSE(too_many.has_value());
    CHECK(too_many.error().code == Error::Code::kInvalidInput);
    CHECK(too_many.error().message.find("limit is 3") != std::string::npos);
}

TEST_CASE("resolve: one card kind over the limit is invalid input naming it") {
    CardLimitGuard guard("5");
    DeckRow deck   = MakeDeck();
    deck.overrides = {{"cards", {{"uni:seven", 6}}},
                      {"settings", json::object()}};

    auto too_many = uni::decks::Resolve(deck, StagedMods());
    REQUIRE_FALSE(too_many.has_value());
    CHECK(too_many.error().code == Error::Code::kInvalidInput);
    CHECK(too_many.error().message.find("uni:seven") != std::string::npos);
    CHECK(too_many.error().message.find("limit is 5") != std::string::npos);
}

TEST_CASE("resolve: the default card limit is 1024") {
    CardLimitGuard guard("0");
    CHECK(uni::decks::DeckCardLimit() == uni::decks::kDefaultDeckCardLimit);
    CHECK(uni::decks::Resolve(MakeDeck(), StagedMods()).has_value());
}

TEST_CASE("availability: reports the missing mods, sorted") {
    DeckRow deck = MakeDeck();
    deck.mods    = {"seven_zero", "uni"};

    auto ok = uni::decks::Availability(deck, {"uni", "seven_zero"});
    CHECK(ok.ok);
    CHECK(ok.missing_mods.empty());

    auto missing = uni::decks::Availability(deck, {"uni"});
    CHECK_FALSE(missing.ok);
    REQUIRE(missing.missing_mods.size() == 1);
    CHECK(missing.missing_mods.front() == "seven_zero");

    auto none = uni::decks::Availability(deck, {});
    CHECK_FALSE(none.ok);
    CHECK(none.missing_mods == std::vector<std::string>{"seven_zero", "uni"});
}

TEST_CASE("resolve: a settings override re-expands the card counts") {
    auto loaded = match::modload::ScanModsDirectory(ProjectModsRoot());
    REQUIRE(loaded.ok());

    DeckRow plain   = MakeDeck();
    auto base       = uni::decks::Resolve(plain, loaded.mods);
    REQUIRE(base.has_value());

    DeckRow deck   = MakeDeck();
    deck.overrides = {{"cards", json::object()},
                      {"settings", {{"uni:count_numbered", 5}}}};
    auto resolved  = uni::decks::Resolve(deck, loaded.mods);
    REQUIRE(resolved.has_value());
    // INFO: `copies` is an expression over a setting, so the snapshot must
    //       carry the re-expanded counts, not the default expansion.
    CHECK(base->snapshot["cards"]["uni:red_1"] == 2);
    CHECK(resolved->snapshot["cards"]["uni:red_1"] == 5);
    CHECK(resolved->total_cards > base->total_cards);
    // INFO: the deal keeps its `@settings...` expression and the assembler
    //       resolves it against the snapshot bag, so a hand-size override
    //       needs no rewrite here.
    CHECK(resolved->snapshot["deal"]["hand_size"]
          == "@settings.uni:starting_cards");
}

TEST_CASE("snapshot: rebuilds a base reference and only the override diff") {
    DeckRow deck  = MakeDeck();
    deck.mods     = {"seven_zero", "uni"};
    deck.overrides = {{"cards", {{"uni:seven", 6}}},
                      {"settings", {{"uni:starting_cards", 9}}}};
    auto resolved = uni::decks::Resolve(deck, StagedMods());
    REQUIRE(resolved.has_value());

    auto row = uni::decks::FromSnapshot(resolved->snapshot,
                                        resolved->active_mods, StagedMods());
    REQUIRE(row.has_value());
    CHECK(row->base_deck == "uni:classic");
    CHECK(row->mods == std::vector<std::string>{"seven_zero", "uni"});
    CHECK(row->overrides["cards"] == json{{"uni:seven", 6}});
    CHECK(row->overrides["settings"] == json{{"uni:starting_cards", 9}});

    auto again = uni::decks::Resolve(*row, StagedMods());
    REQUIRE(again.has_value());
    CHECK(again->snapshot["cards"]["uni:seven"] == 6);
    CHECK(again->snapshot["cards"]["uni:wild"] == 2);
    CHECK(again->snapshot["settings"]["uni:starting_cards"] == 9);
    CHECK(again->total_cards == resolved->total_cards);
}

TEST_CASE("snapshot: an unknown card kind or setting is refused") {
    DeckRow deck = MakeDeck();
    auto resolved = uni::decks::Resolve(deck, StagedMods());
    REQUIRE(resolved.has_value());

    json snapshot = resolved->snapshot;
    snapshot["cards"]["uni:bogus"] = 1;
    CHECK_FALSE(uni::decks::FromSnapshot(snapshot, resolved->active_mods,
                                         StagedMods()).has_value());

    snapshot = resolved->snapshot;
    snapshot["settings"]["uni:bogus"] = 1;
    CHECK_FALSE(uni::decks::FromSnapshot(snapshot, resolved->active_mods,
                                         StagedMods()).has_value());
}

TEST_CASE("availability: the lobby union accepts a mod any member supplies") {
    DeckRow deck = MakeDeck();
    deck.mods    = {"seven_zero", "uni"};

    auto union_ok = uni::decks::UnionAvailability(deck, {{"uni"}, {"seven_zero"}});
    CHECK(union_ok.ok);
    CHECK(union_ok.missing_mods.empty());

    auto one_member = uni::decks::UnionAvailability(deck, {{"uni"}});
    CHECK_FALSE(one_member.ok);
    REQUIRE(one_member.missing_mods.size() == 1);
    CHECK(one_member.missing_mods.front() == "seven_zero");

    auto empty_lobby = uni::decks::UnionAvailability(deck, {});
    CHECK_FALSE(empty_lobby.ok);
    CHECK(empty_lobby.missing_mods.size() == 2);

    auto union_dupes = uni::decks::UnionAvailability(deck, {{"uni"}, {"uni"}});
    CHECK_FALSE(union_dupes.ok);
    REQUIRE(union_dupes.missing_mods.size() == 1);
    CHECK(union_dupes.missing_mods.front() == "seven_zero");
}

}  // TEST_SUITE
