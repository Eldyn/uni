#include <doctest/doctest.h>

#include "hand_size_support.hpp"

#include <match/engine/match_assembler.hpp>
#include <match/ecs/compact_card.hpp>
#include <match/modload/mod_loader.hpp>
#include <match/ops/op_helpers.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

/**
 * @file engine_assembler_test.cpp
 * @brief `MatchAssembler` acceptance tests.
 *
 * Builds matches from the real `mods/` tree and the uni classic deck, so
 * the frozen registries, entity layout, deterministic instance ids, bound
 * enforcement and RNG seeding are all exercised against shipped content.
 */

namespace fs = std::filesystem;
namespace ecs = match::ecs;
using namespace match::engine;
using namespace match::ecs;
using namespace match::modload;

namespace {

std::string AssemblyMessage(const AssemblyResult& result) {
    return result.error.has_value() ? result.error->message
                                    : std::string("assembly failed");
}

/** @brief Capture stdout for the lifetime of the object (WARN checks). */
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

/* INFO: locate the project root from this file, mirroring
 *       uni_content_test.cpp, so the test is cwd-independent. */
fs::path ProjectRoot() {
    fs::path p(__FILE__);
    while (!p.empty()) {
        std::error_code ec;
        if (fs::is_directory(p / "contract" / "schemas", ec)) return p;
        fs::path parent = p.parent_path();
        if (parent == p) break;
        p = parent;
    }
    return {};
}

struct Content {
    std::vector<LoadedMod> mods;
    DeckDef classic;
};

bool LoadContent(Content& out) {
    const fs::path root = ProjectRoot();
    if (root.empty()) return false;
    LoadResult load = ScanModsDirectory((root / "mods").string());
    if (!load.ok()) return false;
    out.mods = std::move(load.mods);
    for (const LoadedMod& mod : out.mods) {
        for (const DeckDef& deck : mod.decks) {
            if (deck.deck_id == "uni:classic") out.classic = deck;
        }
    }
    return !out.classic.deck_id.empty();
}

MatchAssemblyOptions Players(int count, uint64_t seed) {
    MatchAssemblyOptions options;
    options.seed = seed;
    for (int i = 0; i < count; ++i) {
        MatchPlayerSpec spec;
        spec.username = "player" + std::to_string(i);
        options.players.push_back(spec);
    }
    return options;
}

std::vector<std::string> HandKinds(const MatchAssembly& assembly,
                                   ecs::Entity player) {
    std::vector<std::string> kinds;
    const ecs::Hand* hand = assembly.store.Get<ecs::Hand>(player);
    if (hand == nullptr) return kinds;
    for (ecs::Entity card : hand->cards) {
        const ecs::CardIdentity* identity =
            assembly.store.Get<ecs::CardIdentity>(card);
        kinds.push_back(identity == nullptr ? "" : identity->kind_id);
    }
    return kinds;
}

std::size_t PileSize(const MatchAssembly& assembly, ecs::PileKind kind) {
    for (ecs::Entity pile :
         assembly.store.EntitiesWith<ecs::PileContents>()) {
        const ecs::PileContents* contents =
            assembly.store.Get<ecs::PileContents>(pile);
        if (contents != nullptr && contents->kind == kind) {
            return contents->cards.size();
        }
    }
    return 0;
}

ModManifest SynthManifest(const std::string& id) {
    ModManifest manifest;
    manifest.id = id;
    manifest.name = id;
    manifest.version = "1.0.0";
    return manifest;
}

CardDef SynthCard(const std::string& ns, std::vector<std::string> tags) {
    CardDef card;
    card.id = "card";
    card.namespace_id = ns;
    card.kind_id = ns + ":card";
    card.title = ns;
    card.face.kind = match::modload::FaceKind::kText;
    card.face.color = std::string("red");
    card.face.label = ns;
    card.tags = std::move(tags);
    return card;
}

DeckDef SynthDeck(const std::string& mod_id) {
    DeckDef deck;
    deck.id = mod_id;
    deck.namespace_id = mod_id;
    deck.deck_id = mod_id + ":deck";
    deck.name = mod_id;
    deck.mods = {mod_id};
    deck.cards = {{mod_id + ":card", 10}};
    return deck;
}

}  // namespace

TEST_CASE("engine assembler: classic deck builds entities and hands") {
    Content content;
    REQUIRE(LoadContent(content));

    AssemblyResult result =
        MatchAssembler::Assemble(content.mods, match::testing::WithHandSize(content.classic, /*cards=*/7), Players(/*count=*/4, /*seed=*/42));
    REQUIRE_MESSAGE(result.ok(), AssemblyMessage(result));
    MatchAssembly& assembly = *result.assembly;

    CHECK(assembly.store.LiveCount() == 108 + 4 + 2 + 1);
    CHECK(assembly.registries.cards.size() == 108);
    CHECK(assembly.registries.players.size() == 4);
    CHECK(assembly.registries.content->mods.size() == 1);
    CHECK(assembly.registries.content->mods.front().id == "uni");

    for (ecs::Entity player : assembly.registries.players) {
        CHECK(HandKinds(assembly, player).size() == 7);
    }
    CHECK(PileSize(assembly, ecs::PileKind::kDraw) == 108 - 28 - 1);
    CHECK(PileSize(assembly, ecs::PileKind::kDiscard) == 1);

    const ecs::TurnState* first =
        assembly.store.Get<ecs::TurnState>(assembly.registries.players[0]);
    REQUIRE(first != nullptr);
    CHECK(first->is_current);

    const ecs::ActiveTypeReq* active =
        assembly.store.Get<ecs::ActiveTypeReq>(assembly.registries.match);
    REQUIRE(active != nullptr);
    CHECK(active->type.has_value());
}

TEST_CASE("engine assembler: kind table and CompactCardV2 round-trip") {
    Content content;
    REQUIRE(LoadContent(content));
    AssemblyResult result =
        MatchAssembler::Assemble(content.mods, match::testing::WithHandSize(content.classic, 7), Players(2, 7));
    REQUIRE(result.ok());
    MatchAssembly& assembly = *result.assembly;
    const MatchRegistries& reg = assembly.registries;

    REQUIRE(reg.content->kinds_by_mod.size() == 1);
    CHECK(reg.content->kinds_by_mod.front().size() == 54);
    CHECK(std::is_sorted(reg.content->kinds_by_mod.front().begin(),
                         reg.content->kinds_by_mod.front().end()));

    std::map<std::string, uint32_t> instances;
    for (std::size_t i = 0; i < reg.cards.size(); ++i) {
        const ecs::Entity card = reg.cards[i];
        const ecs::CardIdentity* identity =
            assembly.store.Get<ecs::CardIdentity>(card);
        REQUIRE(identity != nullptr);

        const ecs::CompactCardV2 packed = reg.card_ids[i];
        CHECK(packed.ModIndex() == 0);
        CHECK(packed.KindIndex() == identity->kind_index);
        CHECK(identity->kind_id ==
              reg.content->kinds_by_mod[0][packed.KindIndex()]);

        const std::optional<ecs::CompactCardV2> looked_up = reg.CardId(card);
        REQUIRE(looked_up.has_value());
        CHECK(looked_up->bits == packed.bits);
        const std::optional<ecs::Entity> back = reg.CardEntity(packed);
        REQUIRE(back.has_value());
        CHECK(*back == card);

        const uint32_t instance = packed.InstanceId();
        const uint32_t expected = instances[identity->kind_id]++;
        CHECK(instance == expected);
    }

    const std::optional<KindIndex> red5 = reg.FindKind("uni:red_5");
    REQUIRE(red5.has_value());
    CHECK(red5->mod_index == 0);
    CHECK_FALSE(reg.FindKind("ghost:nope").has_value());
}

TEST_CASE("engine assembler: same seed assembles identically") {
    Content content;
    REQUIRE(LoadContent(content));
    AssemblyResult a =
        MatchAssembler::Assemble(content.mods, match::testing::WithHandSize(content.classic, 7), Players(4, 123456789));
    AssemblyResult b =
        MatchAssembler::Assemble(content.mods, match::testing::WithHandSize(content.classic, 7), Players(4, 123456789));
    REQUIRE(a.ok());
    REQUIRE(b.ok());

    for (std::size_t p = 0; p < a.assembly->registries.players.size(); ++p) {
        CHECK(HandKinds(*a.assembly, a.assembly->registries.players[p])
              == HandKinds(*b.assembly, b.assembly->registries.players[p]));
    }
    CHECK(PileSize(*a.assembly, ecs::PileKind::kDraw)
          == PileSize(*b.assembly, ecs::PileKind::kDraw));
    CHECK(PileSize(*a.assembly, ecs::PileKind::kDiscard)
          == PileSize(*b.assembly, ecs::PileKind::kDiscard));
    for (std::size_t i = 0; i < a.assembly->registries.card_ids.size(); ++i) {
        CHECK(a.assembly->registries.card_ids[i].bits
              == b.assembly->registries.card_ids[i].bits);
    }
}

TEST_CASE("engine assembler: matches share prepared content, not entities") {
    Content content;
    REQUIRE(LoadContent(content));

    AssemblyContentResult prepared =
        MatchAssembler::PrepareContent(content.mods, content.classic);
    REQUIRE(prepared.ok());

    MatchAssemblyOptions second_options = Players(2, 222);
    second_options.players[0].username = "other0";
    second_options.players[1].username = "other1";

    AssemblyResult first =
        MatchAssembler::Assemble(prepared.content, match::testing::WithHandSize(content.classic, 7), Players(2, 111));
    AssemblyResult second =
        MatchAssembler::Assemble(prepared.content, content.classic,
                                 second_options);
    REQUIRE_MESSAGE(first.ok(), AssemblyMessage(first));
    REQUIRE_MESSAGE(second.ok(), AssemblyMessage(second));

    CHECK(first.assembly->registries.content.get()
          == second.assembly->registries.content.get());
    CHECK(first.assembly->registries.content.get() == prepared.content.get());

    CHECK(first.assembly->registries.cards.size()
          == second.assembly->registries.cards.size());
    CHECK(first.assembly->registries.cards.size() > 0);
    CHECK(first.assembly->registries.cards.data()
          != second.assembly->registries.cards.data());
    CHECK(first.assembly->registries.players.size()
          == second.assembly->registries.players.size());
    CHECK(first.assembly->registries.players.size() > 0);
    CHECK(first.assembly->registries.players.data()
          != second.assembly->registries.players.data());

    AssemblyResult legacy =
        MatchAssembler::Assemble(content.mods, match::testing::WithHandSize(content.classic, 7), Players(2, 333));
    REQUIRE_MESSAGE(legacy.ok(), AssemblyMessage(legacy));
}

TEST_CASE("engine assembler: RNG seeding is explicit and deterministic") {
    Content content;
    REQUIRE(LoadContent(content));

    AssemblyResult first =
        MatchAssembler::Assemble(content.mods, match::testing::WithHandSize(content.classic, 7), Players(2, 987654321));
    REQUIRE(first.ok());
    const ecs::RngState* state = first.assembly->store.Get<ecs::RngState>(
        first.assembly->registries.match);
    REQUIRE(state != nullptr);
    CHECK(state->seed == 987654321u);

    const ecs::MatchMeta* meta = first.assembly->store.Get<ecs::MatchMeta>(
        first.assembly->registries.match);
    REQUIRE(meta != nullptr);
    CHECK(meta->rng_seed == 987654321u);

    AssemblyResult other =
        MatchAssembler::Assemble(content.mods, match::testing::WithHandSize(content.classic, 7), Players(2, 111));
    REQUIRE(other.ok());
    const ecs::RngState* other_state = other.assembly->store.Get<ecs::RngState>(
        other.assembly->registries.match);
    REQUIRE(other_state != nullptr);
    CHECK(other_state->seed == 111u);
    CHECK(other_state->seed != state->seed);
}

TEST_CASE("engine assembler: installs uni restriction entries") {
    Content content;
    REQUIRE(LoadContent(content));
    AssemblyResult result =
        MatchAssembler::Assemble(content.mods, match::testing::WithHandSize(content.classic, 7), Players(4, 5));
    REQUIRE(result.ok());

    const ecs::PlayRestriction* pipeline =
        result.assembly->store.Get<ecs::PlayRestriction>(
            result.assembly->registries.match);
    REQUIRE(pipeline != nullptr);
    REQUIRE(pipeline->entries.size() == 3);
    CHECK(pipeline->entries[0].id == "uni:turn_order");
    CHECK(pipeline->entries[1].id == "uni:match_type_or_value");
    CHECK(pipeline->entries[2].id == "uni:must_own_card");
    CHECK(pipeline->entries[1].phase == ecs::RestrictionPhase::kDeny);

    REQUIRE(result.assembly->play_matcher != nullptr);
    PlayAttempt out_of_turn;
    out_of_turn.player = "player1";
    out_of_turn.in_turn = false;
    CHECK(result.assembly->play_matcher->Matches(
        nlohmann::json{{"plays_out_of_turn", nlohmann::json::object()}},
        out_of_turn));
    out_of_turn.in_turn = true;
    CHECK_FALSE(result.assembly->play_matcher->Matches(
        nlohmann::json{{"plays_out_of_turn", nlohmann::json::object()}},
        out_of_turn));

    // INFO: The tag table is per-assembly, read through the
    //       assembly's own registries, not a process-global static.
    CHECK(match::ops::CardHasTag(&result.assembly->registries, "uni:red_5",
                                 "red"));
    CHECK(match::ops::CardHasTag(&result.assembly->registries,
                                 "uni:wild_draw4", "stackable"));
    CHECK_FALSE(match::ops::CardHasTag(&result.assembly->registries,
                                       "uni:red_5", "stackable"));
}

TEST_CASE("engine assembler: per-match card tags are isolated") {
    // INFO: Regression - assembling a second match used to REPLACE a
    //       process-global tag table, changing the first match's `has_card_tag`
    //       / `draw_penalty` / `tag:` results. With the table on each match's
    //       registries the two assemblies stay isolated.
    LoadedMod mod_a;
    mod_a.manifest = SynthManifest("mod_a");
    mod_a.cards.push_back(SynthCard("mod_a", {"alpha"}));
    LoadedMod mod_b;
    mod_b.manifest = SynthManifest("mod_b");
    mod_b.cards.push_back(SynthCard("mod_b", {"beta"}));

    AssemblyResult a = MatchAssembler::Assemble({mod_a}, match::testing::WithHandSize(SynthDeck("mod_a"), 3), Players(2, 1));
    REQUIRE_MESSAGE(a.ok(), AssemblyMessage(a));
    AssemblyResult b = MatchAssembler::Assemble({mod_b}, match::testing::WithHandSize(SynthDeck("mod_b"), 3), Players(2, 2));
    REQUIRE_MESSAGE(b.ok(), AssemblyMessage(b));

    CHECK(match::ops::CardHasTag(&a.assembly->registries, "mod_a:card",
                                 "alpha"));
    CHECK_FALSE(match::ops::CardHasTag(&a.assembly->registries, "mod_b:card",
                                       "beta"));
    CHECK(match::ops::CardHasTag(&b.assembly->registries, "mod_b:card",
                                 "beta"));
    CHECK_FALSE(match::ops::CardHasTag(&b.assembly->registries, "mod_a:card",
                                       "alpha"));
}

namespace {

/** @brief The wire ids of `seat`'s hand, in the order the cards were dealt. */
std::vector<uint32_t> DealtHand(const AssemblyResult& result, std::size_t seat) {
    const ecs::Entity player = result.assembly->registries.players[seat];
    std::vector<uint32_t> bits;
    for (const ecs::Entity card : match::ops::HandOf(result.assembly->store, player)) {
        bits.push_back(result.assembly->registries.CardId(card)->bits);
    }
    return bits;
}

}  // namespace

TEST_CASE("engine assembler: the deal order decides who holds which dealt card") {
    Content content;
    REQUIRE(LoadContent(content));
    DeckDef sequential = match::testing::WithHandSize(content.classic, 2);
    DeckDef round_robin = sequential;
    round_robin.deal["order"] = "round_robin";

    AssemblyResult first = MatchAssembler::Assemble(content.mods, sequential, Players(2, 31));
    AssemblyResult second = MatchAssembler::Assemble(content.mods, round_robin, Players(2, 31));
    REQUIRE_MESSAGE(first.ok(), AssemblyMessage(first));
    REQUIRE_MESSAGE(second.ok(), AssemblyMessage(second));

    // INFO: the same seed shuffles the same pile. Sequential deals c0 c1 to
    //       seat 0 and c2 c3 to seat 1; round robin deals c0 c2 and c1 c3.
    const std::vector<uint32_t> s0 = DealtHand(first, 0);
    const std::vector<uint32_t> s1 = DealtHand(first, 1);
    REQUIRE(s0.size() == 2);
    REQUIRE(s1.size() == 2);
    CHECK(DealtHand(second, 0) == std::vector<uint32_t>{s0[0], s1[0]});
    CHECK(DealtHand(second, 1) == std::vector<uint32_t>{s0[1], s1[1]});
}

TEST_CASE("engine assembler: an exact deal keeps a card in the draw pile") {
    Content content;
    REQUIRE(LoadContent(content));
    // INFO: 9 cards x 12 seats consumes all 108 classic cards.
    DeckDef deck = match::testing::WithHandSize(content.classic, 9);

    AssemblyResult result =
        MatchAssembler::Assemble(content.mods, deck, Players(12, 42));
    REQUIRE_MESSAGE(result.ok(), AssemblyMessage(result));
    MatchAssembly& assembly = *result.assembly;

    REQUIRE_EQ(assembly.registries.players.size(), 12u);
    for (ecs::Entity player : assembly.registries.players) {
        CHECK(HandKinds(assembly, player).size() == 8);
    }
    CHECK(PileSize(assembly, ecs::PileKind::kDraw) >= 1);
    CHECK_EQ(PileSize(assembly, ecs::PileKind::kDiscard), 1u);
}

TEST_CASE("engine assembler: a reduced deal warns") {
    Content content;
    REQUIRE(LoadContent(content));
    DeckDef deck = match::testing::WithHandSize(content.classic, 9);

    CaptureLog capture;
    AssemblyResult result =
        MatchAssembler::Assemble(content.mods, deck, Players(12, 42));
    REQUIRE_MESSAGE(result.ok(), AssemblyMessage(result));

    CHECK(capture.Text().find("[Assembler] reducing hand") != std::string::npos);
}

TEST_CASE("engine assembler: a deck without a deal block deals no cards") {
    Content content;
    REQUIRE(LoadContent(content));
    DeckDef deck = content.classic;
    deck.deal = nlohmann::json();

    AssemblyResult result = MatchAssembler::Assemble(content.mods, deck, Players(2, 5));
    REQUIRE_MESSAGE(result.ok(), AssemblyMessage(result));
    CHECK(DealtHand(result, 0).empty());
    CHECK(DealtHand(result, 1).empty());
}

TEST_CASE("engine assembler: a deal that does not resolve fails assembly") {
    Content content;
    REQUIRE(LoadContent(content));
    DeckDef deck = content.classic;
    deck.deal = nlohmann::json{{"hand_size", "@settings.uni:no_such_setting"}};

    AssemblyResult result = MatchAssembler::Assemble(content.mods, deck, Players(2, 5));
    CHECK_FALSE(result.ok());
    CHECK(AssemblyMessage(result).find("deal") != std::string::npos);
}

TEST_CASE("engine assembler: all active mods subscribe restrictions") {
    Content content;
    REQUIRE(LoadContent(content));
    DeckDef deck = content.classic;
    deck.mods = {"uni", "jump_in", "no_bluffing"};

    AssemblyResult result =
        MatchAssembler::Assemble(content.mods, match::testing::WithHandSize(deck, 7), Players(4, 3));
    REQUIRE_MESSAGE(result.ok(), AssemblyMessage(result));
    const ecs::PlayRestriction* pipeline =
        result.assembly->store.Get<ecs::PlayRestriction>(
            result.assembly->registries.match);
    REQUIRE(pipeline != nullptr);
    REQUIRE(pipeline->entries.size() == 5);
    CHECK(pipeline->entries[3].id == "jump_in:identical_out_of_turn");
    CHECK(pipeline->entries[3].phase == ecs::RestrictionPhase::kAllow);
    CHECK(pipeline->entries[4].id == "no_bluffing:drawn_four");

    bool has_match_start_system = false;
    for (const ModSystem& system : result.assembly->Systems()) {
        if (system.hook.name == "match_start") has_match_start_system = true;
    }
    CHECK(has_match_start_system);
}

TEST_CASE("engine assembler: enforces index-space bounds") {
    Content content;
    REQUIRE(LoadContent(content));

    SUBCASE("copy count over 4096") {
        DeckDef deck = content.classic;
        deck.cards = {{"uni:red_5", 4097}};
        AssemblyResult result =
            MatchAssembler::Assemble(content.mods, match::testing::WithHandSize(deck, 7), Players(2, 1));
        CHECK_FALSE(result.ok());
        REQUIRE(result.error.has_value());
        CHECK(result.error->check == "assembly.copy_count");
    }
    SUBCASE("unknown kind") {
        DeckDef deck = content.classic;
        deck.cards = {{"uni:not_a_card", 1}};
        AssemblyResult result =
            MatchAssembler::Assemble(content.mods, match::testing::WithHandSize(deck, 7), Players(2, 1));
        CHECK_FALSE(result.ok());
        REQUIRE(result.error.has_value());
        CHECK(result.error->check == "assembly.unknown_kind");
    }
    SUBCASE("unknown mod") {
        DeckDef deck = content.classic;
        deck.mods = {"ghost"};
        AssemblyResult result =
            MatchAssembler::Assemble(content.mods, match::testing::WithHandSize(deck, 7), Players(2, 1));
        CHECK_FALSE(result.ok());
        REQUIRE(result.error.has_value());
        CHECK(result.error->check == "assembly.unknown_mod");
    }
    SUBCASE("no players") {
        AssemblyResult result =
            MatchAssembler::Assemble(content.mods, content.classic,
                                     MatchAssemblyOptions{});
        CHECK_FALSE(result.ok());
        REQUIRE(result.error.has_value());
        CHECK(result.error->check == "assembly.no_players");
    }
}
