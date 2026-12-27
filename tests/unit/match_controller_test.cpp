#include <doctest/doctest.h>
#include <action_router.hpp>
#include <controllers/match_controller.hpp>
#include <controllers/ilobby_store.hpp>
#include <match/ecs/compact_card.hpp>
#include <match/ecs/components.hpp>
#include <match/engine/match_assembler.hpp>
#include <match/engine/match_instance.hpp>
#include <match/modload/mod_loader.hpp>
#include <match/duration.hpp>
#include <match/ops/op_helpers.hpp>
#include <match/server/match_session.hpp>
#include <common/lobby.hpp>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include "support/fake_broadcaster.hpp"
#include "support/fake_timer_service.hpp"

using json = nlohmann::json;
namespace ecs = match::ecs;

// ---------------------------------------------------------------------------
// Fakes
// ---------------------------------------------------------------------------

// Single-lobby test double for ILobbyStore. Gives tests full control over the
// Lobby/MatchSession being driven, without the overhead of LobbyController's
// invite-code/join machinery.
class FakeLobbyStore : public ILobbyStore {
public:
    Lobby lobby;
    std::map<uint32_t, Lobby> extra_lobbies;
    uint32_t match_over_notifications = 0;
    std::vector<std::string> store_calls;
    std::map<std::string, std::int64_t> payouts_to_settle;

    Lobby* GetLobbyById(uint32_t id) override {
        if (lobby.id == id) return &lobby;
        const auto extra = extra_lobbies.find(id);
        return extra == extra_lobbies.end() ? nullptr : &extra->second;
    }

    void OnGameStarted(MatchStartedCallback cb) override {
        game_started_cbs.push_back(std::move(cb));
    }

    void OnMatchSeatDisconnected(MatchSeatDisconnectedCallback cb) override {
        match_seat_disconnected_cbs.push_back(std::move(cb));
    }

    void OnPlayerReplaced(PlayerReplacedCallback cb) override {
        player_replaced_cbs.push_back(std::move(cb));
    }

    void OnMatchAborted(MatchAbortedCallback cb) override {
        match_aborted_cbs.push_back(std::move(cb));
    }

    void OnLobbyDestroyed(LobbyDestroyedCallback cb) override {
        lobby_destroyed_cbs.push_back(std::move(cb));
    }

    void NotifyMatchOver(uint32_t) override {
        ++match_over_notifications;
        store_calls.push_back("notify");
    }

    void SettleMatchPayout(uint32_t) override {
        store_calls.push_back("settle");
        if (lobby.session) lobby.session->SetPayouts(payouts_to_settle);
    }

    void FireGameStarted(Lobby* target = nullptr) {
        for (auto& cb : game_started_cbs) cb(target != nullptr ? target : &lobby);
    }

    void FireMatchSeatDisconnected(Lobby* target = nullptr) {
        for (auto& cb : match_seat_disconnected_cbs) {
            cb(target != nullptr ? target : &lobby);
        }
    }

    void FireMatchAborted(const std::string& winner,
                          Lobby* target = nullptr) {
        for (auto& cb : match_aborted_cbs) {
            cb(target != nullptr ? target : &lobby, winner);
        }
    }

    void FireLobbyDestroyed(const std::string& lobby_code) {
        for (auto& cb : lobby_destroyed_cbs) cb(lobby_code);
    }

    std::vector<MatchStartedCallback>   game_started_cbs;
    std::vector<MatchSeatDisconnectedCallback> match_seat_disconnected_cbs;
    std::vector<PlayerReplacedCallback> player_replaced_cbs;
    std::vector<MatchAbortedCallback>   match_aborted_cbs;
    std::vector<LobbyDestroyedCallback> lobby_destroyed_cbs;
};

// FakeTimerService that also records the last requested timeout for each key,
// so tests can assert on the timeout-mode selection (bot-thinking delay vs.
// full human AFK turn-time-limit) without needing a real clock.
class RecordingTimerService : public FakeTimerService {
public:
    std::map<std::string, int> last_timeout_ms;
    std::map<std::string, int> schedule_counts;

    void Schedule(const std::string& key, int timeout_ms, bool repeat,
                  std::function<void()> cb) override {
        last_timeout_ms[key] = timeout_ms;
        ++schedule_counts[key];
        FakeTimerService::Schedule(key, timeout_ms, repeat, std::move(cb));
    }
};

// ---------------------------------------------------------------------------
// New-engine content: the mods folder + the uni classic deck, loaded once.
// ---------------------------------------------------------------------------

namespace {

namespace fs = std::filesystem;

// INFO: locate the project root from this file so the test is cwd-independent
//       (mirrors bot_policy_test.cpp).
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
    std::vector<match::modload::LoadedMod> mods;
    match::modload::DeckDef classic;
};

bool LoadContent(Content& out) {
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

const Content& ContentCache() {
    static Content content;
    static const bool loaded = LoadContent(content);
    REQUIRE_MESSAGE(loaded, "failed to load mods/classic deck");
    return content;
}

}  // namespace

// ---------------------------------------------------------------------------
// Fixture: fresh router/bus/timers/lobby-store/controller per test case.
// ---------------------------------------------------------------------------
struct MatchFixture {
    ActionRouter     router;
    FakeBroadcaster  bus;
    RecordingTimerService timers;
    FakeLobbyStore   store;
    MatchController  match_ctrl{router, bus, timers, store};

    // INFO: fake timers fire instantly, so engine time is the wall clock plus
    //       a skew that tests advance to model elapsed real time.
    int64_t clock_skew_ms = 0;

    // INFO: an opaque per-seat socket key; the FakeBroadcaster stores but
    //       never dereferences it, so EmitEvents/BroadcastSnapshot reach it.
    static AppWebSocket* SeatSocket(int index) {
        return reinterpret_cast<AppWebSocket*>(
            static_cast<std::uintptr_t>(0x200 + index));
    }

    // Builds and starts a new-engine match for the given players, wiring it
    // into the fake lobby store, then fires the OnGameStarted hook (as
    // LobbyController would after a real match start).
    void SetupMatch(const std::vector<std::pair<std::string, bool>>& players_info,
                     const LobbySettings& settings) {
        SetupMatchFor(store.lobby, 1, "TEST01", players_info, settings);
    }

    // Same as SetupMatch, for a lobby other than the fixture's primary one.
    void SetupMatchFor(Lobby& target, uint32_t lobby_id,
                       const std::string& invite_code,
                       const std::vector<std::pair<std::string, bool>>& players_info,
                       const LobbySettings& settings) {
        target.id = lobby_id;
        target.invite_code = invite_code;
        target.host = players_info.front().first;
        target.settings = settings;
        target.members.clear();
        target.session.reset();

        int seat = 0;
        for (const auto& [username, is_bot] : players_info) {
            target.members.emplace_back(username, SeatSocket(seat),
                                        !is_bot, is_bot, seat);
            ++seat;
        }

        const Content& content = ContentCache();
        match::modload::DeckDef deck = content.classic;
        for (const std::string& mod : settings.active_mods) {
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
        for (const auto& member : target.members) {
            options.players.push_back({member.username, member.is_bot,
                                       member.is_connected, member.is_ready});
        }

        match::engine::AssemblyResult result =
            match::engine::MatchAssembler::Assemble(active_mods, deck, options);
        std::string assembly_error =
            result.error.has_value() ? result.error->message
                                     : std::string("assembly failed");
        REQUIRE_MESSAGE(result.ok(), assembly_error);
        const match::NowMs skewed_clock = [this]() {
            return match::DefaultNowMs()() + clock_skew_ms;
        };
        auto engine = std::make_unique<match::engine::MatchInstance>(
            std::move(result.assembly), skewed_clock);

        match::server::MatchSession::SocketMap sockets;
        for (const auto& member : target.members) {
            sockets[member.username] = member.socket;
        }
        target.session = std::make_unique<match::server::MatchSession>(
            std::move(engine), std::move(active_mods), std::move(sockets));

        store.FireGameStarted(&target);
    }

    void OpenBarrierNow(Lobby& target) {
        const std::string key = "ready_" + std::to_string(target.id);
        if (timers.Has(key)) timers.Fire(key);
    }

    match::engine::MatchInstance& Engine() {
        return store.lobby.session->Engine();
    }

    // Opens the ready barrier the way the timeout (or a full set of
    // `match_client_ready` reports) would, so pre-barrier tests get a live
    // match. Only valid after SetupMatch.
    void OpenBarrierNow() {
        if (timers.Has("ready_1")) timers.Fire("ready_1");
    }

    // Stable per-username socket data, so a WsContext can be built for a seat
    // and dispatched through the router (mirrors LobbyController's own data).
    std::map<std::string, PerSocketData> socket_data;

    WsContext ContextFor(const std::string& username, Lobby* target = nullptr) {
        Lobby& lobby = target != nullptr ? *target : store.lobby;
        PerSocketData& sd = socket_data[username];
        sd.username = username;
        sd.lobby_id = lobby.id;
        LobbyMember* member = lobby.FindMember(username);
        AppWebSocket* sock = member != nullptr ? member->socket : nullptr;
        return WsContext{sock, &sd, uWS::OpCode::TEXT};
    }

    // Counts `match_event` frames of a given `type`, optionally scoped to one
    // recipient socket.
    std::size_t CountMatchEvents(const std::string& type,
                                 AppWebSocket* only = nullptr) const {
        std::size_t n = 0;
        for (const SentFrame& frame : bus.sent) {
            if (only != nullptr && frame.to != only) continue;
            const json packet = json::parse(frame.payload);
            if (packet.value("action", std::string()) == "match_event"
                && packet.value("id", std::string()) == type) {
                ++n;
            }
        }
        return n;
    }

    // Counts `error` response frames with a given contract code, optionally
    // scoped to one recipient socket.
    std::size_t CountErrorFrames(const std::string& code,
                                 AppWebSocket* only = nullptr) const {
        std::size_t n = 0;
        for (const SentFrame& frame : bus.sent) {
            if (only != nullptr && frame.to != only) continue;
            const json packet = json::parse(frame.payload);
            if (packet.value("action", std::string()) == "error"
                && packet.value("code", std::string()) == code) {
                ++n;
            }
        }
        return n;
    }

    // Drains the single-shot "turn_1" timer chain until the match ends or the
    // fake timer service no longer has a pending callback for the lobby.
    // FakeTimerService::Fire() does not consume the callback entry (it mimics
    // a re-armable slot keyed by lobby id), so IsMatchOver() is the real
    // termination signal; Has() is only used to detect that nothing new was
    // armed (e.g. the engine is waiting on a human who never responds).
    int DrainTurnTimer(int max_fires) {
        int fired = 0;
        while (!Engine().IsMatchOver() && fired < max_fires) {
            if (!timers.Has("turn_1")) break;
            clock_skew_ms += timers.last_timeout_ms["turn_1"];
            timers.Fire("turn_1");
            ++fired;
        }
        return fired;
    }
};

// INFO: force a seat's hand to exactly `cards` (test setup for a scripted
//       human win), mirroring match_session_test.cpp.
static void ForceHand(match::engine::MatchInstance& engine,
                      match::ecs::Entity player,
                      const std::vector<match::ecs::Entity>& cards) {
    match::ecs::Hand* hand = engine.Store().Get<match::ecs::Hand>(player);
    REQUIRE(hand != nullptr);
    const std::vector<match::ecs::Entity> existing = hand->cards;
    for (match::ecs::Entity card : existing) {
        match::ops::MoveCardToZone(
            engine.Store(), card,
            match::ecs::ZoneRef{match::ecs::ZoneKind::kDrawPile,
                                match::ecs::Entity{}});
    }
    for (match::ecs::Entity card : cards) {
        match::ops::MoveCardToZone(
            engine.Store(), card,
            match::ecs::ZoneRef{match::ecs::ZoneKind::kHand, player});
    }
}

static std::vector<match::ecs::Entity> CardsByKind(
    const match::engine::MatchInstance& engine, const std::string& kind) {
    std::vector<match::ecs::Entity> out;
    for (match::ecs::Entity card : engine.Registries().cards) {
        const match::ecs::CardIdentity* identity =
            engine.Store().Get<match::ecs::CardIdentity>(card);
        if (identity != nullptr && identity->kind_id == kind) {
            out.push_back(card);
        }
    }
    return out;
}

static uint32_t BitsOf(const match::engine::MatchInstance& engine,
                       match::ecs::Entity card) {
    const std::optional<match::ecs::CompactCardV2> id =
        engine.Registries().CardId(card);
    REQUIRE(id.has_value());
    return id->bits;
}

// INFO: top the draw pile with a non-wild card and set the active type to its
//       colour, so the next voluntary draw parks a `PendingPlayDrawn` choice.
static std::optional<match::ecs::Entity> ArmPlayableDraw(
    match::engine::MatchInstance& engine) {
    match::ecs::PileContents* draw = nullptr;
    for (match::ecs::Entity pile :
         engine.Store().EntitiesWith<match::ecs::PileContents>()) {
        match::ecs::PileContents* contents =
            engine.Store().Get<match::ecs::PileContents>(pile);
        if (contents != nullptr
            && contents->kind == match::ecs::PileKind::kDraw) {
            draw = contents;
            break;
        }
    }
    if (draw == nullptr) return std::nullopt;
    for (std::size_t i = 0; i < draw->cards.size(); ++i) {
        const match::ecs::FaceSpec* face =
            engine.Store().Get<match::ecs::FaceSpec>(draw->cards[i]);
        if (face == nullptr || face->color == "white") continue;
        std::swap(draw->cards[i], draw->cards.back());
        for (std::size_t j = 0; j < draw->cards.size(); ++j) {
            if (match::ecs::InZone* in =
                    engine.Store().Get<match::ecs::InZone>(draw->cards[j])) {
                in->ordinal = static_cast<uint32_t>(j);
            }
        }
        match::ecs::ActiveTypeReq* req = engine.Store().Get<
            match::ecs::ActiveTypeReq>(engine.Registries().match);
        REQUIRE(req != nullptr);
        req->type = face->color;
        return draw->cards.back();
    }
    return std::nullopt;
}

static LobbySettings settings_with_mode(BotTakeoverMode mode, int turn_time_limit_ms = 15'000) {
    LobbySettings s;
    s.bot_mode = mode;
    s.turn_time_limit_ms = turn_time_limit_ms;
    return s;
}

static std::vector<std::pair<std::string, bool>> human_vs_bot() {
    return {{"Alice", false}, {"BotBob", true}};
}

static std::vector<std::pair<std::string, bool>> bot_vs_human() {
    return {{"BotBob", true}, {"Alice", false}};
}

static std::vector<std::pair<std::string, bool>> all_bots(int count) {
    std::vector<std::pair<std::string, bool>> players;
    for (int i = 0; i < count; ++i) {
        players.emplace_back("Bot" + std::to_string(i), true);
    }
    return players;
}

// ---------------------------------------------------------------------------
// Tests: bot-autoplay chain termination + turn-timeout mode selection.
// ---------------------------------------------------------------------------
TEST_SUITE("MatchController") {
TEST_CASE("OnTurnStarted: arms a turn timer as soon as a match starts") {
    MatchFixture f;
    f.SetupMatch(human_vs_bot(), settings_with_mode(BotTakeoverMode::kWaitUntilTurnEnd));
    f.OpenBarrierNow();

    // Under kWaitUntilTurnEnd, a timer is always armed for the current turn:
    // it doubles as the bot-thinking delay for a bot player and as the AFK
    // takeover timer for a human player.
    CHECK(f.timers.Has("turn_1"));
}

TEST_CASE("director: pause freezes the turn driver and step resumes it") {
    MatchFixture f;
    LobbySettings settings = settings_with_mode(BotTakeoverMode::kWaitUntilTurnEnd);
    settings.creative = true;
    settings.ranked = false;
    f.SetupMatch(human_vs_bot(), settings);
    f.OpenBarrierNow();
    REQUIRE(f.timers.Has("turn_1"));

    f.router.Dispatch(f.ContextFor("Alice"), json{
        {"action", ws::ClientAction::kDirectorCommand},
        {"op", "pause"}});
    CHECK_FALSE(f.timers.Has("turn_1"));

    f.router.Dispatch(f.ContextFor("Alice"), json{
        {"action", ws::ClientAction::kDirectorCommand},
        {"op", "step"}});
    CHECK(f.timers.Has("turn_1"));
}

TEST_CASE("director: unpause re-arms the turn driver and the ready timer") {
    MatchFixture f;
    LobbySettings settings = settings_with_mode(BotTakeoverMode::kWaitUntilTurnEnd);
    settings.creative = true;
    settings.ranked = false;
    f.SetupMatch(human_vs_bot(), settings);
    f.OpenBarrierNow();
    REQUIRE(f.timers.Has("turn_1"));

    const auto pause = [&]() {
        f.router.Dispatch(f.ContextFor("Alice"), json{
            {"action", ws::ClientAction::kDirectorCommand},
            {"op", "pause"}});
    };

    pause();
    CHECK_FALSE(f.timers.Has("turn_1"));
    CHECK_FALSE(f.timers.Has("ready_1"));

    pause();
    CHECK(f.timers.Has("turn_1"));
    CHECK(f.timers.Has("ready_1"));
}

TEST_CASE("director: pausing one lobby leaves another lobby running") {
    MatchFixture f;
    LobbySettings settings = settings_with_mode(BotTakeoverMode::kWaitUntilTurnEnd);
    settings.creative = true;
    settings.ranked = false;
    f.SetupMatch(human_vs_bot(), settings);
    f.OpenBarrierNow();

    Lobby& second = f.store.extra_lobbies[2];
    f.SetupMatchFor(second, 2, "TEST02", human_vs_bot(), settings);
    f.OpenBarrierNow(second);
    REQUIRE(f.timers.Has("turn_1"));
    REQUIRE(f.timers.Has("turn_2"));

    f.router.Dispatch(f.ContextFor("Alice"), json{
        {"action", ws::ClientAction::kDirectorCommand},
        {"op", "pause"}});

    CHECK_FALSE(f.timers.Has("turn_1"));
    CHECK(f.timers.Has("turn_2"));
}

TEST_CASE("director: a paused lobby's turn timer callback does nothing") {
    MatchFixture f;
    LobbySettings settings = settings_with_mode(BotTakeoverMode::kWaitUntilTurnEnd);
    settings.creative = true;
    settings.ranked = false;
    f.SetupMatch(human_vs_bot(), settings);
    f.OpenBarrierNow();

    const auto pause = [&]() {
        f.router.Dispatch(f.ContextFor("Alice"), json{
            {"action", ws::ClientAction::kDirectorCommand},
            {"op", "pause"}});
    };
    const auto step = [&]() {
        f.router.Dispatch(f.ContextFor("Alice"), json{
            {"action", ws::ClientAction::kDirectorCommand},
            {"op", "step"}});
    };

    pause();
    // `step` re-arms the driver once, then restores the pause; the late timer
    // must not start another turn.
    step();
    const int armed = f.timers.schedule_counts["turn_1"];
    REQUIRE(armed > 0);

    f.timers.Fire("turn_1");
    CHECK_EQ(f.timers.schedule_counts["turn_1"], armed);
}

TEST_CASE("director: match end clears the Creative pause") {
    MatchFixture f;
    LobbySettings settings = settings_with_mode(BotTakeoverMode::kWaitUntilTurnEnd);
    settings.creative = true;
    settings.ranked = false;
    f.SetupMatch(human_vs_bot(), settings);
    f.OpenBarrierNow();

    f.router.Dispatch(f.ContextFor("Alice"), json{
        {"action", ws::ClientAction::kDirectorCommand},
        {"op", "pause"}});

    // INFO: pause only stops the controller timers; engine input still flows,
    //       so a winning play ends the match while paused.
    REQUIRE(f.Engine().GetCurrentPlayerUsername() == "Alice");
    const std::vector<match::ecs::Entity> wilds =
        CardsByKind(f.Engine(), "uni:wild");
    REQUIRE(wilds.size() >= 1);
    ForceHand(f.Engine(), *f.Engine().FindPlayer("Alice"), {wilds[0]});
    f.router.Dispatch(f.ContextFor("Alice"), json{
        {"action", ws::ClientAction::kMatchPlayCard},
        {"card_id", BitsOf(f.Engine(), wilds[0])}});
    f.router.Dispatch(f.ContextFor("Alice"), json{
        {"action", ws::ClientAction::kMatchPromptResponse},
        {"prompt_id", "choose_color"},
        {"value", "red"}});
    REQUIRE(f.Engine().IsMatchOver());

    // INFO: a fresh match in the same lobby must start unpaused.
    f.SetupMatch(human_vs_bot(), settings);
    f.OpenBarrierNow();
    CHECK(f.timers.Has("turn_1"));
}

TEST_CASE("director: lobby teardown clears the Creative pause") {
    MatchFixture f;
    LobbySettings settings = settings_with_mode(BotTakeoverMode::kWaitUntilTurnEnd);
    settings.creative = true;
    settings.ranked = false;
    f.SetupMatch(human_vs_bot(), settings);
    f.OpenBarrierNow();

    f.router.Dispatch(f.ContextFor("Alice"), json{
        {"action", ws::ClientAction::kDirectorCommand},
        {"op", "pause"}});
    f.store.FireLobbyDestroyed(f.store.lobby.invite_code);

    f.SetupMatch(human_vs_bot(), settings);
    f.OpenBarrierNow();
    CHECK(f.timers.Has("turn_1"));
}

TEST_CASE("director: force_turn closes an open response window") {
    MatchFixture f;
    LobbySettings settings = settings_with_mode(BotTakeoverMode::kWaitUntilTurnEnd);
    settings.creative = true;
    settings.ranked = false;
    settings.active_mods = {"jump_in"};
    f.SetupMatch(human_vs_bot(), settings);
    f.OpenBarrierNow();

    match::engine::MatchInstance& engine = f.Engine();
    const std::string current = engine.GetCurrentPlayerUsername();
    REQUIRE_FALSE(current.empty());
    engine.Store().Get<match::ecs::ActiveTypeReq>(engine.Registries().match)
        ->type = "red";
    const std::vector<match::ecs::Entity> red2 =
        CardsByKind(engine, "uni:red_draw2");
    REQUIRE(red2.size() >= 2);
    ForceHand(engine, *engine.FindPlayer(current), {red2[0], red2[1]});
    REQUIRE(f.router.Dispatch(f.ContextFor(current), json{
        {"action", ws::ClientAction::kMatchPlayCard},
        {"card_id", BitsOf(engine, red2[0])}}));
    REQUIRE(engine.WindowOpen());

    f.router.Dispatch(f.ContextFor("Alice"), json{
        {"action", ws::ClientAction::kDirectorCommand},
        {"op", "force_turn"}});

    CHECK_FALSE(engine.WindowOpen());
}

TEST_CASE("director: force_turn clears a pending op-input prompt") {
    MatchFixture f;
    LobbySettings settings = settings_with_mode(BotTakeoverMode::kWaitUntilTurnEnd);
    settings.creative = true;
    settings.ranked = false;
    f.SetupMatch(human_vs_bot(), settings);
    f.OpenBarrierNow();

    match::engine::MatchInstance& engine = f.Engine();
    const std::string current = engine.GetCurrentPlayerUsername();
    REQUIRE_FALSE(current.empty());
    const std::vector<match::ecs::Entity> wilds =
        CardsByKind(engine, "uni:wild");
    REQUIRE(wilds.size() >= 2);
    ForceHand(engine, *engine.FindPlayer(current), {wilds[0], wilds[1]});
    REQUIRE(f.router.Dispatch(f.ContextFor(current), json{
        {"action", ws::ClientAction::kMatchPlayCard},
        {"card_id", BitsOf(engine, wilds[0])}}));
    REQUIRE(engine.PendingInput().has_value());

    f.router.Dispatch(f.ContextFor("Alice"), json{
        {"action", ws::ClientAction::kDirectorCommand},
        {"op", "force_turn"}});

    CHECK_FALSE(engine.PendingInput().has_value());
}

TEST_CASE("director: checkpoint is refused outside dev") {
    MatchFixture f;
    LobbySettings settings = settings_with_mode(BotTakeoverMode::kWaitUntilTurnEnd);
    settings.creative = true;
    settings.ranked = false;
    f.SetupMatch(human_vs_bot(), settings);
    f.OpenBarrierNow();
    f.bus.Clear();

    const char* old_env = std::getenv("UNI_ENV");
    const bool had_env = old_env != nullptr;
    const std::string saved = had_env ? old_env : std::string();
    ::setenv("UNI_ENV", "production", 1);
    f.router.Dispatch(f.ContextFor("Alice"), json{
        {"action", ws::ClientAction::kDirectorCommand},
        {"op", "checkpoint"},
        {"args", json{{"mode", "save"}}},
        {"request_id", "req-checkpoint-prod"}});
    if (had_env) {
        ::setenv("UNI_ENV", saved.c_str(), 1);
    } else {
        ::unsetenv("UNI_ENV");
    }

    REQUIRE_FALSE(f.bus.sent.empty());
    const json err = json::parse(f.bus.sent.back().payload);
    CHECK_EQ(err.value("action", std::string()), "error");
    CHECK_EQ(err.value("code", std::string()), "invalid_payload");
    CHECK(err.value("detail", std::string()).find("dev-only")
          != std::string::npos);
    CHECK_FALSE(f.store.lobby.session->HasCheckpoint());
}

TEST_CASE("director: non-host pause is denied with not_host") {
    MatchFixture f;
    LobbySettings settings = settings_with_mode(BotTakeoverMode::kWaitUntilTurnEnd);
    settings.creative = true;
    settings.ranked = false;
    f.SetupMatch(human_vs_bot(), settings);
    f.OpenBarrierNow();
    REQUIRE(f.timers.Has("turn_1"));
    f.bus.Clear();

    f.router.Dispatch(f.ContextFor("BotBob"), json{
        {"action", ws::ClientAction::kDirectorCommand},
        {"op", "pause"}});
    REQUIRE_FALSE(f.bus.sent.empty());
    auto err = json::parse(f.bus.sent.back().payload);
    CHECK_EQ(err["action"], "error");
    CHECK_EQ(err["code"], "not_host");
    CHECK(f.timers.Has("turn_1"));
}

TEST_CASE("director: pause in a non-creative lobby is denied") {
    MatchFixture f;
    f.SetupMatch(human_vs_bot(), settings_with_mode(BotTakeoverMode::kWaitUntilTurnEnd));
    f.OpenBarrierNow();
    REQUIRE(f.timers.Has("turn_1"));
    f.bus.Clear();

    f.router.Dispatch(f.ContextFor("Alice"), json{
        {"action", ws::ClientAction::kDirectorCommand},
        {"op", "pause"}});
    REQUIRE_FALSE(f.bus.sent.empty());
    auto err = json::parse(f.bus.sent.back().payload);
    CHECK_EQ(err["action"], "error");
    CHECK_EQ(err["code"], "invalid_payload");
    CHECK(f.timers.Has("turn_1"));
}

TEST_CASE("director: script for a human seat is denied") {    MatchFixture f;
    LobbySettings settings = settings_with_mode(BotTakeoverMode::kWaitUntilTurnEnd);
    settings.creative = true;
    settings.ranked = false;
    f.SetupMatch(human_vs_bot(), settings);
    f.bus.Clear();

    f.router.Dispatch(f.ContextFor("Alice"), json{
        {"action", ws::ClientAction::kDirectorCommand},
        {"op", "script"},
        {"args", json{{"seat", "Alice"}, {"intents", json::array()}}}});
    REQUIRE_FALSE(f.bus.sent.empty());
    auto err = json::parse(f.bus.sent.back().payload);
    CHECK_EQ(err["action"], "error");
    CHECK_EQ(err["code"], "invalid_payload");
}

TEST_CASE("director: stack rigs the draw pile top in order") {
    MatchFixture f;
    LobbySettings settings = settings_with_mode(BotTakeoverMode::kWaitUntilTurnEnd);
    settings.creative = true;
    settings.ranked = false;
    f.SetupMatch(human_vs_bot(), settings);

    auto* session = f.store.lobby.session.get();
    REQUIRE(session != nullptr);
    REQUIRE(session->StackDrawPile({"uni:blue_skip", "uni:blue_reverse"}));
    REQUIRE_FALSE(session->StackDrawPile({"uni:no_such_kind_xyz"}));

    const match::engine::MatchInstance& engine = session->Engine();
    const ecs::Entity pile = engine.Registries().draw_pile;
    const ecs::PileContents* contents =
        engine.Store().Get<ecs::PileContents>(pile);
    REQUIRE(contents != nullptr);
    REQUIRE(contents->cards.size() >= 2);
    const ecs::Entity top =
        contents->cards[contents->cards.size() - 1];
    const ecs::Entity second =
        contents->cards[contents->cards.size() - 2];
    const ecs::CardIdentity* top_id =
        engine.Store().Get<ecs::CardIdentity>(top);
    const ecs::CardIdentity* second_id =
        engine.Store().Get<ecs::CardIdentity>(second);
    REQUIRE(top_id != nullptr);
    REQUIRE(second_id != nullptr);
    CHECK_EQ(top_id->kind_id, "uni:blue_skip");
    CHECK_EQ(second_id->kind_id, "uni:blue_reverse");
    CHECK(engine.Registries().CardId(top).has_value());
}

TEST_CASE("director: host snapshot carries all hands, others see backs") {
    MatchFixture f;
    LobbySettings settings = settings_with_mode(BotTakeoverMode::kWaitUntilTurnEnd);
    settings.creative = true;
    settings.ranked = false;
    f.SetupMatch(human_vs_bot(), settings);
    f.OpenBarrierNow();

    auto hands_of = [&](const std::string& username) {
        std::map<std::string, bool> has_hand;
        for (const SentFrame& frame : f.bus.sent) {
            json packet;
            try {
                packet = json::parse(frame.payload);
            } catch (const json::exception&) {
                continue;
            }
            if (packet.value("action", std::string()) != "match_state_updated") {
                continue;
            }
            if (!packet.contains("match_state") || !packet["match_state"].is_object()) {
                continue;
            }
            const json& state = packet["match_state"];
            if (!state.contains("players") || !state["players"].is_array()) {
                continue;
            }
            // INFO: FakeBroadcaster stores but never dereferences the socket
            //       key, so attribute frames by seat socket identity.
            const std::uintptr_t to =
                reinterpret_cast<std::uintptr_t>(frame.to);
            std::uintptr_t seat = 0;
            for (const LobbyMember& member : f.store.lobby.members) {
                if (member.username == username) {
                    seat = reinterpret_cast<std::uintptr_t>(member.socket);
                }
            }
            if (to != seat) continue;
            for (const json& player : state["players"]) {
                has_hand[player.value("username", std::string())] =
                    player.contains("hand");
            }
        }
        return has_hand;
    };

    f.store.lobby.session->SetDirector("Alice", true);
    f.bus.Clear();
    f.store.lobby.session->BroadcastSnapshot(f.bus);
    CHECK(hands_of("Alice")["BotBob"]);

    f.store.lobby.session->SetDirector("Alice", false);
    f.bus.Clear();
    f.store.lobby.session->BroadcastSnapshot(f.bus);
    CHECK_FALSE(hands_of("Alice")["BotBob"]);
}

TEST_CASE("director: scene sets exact hands and pile top") {
    MatchFixture f;
    LobbySettings settings = settings_with_mode(BotTakeoverMode::kWaitUntilTurnEnd);
    settings.creative = true;
    settings.ranked = false;
    f.SetupMatch(human_vs_bot(), settings);

    auto* session = f.store.lobby.session.get();
    REQUIRE(session != nullptr);
    const json scene = {
        {"seats", json::array({
            {{"username", "Alice"}, {"hand", json::array({"uni:blue_skip"})}},
            {{"username", "BotBob"}, {"hand", json::array({"uni:blue_reverse"})}},
        })},
        {"pile_top", json::array({"uni:wild"})},
        {"discard_top", "uni:blue_0"},
    };
    std::map<std::string, json> intents;
    REQUIRE(session->ApplyScene(scene, &intents));

    const match::engine::MatchInstance& engine = session->Engine();
    auto hand_kinds = [&](const std::string& username) {
        std::vector<std::string> kinds;
        const auto player = engine.FindPlayer(username);
        REQUIRE(player.has_value());
        for (ecs::Entity card :
             match::ops::HandOf(engine.Store(), *player)) {
            const ecs::CardIdentity* id =
                engine.Store().Get<ecs::CardIdentity>(card);
            REQUIRE(id != nullptr);
            kinds.push_back(id->kind_id);
        }
        return kinds;
    };
    CHECK(hand_kinds("Alice") == std::vector<std::string>{"uni:blue_skip"});
    CHECK(hand_kinds("BotBob") == std::vector<std::string>{"uni:blue_reverse"});
}

TEST_CASE("director: non-object args are rejected with a specific error") {
    // BUG (task F2): `args.value(...)` on a non-object `args` threw
    //       type_error.306 out of the handler, so the client saw the generic
    //       "Malformed request" toast from the router catch. Every op now
    //       validates `args` first; hostile shapes get a specific error and
    //       the match is untouched.
    MatchFixture f;
    LobbySettings settings = settings_with_mode(BotTakeoverMode::kWaitUntilTurnEnd);
    settings.creative = true;
    settings.ranked = false;
    f.SetupMatch(human_vs_bot(), settings);
    f.OpenBarrierNow();
    f.bus.Clear();

    for (const std::string& op : {"script", "stack", "checkpoint", "load_scene"}) {
        for (const json& bad_args : {json(123), json("x"), json::array(), json(nullptr)}) {
            f.router.Dispatch(f.ContextFor("Alice"), json{
                {"action", ws::ClientAction::kDirectorCommand},
                {"op", op},
                {"args", bad_args},
                {"request_id", "req-" + op}});
            REQUIRE_FALSE(f.bus.sent.empty());
            auto err = json::parse(f.bus.sent.back().payload);
            CHECK_EQ(err.value("action", std::string()), "error");
            CHECK_EQ(err.value("code", std::string()), "invalid_payload");
            CHECK_NE(err.value("detail", std::string()), "Malformed request");
            f.bus.Clear();
        }
    }
    CHECK(f.store.lobby.session != nullptr);

    // INFO: mistyped intent scalars fall back to defaults instead of
    //       throwing (type_error.302); non-object entries are skipped.
    f.router.Dispatch(f.ContextFor("Alice"), json{
        {"action", ws::ClientAction::kDirectorCommand},
        {"op", "script"},
        {"args", json{{"seat", "BotBob"},
                      {"intents", json::array({
                          json{{"type", 123}, {"bits", "x"}},
                          json(42), json("s")})}}},
        {"request_id", "req-script-hostile"}});
    for (const SentFrame& frame : f.bus.sent) {
        auto packet = json::parse(frame.payload);
        if (packet.value("action", std::string()) == "error") {
            CHECK_NE(packet.value("detail", std::string()), "Malformed request");
        }
    }
    CHECK(f.store.lobby.session != nullptr);
}

TEST_CASE("director: scene rejects unknown seats and kinds") {
    MatchFixture f;
    LobbySettings settings = settings_with_mode(BotTakeoverMode::kWaitUntilTurnEnd);
    settings.creative = true;
    settings.ranked = false;
    f.SetupMatch(human_vs_bot(), settings);

    auto* session = f.store.lobby.session.get();
    REQUIRE(session != nullptr);
    std::map<std::string, json> intents;
    CHECK_FALSE(session->ApplyScene(
        json{{"seats", json::array({{ {"username", "Ghost"} }})}}, &intents));
    CHECK_FALSE(session->ApplyScene(
        json{{"seats", json::array({
            json{{"username", "Alice"},
                 {"hand", json::array({"uni:nope"})}},
        })}}, &intents));
}

TEST_CASE("director: load_scene rejects a traversal name") {
    MatchFixture f;
    LobbySettings settings = settings_with_mode(BotTakeoverMode::kWaitUntilTurnEnd);
    settings.creative = true;
    settings.ranked = false;
    f.SetupMatch(human_vs_bot(), settings);
    f.OpenBarrierNow();

    for (const std::string& name : {"../secret", "a/b", "a.b", ""}) {
        f.bus.Clear();
        f.router.Dispatch(f.ContextFor("Alice"), json{
            {"action", ws::ClientAction::kDirectorCommand},
            {"op", "load_scene"},
            {"args", json{{"name", name}}},
            {"request_id", "req-scene-name"}});
        REQUIRE_FALSE(f.bus.sent.empty());
        const json err = json::parse(f.bus.sent.back().payload);
        CHECK_EQ(err.value("action", std::string()), "error");
        CHECK_EQ(err.value("code", std::string()), "invalid_payload");
        CHECK_EQ(err.value("detail", std::string()), "invalid scene name");
    }
}

TEST_CASE("director: checkpoint saves and restores visible state") {
    MatchFixture f;
    LobbySettings settings = settings_with_mode(BotTakeoverMode::kWaitUntilTurnEnd);
    settings.creative = true;
    settings.ranked = false;
    f.SetupMatch(human_vs_bot(), settings);
    f.OpenBarrierNow();

    auto* session = f.store.lobby.session.get();
    REQUIRE(session != nullptr);

    f.router.Dispatch(f.ContextFor("Alice"), json{
        {"action", ws::ClientAction::kDirectorCommand},
        {"op", "checkpoint"},
        {"args", json{{"mode", "save"}}}});
    REQUIRE(session->HasCheckpoint());

    auto hand_kinds_of = [&](const std::string& username) {
        std::vector<std::string> kinds;
        const match::engine::MatchInstance& eng = session->Engine();
        const auto player = eng.FindPlayer(username);
        REQUIRE(player.has_value());
        for (ecs::Entity card :
             match::ops::HandOf(eng.Store(), *player)) {
            const ecs::CardIdentity* id =
                eng.Store().Get<ecs::CardIdentity>(card);
            REQUIRE(id != nullptr);
            kinds.push_back(id->kind_id);
        }
        return kinds;
    };
    const std::vector<std::string> saved_hand = hand_kinds_of("Alice");

    const json scene = {
        {"seats", json::array({
            {{"username", "Alice"}, {"hand", json::array({"uni:wild"})}},
        })},
    };
    std::map<std::string, json> intents;
    REQUIRE(session->ApplyScene(scene, &intents));
    CHECK(hand_kinds_of("Alice") == std::vector<std::string>{"uni:wild"});

    f.router.Dispatch(f.ContextFor("Alice"), json{
        {"action", ws::ClientAction::kDirectorCommand},
        {"op", "checkpoint"},
        {"args", json{{"mode", "load"}}}});
    CHECK(hand_kinds_of("Alice") == saved_hand);
}

// INFO: The controller must publish `defs` + `match_start` on the
//       OnGameStarted hook, before its first engine-event / snapshot flush.
TEST_CASE("OnGameStarted publishes defs and match_start before the first snapshot") {
    MatchFixture f;
    f.SetupMatch(human_vs_bot(),
                 settings_with_mode(BotTakeoverMode::kWaitUntilTurnEnd));
    // INFO: mimic LobbyController::HandleStartGame's post-hook flush.
    f.store.lobby.session->EmitEvents(f.bus);
    f.store.lobby.session->BroadcastSnapshot(f.bus);

    const std::uintptr_t alice_socket =
        reinterpret_cast<std::uintptr_t>(MatchFixture::SeatSocket(0));
    std::vector<json> packets;
    for (const SentFrame& frame : f.bus.sent) {
        if (reinterpret_cast<std::uintptr_t>(frame.to) != alice_socket) continue;
        packets.push_back(json::parse(frame.payload));
    }

    const std::size_t npos = packets.size();
    std::size_t defs_i = npos;
    std::size_t start_i = npos;
    std::size_t snapshot_i = npos;
    int defs_count = 0;
    int start_count = 0;
    for (std::size_t i = 0; i < packets.size(); ++i) {
        const std::string action = packets[i].value("action", std::string());
        if (action == "match_event") {
            const std::string type = packets[i].value("id", std::string());
            if (type == "defs") {
                ++defs_count;
                if (defs_i == npos) defs_i = i;
            } else if (type == "match_start") {
                ++start_count;
                if (start_i == npos) start_i = i;
            }
        } else if (action == "match_state_updated" && snapshot_i == npos) {
            snapshot_i = i;
        }
    }

    CHECK(defs_count == 1);
    CHECK(start_count == 1);
    REQUIRE(snapshot_i != npos);
    CHECK(defs_i < start_i);
    CHECK(start_i < snapshot_i);
}

TEST_CASE("Bot-autoplay chain: firing the bot turn timer eventually reaches match end, "
          "without an infinite loop") {
    MatchFixture f;
    f.SetupMatch(all_bots(4), settings_with_mode(BotTakeoverMode::kWaitUntilTurnEnd));
    f.OpenBarrierNow();

    // Every player is a bot, so the turn timer must be armed as soon as the
    // match starts.
    REQUIRE(f.timers.Has("turn_1"));

    // Repeatedly fire the turn timer, simulating the bots playing out their
    // consecutive turns. This must terminate rather than looping forever.
    constexpr int kMaxFires = 5000;
    int fired = f.DrainTurnTimer(kMaxFires);

    CHECK(fired < kMaxFires);
    CHECK(f.Engine().IsMatchOver());
}

TEST_CASE("Bot-autoplay chain: kPlayInstantly mode still arms one turn timer per bot move "
          "and terminates once drained") {
    MatchFixture f;
    f.SetupMatch(all_bots(4), settings_with_mode(BotTakeoverMode::kPlayInstantly));
    f.OpenBarrierNow();

    // Real bot players (regardless of bot_mode) always go through the
    // timer-armed branch of OnTurnStarted; kPlayInstantly only shortens the
    // bot-thinking delay, it does not bypass the timer chain.
    REQUIRE(f.timers.Has("turn_1"));

    constexpr int kMaxFires = 5000;
    int fired = f.DrainTurnTimer(kMaxFires);

    CHECK(fired < kMaxFires);
    CHECK(f.Engine().IsMatchOver());
}

TEST_CASE("Bot-autoplay chain: a connected human's turn ends the automatic chain, leaving "
          "a single armed timer instead of recursing") {
    MatchFixture f;
    f.SetupMatch(human_vs_bot(), settings_with_mode(BotTakeoverMode::kWaitUntilTurnEnd));
    f.OpenBarrierNow();

    // Regardless of who goes first, exactly one turn timer is armed for the
    // lobby: the chain does not recurse past the point where a response
    // (human input or a later bot timer) is required.
    CHECK(f.timers.Has("turn_1"));
}

TEST_CASE("SetTurnTimer: bot turn uses the bot-thinking delay, not the full turn-time-limit") {
    ActionRouter router;
    FakeBroadcaster bus;
    RecordingTimerService timers;
    FakeLobbyStore store;
    MatchController ctrl(router, bus, timers, store);

    LobbySettings settings = settings_with_mode(BotTakeoverMode::kWaitUntilTurnEnd, 15'000);
    auto players = bot_vs_human();  // BotBob goes first (players[0]).
    store.lobby.id = 1;
    store.lobby.host = players.front().first;
    store.lobby.settings = settings;
    int seat = 0;
    for (const auto& [username, is_bot] : players) {
        store.lobby.members.emplace_back(username, nullptr, !is_bot,
                                         is_bot, seat++);
    }
    const Content& content = ContentCache();
    match::engine::MatchAssemblyOptions options;
    options.seed = 12345;
    for (const auto& member : store.lobby.members) {
        options.players.push_back({member.username, member.is_bot,
                                   member.is_connected, member.is_ready});
    }
    match::engine::AssemblyResult result =
        match::engine::MatchAssembler::Assemble(content.mods, content.classic,
                                                options);
    REQUIRE_MESSAGE(result.ok(), "assembly failed");
    auto engine = std::make_unique<match::engine::MatchInstance>(
        std::move(result.assembly));
    match::server::MatchSession::SocketMap sockets;
    for (const auto& member : store.lobby.members) {
        sockets[member.username] = nullptr;
    }
    store.lobby.session = std::make_unique<match::server::MatchSession>(
        std::move(engine), content.mods, std::move(sockets));
    store.FireGameStarted();

    REQUIRE(store.lobby.session->Engine().GetCurrentPlayerUsername()
            == "BotBob");
    REQUIRE(store.lobby.FindMember("BotBob")->is_bot);
    REQUIRE(timers.last_timeout_ms.count("turn_1") == 1);

    // The default bot "thinking" jitter is bounded well below the 15s human
    // turn-time-limit (defaults: instant=1000ms, wait spread=500-3500ms).
    CHECK(timers.last_timeout_ms["turn_1"] < settings.turn_time_limit_ms);
}

TEST_CASE("SetTurnTimer: human turn uses the full turn-time-limit as the AFK timeout") {
    MatchFixture f;
    LobbySettings settings = settings_with_mode(BotTakeoverMode::kWaitUntilTurnEnd, 15'000);
    f.SetupMatch(human_vs_bot(), settings);  // Alice goes first (players[0]).
    f.OpenBarrierNow();

    REQUIRE(f.Engine().GetCurrentPlayerUsername() == "Alice");
    REQUIRE_FALSE(f.store.lobby.FindMember("Alice")->is_bot);
    REQUIRE(f.timers.last_timeout_ms.count("turn_1") == 1);

    CHECK(f.timers.last_timeout_ms["turn_1"] == settings.turn_time_limit_ms);
}

TEST_CASE("SetTurnTimer: an AFK timer after a draw keeps the prompt grace") {
    MatchFixture f;
    LobbySettings settings = settings_with_mode(
        BotTakeoverMode::kWaitUntilTurnEnd, 10'000);
    settings.active_mods = {"force_play", "progressive"};
    f.SetupMatch(human_vs_bot(), settings);
    f.OpenBarrierNow();

    REQUIRE(f.store.lobby.session->StackDrawPile({"uni:wild"}));
    REQUIRE(f.router.Dispatch(f.ContextFor("Alice"),
                              json{{"action", ws::ClientAction::kMatchDrawCard}}));
    const std::optional<json> pending = f.Engine().PendingInput();
    REQUIRE(pending.has_value());
    const int64_t grace = pending->value("duration_ms", int64_t{0})
                          - settings.turn_time_limit_ms;
    REQUIRE(grace == match::engine::kPromptDrawGracePerCardMs);

    // INFO: the clamp must be the prompt's own duration, not the lobby limit.
    CHECK(f.timers.last_timeout_ms["turn_1"]
          == settings.turn_time_limit_ms + grace);
    CHECK(f.timers.last_timeout_ms["turn_1"] > settings.turn_time_limit_ms);
}

TEST_CASE("SetTurnTimer: firing the human AFK timer under kWaitUntilTurnEnd hands the turn to "
          "the bot and re-arms without infinite recursion") {
    MatchFixture f;
    f.SetupMatch(human_vs_bot(), settings_with_mode(BotTakeoverMode::kWaitUntilTurnEnd));
    f.OpenBarrierNow();

    REQUIRE(f.timers.Has("turn_1"));

    constexpr int kMaxFires = 5000;
    int fired = f.DrainTurnTimer(kMaxFires);

    CHECK(fired < kMaxFires);
}

TEST_CASE("ClearTurnTimer: the match reaching a terminal state stops the timer chain from "
          "re-arming") {
    MatchFixture f;
    f.SetupMatch(all_bots(2), settings_with_mode(BotTakeoverMode::kWaitUntilTurnEnd));
    f.OpenBarrierNow();
    REQUIRE(f.timers.Has("turn_1"));

    constexpr int kMaxFires = 5000;
    int fired = f.DrainTurnTimer(kMaxFires);

    CHECK(fired < kMaxFires);
    CHECK(f.Engine().IsMatchOver());
}
}  // TEST_SUITE("MatchController")

// ---------------------------------------------------------------------------
// Test: full-game bot simulation with all mods enabled.
// ---------------------------------------------------------------------------
TEST_SUITE("MatchController::FullGameSimulation") {
TEST_CASE("Full match: 4 bots with every mod enabled reaches a terminal state "
          "without hanging, crashing, or violating invariants") {
    MatchFixture f;

    LobbySettings settings = settings_with_mode(BotTakeoverMode::kWaitUntilTurnEnd, 15'000);
    settings.active_mods = {"seven_zero", "draw_stacking", "force_play", "jump_in", "progressive"};

    f.SetupMatch(all_bots(4), settings);
    f.OpenBarrierNow();

    constexpr int kMaxFires = 20'000;
    int fired = f.DrainTurnTimer(kMaxFires);

    REQUIRE(fired < kMaxFires);
    REQUIRE(f.Engine().IsMatchOver());

    std::string winner = f.Engine().GetWinner();
    CHECK_FALSE(winner.empty());

    // The winner must be one of the participating bots.
    bool winner_is_participant = false;
    for (const auto& member : f.store.lobby.members) {
        if (member.username == winner) {
            winner_is_participant = true;
            break;
        }
    }
    CHECK(winner_is_participant);

    // Match-over broadcast must have propagated through to the lobby store.
    CHECK_GE(f.store.match_over_notifications, 1);
}

TEST_CASE("Full match: kPlayInstantly mode with all bots and every mod enabled reaches a "
          "terminal state once the bot-thinking timer chain is drained") {
    MatchFixture f;

    LobbySettings settings = settings_with_mode(BotTakeoverMode::kPlayInstantly, 15'000);
    settings.active_mods = {"seven_zero", "draw_stacking", "force_play", "jump_in", "progressive"};

    f.SetupMatch(all_bots(3), settings);
    f.OpenBarrierNow();
    REQUIRE(f.timers.Has("turn_1"));

    constexpr int kMaxFires = 20'000;
    int fired = f.DrainTurnTimer(kMaxFires);

    CHECK(fired < kMaxFires);
    CHECK(f.Engine().IsMatchOver());
    CHECK_FALSE(f.Engine().GetWinner().empty());
}

TEST_CASE("Full match: mixed bot count (2 to 4 players) with every mod enabled always "
          "terminates") {
    for (int player_count = 2; player_count <= 4; ++player_count) {
        MatchFixture f;

        LobbySettings settings = settings_with_mode(BotTakeoverMode::kWaitUntilTurnEnd, 15'000);
        settings.active_mods = {"seven_zero", "draw_stacking", "force_play", "jump_in",
                                 "progressive"};

        f.SetupMatch(all_bots(player_count), settings);
        f.OpenBarrierNow();

        constexpr int kMaxFires = 20'000;
        int fired = f.DrainTurnTimer(kMaxFires);

        CAPTURE(player_count);
        CHECK(fired < kMaxFires);
        CHECK(f.Engine().IsMatchOver());
    }
}
}  // TEST_SUITE("MatchController::FullGameSimulation")

TEST_SUITE("MatchController::Spectator") {
TEST_CASE("Spectator cannot play card, draw card, or provide input") {
    MatchFixture f;
    LobbySettings settings;
    f.SetupMatch({{"Alice", false}, {"Bob", false}}, settings);

    f.store.lobby.members.emplace_back("Charlie", nullptr, true, false, -1, /*is_spectator=*/true);

    PerSocketData sd;
    sd.username = "Charlie";
    sd.lobby_id = 1;
    auto* sock = reinterpret_cast<AppWebSocket*>(0x1234);
    WsContext ctx{sock, &sd};

    // Play card rejected
    f.router.Dispatch(ctx, json{
        {"action", ws::ClientAction::kMatchPlayCard},
        {"card_id", 1}
    });
    REQUIRE_FALSE(f.bus.sent.empty());
    auto err1 = json::parse(f.bus.sent.back().payload);
    CHECK_EQ(err1["action"], "error");
    CHECK_EQ(err1["code"], "spectator_cannot_act");

    // Draw card rejected
    f.bus.Clear();
    f.router.Dispatch(ctx, json{
        {"action", ws::ClientAction::kMatchDrawCard}
    });
    REQUIRE_FALSE(f.bus.sent.empty());
    auto err2 = json::parse(f.bus.sent.back().payload);
    CHECK_EQ(err2["action"], "error");
    CHECK_EQ(err2["code"], "spectator_cannot_act");

    // Keep drawn rejected
    f.bus.Clear();
    f.router.Dispatch(ctx, json{
        {"action", ws::ClientAction::kMatchKeepDrawn}
    });
    REQUIRE_FALSE(f.bus.sent.empty());
    auto err3 = json::parse(f.bus.sent.back().payload);
    CHECK_EQ(err3["action"], "error");
    CHECK_EQ(err3["code"], "spectator_cannot_act");
}
}

// ---------------------------------------------------------------------------
// a human action that ends the match must notify the lobby store
// (teardown + rematch allowed), and an already-finished engine must be
// notified on turn start instead of silently returning.
// ---------------------------------------------------------------------------
TEST_SUITE("MatchController::MatchOver") {
TEST_CASE("A human play that wins the match notifies the lobby store") {
    MatchFixture f;
    // INFO: Alice is human and seated first, so she holds the opening turn.
    f.SetupMatch(human_vs_bot(), settings_with_mode(
        BotTakeoverMode::kWaitUntilTurnEnd));
    f.OpenBarrierNow();

    REQUIRE(f.Engine().GetCurrentPlayerUsername() == "Alice");
    const std::vector<match::ecs::Entity> wilds =
        CardsByKind(f.Engine(), "uni:wild");
    REQUIRE(wilds.size() >= 2);
    const match::ecs::Entity alice = *f.Engine().FindPlayer("Alice");
    ForceHand(f.Engine(), alice, {wilds[0]});
    const uint32_t wild_bits = BitsOf(f.Engine(), wilds[0]);

    PerSocketData sd;
    sd.username = "Alice";
    sd.lobby_id = 1;
    WsContext ctx{f.store.lobby.FindMember("Alice")->socket, &sd,
                  uWS::OpCode::TEXT};

    REQUIRE(f.store.match_over_notifications == 0);
    f.router.Dispatch(ctx, json{
        {"action", ws::ClientAction::kMatchPlayCard},
        {"card_id", wild_bits}
    });
    // INFO: the wild parks a colour prompt; answering it ends the match.
    f.router.Dispatch(ctx, json{
        {"action", ws::ClientAction::kMatchPromptResponse},
        {"prompt_id", "choose_color"},
        {"value", "red"}
    });

    CHECK(f.Engine().IsMatchOver());
    CHECK(f.Engine().GetWinner() == "Alice");
    // INFO: Without routing the post-input broadcast through
    //       BroadcastMatchState this stays 0 and a rematch is rejected.
    CHECK_GE(f.store.match_over_notifications, 1);
}

TEST_CASE("The payout is settled before match_over and the frame carries it") {
    MatchFixture f;
    f.SetupMatch(human_vs_bot(), settings_with_mode(
        BotTakeoverMode::kWaitUntilTurnEnd));
    f.OpenBarrierNow();
    f.store.payouts_to_settle = {{"Alice", 100}};

    REQUIRE(f.Engine().GetCurrentPlayerUsername() == "Alice");
    const std::vector<match::ecs::Entity> wilds =
        CardsByKind(f.Engine(), "uni:wild");
    REQUIRE(wilds.size() >= 2);
    const match::ecs::Entity alice = *f.Engine().FindPlayer("Alice");
    ForceHand(f.Engine(), alice, {wilds[0]});
    const uint32_t wild_bits = BitsOf(f.Engine(), wilds[0]);

    PerSocketData sd;
    sd.username = "Alice";
    sd.lobby_id = 1;
    WsContext ctx{f.store.lobby.FindMember("Alice")->socket, &sd,
                  uWS::OpCode::TEXT};
    f.router.Dispatch(ctx, json{
        {"action", ws::ClientAction::kMatchPlayCard},
        {"card_id", wild_bits}
    });
    f.router.Dispatch(ctx, json{
        {"action", ws::ClientAction::kMatchPromptResponse},
        {"prompt_id", "choose_color"},
        {"value", "red"}
    });

    REQUIRE(f.Engine().IsMatchOver());
    REQUIRE_FALSE(f.store.store_calls.empty());
    CHECK(f.store.store_calls.front() == "settle");
    bool found = false;
    for (const SentFrame& frame : f.bus.sent) {
        const json packet = json::parse(frame.payload, nullptr, false);
        if (packet.is_discarded()) continue;
        if (packet.value("action", std::string()) != "match_over") continue;
        found = true;
        CHECK(packet.at("payouts").at("Alice") == 100);
    }
    CHECK(found);
}

TEST_CASE("OnTurnStarted notifies the lobby store when the engine is already over") {
    MatchFixture f;
    f.SetupMatch(human_vs_bot(), settings_with_mode(
        BotTakeoverMode::kWaitUntilTurnEnd));
    f.OpenBarrierNow();

    const std::vector<match::ecs::Entity> wilds =
        CardsByKind(f.Engine(), "uni:wild");
    REQUIRE(wilds.size() >= 2);
    const match::ecs::Entity alice = *f.Engine().FindPlayer("Alice");
    ForceHand(f.Engine(), alice, {wilds[0]});

    REQUIRE(f.store.match_over_notifications == 0);
    const uint32_t before = f.store.match_over_notifications;

    PerSocketData sd;
    sd.username = "Alice";
    sd.lobby_id = 1;
    WsContext ctx{f.store.lobby.FindMember("Alice")->socket, &sd,
                  uWS::OpCode::TEXT};
    f.router.Dispatch(ctx, json{
        {"action", ws::ClientAction::kMatchPlayCard},
        {"card_id", BitsOf(f.Engine(), wilds[0])}
    });
    f.router.Dispatch(ctx, json{
        {"action", ws::ClientAction::kMatchPromptResponse},
        {"prompt_id", "choose_color"},
        {"value", "red"}
    });
    REQUIRE(f.Engine().IsMatchOver());

    // INFO: The winning human action routed through
    //       BroadcastMatchState must notify the lobby store. Reverting to a
    //       raw BroadcastSnapshot leaves this at `before` (0).
    CHECK_GT(f.store.match_over_notifications, before);
}
}

// ---------------------------------------------------------------------------
// bot / AFK timer steps must emit `match_event` frames, not just
// snapshots (an all-bot match previously emitted no events at all).
// ---------------------------------------------------------------------------
TEST_SUITE("MatchController::BotEvents") {
TEST_CASE("Bot timer steps emit match_event frames to the seated sockets") {
    MatchFixture f;
    f.SetupMatch(all_bots(2), settings_with_mode(
        BotTakeoverMode::kWaitUntilTurnEnd));
    f.OpenBarrierNow();

    REQUIRE(f.timers.Has("turn_1"));
    const std::uintptr_t socket0 =
        reinterpret_cast<std::uintptr_t>(MatchFixture::SeatSocket(0));
    const std::uintptr_t socket1 =
        reinterpret_cast<std::uintptr_t>(MatchFixture::SeatSocket(1));

    constexpr int kMaxFires = 20'000;
    const int fired = f.DrainTurnTimer(kMaxFires);
    REQUIRE(fired < kMaxFires);
    REQUIRE(f.Engine().IsMatchOver());

    std::size_t match_events = 0;
    for (const SentFrame& frame : f.bus.sent) {
        const std::uintptr_t to = reinterpret_cast<std::uintptr_t>(frame.to);
        if (to != socket0 && to != socket1) continue;
        const json packet = json::parse(frame.payload);
        if (packet.value("action", std::string()) == "match_event") {
            ++match_events;
        }
    }
    // INFO: The bot steps must have flushed real events, not
    //       only state snapshots, even without any human input.
    CHECK_GT(match_events, 0u);
}

TEST_CASE("AFK takeover timer emits match_event frames") {
    MatchFixture f;
    f.SetupMatch(human_vs_bot(), settings_with_mode(
        BotTakeoverMode::kWaitUntilTurnEnd));
    f.OpenBarrierNow();
    REQUIRE(f.Engine().GetCurrentPlayerUsername() == "Alice");

    const std::uintptr_t alice_socket =
        reinterpret_cast<std::uintptr_t>(MatchFixture::SeatSocket(0));

    constexpr int kMaxFires = 20'000;
    const int fired = f.DrainTurnTimer(kMaxFires);
    REQUIRE(fired < kMaxFires);

    std::size_t match_events = 0;
    for (const SentFrame& frame : f.bus.sent) {
        if (reinterpret_cast<std::uintptr_t>(frame.to) != alice_socket) {
            continue;
        }
        const json packet = json::parse(frame.payload);
        if (packet.value("action", std::string()) == "match_event") {
            ++match_events;
        }
    }
    CHECK_GT(match_events, 0u);
}
}

// ---------------------------------------------------------------------------
// The client B2a: the Pass button's wire route. `match_window_response`
// carries `pass` (decline) or `card_id` (respond by play) into the session's
// window methods; the action was previously unregistered (ground truth 3).
// ---------------------------------------------------------------------------
TEST_SUITE("MatchController::WindowResponse") {
// INFO: open a real draw_stacking window on a 3-human match: the current
//       player plays a +2, which leaves the other two seats as responders.
TEST_CASE("match_window_response: a jump_in-only window refuses a pass") {
    MatchFixture f;
    LobbySettings settings;
    settings.active_mods = {"jump_in"};
    f.SetupMatch({{"Alice", false}, {"Bob", false}, {"Carol", false}}, settings);
    f.OpenBarrierNow();

    match::engine::MatchInstance& engine = f.Engine();
    const std::string current = engine.GetCurrentPlayerUsername();
    REQUIRE_FALSE(current.empty());

    std::map<std::string, PerSocketData> data;
    auto context_for = [&](const std::string& username) {
        PerSocketData& sd = data[username];
        sd.username = username;
        sd.lobby_id = f.store.lobby.id;
        return WsContext{f.store.lobby.FindMember(username)->socket, &sd,
                         uWS::OpCode::TEXT};
    };

    // INFO: make the +2 legal and leave the acting seat a spare card so the
    //       play does not win outright.
    engine.Store().Get<match::ecs::ActiveTypeReq>(engine.Registries().match)->type = "red";
    const std::vector<match::ecs::Entity> red2 = CardsByKind(engine, "uni:red_draw2");
    REQUIRE(red2.size() >= 2);
    ForceHand(engine, *engine.FindPlayer(current), {red2[0], red2[1]});

    CHECK(f.router.Dispatch(context_for(current), json{
        {"action", ws::ClientAction::kMatchPlayCard},
        {"card_id", BitsOf(engine, red2[0])}
    }));
    REQUIRE(engine.WindowOpen());

    std::string responder;
    const json open_window = engine.ExportWindow();
    for (const json& name : open_window.at("responders")) {
        const std::string candidate = name.get<std::string>();
        if (candidate != current) {
            responder = candidate;
            break;
        }
    }
    REQUIRE_FALSE(responder.empty());

    f.router.Dispatch(
        context_for(responder),
        json{{"action", ws::ClientAction::kMatchWindowResponse}, {"pass", true}});

    bool responder_passed = false;
    const json answered_window = engine.ExportWindow();
    for (const json& response : answered_window.at("responses")) {
        if (response.value("player", std::string()) == responder
            && response.value("pass", false)) {
            responder_passed = true;
        }
    }
    // INFO: with no debt there is nothing to pass on; the window stays open.
    CHECK_FALSE(responder_passed);
    CHECK(engine.WindowOpen());
}

// INFO: jump_in + draw_stacking on a +2: the victim's pass is refused inside
//       the 800 ms hold and draws the debt once it has elapsed.
TEST_CASE("match_window_response: the victim passes only after the hold") {
    MatchFixture f;
    LobbySettings settings;
    settings.active_mods = {"jump_in", "draw_stacking"};
    f.SetupMatch({{"Alice", false}, {"Bob", false}, {"Carol", false}},
                 settings);
    f.OpenBarrierNow();

    match::engine::MatchInstance& engine = f.Engine();
    const std::string current = engine.GetCurrentPlayerUsername();
    REQUIRE_FALSE(current.empty());
    engine.Store()
        .Get<match::ecs::ActiveTypeReq>(engine.Registries().match)
        ->type = "red";
    const std::vector<match::ecs::Entity> red2 =
        CardsByKind(engine, "uni:red_draw2");
    REQUIRE(red2.size() >= 2);
    ForceHand(engine, *engine.FindPlayer(current), {red2[0], red2[1]});
    REQUIRE(f.router.Dispatch(f.ContextFor(current), json{
        {"action", ws::ClientAction::kMatchPlayCard},
        {"card_id", BitsOf(engine, red2[0])}}));
    REQUIRE(engine.WindowOpen());

    const std::vector<std::string> names = {"Alice", "Bob", "Carol"};
    const auto seat_after = [&](const std::string& name) {
        const auto found = std::find(names.begin(), names.end(), name);
        return names[(found - names.begin() + 1) % names.size()];
    };
    const std::string victim = seat_after(current);
    const std::string bystander = seat_after(victim);
    const auto pass_as = [&](const std::string& name) {
        f.router.Dispatch(
            f.ContextFor(name),
            json{{"action", ws::ClientAction::kMatchWindowResponse},
                 {"pass", true}});
    };
    const auto hand_size = [&](const std::string& name) {
        return f.Engine().Store().Get<match::ecs::Hand>(
            *f.Engine().FindPlayer(name))->cards.size();
    };
    const std::size_t victim_hand = hand_size(victim);

    pass_as(victim);
    pass_as(bystander);
    CHECK(engine.WindowOpen());
    CHECK(hand_size(victim) == victim_hand);

    f.clock_skew_ms += 800;
    pass_as(bystander);
    CHECK(engine.WindowOpen());
    pass_as(victim);
    CHECK_FALSE(engine.WindowOpen());
    CHECK(hand_size(victim) == victim_hand + 2);
}

TEST_CASE("match_window_response: card_id reaches RespondWindow") {
    MatchFixture f;
    LobbySettings settings;
    settings.active_mods = {"jump_in"};
    f.SetupMatch({{"Alice", false}, {"Bob", false}, {"Carol", false}}, settings);
    f.OpenBarrierNow();

    match::engine::MatchInstance& engine = f.Engine();
    const std::string current = engine.GetCurrentPlayerUsername();
    REQUIRE_FALSE(current.empty());

    std::vector<std::string> others;
    for (const auto& member : f.store.lobby.members) {
        if (member.username != current) others.push_back(member.username);
    }
    REQUIRE(others.size() == 2);

    std::map<std::string, PerSocketData> data;
    auto context_for = [&](const std::string& username) {
        PerSocketData& sd = data[username];
        sd.username = username;
        sd.lobby_id = f.store.lobby.id;
        return WsContext{f.store.lobby.FindMember(username)->socket, &sd,
                         uWS::OpCode::TEXT};
    };

    engine.Store().Get<match::ecs::ActiveTypeReq>(engine.Registries().match)->type = "red";
    const std::vector<match::ecs::Entity> red2 = CardsByKind(engine, "uni:red_draw2");
    const std::vector<match::ecs::Entity> green2 = CardsByKind(engine, "uni:green_draw2");
    REQUIRE(red2.size() >= 2);
    REQUIRE(green2.size() >= 2);
    ForceHand(engine, *engine.FindPlayer(current), {red2[0], green2[0]});
    ForceHand(engine, *engine.FindPlayer(others[1]), {red2[1], green2[1]});

    CHECK(f.router.Dispatch(context_for(current), json{
        {"action", ws::ClientAction::kMatchPlayCard},
        {"card_id", BitsOf(engine, red2[0])}
    }));
    REQUIRE(engine.WindowOpen());

    const bool handled = f.router.Dispatch(
        context_for(others[1]),
        json{{"action", ws::ClientAction::kMatchWindowResponse},
             {"card_id", BitsOf(engine, red2[1])}});
    CHECK(handled);

    bool responded = false;
    const json answered_window = engine.ExportWindow();
    for (const json& response : answered_window.at("responses")) {
        if (response.value("player", std::string()) == others[1]
            && !response.value("pass", true)
            && response.value("kind", std::string()) == "uni:red_draw2") {
            responded = true;
        }
    }
    // INFO: RespondWindow recorded the card response; the other responder is
    //       still pending, so the window has not closed yet.
    CHECK(responded);
    CHECK(engine.WindowOpen());
}

TEST_CASE("match_window_response: neither pass nor card_id is an invalid payload") {
    MatchFixture f;
    f.SetupMatch(human_vs_bot(), LobbySettings{});
    f.OpenBarrierNow();

    PerSocketData sd;
    sd.username = "Alice";
    sd.lobby_id = f.store.lobby.id;
    WsContext ctx{f.store.lobby.FindMember("Alice")->socket, &sd, uWS::OpCode::TEXT};

    f.bus.Clear();
    CHECK(f.router.Dispatch(
        ctx, json{{"action", ws::ClientAction::kMatchWindowResponse}}));
    REQUIRE_FALSE(f.bus.sent.empty());
    const json err = json::parse(f.bus.sent.back().payload);
    CHECK_EQ(err["action"], "error");
    CHECK_EQ(err["code"], "invalid_payload");
}
}

// ---------------------------------------------------------------------------
// Final-review fix wave (C1/C2): the engine turn deadline is armed into the
// snapshot on every turn start, and an open response window arms its own
// controller timeout tick so it closes at its deadline without player input.
// ---------------------------------------------------------------------------
TEST_SUITE("MatchController::TurnDeadline") {
TEST_CASE("OnTurnStartedSession arms the current player's engine turn deadline") {
    MatchFixture f;
    f.SetupMatch(human_vs_bot(),
                 settings_with_mode(BotTakeoverMode::kWaitUntilTurnEnd, 15'000));
    f.OpenBarrierNow();

    const std::optional<match::ecs::Entity> current =
        f.Engine().GetCurrentPlayer();
    REQUIRE(current.has_value());
    const match::ecs::TurnState* turn =
        f.Engine().Store().Get<match::ecs::TurnState>(*current);
    REQUIRE(turn != nullptr);
    CHECK(turn->turn_deadline_ms > 0);

    // INFO: C2 - the snapshot is the reconnect-safe deadline source.
    f.bus.Clear();
    f.store.lobby.session->BroadcastSnapshot(f.bus);
    int64_t deadline = 0;
    for (const SentFrame& frame : f.bus.sent) {
        const json packet = json::parse(frame.payload);
        if (packet.value("action", std::string()) != "match_state_updated") {
            continue;
        }
        deadline = packet["match_state"].value("turn_deadline_ms", int64_t{0});
        break;
    }
    CHECK(deadline > 0);
}
}

TEST_SUITE("MatchController::JumpInBots") {
// INFO: the mod's gate lasts 800 ms; a bot thinking for the default
//       500-3500 ms spread could never jump in, so a held window pulls the
//       reaction delay to 150..599 ms.
TEST_CASE("bot responders react inside the hold") {
    constexpr int kReactionMinMs = 150;
    constexpr int kReactionMaxMs = 599;
    MatchFixture f;
    LobbySettings settings;
    settings.active_mods = {"jump_in"};
    f.SetupMatch(all_bots(3), settings);
    f.OpenBarrierNow();

    int windows_seen = 0;
    for (int fires = 0; fires < 200 && windows_seen < 10; ++fires) {
        if (f.Engine().IsMatchOver() || !f.timers.Has("turn_1")) break;
        f.clock_skew_ms += f.timers.last_timeout_ms["turn_1"];
        f.timers.Fire("turn_1");
        if (f.Engine().WindowHoldMs() == 0) continue;
        ++windows_seen;
        CHECK(f.timers.last_timeout_ms["turn_1"] >= kReactionMinMs);
        CHECK(f.timers.last_timeout_ms["turn_1"] <= kReactionMaxMs);
    }
    CHECK(windows_seen > 0);
}

TEST_CASE("a bot-only window closes on its own tick when the line ends") {
    MatchFixture f;
    LobbySettings settings;
    settings.active_mods = {"jump_in", "draw_stacking"};
    f.SetupMatch(all_bots(3), settings);
    f.OpenBarrierNow();

    bool opened = false;
    for (int fires = 0; fires < 500 && !opened; ++fires) {
        if (f.Engine().IsMatchOver() || !f.timers.Has("turn_1")) break;
        f.clock_skew_ms += f.timers.last_timeout_ms["turn_1"];
        f.timers.Fire("turn_1");
        opened = f.Engine().WindowOpen();
    }
    REQUIRE(opened);

    // INFO: no bot wake is needed: the window has its own armed tick.
    REQUIRE(f.timers.Has("window_1"));
    const int64_t duration = f.Engine().ExportWindow()["duration_ms"];
    f.clock_skew_ms += duration;
    f.timers.Fire("window_1");
    CHECK_FALSE(f.Engine().WindowOpen());
}

TEST_CASE("all-bot match with jump_in and draw_stacking completes") {
    MatchFixture f;
    LobbySettings settings;
    settings.active_mods = {"jump_in", "draw_stacking"};
    f.SetupMatch(all_bots(4), settings);
    f.OpenBarrierNow();

    constexpr int kMaxFires = 20000;
    const int fired = f.DrainTurnTimer(kMaxFires);
    CHECK(f.Engine().IsMatchOver());
    CHECK(fired < kMaxFires);
}
}

TEST_SUITE("MatchController::WindowTick") {
TEST_CASE("ScheduleWindowTick arms a timeout while a window is open") {
    MatchFixture f;
    LobbySettings settings;
    settings.active_mods = {"draw_stacking"};
    f.SetupMatch({{"Alice", false}, {"Bob", false}, {"Carol", false}}, settings);
    f.OpenBarrierNow();

    match::engine::MatchInstance& engine = f.Engine();
    const std::string current = engine.GetCurrentPlayerUsername();
    REQUIRE_FALSE(current.empty());

    engine.Store().Get<match::ecs::ActiveTypeReq>(engine.Registries().match)->type = "red";
    const std::vector<match::ecs::Entity> red2 =
        CardsByKind(engine, "uni:red_draw2");
    REQUIRE(red2.size() >= 2);
    ForceHand(engine, *engine.FindPlayer(current), {red2[0], red2[1]});

    PerSocketData sd;
    sd.username = current;
    sd.lobby_id = f.store.lobby.id;
    WsContext ctx{f.store.lobby.FindMember(current)->socket, &sd, uWS::OpCode::TEXT};
    REQUIRE(f.router.Dispatch(ctx, json{
        {"action", ws::ClientAction::kMatchPlayCard},
        {"card_id", BitsOf(engine, red2[0])}}));
    REQUIRE(engine.WindowOpen());

    // INFO: C1 - the open window must have its own armed timeout, clamped to
    //       [100, turn_time_limit_ms].
    CHECK(f.timers.Has("window_1"));
    REQUIRE(f.timers.last_timeout_ms.count("window_1") == 1);
    CHECK(f.timers.last_timeout_ms["window_1"] >= 100);
    CHECK(f.timers.last_timeout_ms["window_1"] <= settings.turn_time_limit_ms);
}

TEST_CASE("ScheduleWindowTick cancels its timeout once the window closes") {
    MatchFixture f;
    LobbySettings settings;
    settings.active_mods = {"jump_in"};
    f.SetupMatch({{"Alice", false}, {"Bob", false}, {"Carol", false}}, settings);
    f.OpenBarrierNow();

    match::engine::MatchInstance& engine = f.Engine();
    const std::string current = engine.GetCurrentPlayerUsername();
    REQUIRE_FALSE(current.empty());

    engine.Store().Get<match::ecs::ActiveTypeReq>(engine.Registries().match)->type = "red";
    const std::vector<match::ecs::Entity> red2 =
        CardsByKind(engine, "uni:red_draw2");
    REQUIRE(red2.size() >= 2);
    ForceHand(engine, *engine.FindPlayer(current), {red2[0], red2[1]});

    std::map<std::string, PerSocketData> data;
    auto context_for = [&](const std::string& username) {
        PerSocketData& sd = data[username];
        sd.username = username;
        sd.lobby_id = f.store.lobby.id;
        return WsContext{f.store.lobby.FindMember(username)->socket, &sd,
                         uWS::OpCode::TEXT};
    };

    REQUIRE(f.router.Dispatch(context_for(current), json{
        {"action", ws::ClientAction::kMatchPlayCard},
        {"card_id", BitsOf(engine, red2[0])}}));
    REQUIRE(engine.WindowOpen());
    REQUIRE(f.timers.Has("window_1"));

    std::vector<std::string> responders;
    const json open_window = engine.ExportWindow();
    for (const json& name : open_window.at("responders")) {
        const std::string candidate = name.get<std::string>();
        if (candidate != current) responders.push_back(candidate);
    }
    REQUIRE(responders.size() == 2);

    // INFO: a jump_in-only window cannot be passed, so it closes only when
    //       its clock runs out.
    constexpr int64_t kJumpInHoldMs = 800;
    f.clock_skew_ms += kJumpInHoldMs;
    f.timers.Fire("window_1");

    CHECK_FALSE(engine.WindowOpen());
    CHECK_FALSE(f.timers.Has("window_1"));
}

TEST_CASE("ScheduleWindowTick re-arms the turn driver when the window times out") {
    MatchFixture f;
    LobbySettings settings;
    settings.active_mods = {"draw_stacking"};
    f.SetupMatch({{"Alice", false}, {"Bob", false}, {"Carol", false}}, settings);
    f.OpenBarrierNow();

    match::engine::MatchInstance& engine = f.Engine();
    const std::string current = engine.GetCurrentPlayerUsername();
    REQUIRE_FALSE(current.empty());

    engine.Store().Get<match::ecs::ActiveTypeReq>(engine.Registries().match)->type = "red";
    const std::vector<match::ecs::Entity> red2 =
        CardsByKind(engine, "uni:red_draw2");
    REQUIRE(red2.size() >= 2);
    ForceHand(engine, *engine.FindPlayer(current), {red2[0], red2[1]});

    PerSocketData sd;
    sd.username = current;
    sd.lobby_id = f.store.lobby.id;
    WsContext ctx{f.store.lobby.FindMember(current)->socket, &sd, uWS::OpCode::TEXT};
    REQUIRE(f.router.Dispatch(ctx, json{
        {"action", ws::ClientAction::kMatchPlayCard},
        {"card_id", BitsOf(engine, red2[0])}}));
    REQUIRE(engine.WindowOpen());
    REQUIRE(f.timers.Has("window_1"));

    // INFO: expire the window on the engine clock, then fire its tick.
    engine.Store().Get<match::ecs::WindowState>(engine.Registries().match)
        ->deadline_ms = 1;
    f.timers.last_timeout_ms.clear();
    f.timers.Fire("window_1");

    REQUIRE_FALSE(engine.WindowOpen());
    // INFO: the timeout advanced the turn, so the turn driver must re-arm for
    //       the new actor instead of leaving the pre-window AFK timer live.
    CHECK(f.timers.last_timeout_ms.count("turn_1") == 1);
    CHECK(f.timers.last_timeout_ms["turn_1"] == settings.turn_time_limit_ms);
}
}

// ---------------------------------------------------------------------------
// Ready barrier: the turn driver and seat actions stay gated
// until every seated human reports `match_client_ready`, the `ready_` timeout
// fires, or the last pending seat disconnects.
// ---------------------------------------------------------------------------
TEST_SUITE("MatchController::ReadyBarrier") {
static std::vector<std::pair<std::string, bool>> two_humans() {
    return {{"Alice", false}, {"Bob", false}};
}

TEST_CASE("ready barrier: turn timer is not armed before every human is ready") {
    MatchFixture f;
    f.SetupMatch(two_humans(), LobbySettings{});

    CHECK(f.timers.Has("ready_1"));
    CHECK_FALSE(f.timers.Has("turn_1"));
    CHECK(f.Engine().CurrentTurnDeadlineMs() == 0);
}

TEST_CASE("ready barrier: last match_client_ready opens the barrier") {
    MatchFixture f;
    f.SetupMatch(two_humans(), LobbySettings{});

    f.router.Dispatch(f.ContextFor("Alice"),
                      json{{"action", ws::ClientAction::kMatchClientReady}});
    f.router.Dispatch(f.ContextFor("Bob"),
                      json{{"action", ws::ClientAction::kMatchClientReady}});

    CHECK(f.CountMatchEvents("match_begin", MatchFixture::SeatSocket(0)) == 1);
    CHECK(f.CountMatchEvents("match_begin", MatchFixture::SeatSocket(1)) == 1);
    CHECK_FALSE(f.timers.Has("ready_1"));
    CHECK(f.timers.Has("turn_1"));
    CHECK(f.Engine().CurrentTurnDeadlineMs() > 0);
}

TEST_CASE("snapshot request: a seat gets a snapshot and a flood is limited") {
    MatchFixture f;
    f.SetupMatch(two_humans(), LobbySettings{});
    f.OpenBarrierNow();
    f.store.lobby.session->SetSnapshotRequestIntervalMs(60'000);
    AppWebSocket* alice_socket = MatchFixture::SeatSocket(0);
    auto count_snapshots_for_alice = [&]() {
        std::size_t count = 0;
        for (const SentFrame& frame : f.bus.sent) {
            if (frame.to != alice_socket) continue;
            const json packet = json::parse(frame.payload);
            if (packet.value("action", std::string()) == "match_state_updated") {
                ++count;
            }
        }
        return count;
    };
    const std::size_t snapshots_before = count_snapshots_for_alice();

    for (int attempt = 0; attempt < 10; ++attempt) {
        f.router.Dispatch(
            f.ContextFor("Alice"),
            json{{"action", ws::ClientAction::kMatchSnapshotRequest}});
    }

    CHECK(count_snapshots_for_alice() == snapshots_before + 1);
}

TEST_CASE("ready barrier: timeout opens the barrier with a pending human") {
    MatchFixture f;
    f.SetupMatch(two_humans(), LobbySettings{});

    f.router.Dispatch(f.ContextFor("Alice"),
                      json{{"action", ws::ClientAction::kMatchClientReady}});
    REQUIRE(f.timers.Has("ready_1"));
    f.timers.Fire("ready_1");

    CHECK(f.CountMatchEvents("match_begin", MatchFixture::SeatSocket(0)) == 1);
    CHECK(f.timers.Has("turn_1"));
}

TEST_CASE("ready barrier: actions are rejected while the barrier is closed") {
    MatchFixture f;
    f.SetupMatch(two_humans(), LobbySettings{});

    const std::string current = f.Engine().GetCurrentPlayerUsername();
    REQUIRE_FALSE(current.empty());
    const match::ecs::Entity seat = *f.Engine().FindPlayer(current);
    const match::ecs::Hand* hand = f.Engine().Store().Get<match::ecs::Hand>(seat);
    REQUIRE(hand != nullptr);
    const std::size_t before = hand->cards.size();

    REQUIRE(f.router.Dispatch(f.ContextFor(current),
                              json{{"action", ws::ClientAction::kMatchDrawCard}}));

    hand = f.Engine().Store().Get<match::ecs::Hand>(seat);
    REQUIRE(hand != nullptr);
    CHECK(hand->cards.size() == before);
    CHECK(f.CountMatchEvents("cards_drawn") == 0);
}

TEST_CASE("ready barrier: play_card is rejected while the barrier is closed") {
    MatchFixture f;
    f.SetupMatch(two_humans(), LobbySettings{});

    match::engine::MatchInstance& engine = f.Engine();
    const std::string current = engine.GetCurrentPlayerUsername();
    REQUIRE_FALSE(current.empty());
    const match::ecs::Entity seat = *engine.FindPlayer(current);

    // INFO: park a real playable card in the actor's hand so a rejected play
    //       would visibly change hand size or the event log if it slipped past
    //       the barrier gate.
    const std::vector<match::ecs::Entity> reds =
        CardsByKind(engine, "uni:red_5");
    REQUIRE_FALSE(reds.empty());
    ForceHand(engine, seat, {reds.front()});

    const match::ecs::Hand* hand = engine.Store().Get<match::ecs::Hand>(seat);
    REQUIRE(hand != nullptr);
    const std::size_t hand_before = hand->cards.size();
    const std::size_t events_before = engine.Events().size();

    REQUIRE(f.router.Dispatch(
        f.ContextFor(current),
        json{{"action", ws::ClientAction::kMatchPlayCard},
             {"card_id", BitsOf(engine, reds.front())}}));

    hand = engine.Store().Get<match::ecs::Hand>(seat);
    REQUIRE(hand != nullptr);
    CHECK(hand->cards.size() == hand_before);
    CHECK(engine.Events().size() == events_before);
    CHECK(f.CountMatchEvents("card_played") == 0);
    CHECK(f.CountErrorFrames("cannot_draw", f.ContextFor(current).socket) == 1);
}

TEST_CASE("ready barrier: submit_input and prompt_response are rejected while closed") {
    MatchFixture f;
    f.SetupMatch(two_humans(), LobbySettings{});

    match::engine::MatchInstance& engine = f.Engine();
    const std::string current = engine.GetCurrentPlayerUsername();
    REQUIRE_FALSE(current.empty());
    const std::size_t events_before = engine.Events().size();

    const json input = json{{"action", ws::ClientAction::kMatchSubmitInput},
                            {"prompt_id", "choose_color"},
                            {"value", "red"}};
    const json prompt = json{{"action", ws::ClientAction::kMatchPromptResponse},
                             {"prompt_id", "choose_color"},
                             {"value", "red"}};
    REQUIRE(f.router.Dispatch(f.ContextFor(current), input));
    REQUIRE(f.router.Dispatch(f.ContextFor(current), prompt));

    CHECK(engine.Events().size() == events_before);
    CHECK(f.CountErrorFrames("cannot_draw", f.ContextFor(current).socket) == 2);
}

TEST_CASE("ready barrier: window_response is rejected while the barrier is closed") {
    MatchFixture f;
    f.SetupMatch(two_humans(), LobbySettings{});

    match::engine::MatchInstance& engine = f.Engine();
    const std::string current = engine.GetCurrentPlayerUsername();
    REQUIRE_FALSE(current.empty());
    REQUIRE_FALSE(engine.WindowOpen());
    const std::size_t events_before = engine.Events().size();

    REQUIRE(f.router.Dispatch(
        f.ContextFor(current),
        json{{"action", ws::ClientAction::kMatchWindowResponse}, {"pass", true}}));

    CHECK_FALSE(engine.WindowOpen());
    CHECK(engine.Events().size() == events_before);
    CHECK(f.CountMatchEvents("window_responded") == 0);
    CHECK(f.CountErrorFrames("cannot_draw", f.ContextFor(current).socket) == 1);
}

TEST_CASE("ready barrier: disconnect of last pending seat opens the barrier") {
    MatchFixture f;
    f.SetupMatch(two_humans(), LobbySettings{});

    f.router.Dispatch(f.ContextFor("Alice"),
                      json{{"action", ws::ClientAction::kMatchClientReady}});
    REQUIRE(f.CountMatchEvents("match_begin") == 0);

    // INFO: mimic LobbyController::OnClose's non-spectator branch: unbind the
    //       socket, mark the seat ready, then fire the disconnect hooks.
    f.store.lobby.session->BindSocket("Bob", nullptr);
    REQUIRE(f.store.lobby.session->MarkSeatReady("Bob", f.bus));
    f.store.FireMatchSeatDisconnected();

    CHECK(f.CountMatchEvents("match_begin", MatchFixture::SeatSocket(0)) == 1);
    CHECK_FALSE(f.timers.Has("ready_1"));
    CHECK(f.timers.Has("turn_1"));
}

TEST_CASE("ready barrier: match_client_ready after open is ignored") {
    MatchFixture f;
    f.SetupMatch(two_humans(), LobbySettings{});

    f.router.Dispatch(f.ContextFor("Alice"),
                      json{{"action", ws::ClientAction::kMatchClientReady}});
    f.router.Dispatch(f.ContextFor("Bob"),
                      json{{"action", ws::ClientAction::kMatchClientReady}});
    REQUIRE(f.CountMatchEvents("match_begin") == 2);
    const int turn_schedules = f.timers.schedule_counts["turn_1"];

    f.router.Dispatch(f.ContextFor("Alice"),
                      json{{"action", ws::ClientAction::kMatchClientReady}});

    CHECK(f.CountMatchEvents("match_begin") == 2);
    CHECK(f.timers.schedule_counts["turn_1"] == turn_schedules);
}
}  // TEST_SUITE("MatchController::ReadyBarrier")

TEST_SUITE("MatchController::KeepDrawn") {
TEST_CASE("keep drawn: the owner's hold resolves and advances the turn") {
    MatchFixture f;
    f.SetupMatch({{"Alice", false}, {"Bob", false}}, LobbySettings{});
    f.OpenBarrierNow();

    match::engine::MatchInstance& engine = f.Engine();
    REQUIRE(engine.GetCurrentPlayerUsername() == "Alice");
    const std::optional<match::ecs::Entity> drawn = ArmPlayableDraw(engine);
    REQUIRE(drawn.has_value());
    REQUIRE(engine.DrawCard("Alice"));
    REQUIRE(engine.PendingPlayDrawnState().has_value());

    REQUIRE(f.router.Dispatch(f.ContextFor("Alice"),
                              json{{"action", ws::ClientAction::kMatchKeepDrawn}}));

    CHECK_FALSE(engine.PendingPlayDrawnState().has_value());
    CHECK(engine.GetCurrentPlayerUsername() == "Bob");
    CHECK(f.CountMatchEvents("turn_advance") >= 1);
    CHECK(f.timers.Has("turn_1"));
}

TEST_CASE("AFK timeout on a held draw keeps it instead of playing it") {
    MatchFixture f;
    f.SetupMatch(human_vs_bot(), settings_with_mode(
        BotTakeoverMode::kWaitUntilTurnEnd));
    f.OpenBarrierNow();

    match::engine::MatchInstance& engine = f.Engine();
    REQUIRE(engine.GetCurrentPlayerUsername() == "Alice");

    // INFO: park a playable held draw on the idle human, then let the turn
    //       clock expire through the controller's AFK takeover timer.
    const std::optional<match::ecs::Entity> drawn = ArmPlayableDraw(engine);
    REQUIRE(drawn.has_value());
    REQUIRE(engine.DrawCard("Alice"));
    REQUIRE(engine.PendingPlayDrawnState().has_value());
    const match::ecs::Entity alice = *engine.FindPlayer("Alice");
    const match::ecs::Hand* hand = engine.Store().Get<match::ecs::Hand>(alice);
    REQUIRE(hand != nullptr);
    const std::size_t hand_before = hand->cards.size();

    REQUIRE(f.timers.Has("turn_1"));
    f.timers.Fire("turn_1");

    // INFO: the timeout is the engine's auto-keep, so the card stays in the
    //       hand and the turn passes on; the AFK bot must not play it.
    CHECK_FALSE(engine.PendingPlayDrawnState().has_value());
    hand = engine.Store().Get<match::ecs::Hand>(alice);
    REQUIRE(hand != nullptr);
    CHECK(hand->cards.size() == hand_before);
    CHECK(std::find(hand->cards.begin(), hand->cards.end(), *drawn)
          != hand->cards.end());
    const match::ecs::InZone* zone =
        engine.Store().Get<match::ecs::InZone>(*drawn);
    REQUIRE(zone != nullptr);
    CHECK(zone->zone.kind == match::ecs::ZoneKind::kHand);
    CHECK(engine.GetCurrentPlayerUsername() == "BotBob");
    CHECK(f.CountMatchEvents("turn_advance") >= 1);
}
}  // TEST_SUITE("MatchController::KeepDrawn")

// ---------------------------------------------------------------------------
// Director seat ops (task F4): rename, skin, flip.
// ---------------------------------------------------------------------------

namespace {

// INFO: the latest snapshot row broadcast for `username`, or null json when
//       no snapshot carried that seat (copies: frames outlive the call).
json SnapshotRowFor(const FakeBroadcaster& bus, const std::string& username) {
    json found = json(nullptr);
    for (const SentFrame& frame : bus.sent) {
        json packet;
        try {
            packet = json::parse(frame.payload);
        } catch (const json::exception&) {
            continue;
        }
        if (packet.value("action", std::string()) != "match_state_updated") {
            continue;
        }
        if (!packet.contains("match_state")
            || !packet["match_state"].contains("players")) {
            continue;
        }
        for (const json& row : packet["match_state"]["players"]) {
            if (row.value("username", std::string()) == username) found = row;
        }
    }
    return found;
}

LobbySettings CreativeSettings() {
    LobbySettings settings =
        settings_with_mode(BotTakeoverMode::kWaitUntilTurnEnd);
    settings.creative = true;
    settings.ranked = false;
    return settings;
}

void DispatchDirector(MatchFixture& f, const std::string& from,
                      const std::string& op, const json& args,
                      const std::string& request_id = "req-seat-op") {
    f.router.Dispatch(f.ContextFor(from), json{
        {"action", ws::ClientAction::kDirectorCommand},
        {"op", op},
        {"args", args},
        {"request_id", request_id}});
}

json LastError(const FakeBroadcaster& bus) {
    REQUIRE_FALSE(bus.sent.empty());
    return json::parse(bus.sent.back().payload);
}

}  // namespace

TEST_SUITE("MatchController::DirectorSeats") {
TEST_CASE("director: seat ops are whitelisted") {
    const match::ops::OpRuntime runtime = match::ops::MakeDefaultRuntime();
    CHECK(runtime.IsDirectorOp("rename"));
    CHECK(runtime.IsDirectorOp("skin"));
    CHECK(runtime.IsDirectorOp("flip"));
    CHECK(runtime.IsDirectorOp("xray"));
}

TEST_CASE("director: xray false turns the host projection off") {
    MatchFixture f;
    f.SetupMatch(human_vs_bot(), CreativeSettings());
    f.OpenBarrierNow();

    auto* session = f.store.lobby.session.get();
    REQUIRE(session != nullptr);

    // INFO: FakeBroadcaster stores but never dereferences the socket key, so
    //       attribute frames by seat socket identity.
    auto host_sees_bot_hand = [&]() {
        f.bus.Clear();
        session->BroadcastSnapshot(f.bus);
        const std::uintptr_t alice =
            reinterpret_cast<std::uintptr_t>(f.store.lobby.members[0].socket);
        bool seen = false;
        for (const SentFrame& frame : f.bus.sent) {
            if (reinterpret_cast<std::uintptr_t>(frame.to) != alice) continue;
            const json packet = json::parse(frame.payload);
            if (!packet.contains("match_state")) continue;
            for (const json& player : packet["match_state"]["players"]) {
                if (player.value("username", std::string()) == "BotBob"
                    && player.contains("hand")) {
                    seen = true;
                }
            }
        }
        return seen;
    };

    // INFO: match start grants the host the director projection.
    session->SetDirector("Alice", true);
    CHECK(host_sees_bot_hand());

    DispatchDirector(f, "Alice", "xray", json{{"enabled", false}}, "req-xray-off");
    CHECK(f.CountErrorFrames("invalid_payload") == 0);
    CHECK_FALSE(session->IsDirector("Alice"));
    CHECK_FALSE(host_sees_bot_hand());

    DispatchDirector(f, "Alice", "xray", json{{"enabled", true}}, "req-xray-on");
    CHECK(session->IsDirector("Alice"));
    CHECK(host_sees_bot_hand());
}

TEST_CASE("director: xray needs a boolean enabled") {
    MatchFixture f;
    f.SetupMatch(human_vs_bot(), CreativeSettings());
    f.OpenBarrierNow();
    f.bus.Clear();

    DispatchDirector(f, "Alice", "xray", json{{"enabled", "yes"}}, "req-xray-bad");
    CHECK(f.CountErrorFrames("invalid_payload") == 1);
    CHECK_FALSE(f.store.lobby.session->IsDirector("Alice"));
}

TEST_CASE("director: rename swaps the seat and syncs the roster") {
    MatchFixture f;
    f.SetupMatch(human_vs_bot(), CreativeSettings());
    f.OpenBarrierNow();
    f.bus.Clear();

    DispatchDirector(f, "Alice", "rename",
                     json{{"seat", "BotBob"}, {"to", "BotZed"}}, "req-rename");
    CHECK(f.CountErrorFrames("invalid_payload") == 0);
    CHECK(f.CountErrorFrames("not_host") == 0);

    // INFO: engine seat moved, bot flag preserved.
    CHECK_FALSE(f.Engine().FindPlayer("BotBob").has_value());
    const std::optional<match::ecs::Entity> zed =
        f.Engine().FindPlayer("BotZed");
    REQUIRE(zed.has_value());
    const match::ecs::PlayerInfo* info =
        f.Engine().Store().Get<match::ecs::PlayerInfo>(*zed);
    REQUIRE(info != nullptr);
    CHECK(info->is_bot);

    // INFO: lobby roster synced (username key + bot flag).
    CHECK(f.store.lobby.FindMember("BotBob") == nullptr);
    const LobbyMember* member = f.store.lobby.FindMember("BotZed");
    REQUIRE(member != nullptr);
    CHECK(member->is_bot);

    // INFO: the re-broadcast carries the new seat.
    CHECK_FALSE(SnapshotRowFor(f.bus, "BotZed").is_null());
    CHECK(SnapshotRowFor(f.bus, "BotBob").is_null());
}

TEST_CASE("director: rename rejects empty/duplicate/overlong/unknown seats") {
    MatchFixture f;
    f.SetupMatch(human_vs_bot(), CreativeSettings());
    f.OpenBarrierNow();

    auto denies = [&](const json& args) {
        f.bus.Clear();
        DispatchDirector(f, "Alice", "rename", args);
        const json err = LastError(f.bus);
        CHECK_EQ(err.value("action", std::string()), "error");
        CHECK_EQ(err.value("code", std::string()), "invalid_payload");
    };
    denies(json{{"seat", "BotBob"}, {"to", ""}});
    denies(json{{"seat", "BotBob"}, {"to", "Alice"}});
    denies(json{{"seat", "BotBob"}, {"to", std::string(33, 'x')}});
    denies(json{{"seat", "Ghost"}, {"to", "BotZed"}});
    denies(json{{"seat", ""}, {"to", "BotZed"}});

    // INFO: every denial leaves the seats untouched.
    CHECK(f.Engine().FindPlayer("BotBob").has_value());
    CHECK(f.Engine().FindPlayer("Alice").has_value());
    CHECK(f.store.lobby.FindMember("BotBob") != nullptr);
}

TEST_CASE("director: rename and skin are dev-only") {
    MatchFixture f;
    f.SetupMatch(human_vs_bot(), CreativeSettings());
    f.OpenBarrierNow();

    // INFO: production env flips IsDevContentAllowed off for these two ops.
    const char* old_env = std::getenv("UNI_ENV");
    const bool had_env = old_env != nullptr;
    const std::string saved = had_env ? old_env : std::string();
    ::setenv("UNI_ENV", "production", 1);
    DispatchDirector(f, "Alice", "rename",
                     json{{"seat", "BotBob"}, {"to", "BotZed"}}, "req-rename");
    const json rename_err = LastError(f.bus);
    f.bus.Clear();
    DispatchDirector(f, "Alice", "skin",
                     json{{"seat", "BotBob"}, {"skin", "player"}}, "req-skin");
    const json skin_err = LastError(f.bus);
    // INFO: restore before asserting so a red test cannot poison later cases.
    if (had_env) {
        ::setenv("UNI_ENV", saved.c_str(), 1);
    } else {
        ::unsetenv("UNI_ENV");
    }

    for (const json* err : {&rename_err, &skin_err}) {
        CHECK_EQ(err->value("action", std::string()), "error");
        CHECK_EQ(err->value("code", std::string()), "invalid_payload");
        CHECK(err->value("detail", std::string()).find("dev-only")
              != std::string::npos);
    }
    CHECK(f.Engine().FindPlayer("BotBob").has_value());
    CHECK(f.Engine().FindPlayer("Alice").has_value());
}

TEST_CASE("director: skin overrides the strip without flipping is_bot") {
    MatchFixture f;
    f.SetupMatch(human_vs_bot(), CreativeSettings());
    f.OpenBarrierNow();
    f.bus.Clear();

    DispatchDirector(f, "Alice", "skin",
                     json{{"seat", "BotBob"}, {"skin", "player"}}, "req-skin");
    CHECK(f.CountErrorFrames("invalid_payload") == 0);

    // INFO: the snapshot row carries the override while the flags stay bot.
    const json row = SnapshotRowFor(f.bus, "BotBob");
    REQUIRE_FALSE(row.is_null());
    CHECK(row.value("skin", std::string()) == "player");
    CHECK(row.value("is_bot", false) == true);
    const std::optional<match::ecs::Entity> seat =
        f.Engine().FindPlayer("BotBob");
    REQUIRE(seat.has_value());
    const match::ecs::PlayerInfo* info =
        f.Engine().Store().Get<match::ecs::PlayerInfo>(*seat);
    REQUIRE(info != nullptr);
    CHECK(info->is_bot);
}

TEST_CASE("director: skin rejects bad values and unknown seats") {
    MatchFixture f;
    f.SetupMatch(human_vs_bot(), CreativeSettings());
    f.OpenBarrierNow();

    auto denies = [&](const json& args) {
        f.bus.Clear();
        DispatchDirector(f, "Alice", "skin", args);
        const json err = LastError(f.bus);
        CHECK_EQ(err.value("action", std::string()), "error");
        CHECK_EQ(err.value("code", std::string()), "invalid_payload");
    };
    denies(json{{"seat", "BotBob"}, {"skin", "alien"}});
    denies(json{{"seat", "BotBob"}, {"skin", ""}});
    denies(json{{"seat", "Ghost"}, {"skin", "bot"}});
    // INFO: a rejected skin never lands in the snapshot.
    f.bus.Clear();
    f.store.lobby.session->BroadcastSnapshot(f.bus);
    CHECK(SnapshotRowFor(f.bus, "BotBob").value("skin", std::string()).empty());
}

TEST_CASE("director: flip moves a seat between bot and human in prod") {
    MatchFixture f;
    f.SetupMatch(human_vs_bot(), CreativeSettings());
    f.OpenBarrierNow();

    // INFO: no UNI_ENV override here: flip works outside dev too.
    f.bus.Clear();
    DispatchDirector(f, "Alice", "flip",
                     json{{"seat", "BotBob"}, {"to", "human"}}, "req-flip");
    CHECK(f.CountErrorFrames("invalid_payload") == 0);
    const std::optional<match::ecs::Entity> seat =
        f.Engine().FindPlayer("BotBob");
    REQUIRE(seat.has_value());
    const match::ecs::PlayerInfo* human_info =
        f.Engine().Store().Get<match::ecs::PlayerInfo>(*seat);
    REQUIRE(human_info != nullptr);
    CHECK_FALSE(human_info->is_bot);
    CHECK(human_info->connected);
    const LobbyMember* member = f.store.lobby.FindMember("BotBob");
    REQUIRE(member != nullptr);
    CHECK_FALSE(member->is_bot);

    // INFO: back to bot re-flags the same seat (name preserved).
    f.bus.Clear();
    DispatchDirector(f, "Alice", "flip",
                     json{{"seat", "BotBob"}, {"to", "bot"}}, "req-flip-back");
    CHECK(f.CountErrorFrames("invalid_payload") == 0);
    REQUIRE(f.Engine().FindPlayer("BotBob").has_value());
    const match::ecs::PlayerInfo* bot_info =
        f.Engine().Store().Get<match::ecs::PlayerInfo>(*seat);
    REQUIRE(bot_info != nullptr);
    CHECK(bot_info->is_bot);
    member = f.store.lobby.FindMember("BotBob");
    REQUIRE(member != nullptr);
    CHECK(member->is_bot);

    // INFO: the "player" alias flips human-side as well.
    f.bus.Clear();
    DispatchDirector(f, "Alice", "flip",
                     json{{"seat", "BotBob"}, {"to", "player"}},
                     "req-flip-alias");
    CHECK(f.CountErrorFrames("invalid_payload") == 0);
    CHECK_FALSE(f.store.lobby.FindMember("BotBob")->is_bot);

    // INFO: bad targets and unknown seats are denied, state untouched.
    auto denies = [&](const json& args) {
        f.bus.Clear();
        DispatchDirector(f, "Alice", "flip", args);
        const json err = LastError(f.bus);
        CHECK_EQ(err.value("action", std::string()), "error");
        CHECK_EQ(err.value("code", std::string()), "invalid_payload");
    };
    denies(json{{"seat", "BotBob"}, {"to", "alien"}});
    denies(json{{"seat", "BotBob"}, {"to", ""}});
    denies(json{{"seat", "Ghost"}, {"to", "bot"}});
    CHECK(f.Engine().FindPlayer("BotBob").has_value());
}

TEST_CASE("director: script queues are cleared when the match ends") {
    MatchFixture f;
    f.SetupMatch(all_bots(2), CreativeSettings());
    f.OpenBarrierNow();

    DispatchDirector(f, "Bot0", "script",
                     json{{"seat", "Bot0"},
                          {"intents", json::array({json{{"type", "draw"}}})}},
                     "req-script");
    REQUIRE_FALSE(f.match_ctrl.ScriptQueuesForTests().empty());

    // INFO: an aborted match is over; the queue must not survive it.
    f.store.FireMatchAborted("Bot0");
    CHECK(f.match_ctrl.ScriptQueuesForTests().empty());
}

TEST_CASE("director: a new match starts with an empty script queue") {
    MatchFixture f;
    f.SetupMatch(all_bots(2), CreativeSettings());

    DispatchDirector(f, "Bot0", "script",
                     json{{"seat", "Bot0"},
                          {"intents", json::array({json{{"type", "draw"}}})}},
                     "req-script");
    REQUIRE_FALSE(f.match_ctrl.ScriptQueuesForTests().empty());

    // INFO: the rematch fires OnGameStarted, which drops the stale queue.
    f.SetupMatch(all_bots(2), CreativeSettings());
    CHECK(f.match_ctrl.ScriptQueuesForTests().empty());
}

TEST_CASE("director: a seat rename clears the script queue") {
    MatchFixture f;
    f.SetupMatch(human_vs_bot(), CreativeSettings());
    f.OpenBarrierNow();

    DispatchDirector(f, "Alice", "script",
                     json{{"seat", "BotBob"},
                          {"intents", json::array({json{{"type", "draw"}}})}},
                     "req-script");
    REQUIRE(f.match_ctrl.ScriptQueuesForTests().count("BotBob") == 1);

    DispatchDirector(f, "Alice", "rename",
                     json{{"seat", "BotBob"}, {"to", "BotZed"}}, "req-rename");
    CHECK(f.match_ctrl.ScriptQueuesForTests().empty());
}
}  // TEST_SUITE("MatchController::DirectorSeats")

namespace {

std::vector<ecs::Entity> HandOfSeat(MatchFixture& f,
                                    const std::string& username) {
    const std::optional<ecs::Entity> player = f.Engine().FindPlayer(username);
    REQUIRE(player.has_value());
    return match::ops::HandOf(f.Engine().Store(), *player);
}

}  // namespace

TEST_SUITE("MatchController::DirectorCards") {
TEST_CASE("director: card-control ops are whitelisted") {
    const match::ops::OpRuntime runtime = match::ops::MakeDefaultRuntime();
    CHECK(runtime.IsDirectorOp("materialize_card"));
    CHECK(runtime.IsDirectorOp("move_card"));
    CHECK(runtime.IsDirectorOp("transfer_card"));
    CHECK(runtime.IsDirectorOp("remove_card"));
    CHECK(runtime.IsDirectorOp("replace_card"));
    CHECK(runtime.IsDirectorOp("swap_hands"));
}

TEST_CASE("director: materialize_card gives a card to a seat") {
    MatchFixture f;
    f.SetupMatch(human_vs_bot(), CreativeSettings());
    f.OpenBarrierNow();
    ForceHand(f.Engine(), *f.Engine().FindPlayer("Alice"), {});

    DispatchDirector(f, "Alice", "materialize_card",
                     json{{"seat", "Alice"}, {"kind", "uni:blue_skip"}},
                     "req-materialize");

    const std::vector<ecs::Entity> hand = HandOfSeat(f, "Alice");
    REQUIRE_EQ(hand.size(), 1);
    const ecs::CardIdentity* identity =
        f.Engine().Store().Get<ecs::CardIdentity>(hand.front());
    REQUIRE(identity != nullptr);
    CHECK_EQ(identity->kind_id, "uni:blue_skip");
    CHECK(f.CountMatchEvents("card_created") > 0);
}

TEST_CASE("director: move_card relocates a card between seats") {
    MatchFixture f;
    f.SetupMatch(human_vs_bot(), CreativeSettings());
    f.OpenBarrierNow();
    const std::vector<ecs::Entity> reds = CardsByKind(f.Engine(), "uni:red_5");
    REQUIRE_FALSE(reds.empty());
    const ecs::Entity card = reds.front();
    ForceHand(f.Engine(), *f.Engine().FindPlayer("Alice"), {card});
    ForceHand(f.Engine(), *f.Engine().FindPlayer("BotBob"), {});

    DispatchDirector(f, "Alice", "move_card",
                     json{{"card", BitsOf(f.Engine(), card)},
                          {"seat", "BotBob"}},
                     "req-move");

    CHECK(HandOfSeat(f, "Alice").empty());
    const std::vector<ecs::Entity> bot_hand = HandOfSeat(f, "BotBob");
    REQUIRE_EQ(bot_hand.size(), 1);
    CHECK(bot_hand.front() == card);
}

TEST_CASE("director: transfer_card moves one copy to another seat") {
    MatchFixture f;
    f.SetupMatch(human_vs_bot(), CreativeSettings());
    f.OpenBarrierNow();
    const std::vector<ecs::Entity> reds = CardsByKind(f.Engine(), "uni:red_5");
    REQUIRE_FALSE(reds.empty());
    const ecs::Entity card = reds.front();
    ForceHand(f.Engine(), *f.Engine().FindPlayer("Alice"), {card});
    ForceHand(f.Engine(), *f.Engine().FindPlayer("BotBob"), {});

    DispatchDirector(f, "Alice", "transfer_card",
                     json{{"card", BitsOf(f.Engine(), card)},
                          {"seat", "BotBob"}},
                     "req-transfer");

    CHECK(HandOfSeat(f, "Alice").empty());
    const std::vector<ecs::Entity> bot_hand = HandOfSeat(f, "BotBob");
    REQUIRE_EQ(bot_hand.size(), 1);
    CHECK(bot_hand.front() == card);
    CHECK(f.CountMatchEvents("card_moved") > 0);
}

TEST_CASE("director: remove_card drops a card out of the hand") {
    MatchFixture f;
    f.SetupMatch(human_vs_bot(), CreativeSettings());
    f.OpenBarrierNow();
    const std::vector<ecs::Entity> reds = CardsByKind(f.Engine(), "uni:red_5");
    REQUIRE_FALSE(reds.empty());
    const ecs::Entity card = reds.front();
    ForceHand(f.Engine(), *f.Engine().FindPlayer("Alice"), {card});

    DispatchDirector(f, "Alice", "remove_card",
                     json{{"card", BitsOf(f.Engine(), card)}}, "req-remove");

    CHECK(HandOfSeat(f, "Alice").empty());
    const std::optional<ecs::ZoneRef> zone =
        match::ops::FindCardZone(f.Engine().Store(), card);
    REQUIRE(zone.has_value());
    CHECK(zone->kind == ecs::ZoneKind::kLimbo);
    CHECK(f.CountMatchEvents("card_removed") > 0);
}

TEST_CASE("director: replace_card changes the card kind") {
    MatchFixture f;
    f.SetupMatch(human_vs_bot(), CreativeSettings());
    f.OpenBarrierNow();
    const std::vector<ecs::Entity> reds = CardsByKind(f.Engine(), "uni:red_5");
    REQUIRE_FALSE(reds.empty());
    const ecs::Entity card = reds.front();
    ForceHand(f.Engine(), *f.Engine().FindPlayer("Alice"), {card});

    DispatchDirector(f, "Alice", "replace_card",
                     json{{"card", BitsOf(f.Engine(), card)},
                          {"kind", "uni:blue_skip"}},
                     "req-replace");

    const ecs::CardIdentity* identity =
        f.Engine().Store().Get<ecs::CardIdentity>(card);
    REQUIRE(identity != nullptr);
    CHECK_EQ(identity->kind_id, "uni:blue_skip");
    CHECK(f.CountMatchEvents("card_replaced") > 0);
}

TEST_CASE("director: swap_hands exchanges both hands") {
    MatchFixture f;
    f.SetupMatch(human_vs_bot(), CreativeSettings());
    f.OpenBarrierNow();
    const std::vector<ecs::Entity> reds = CardsByKind(f.Engine(), "uni:red_5");
    const std::vector<ecs::Entity> blues =
        CardsByKind(f.Engine(), "uni:blue_skip");
    REQUIRE_FALSE(reds.empty());
    REQUIRE_FALSE(blues.empty());
    const std::vector<ecs::Entity> alice_hand{reds.front()};
    const std::vector<ecs::Entity> bot_hand{blues.front()};
    ForceHand(f.Engine(), *f.Engine().FindPlayer("Alice"), alice_hand);
    ForceHand(f.Engine(), *f.Engine().FindPlayer("BotBob"), bot_hand);

    DispatchDirector(f, "Alice", "swap_hands",
                     json{{"a", "Alice"}, {"b", "BotBob"}}, "req-swap");

    CHECK(HandOfSeat(f, "Alice") == bot_hand);
    CHECK(HandOfSeat(f, "BotBob") == alice_hand);
    CHECK(f.CountMatchEvents("hands_swapped") > 0);
}

TEST_CASE("director: unknown seat, kind and card are rejected unchanged") {
    MatchFixture f;
    f.SetupMatch(human_vs_bot(), CreativeSettings());
    f.OpenBarrierNow();
    ForceHand(f.Engine(), *f.Engine().FindPlayer("Alice"), {});
    ForceHand(f.Engine(), *f.Engine().FindPlayer("BotBob"), {});

    DispatchDirector(f, "Alice", "materialize_card",
                     json{{"seat", "Ghost"}, {"kind", "uni:blue_skip"}},
                     "req-materialize-seat");
    CHECK_EQ(LastError(f.bus).value("code", std::string()), "invalid_payload");
    CHECK(HandOfSeat(f, "Alice").empty());

    DispatchDirector(f, "Alice", "materialize_card",
                     json{{"seat", "Alice"}, {"kind", "uni:no_such_kind"}},
                     "req-materialize-kind");
    CHECK_EQ(LastError(f.bus).value("code", std::string()), "invalid_payload");
    CHECK(HandOfSeat(f, "Alice").empty());

    DispatchDirector(f, "Alice", "remove_card",
                     json{{"card", 0xFFFFFFFFu}}, "req-remove-unknown");
    CHECK_EQ(LastError(f.bus).value("code", std::string()), "invalid_payload");
    CHECK(HandOfSeat(f, "Alice").empty());
}

TEST_CASE("director: card control is host, creative and unranked only") {
    MatchFixture non_host;
    non_host.SetupMatch(human_vs_bot(), CreativeSettings());
    non_host.OpenBarrierNow();
    DispatchDirector(non_host, "BotBob", "swap_hands",
                     json{{"a", "Alice"}, {"b", "BotBob"}}, "req-nonhost");
    CHECK_EQ(LastError(non_host.bus).value("code", std::string()), "not_host");

    MatchFixture ranked;
    LobbySettings ranked_settings = CreativeSettings();
    ranked_settings.ranked = true;
    ranked.SetupMatch(human_vs_bot(), ranked_settings);
    ranked.OpenBarrierNow();
    DispatchDirector(ranked, "Alice", "swap_hands",
                     json{{"a", "Alice"}, {"b", "BotBob"}}, "req-ranked");
    CHECK_EQ(LastError(ranked.bus).value("code", std::string()),
             "invalid_payload");

    MatchFixture casual;
    LobbySettings casual_settings = CreativeSettings();
    casual_settings.creative = false;
    casual.SetupMatch(human_vs_bot(), casual_settings);
    casual.OpenBarrierNow();
    DispatchDirector(casual, "Alice", "swap_hands",
                     json{{"a", "Alice"}, {"b", "BotBob"}}, "req-casual");
    CHECK_EQ(LastError(casual.bus).value("code", std::string()),
             "invalid_payload");
}
}  // TEST_SUITE("MatchController::DirectorCards")

