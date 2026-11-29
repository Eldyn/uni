#include <doctest/doctest.h>
#include <common/lobby.hpp>
#include <common/contract.hpp>
#include <match/ecs/components.hpp>
#include <match/engine/match_assembler.hpp>
#include <match/engine/match_instance.hpp>
#include <match/modload/mod_loader.hpp>
#include <match/server/match_session.hpp>
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <memory>
#include <random>
#include <string>
#include <utility>
#include <vector>

TEST_CASE("LobbyMember defaults to not ready") {
    LobbyMember member("alice", nullptr, true, false, 0);
    CHECK_FALSE(member.is_ready);
}

TEST_CASE("lobby: Sanitize clamps out-of-range numeric fields") {
    LobbySettings settings;
    settings.turn_time_limit_ms = contract::kTurnTimeMinMs - 1;
    settings.bot_count          = contract::kBotCountMax + 1;

    settings.Sanitize();

    CHECK(settings.turn_time_limit_ms == contract::kTurnTimeMinMs);
    CHECK(settings.bot_count == contract::kBotCountMax);
}

TEST_CASE("lobby: Sanitize clamps max_players to [2, contract::kMaxLobbyMembers] by default") {
    LobbySettings low;
    low.max_players = 1;
    low.Sanitize();
    CHECK_EQ(low.max_players, 2);

    LobbySettings high;
    high.max_players = contract::kMaxLobbyMembers + 5;
    high.Sanitize();
    CHECK_EQ(high.max_players, contract::kMaxLobbyMembers);
}

TEST_CASE("lobby: Sanitize clamps max_players against a caller-supplied ceiling") {
    LobbySettings settings;
    settings.max_players = 10;

    settings.Sanitize(6);

    CHECK_EQ(settings.max_players, 6);
}

/** @brief A deck snapshot whose deal reads the hand size from `uni:starting_cards`. */
nlohmann::json DealtDeck(int cards, int hand_size) {
    return nlohmann::json{{"cards", {{"uni:red_0", cards}}},
                          {"settings", {{"uni:starting_cards", hand_size}}},
                          {"deal", {{"hand_size", "@settings.uni:starting_cards"},
                                    {"order", "sequential"}}}};
}

TEST_CASE("lobby: Sanitize clamps the declared hand size down when it would exceed the deck size") {
    LobbySettings settings;
    settings.max_players = contract::kMaxLobbyMembers;
    settings.deck = DealtDeck(40, 20);
    REQUIRE_EQ(settings.DeckSize(), 40);

    settings.Sanitize();

    CHECK_EQ(settings.deck["settings"]["uni:starting_cards"].get<int>(),
             (settings.DeckSize() - 2) / settings.max_players);
}

TEST_CASE("lobby: Sanitize leaves a drawable card after an exact-deal hand size") {
    // INFO: 3 cards x 16 seats consumes the whole snapshot; the opening
    //       discard would then leave no card to draw.
    LobbySettings exact;
    exact.max_players = contract::kMaxLobbyMembers;
    exact.deck = DealtDeck(contract::kMaxLobbyMembers * 3, 3);
    REQUIRE_EQ(exact.DeckSize(), contract::kMaxLobbyMembers * 3);

    exact.Sanitize();

    CHECK_EQ(exact.deck["settings"]["uni:starting_cards"].get<int>(), 2);

    // INFO: a single leftover card is not enough either: it opens the discard.
    LobbySettings one_left;
    one_left.max_players = contract::kMaxLobbyMembers;
    one_left.deck = DealtDeck(contract::kMaxLobbyMembers * 3 + 1, 3);
    REQUIRE_EQ(one_left.DeckSize(), contract::kMaxLobbyMembers * 3 + 1);

    one_left.Sanitize();

    CHECK_EQ(one_left.deck["settings"]["uni:starting_cards"].get<int>(), 2);
}

TEST_CASE("lobby: Sanitize floors the deck-size clamp at one card") {
    LobbySettings settings;
    settings.max_players = contract::kMaxLobbyMembers;
    settings.deck = DealtDeck(4, 7);
    REQUIRE_EQ(settings.DeckSize(), 4);

    settings.Sanitize();

    CHECK_EQ(settings.deck["settings"]["uni:starting_cards"].get<int>(), 1);
}

TEST_CASE("lobby: Sanitize clamps out-of-range bot_mode") {
    LobbySettings settings;
    settings.bot_mode = static_cast<BotTakeoverMode>(contract::kBotModeMax + 1);

    settings.Sanitize();

    CHECK(static_cast<int>(settings.bot_mode) == contract::kBotModeMax);
}

TEST_CASE("lobby: Sanitize deduplicates mod names preserving order") {
    LobbySettings settings;
    settings.active_mods = {"seven_zero", "not_a_real_mod", "force_play"};

    settings.Sanitize();

    // INFO: unknown mod names are no longer stripped here; the mod loader
    //       ignores ids it cannot resolve, so Sanitize only dedupes.
    CHECK(settings.active_mods ==
          std::vector<std::string>{"seven_zero", "not_a_real_mod", "force_play"});
}

TEST_CASE("lobby: Sanitize deduplicates repeated valid mods preserving order") {
    LobbySettings settings;
    settings.active_mods = {"jump_in", "draw_stacking", "jump_in", "progressive", "draw_stacking"};

    settings.Sanitize();

    CHECK(settings.active_mods ==
          std::vector<std::string>{"jump_in", "draw_stacking", "progressive"});
}

TEST_CASE("lobby: Sanitize leaves a full set of valid mods unchanged") {
    LobbySettings settings;
    settings.active_mods = {"seven_zero", "draw_stacking", "force_play", "jump_in", "progressive"};

    settings.Sanitize();

    CHECK(settings.active_mods ==
          std::vector<std::string>{"seven_zero", "draw_stacking", "force_play", "jump_in",
                                    "progressive"});
}

namespace {

int CountBots(const Lobby& lobby) {
    return static_cast<int>(std::ranges::count_if(lobby.members, [](const LobbyMember& m) {
        return m.is_bot;
    }));
}

namespace fs = std::filesystem;

/** @brief Locate the repo root so mods load cwd-independently. */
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

struct SessionContent {
    std::vector<match::modload::LoadedMod> mods;
    match::modload::DeckDef classic;
};

bool LoadSessionContent(SessionContent& out) {
    const fs::path root = ProjectRoot();
    if (root.empty()) return false;
    match::modload::LoadResult load =
        match::modload::ScanModsDirectory((root / "mods").string());
    if (!load.ok()) return false;
    out.mods = std::move(load.mods);
    for (const match::modload::LoadedMod& mod : out.mods) {
        for (const match::modload::DeckDef& deck : mod.decks) {
            if (deck.deck_id == "uni:classic") out.classic = deck;
        }
    }
    return !out.classic.deck_id.empty();
}

const SessionContent& Content() {
    static SessionContent content;
    static const bool loaded = LoadSessionContent(content);
    REQUIRE_MESSAGE(loaded, "failed to load mods/classic deck");
    return content;
}

/**
 * @brief Attach a started new-engine session for `players` to `lobby`.
 *
 * Mirrors `LobbyController::HandleStartGame`: the uni classic deck plus
 * any rule mods named by `lobby.settings.active_mods`.
 */
void AttachSession(Lobby& lobby,
                   const std::vector<std::pair<std::string, bool>>& players) {
    const SessionContent& content = Content();
    match::modload::DeckDef deck = content.classic;
    for (const std::string& mod : lobby.settings.active_mods) {
        if (std::find(deck.mods.begin(), deck.mods.end(), mod)
            == deck.mods.end()) {
            deck.mods.push_back(mod);
        }
    }

    std::vector<match::modload::LoadedMod> active_mods;
    for (const auto& mod : content.mods) {
        if (std::find(deck.mods.begin(), deck.mods.end(), mod.manifest.id)
            != deck.mods.end()) {
            active_mods.push_back(mod);
        }
    }

    match::engine::MatchAssemblyOptions options;
    options.seed = 12345;
    for (const auto& [username, is_bot] : players) {
        options.players.push_back({username, is_bot, true, true});
    }

    match::engine::AssemblyResult result =
        match::engine::MatchAssembler::Assemble(active_mods, deck, options);
    std::string assembly_error = result.error.has_value()
                                     ? result.error->message
                                     : std::string("assembly failed");
    REQUIRE_MESSAGE(result.ok(), assembly_error);
    auto engine = std::make_unique<match::engine::MatchInstance>(
        std::move(result.assembly));

    match::server::MatchSession::SocketMap sockets;
    for (const auto& [username, is_bot] : players) {
        (void)is_bot;
        sockets[username] = nullptr;
    }
    lobby.session = std::make_unique<match::server::MatchSession>(
        std::move(engine), std::move(active_mods), std::move(sockets));
}

/** @brief The engine `PlayerInfo` for `username`, or nullptr. */
const match::ecs::PlayerInfo* EnginePlayer(Lobby& lobby,
                                           const std::string& username) {
    const auto entity = lobby.session->Engine().FindPlayer(username);
    if (!entity.has_value()) return nullptr;
    return lobby.session->Engine().Store().Get<match::ecs::PlayerInfo>(*entity);
}

}  // namespace

TEST_CASE("lobby: SyncBots tops up bots to settings.bot_count") {
    Lobby lobby;
    lobby.id = 1;
    lobby.members.emplace_back("Host", nullptr, true, false);
    lobby.settings.bot_count = 3;

    std::mt19937 rng(42);
    lobby.SyncBots(rng);

    CHECK_EQ(lobby.members.size(), 4);
    CHECK_EQ(CountBots(lobby), 3);
}

TEST_CASE("lobby: SyncBots removes bots when bot_count is lowered") {
    Lobby lobby;
    lobby.id = 1;
    lobby.members.emplace_back("Host", nullptr, true, false);
    lobby.settings.bot_count = 3;

    std::mt19937 rng(42);
    lobby.SyncBots(rng);
    REQUIRE(CountBots(lobby) == 3);

    lobby.settings.bot_count = 1;
    lobby.SyncBots(rng);

    CHECK_EQ(lobby.members.size(), 2);
    CHECK_EQ(CountBots(lobby), 1);
}

TEST_CASE("lobby: SyncBots clamps desired bots to the lobby's max_players") {
    Lobby lobby;
    lobby.id = 1;
    lobby.settings.max_players = 10;
    int human_count = lobby.settings.max_players - 1;
    for (int i = 0; i < human_count; ++i)
        lobby.members.emplace_back("Human" + std::to_string(i), nullptr, true, false);
    lobby.settings.bot_count = human_count;

    std::mt19937 rng(42);
    lobby.SyncBots(rng);

    CHECK_EQ(lobby.members.size(), static_cast<std::size_t>(lobby.settings.max_players));
    CHECK_EQ(CountBots(lobby), 1);
}

TEST_CASE("lobby: ClampBotCountToCapacity lowers bot_count to the seats humans leave free") {
    Lobby lobby;
    lobby.id = 1;
    lobby.members.emplace_back("Host", nullptr, true, false);
    lobby.settings.max_players = 2;
    lobby.settings.bot_count   = 4;

    lobby.ClampBotCountToCapacity();

    CHECK_EQ(lobby.settings.bot_count, 1);
}

TEST_CASE("lobby: ClampSeatCountToMembers never drops below the seated members") {
    Lobby lobby;
    lobby.id = 1;
    lobby.settings.max_players = 4;
    lobby.members.emplace_back("Host", nullptr, true, false);
    lobby.members.emplace_back("Bot1", nullptr, false, false);
    lobby.members.emplace_back("Bot2", nullptr, false, false);

    lobby.settings.max_players = 2;
    lobby.ClampSeatCountToMembers();

    CHECK_EQ(lobby.settings.max_players, 3);
}

TEST_CASE("lobby: ClampSeatCountToMembers caps the seats at the contract ceiling") {
    Lobby lobby;
    lobby.id = 1;
    lobby.members.emplace_back("Host", nullptr, true, false);

    lobby.settings.max_players = contract::kMaxLobbyMembers + 4;
    lobby.ClampSeatCountToMembers();

    CHECK_EQ(lobby.settings.max_players, contract::kMaxLobbyMembers);
}

TEST_CASE("lobby: ClampBotCountToCapacity reserves a human seat in an empty lobby") {
    Lobby lobby;
    lobby.id = 1;
    lobby.settings.max_players = 3;
    lobby.settings.bot_count   = 5;

    lobby.ClampBotCountToCapacity();

    CHECK_EQ(lobby.settings.bot_count, 2);
}

TEST_CASE("lobby: ClampBotCountToCapacity leaves a bot_count that already fits") {
    Lobby lobby;
    lobby.id = 1;
    lobby.members.emplace_back("Host", nullptr, true, false);
    lobby.settings.max_players = 4;
    lobby.settings.bot_count   = 2;

    lobby.ClampBotCountToCapacity();

    CHECK_EQ(lobby.settings.bot_count, 2);
}

TEST_CASE("lobby: SyncBots is a no-op when a match is in progress") {
    Lobby lobby;
    lobby.id = 1;
    lobby.members.emplace_back("Host", nullptr, true, false);
    lobby.settings.bot_count = 2;

    AttachSession(lobby, {{"Host", false}, {"BotX", true}});

    std::mt19937 rng(42);
    lobby.SyncBots(rng);

    CHECK_EQ(lobby.members.size(), 1);
    CHECK_EQ(CountBots(lobby), 0);
}

TEST_CASE("lobby: SyncBots picks bot names unique against existing members") {
    Lobby lobby;
    lobby.id = 1;
    lobby.members.emplace_back("Alice", nullptr, true, false);
    lobby.settings.bot_count = 3;

    std::mt19937 rng(1337);
    lobby.SyncBots(rng);

    REQUIRE(lobby.members.size() == 4);
    std::vector<std::string> names;
    for (const auto& m : lobby.members) names.push_back(m.username);
    std::ranges::sort(names);
    CHECK(std::ranges::adjacent_find(names) == names.end());
}

TEST_CASE("lobby: GenerateInviteCode produces a 6-character alphanumeric code") {
    std::string code = Lobby::GenerateInviteCode();

    CHECK_EQ(code.size(), 6);
    CHECK(std::ranges::all_of(code, [](char c) { return std::isalnum(static_cast<unsigned char>(c)); }));
}

TEST_CASE("lobby: RemoveMember erases a member with no match in progress") {
    Lobby lobby;
    lobby.id = 1;
    lobby.members.emplace_back("Alice", nullptr, true, false);
    lobby.members.emplace_back("Bob", nullptr, true, false);

    std::mt19937 rng(42);
    auto result = lobby.RemoveMember("Alice", rng);

    CHECK(result.found);
    CHECK_EQ(result.match_outcome, MemberRemovalOutcome::kMatchUnaffected);
    CHECK_EQ(lobby.members.size(), 1);
    CHECK_EQ(lobby.members[0].username, "Bob");
}

TEST_CASE("lobby: RemoveMember reports not found for an unknown username") {
    Lobby lobby;
    lobby.id = 1;
    lobby.members.emplace_back("Alice", nullptr, true, false);

    std::mt19937 rng(42);
    auto result = lobby.RemoveMember("Ghost", rng);

    CHECK_FALSE(result.found);
    CHECK_EQ(lobby.members.size(), 1);
}

TEST_CASE("lobby: RemoveMember aborts the match when quit_deletes_match is set") {
    Lobby lobby;
    lobby.id = 1;
    lobby.settings.quit_deletes_match = true;
    lobby.members.emplace_back("Alice", nullptr, true, false);
    lobby.members.emplace_back("Bob", nullptr, true, false);

    AttachSession(lobby, {{"Alice", false}, {"Bob", false}});

    std::mt19937 rng(42);
    auto result = lobby.RemoveMember("Alice", rng);

    CHECK_EQ(result.match_outcome, MemberRemovalOutcome::kMatchAborted);
    // session is deliberately left intact so the caller can persist its state
    // before tearing it down itself.
    CHECK(lobby.session);
    CHECK_EQ(lobby.members.size(), 1);
}

TEST_CASE("lobby: RemoveMember replaces the departing player with a bot") {
    Lobby lobby;
    lobby.id = 1;
    lobby.settings.allow_bot_replacement = true;
    lobby.members.emplace_back("Alice", nullptr, true, false);
    lobby.members.emplace_back("Bob", nullptr, true, false);

    AttachSession(lobby, {{"Alice", false}, {"Bob", false}});

    std::mt19937 rng(42);
    auto result = lobby.RemoveMember("Alice", rng);

    CHECK_EQ(result.match_outcome, MemberRemovalOutcome::kPlayerReplacedByBot);
    CHECK_FALSE(result.new_bot_name.empty());
    REQUIRE(lobby.session);
    CHECK_EQ(lobby.members.size(), 2);
    bool bot_present = false;
    for (const auto& m : lobby.members)
        if (m.username == result.new_bot_name && m.is_bot) bot_present = true;
    CHECK(bot_present);
}

TEST_CASE("lobby: a bot replacement renames the seat and unbinds the leaver") {
    Lobby lobby;
    lobby.id = 1;
    lobby.settings.allow_bot_replacement = true;
    lobby.members.emplace_back("Alice", nullptr, true, false);
    lobby.members.emplace_back("Bob", nullptr, true, false);

    AttachSession(lobby, {{"Alice", false}, {"Bob", false}});
    auto* leaver_socket = reinterpret_cast<AppWebSocket*>(0x1);
    REQUIRE(lobby.session->BindSocket("Alice", leaver_socket));

    std::mt19937 rng(42);
    auto result = lobby.RemoveMember("Alice", rng);

    REQUIRE_EQ(result.match_outcome, MemberRemovalOutcome::kPlayerReplacedByBot);
    CHECK_NE(result.new_bot_name, "Alice");
    CHECK(lobby.FindMember("Alice") == nullptr);
    CHECK_FALSE(lobby.session->Engine().FindPlayer("Alice").has_value());
    CHECK(lobby.session->Engine().FindPlayer(result.new_bot_name).has_value());

    const auto& sockets = lobby.session->Sockets();
    CHECK_FALSE(sockets.contains("Alice"));
    REQUIRE(sockets.contains(result.new_bot_name));
    CHECK(sockets.at(result.new_bot_name) == nullptr);
}

TEST_CASE("lobby: RemoveMember replacing the current turn-holder reports was_their_turn") {
    Lobby lobby;
    lobby.id = 1;
    lobby.settings.allow_bot_replacement = true;
    lobby.members.emplace_back("Alice", nullptr, true, false);
    lobby.members.emplace_back("Bob", nullptr, true, false);

    AttachSession(lobby, {{"Alice", false}, {"Bob", false}});
    std::string turn_holder =
        lobby.session->Engine().GetCurrentPlayerUsername();

    std::mt19937 rng(42);
    auto result = lobby.RemoveMember(turn_holder, rng);

    CHECK(result.was_their_turn);
}

TEST_CASE("lobby: RemoveMember replacing a non-turn-holder reports was_their_turn false") {
    Lobby lobby;
    lobby.id = 1;
    lobby.settings.allow_bot_replacement = true;
    lobby.members.emplace_back("Alice", nullptr, true, false);
    lobby.members.emplace_back("Bob", nullptr, true, false);

    AttachSession(lobby, {{"Alice", false}, {"Bob", false}});
    std::string turn_holder =
        lobby.session->Engine().GetCurrentPlayerUsername();
    std::string other = (turn_holder == "Alice") ? "Bob" : "Alice";

    std::mt19937 rng(42);
    auto result = lobby.RemoveMember(other, rng);

    CHECK_FALSE(result.was_their_turn);
}

TEST_CASE("lobby: RemoveMember erases the member but keeps the engine seat") {
    Lobby lobby;
    lobby.id = 1;
    lobby.settings.quit_deletes_match = false;
    lobby.settings.allow_bot_replacement = false;
    lobby.members.emplace_back("Alice", nullptr, true, false);
    lobby.members.emplace_back("Bob", nullptr, true, false);

    AttachSession(lobby, {{"Alice", false}, {"Bob", false}});

    std::mt19937 rng(42);
    auto result = lobby.RemoveMember("Alice", rng);

    CHECK_EQ(result.match_outcome, MemberRemovalOutcome::kPlayerDroppedFromEngine);
    REQUIRE(lobby.session);
    CHECK_EQ(lobby.members.size(), 1);
}

TEST_CASE("lobby: PromoteNextHost promotes the first connected non-bot member") {
    Lobby lobby;
    lobby.id = 1;
    lobby.host = "Alice";
    lobby.members.emplace_back("Bot1", nullptr, true, true);
    lobby.members.emplace_back("Bob", nullptr, false, false);
    lobby.members.emplace_back("Carol", nullptr, true, false);

    bool promoted = lobby.PromoteNextHost();

    CHECK(promoted);
    CHECK_EQ(lobby.host, "Carol");
}

TEST_CASE("lobby: PromoteNextHost is a no-op when no eligible member exists") {
    Lobby lobby;
    lobby.id = 1;
    lobby.host = "Alice";
    lobby.members.emplace_back("Bot1", nullptr, true, true);
    lobby.members.emplace_back("Bob", nullptr, false, false);

    bool promoted = lobby.PromoteNextHost();

    CHECK_FALSE(promoted);
    CHECK_EQ(lobby.host, "Alice");
}

TEST_CASE("lobby: AddOrHijack hijacks an existing bot slot") {
    Lobby lobby;
    lobby.id = 1;
    lobby.settings.allow_bot_takeover = true;
    lobby.members.emplace_back("Alice", nullptr, true, false);
    lobby.members.emplace_back("Bot1", nullptr, true, true);

    auto result = lobby.AddOrHijack("Charlie", nullptr);

    CHECK_EQ(result.outcome, JoinOutcome::kHijackedBot);
    CHECK_EQ(result.old_bot_name, "Bot1");
    CHECK_EQ(lobby.members.size(), 2);
    bool charlie_present = false;
    for (const auto& m : lobby.members)
        if (m.username == "Charlie" && !m.is_bot) charlie_present = true;
    CHECK(charlie_present);
}

TEST_CASE("lobby: AddOrHijack renames the engine-side player when hijacking mid-match") {
    Lobby lobby;
    lobby.id = 1;
    lobby.settings.allow_bot_takeover = true;
    lobby.members.emplace_back("Alice", nullptr, true, false);
    lobby.members.emplace_back("Bot1", nullptr, true, true);

    AttachSession(lobby, {{"Alice", false}, {"Bot1", true}});

    auto result = lobby.AddOrHijack("Charlie", nullptr);

    CHECK_EQ(result.outcome, JoinOutcome::kHijackedBot);
    const match::ecs::PlayerInfo* engine_player =
        EnginePlayer(lobby, "Charlie");
    REQUIRE(engine_player != nullptr);
    CHECK_FALSE(engine_player->is_bot);
    CHECK(EnginePlayer(lobby, "Bot1") == nullptr);
}

TEST_CASE("lobby: AddOrHijack fills an empty slot when no bots are hijackable") {
    Lobby lobby;
    lobby.id = 1;
    lobby.members.emplace_back("Alice", nullptr, true, false);

    auto result = lobby.AddOrHijack("Bob", nullptr);

    CHECK_EQ(result.outcome, JoinOutcome::kJoinedEmptySlot);
    CHECK_EQ(lobby.members.size(), 2);
}

TEST_CASE("lobby: AddOrHijack reports full when at the lobby's max_players capacity") {
    Lobby lobby;
    lobby.id = 1;
    lobby.settings.max_players = 8;
    for (int i = 0; i < lobby.settings.max_players; ++i)
        lobby.members.emplace_back("Player" + std::to_string(i), nullptr, true, false);

    auto result = lobby.AddOrHijack("Overflow", nullptr);

    CHECK_EQ(result.outcome, JoinOutcome::kLobbyFull);
    CHECK_EQ(lobby.members.size(), static_cast<std::size_t>(lobby.settings.max_players));
}

TEST_CASE("lobby: AddOrHijack admits mid-game joiner as spectator when no bots are hijackable") {
    Lobby lobby;
    lobby.id = 1;
    lobby.settings.allow_bot_takeover = false;
    lobby.members.emplace_back("Alice", nullptr, true, false);

    AttachSession(lobby, {{"Alice", false}, {"Bob", false}});

    auto result = lobby.AddOrHijack("Charlie", nullptr);

    CHECK_EQ(result.outcome, JoinOutcome::kJoinedAsSpectator);
    LobbyMember* m = lobby.FindMember("Charlie");
    REQUIRE(m);
    CHECK(m->is_spectator);
}

TEST_CASE("lobby: AddOrHijack allows more than 4 members up to max_players") {
    Lobby lobby;
    lobby.id = 1;
    lobby.settings.max_players = 6;
    for (int i = 0; i < 5; ++i)
        lobby.members.emplace_back("Player" + std::to_string(i), nullptr, true, false);

    auto result = lobby.AddOrHijack("Sixth", nullptr);

    CHECK_EQ(result.outcome, JoinOutcome::kJoinedEmptySlot);
    CHECK_EQ(lobby.members.size(), 6);
}

TEST_CASE("lobby: a sanitized 8-player lobby fills with humans then bots up to max_players") {
    Lobby lobby;
    lobby.id = 1;
    lobby.settings.max_players = 8;
    lobby.settings.bot_count = 5;
    lobby.settings.allow_bot_takeover = false;
    lobby.settings.Sanitize();
    CHECK_EQ(lobby.settings.max_players, 8);

    for (int i = 0; i < 6; ++i) {
        auto result = lobby.AddOrHijack("Human" + std::to_string(i), nullptr);
        CHECK_EQ(result.outcome, JoinOutcome::kJoinedEmptySlot);
    }
    REQUIRE_EQ(lobby.members.size(), 6);

    std::mt19937 rng(42);
    lobby.SyncBots(rng);

    CHECK_EQ(lobby.members.size(), 8);
    CHECK_EQ(CountBots(lobby), 2);

    auto overflow = lobby.AddOrHijack("Overflow", nullptr);
    CHECK_EQ(overflow.outcome, JoinOutcome::kLobbyFull);
}

TEST_CASE("lobby: seat_index survives leave/join, lowest free seat is reused first") {
    Lobby lobby;
    lobby.id = 1;
    lobby.settings.allow_bot_takeover = false;

    lobby.AddOrHijack("Alice", nullptr);
    lobby.AddOrHijack("Bob", nullptr);
    lobby.AddOrHijack("Carol", nullptr);
    lobby.AddOrHijack("Dave", nullptr);
    REQUIRE_EQ(lobby.members.size(), 4);

    auto seat_of = [&](const std::string& name) {
        auto it = std::ranges::find(lobby.members, name, &LobbyMember::username);
        REQUIRE(it != lobby.members.end());
        return it->seat_index;
    };
    CHECK_EQ(seat_of("Alice"), 0);
    CHECK_EQ(seat_of("Bob"), 1);
    CHECK_EQ(seat_of("Carol"), 2);
    CHECK_EQ(seat_of("Dave"), 3);

    std::mt19937 rng(42);
    lobby.RemoveMember("Bob", rng);
    lobby.RemoveMember("Dave", rng);
    REQUIRE_EQ(lobby.members.size(), 2);
    CHECK_EQ(seat_of("Alice"), 0);
    CHECK_EQ(seat_of("Carol"), 2);

    lobby.AddOrHijack("Eve", nullptr);
    lobby.AddOrHijack("Frank", nullptr);
    REQUIRE_EQ(lobby.members.size(), 4);

    CHECK_EQ(seat_of("Eve"), 1);
    CHECK_EQ(seat_of("Frank"), 3);
    CHECK_EQ(seat_of("Alice"), 0);
    CHECK_EQ(seat_of("Carol"), 2);
}

TEST_CASE("lobby: AddOrHijack preserves seat_index when hijacking a bot slot") {
    Lobby lobby;
    lobby.id = 1;
    lobby.settings.allow_bot_takeover = true;
    lobby.members.emplace_back("Alice", nullptr, true, false, 0);
    lobby.members.emplace_back("Bot1", nullptr, true, true, 1);
    lobby.members.emplace_back("Carol", nullptr, true, false, 2);

    auto result = lobby.AddOrHijack("Charlie", nullptr);
    CHECK_EQ(result.outcome, JoinOutcome::kHijackedBot);

    auto it = std::ranges::find(lobby.members, "Charlie", &LobbyMember::username);
    REQUIRE(it != lobby.members.end());
    CHECK_EQ(it->seat_index, 1);
}

TEST_CASE("lobby: AddOrHijack decrements settings.bot_count when hijacking a bot") {
    Lobby lobby;
    lobby.id = 1;
    lobby.settings.allow_bot_takeover = true;
    lobby.settings.bot_count = 2;
    lobby.members.emplace_back("Alice", nullptr, true, false, 0);
    lobby.members.emplace_back("Bot1", nullptr, true, true, 1);

    auto result = lobby.AddOrHijack("Charlie", nullptr);

    CHECK_EQ(result.outcome, JoinOutcome::kHijackedBot);
    CHECK_EQ(lobby.settings.bot_count, 1);
}

TEST_CASE("lobby: AddOrHijack never drives settings.bot_count below zero") {
    Lobby lobby;
    lobby.id = 1;
    lobby.settings.allow_bot_takeover = true;
    lobby.settings.bot_count = 0;
    lobby.members.emplace_back("Alice", nullptr, true, false, 0);
    lobby.members.emplace_back("Bot1", nullptr, true, true, 1);

    auto result = lobby.AddOrHijack("Charlie", nullptr);

    CHECK_EQ(result.outcome, JoinOutcome::kHijackedBot);
    CHECK_EQ(lobby.settings.bot_count, 0);
}

TEST_CASE("lobby: Create builds a sanitized lobby with the host as first member") {
    Lobby lobby = Lobby::Create(7, "Alice", nullptr, true, "Alice's Room",
                                 contract::kTurnTimeMinMs - 1,
                                 [](const std::string&) { return false; });

    CHECK_EQ(lobby.id, 7);
    CHECK_EQ(lobby.host, "Alice");
    CHECK_EQ(lobby.name, "Alice's Room");
    CHECK(lobby.settings.is_public);
    CHECK_EQ(lobby.settings.turn_time_limit_ms, contract::kTurnTimeMinMs);
    REQUIRE_EQ(lobby.members.size(), 1);
    CHECK_EQ(lobby.members[0].username, "Alice");
    CHECK_FALSE(lobby.invite_code.empty());
}

TEST_CASE("lobby: Create retries on invite code collision") {
    int attempts = 0;
    Lobby lobby = Lobby::Create(1, "Alice", nullptr, false, "Room", 15000,
                                 [&](const std::string&) { return ++attempts < 3; });

    CHECK_GE(attempts, 3);
    CHECK_FALSE(lobby.invite_code.empty());
}

TEST_CASE("lobby: Create throws after exhausting collision retries") {
    CHECK_THROWS_AS(
        Lobby::Create(1, "Alice", nullptr, false, "Room", 15000,
                      [](const std::string&) { return true; }),
        std::runtime_error);
}

TEST_CASE("lobby: CollectExpiredDisconnects returns members past the grace window") {
    Lobby lobby;
    lobby.id = 1;
    lobby.members.emplace_back("Alice", nullptr, false, false);
    lobby.members.back().disconnected_at = std::chrono::steady_clock::now() - std::chrono::hours(1);
    lobby.members.emplace_back("Bob", nullptr, true, false);
    lobby.members.emplace_back("Bot1", nullptr, false, true);

    auto expired = lobby.CollectExpiredDisconnects(std::chrono::steady_clock::now(), 30'000);

    REQUIRE_EQ(expired.size(), 1);
    CHECK_EQ(expired[0], "Alice");
}

TEST_CASE("lobby: CollectExpiredDisconnects excludes members within grace") {
    Lobby lobby;
    lobby.id = 1;
    lobby.members.emplace_back("Alice", nullptr, false, false);
    lobby.members.back().disconnected_at = std::chrono::steady_clock::now();

    auto expired = lobby.CollectExpiredDisconnects(std::chrono::steady_clock::now(), 30'000);

    CHECK(expired.empty());
}

TEST_CASE("lobby: LobbySettings ranked defaults to true and roundtrips through json") {
    LobbySettings settings;
    CHECK(settings.ranked == true);

    nlohmann::json j = settings;
    CHECK(j["ranked"] == true);

    j["ranked"] = false;
    LobbySettings unranked = j.get<LobbySettings>();
    CHECK(unranked.ranked == false);
}

TEST_CASE("lobby: creative forces ranked off on sanitize") {
    LobbySettings settings;
    settings.creative = true;
    settings.ranked = true;
    settings.Sanitize();
    CHECK_FALSE(settings.ranked);
}

TEST_CASE("lobby: 120s grace period is respected") {
    Lobby lobby;
    lobby.id = 1;
    lobby.members.emplace_back("Alice", nullptr, false, false);
    lobby.members.back().disconnected_at = std::chrono::steady_clock::now() - std::chrono::seconds(60);

    lobby.members.emplace_back("Bob", nullptr, false, false);
    lobby.members.back().disconnected_at = std::chrono::steady_clock::now() - std::chrono::seconds(130);

    auto expired = lobby.CollectExpiredDisconnects(std::chrono::steady_clock::now(), 120'000);
    REQUIRE_EQ(expired.size(), 1);
    CHECK_EQ(expired[0], "Bob");
}

TEST_CASE("lobby: Sanitize coerces unknown and legacy modes to standard") {
    for (const char* legacy : {"elimination", "bogus", ""}) {
        LobbySettings settings;
        settings.mode = legacy;
        settings.Sanitize();
        CHECK(settings.mode == "standard");
    }
    LobbySettings race;
    race.mode = "race";
    race.Sanitize();
    CHECK(race.mode == "race");
}

TEST_CASE("lobby: Sanitize clamps race_percent and snaps it to the step") {
    const std::vector<std::pair<int, int>> cases = {
        {-10, 5}, {0, 5}, {1, 5}, {7, 5}, {8, 10}, {50, 50}, {52, 50},
        {53, 55}, {94, 95}, {95, 95}, {100, 95}, {9999, 95}};
    for (const auto& [input, expected] : cases) {
        LobbySettings settings;
        settings.race_percent = input;
        settings.Sanitize();
        CHECK_MESSAGE(settings.race_percent == expected, "input ", input);
    }
    CHECK(LobbySettings{}.race_percent == contract::kRacePercentDefault);
}

TEST_CASE("lobby: RaceTarget resolves ceil(percent * seats / 100) in [1, seats-1]") {
    auto target = [](int percent, int seats) {
        LobbySettings settings;
        settings.race_percent = percent;
        return settings.RaceTarget(seats);
    };
    CHECK(target(50, 2) == 1);
    CHECK(target(95, 2) == 1);
    CHECK(target(5, 2) == 1);
    CHECK(target(50, 3) == 2);
    CHECK(target(5, 3) == 1);
    CHECK(target(95, 3) == 2);
    CHECK(target(50, 4) == 2);
    CHECK(target(25, 4) == 1);
    CHECK(target(95, 4) == 3);
    CHECK(target(5, 16) == 1);
    CHECK(target(10, 16) == 2);
    CHECK(target(25, 16) == 4);
    CHECK(target(50, 16) == 8);
    CHECK(target(95, 16) == 15);
}

TEST_CASE("lobby: race_percent and mode survive a JSON round trip") {
    LobbySettings settings;
    settings.mode = "race";
    settings.race_percent = 35;
    const nlohmann::json encoded = settings;
    CHECK(encoded["race_percent"] == 35);
    CHECK_FALSE(encoded.contains("survivor_count"));
    const LobbySettings decoded = encoded.get<LobbySettings>();
    CHECK(decoded.mode == "race");
    CHECK(decoded.race_percent == 35);

    LobbySettings legacy = nlohmann::json{{"mode", "elimination"}}.get<LobbySettings>();
    legacy.Sanitize();
    CHECK(legacy.mode == "standard");
    CHECK(legacy.race_percent == contract::kRacePercentDefault);
}

TEST_CASE("lobby: QuitBeforeEnd marks a dropped leaver and keeps a finisher") {
    Lobby lobby;
    lobby.id = 1;
    lobby.settings.quit_deletes_match = false;
    lobby.settings.allow_bot_replacement = false;
    lobby.members.emplace_back("Alice", nullptr, true, false);
    lobby.members.emplace_back("Bob", nullptr, true, false);
    AttachSession(lobby, {{"Alice", false}, {"Bob", false}});

    std::mt19937 rng(42);
    lobby.RemoveMember("Alice", rng);

    CHECK(lobby.session->SeatQuit("Alice"));
    CHECK(lobby.QuitBeforeEnd("Alice"));
    CHECK_FALSE(lobby.QuitBeforeEnd("Bob"));
}

TEST_CASE("lobby: QuitBeforeEnd marks a leaver replaced by a bot") {
    Lobby lobby;
    lobby.id = 1;
    lobby.settings.allow_bot_replacement = true;
    lobby.members.emplace_back("Alice", nullptr, true, false);
    lobby.members.emplace_back("Bob", nullptr, true, false);
    AttachSession(lobby, {{"Alice", false}, {"Bob", false}});

    std::mt19937 rng(42);
    lobby.RemoveMember("Alice", rng);

    CHECK(lobby.session->SeatQuit("Alice"));
    CHECK(lobby.QuitBeforeEnd("Alice"));
    CHECK_FALSE(lobby.QuitBeforeEnd("Bob"));
}

TEST_CASE("lobby: QuitBeforeEnd follows the connection at the end") {
    Lobby lobby;
    lobby.id = 1;
    lobby.members.emplace_back("Alice", nullptr, true, false);
    lobby.members.emplace_back("Bob", nullptr, true, false);
    AttachSession(lobby, {{"Alice", false}, {"Bob", false}});

    lobby.FindMember("Alice")->is_connected = false;
    CHECK(lobby.QuitBeforeEnd("Alice"));
    CHECK_FALSE(lobby.QuitBeforeEnd("Bob"));

    lobby.FindMember("Alice")->is_connected = true;
    CHECK_FALSE(lobby.QuitBeforeEnd("Alice"));
}

TEST_CASE("match session: payouts start unsettled and keep what is set") {
    Lobby lobby;
    lobby.id = 1;
    lobby.members.emplace_back("Alice", nullptr, true, false);
    lobby.members.emplace_back("Bob", nullptr, true, false);
    AttachSession(lobby, {{"Alice", false}, {"Bob", false}});

    CHECK_FALSE(lobby.session->PayoutsSettled());
    lobby.session->SetPayouts({{"Alice", 100}});
    CHECK(lobby.session->PayoutsSettled());
    CHECK(lobby.session->Payouts().at("Alice") == 100);
}

TEST_CASE("lobby: Sanitize leaves a literal or undeclared hand size alone") {
    LobbySettings literal;
    literal.max_players = contract::kMaxLobbyMembers;
    literal.deck = nlohmann::json{{"cards", {{"uni:red_0", 4}}},
                                  {"settings", {{"uni:starting_cards", 7}}},
                                  {"deal", {{"hand_size", 7}}}};
    literal.Sanitize();
    CHECK_EQ(literal.deck["settings"]["uni:starting_cards"].get<int>(), 7);

    LobbySettings undeclared;
    undeclared.max_players = contract::kMaxLobbyMembers;
    undeclared.deck = nlohmann::json{{"cards", {{"uni:red_0", 4}}},
                                     {"settings", {{"uni:starting_cards", 7}}}};
    undeclared.Sanitize();
    CHECK_EQ(undeclared.deck["settings"]["uni:starting_cards"].get<int>(), 7);
}
