#include <doctest/doctest.h>

#include <common/env.hpp>
#include <match/ecs/components.hpp>
#include <match/engine/match_assembler.hpp>
#include <match/engine/match_instance.hpp>
#include <match/modload/mod_loader.hpp>
#include <match/ops/op_helpers.hpp>
#include <match/server/match_session.hpp>
#include <match/timers.hpp>

#include <nlohmann/json.hpp>

#include "support/fake_broadcaster.hpp"

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

/**
 * @file match_session_cause_test.cpp
 * @brief The cause window through the session drain.
 *
 * A play that opens a drawing window can leave its cause hundreds of events
 * behind: the response re-opens the window, and the debt payment draws inside
 * the resumed route. The session drain stamps those envelopes from one
 * persistent sink per seat, so the ring that resolves the `cause` is the one
 * the live client sees. The test reads the wire frames and asserts where the
 * cause survives and where it is omitted.
 */

namespace fs = std::filesystem;
namespace ecs = match::ecs;
namespace ops = match::ops;
using namespace match::engine;
using namespace match::modload;
using match::server::MatchSession;
using nlohmann::json;

namespace {

/** @brief Deterministic wall clock for the window/turn timers. */
struct FakeClock {
    int64_t now = 0;

    match::NowMs Fn() {
        return [this]() { return now; };
    }
};

match::WindowConfig FixedWindow(int64_t ms) {
    match::WindowConfig config;
    config.window_ms = ms;
    config.mode = match::WindowMode::kFixed;
    return config;
}

struct EnvOverride {
    std::string key;
    EnvOverride(std::string name, const std::string& value)
        : key(std::move(name)) {
        Env::SetEnv(key, value);
    }
    ~EnvOverride() { Env::SetEnv(key, std::string()); }
};

fs::path ProjectRoot() {
    fs::path path(__FILE__);
    while (!path.empty()) {
        std::error_code error;
        if (fs::is_directory(path / "contract" / "schemas", error)) {
            return path;
        }
        fs::path parent = path.parent_path();
        if (parent == path) break;
        path = parent;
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

AppWebSocket* Socket(int index) {
    return reinterpret_cast<AppWebSocket*>(
        static_cast<std::uintptr_t>(0x600 + index));
}

/** @brief Replace a player's hand with exactly `cards` (test setup). */
void ForceHand(MatchInstance& engine, ecs::Entity player,
               const std::vector<ecs::Entity>& cards) {
    ecs::Hand* hand = engine.Store().Get<ecs::Hand>(player);
    REQUIRE(hand != nullptr);
    const std::vector<ecs::Entity> existing = hand->cards;
    for (ecs::Entity card : existing) {
        ops::MoveCardToZone(engine.Store(), card,
                            ecs::ZoneRef{ecs::ZoneKind::kDrawPile,
                                         ecs::Entity{}});
    }
    for (ecs::Entity card : cards) {
        ops::MoveCardToZone(engine.Store(), card,
                            ecs::ZoneRef{ecs::ZoneKind::kHand, player});
    }
}

/** @brief First card whose face matches `color` + `label`, or nullopt. */
std::optional<ecs::Entity> FindCard(MatchInstance& engine,
                                    const std::string& color,
                                    const std::string& label) {
    for (ecs::Entity card : engine.Registries().cards) {
        const ecs::FaceSpec* face = engine.Store().Get<ecs::FaceSpec>(card);
        if (face != nullptr && face->color == color && face->label == label) {
            return card;
        }
    }
    return std::nullopt;
}

/** @brief One `emit_event` node, chained to the next. */
json EmitNode(int index, int count, const json& payload) {
    json node = {{"id", "n" + std::to_string(index)},
                 {"op", "emit_event"},
                 {"args", {{"id", "test:apple_eaten"}, {"payload", payload}}}};
    if (index < count) node["next"] = "n" + std::to_string(index + 1);
    return node;
}

/**
 * @brief Attach a test-mod system that emits `count` events per window close.
 *
 * The events run before `window_closed` is appended, so the close and the
 * route that follows it sit `count` entries later in every seat's stream.
 */
void AttachWindowCloseFlood(MatchInstance& engine, int count) {
    json nodes = json::array();
    const json payload = {{"count", 1}};
    for (int index = 1; index <= count; ++index) {
        nodes.push_back(EmitNode(index, count, payload));
    }
    BehaviorGraph graph;
    graph.nodes = std::move(nodes);
    graph.raw = json{{"nodes", graph.nodes}};
    MatchAssembly& assembly = engine.Assembly();
    ModSystem system;
    system.mod_id = "test";
    system.registration_index = 0;
    system.hook = ecs::HookId{"window_close", ecs::HookPhase::kBefore};
    system.source_id = "test:window_close_flood";
    system.graph = std::move(graph);
    const std::size_t index = assembly.systems.size();
    assembly.systems.push_back(std::move(system));
    assembly.bus.Subscribe(
        "test", 0, assembly.systems[index].hook,
        [&assembly, index](ecs::HookPayload& hook) {
            assembly.RunSystem(index, hook);
        });
}

std::vector<json> FramesTo(const FakeBroadcaster& fake, AppWebSocket* socket) {
    std::vector<json> frames;
    for (const SentFrame& frame : fake.sent) {
        if (frame.to != socket) continue;
        frames.push_back(json::parse(frame.payload));
    }
    return frames;
}

/** @brief What one drain carries for one seat. */
struct DeepCause {
    std::uint32_t play_sequence = 0;
    std::uint32_t drawn_sequence = 0;
    std::size_t flood_frames = 0;
    std::optional<std::uint32_t> cause;
};

/**
 * @brief Play a draw window, answer it, then pay the debt under a flood.
 *
 * The play opens the window, the response re-opens it, and the reopened
 * window pays the debt inside its default route. Every envelope comes out of
 * one session drain per seat.
 */
DeepCause DrainWindowChain(Content& content, int flood_count) {
    EnvOverride events_cap("UNI_MOD_EVENTS_PER_TURN", "4000");
    EnvOverride chain_cap("UNI_MOD_CAUSE_CHAIN_MAX", "1000");

    DeckDef deck = content.classic;
    deck.mods = {"uni", "draw_stacking", "test"};
    MatchAssemblyOptions options;
    options.seed = 42;
    for (const char* seat : {"player0", "player1", "player2"}) {
        MatchPlayerSpec spec;
        spec.username = seat;
        options.players.push_back(spec);
    }
    FakeClock clock;
    AssemblyResult assembled =
        MatchAssembler::Assemble(content.mods, deck, options);
    REQUIRE_MESSAGE(assembled.ok(), "assembly failed");
    std::unique_ptr<MatchInstance> engine =
        std::make_unique<MatchInstance>(std::move(assembled.assembly),
                                        FixedWindow(7000), clock.Fn());

    const ecs::Entity player0 = *engine->FindPlayer("player0");
    const ecs::Entity player1 = *engine->FindPlayer("player1");
    const ecs::Entity player2 = *engine->FindPlayer("player2");
    const std::optional<ecs::Entity> draw2 = FindCard(*engine, "red", "+2");
    const std::optional<ecs::Entity> stack2 = FindCard(*engine, "green", "+2");
    const std::optional<ecs::Entity> filler0 = FindCard(*engine, "blue", "5");
    const std::optional<ecs::Entity> filler1 = FindCard(*engine, "blue", "6");
    const std::optional<ecs::Entity> filler2 = FindCard(*engine, "blue", "7");
    REQUIRE(draw2.has_value());
    REQUIRE(stack2.has_value());
    REQUIRE(filler0.has_value());
    REQUIRE(filler1.has_value());
    REQUIRE(filler2.has_value());
    ForceHand(*engine, player0, {*draw2, *filler0});
    ForceHand(*engine, player1, {*stack2, *filler1});
    ForceHand(*engine, player2, {*filler2});
    engine->Store()
        .Get<ecs::ActiveTypeReq>(engine->Registries().match)
        ->type = "red";

    AttachWindowCloseFlood(*engine, flood_count);

    MatchSession::SocketMap sockets;
    sockets["player0"] = Socket(0);
    sockets["player1"] = Socket(1);
    sockets["player2"] = Socket(2);
    MatchSession session(std::move(engine), content.mods, sockets);
    FakeBroadcaster fake;
    session.EmitMatchStart(fake);

    REQUIRE(session.Engine().PlayCard("player0", *draw2));
    session.EmitEvents(fake);
    REQUIRE(session.Engine().RespondWindow("player1", *stack2));
    session.EmitEvents(fake);

    const json reopened = session.Engine().ExportWindow();
    REQUIRE(reopened["responders"].is_array());
    for (const json& responder : reopened["responders"]) {
        if (!session.Engine().WindowOpen()) break;
        if (!responder.is_string()) continue;
        REQUIRE(session.Engine().PassWindow(responder.get<std::string>()));
    }
    session.EmitEvents(fake);

    DeepCause out;
    for (const json& frame : FramesTo(fake, Socket(1))) {
        const std::string id = frame.value("id", std::string());
        if (id == "card_played" && out.play_sequence == 0) {
            out.play_sequence = frame["sequence"].get<std::uint32_t>();
        }
        if (id == "test:apple_eaten") ++out.flood_frames;
        if (id != "cards_drawn") continue;
        const json& payload = frame["payload"];
        if (!payload.value("from_debt", false)) continue;
        out.drawn_sequence = frame["sequence"].get<std::uint32_t>();
        if (frame.contains("cause")) {
            out.cause = frame["cause"].get<std::uint32_t>();
        }
    }
    REQUIRE(out.play_sequence != 0);
    REQUIRE(out.drawn_sequence != 0);
    REQUIRE(out.drawn_sequence > out.play_sequence);
    return out;
}

}  // namespace

TEST_CASE("cause: the session drain keeps a cause 512 events back") {
    Content content;
    REQUIRE(LoadContent(content));

    SUBCASE("inside the window the cause survives") {
        const DeepCause run = DrainWindowChain(content, 200);
        CHECK(run.flood_frames == 400);
        CHECK(run.drawn_sequence - run.play_sequence <= 512u);
        REQUIRE(run.cause.has_value());
        CHECK(run.cause.value() == run.play_sequence);
    }

    SUBCASE("past the window the cause is omitted") {
        const DeepCause run = DrainWindowChain(content, 300);
        CHECK(run.flood_frames == 600);
        CHECK(run.drawn_sequence - run.play_sequence > 512u);
        CHECK_FALSE(run.cause.has_value());
    }
}
