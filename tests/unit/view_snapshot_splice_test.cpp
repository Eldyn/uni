#include <doctest/doctest.h>

#include "support/fake_broadcaster.hpp"
#include "support/hidden_cards.hpp"
#include "support/leak_scanner.hpp"

#include <match/ecs/compact_card.hpp>
#include <match/ecs/components.hpp>
#include <match/engine/match_assembler.hpp>
#include <match/engine/match_instance.hpp>
#include <match/modload/mod_loader.hpp>
#include <match/ops/op_helpers.hpp>
#include <match/server/bot_policy.hpp>
#include <match/server/match_session.hpp>
#include <match/timers.hpp>
#include <match/view/event_projector.hpp>
#include <match/view/event_sink.hpp>
#include <match/view/event_tail.hpp>
#include <match/view/view_builder.hpp>
#include <match/view/view_util.hpp>

#include <nlohmann/json.hpp>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

/**
 * @file view_snapshot_splice_test.cpp
 * @brief The spliced seat snapshot must equal the reference dump byte for
 *        byte, leak no hidden card, survive a sentinel collision and take the
 *        per-seat fallback only for a base it cannot split.
 */

namespace fs = std::filesystem;
namespace ecs = match::ecs;
using match::engine::MatchAssembler;
using match::engine::MatchAssemblyOptions;
using match::engine::MatchInstance;
using match::engine::MatchPlayerSpec;
using match::modload::DeckDef;
using match::modload::LoadedMod;
using match::server::BotStep;
using match::server::HeuristicBotPolicy;
using match::server::MatchSession;
using match::view::EventSink;
using match::view::EventTail;
using match::view::SnapshotOptions;
using match::view::ViewBuilder;
using match::view::Viewer;
using nlohmann::json;

namespace {

constexpr int kSeats = 16;
constexpr int kSteps = 300;
constexpr uint64_t kSeed = 7;

fs::path ProjectRoot() {
    fs::path path(__FILE__);
    while (!path.empty()) {
        std::error_code error;
        if (fs::is_directory(path / "contract" / "schemas", error)) return path;
        fs::path parent = path.parent_path();
        if (parent == path) break;
        path = parent;
    }
    return {};
}

std::string SeatName(int seat) { return "seat" + std::to_string(seat); }

struct Content {
    std::vector<LoadedMod> mods;
    DeckDef deck;
};

bool LoadContent(Content& content, std::vector<std::string> deck_mods) {
    const fs::path root = ProjectRoot();
    if (root.empty()) return false;
    auto load = match::modload::ScanModsDirectory((root / "mods").string());
    if (!load.ok()) return false;
    content.mods = std::move(load.mods);
    for (const LoadedMod& mod : content.mods) {
        for (const DeckDef& candidate : mod.decks) {
            if (candidate.deck_id == "uni:classic") content.deck = candidate;
        }
    }
    if (!deck_mods.empty()) content.deck.mods = std::move(deck_mods);
    return !content.deck.deck_id.empty();
}

std::unique_ptr<MatchInstance> MakeEngine(
    Content& content, const std::shared_ptr<int64_t>& now,
    std::vector<std::string> usernames, uint64_t seed) {
    MatchAssemblyOptions options;
    options.seed = seed;
    for (const std::string& username : usernames) {
        MatchPlayerSpec spec;
        spec.username = username;
        options.players.push_back(spec);
    }
    auto assembled =
        MatchAssembler::Assemble(content.mods, content.deck, options);
    REQUIRE(assembled.ok());
    match::WindowConfig window;
    window.window_ms = 7000;
    window.mode = match::WindowMode::kFixed;
    return std::make_unique<MatchInstance>(
        std::move(assembled.assembly), window,
        match::NowMs([now]() { return *now; }));
}

std::vector<std::string> SeatNames() {
    std::vector<std::string> names;
    for (int seat = 0; seat < kSeats; ++seat) names.push_back(SeatName(seat));
    return names;
}

/** Bits the snapshot shows on purpose: every offer that is not lost. */
std::set<uint32_t> PublicOfferBits(const MatchInstance& match) {
    std::set<uint32_t> bits;
    if (!match.WindowOpen()) return bits;
    const json window = match.ExportWindow();
    for (const json& response : window.value("responses", json::array())) {
        if (!response.is_object()) continue;
        if (response.value("outcome", std::string()) == "lost") continue;
        if (!response.contains("card")) continue;
        const uint32_t card = match::view::CardBitsFor(match, response["card"]);
        if (card != 0u) bits.insert(card);
    }
    return bits;
}

/**
 * The cards `viewer` must not learn about, by whose view the server sends.
 *
 * Uses the production predicate (`IsCardHiddenFrom`), so a card in an open
 * offer that is not lost is exempt while the owner of a lost offer keeps it.
 */
std::vector<leak_scanner::HiddenCard> HiddenCardsFor(const MatchInstance& match,
                                                     const Viewer& viewer) {
    std::vector<leak_scanner::HiddenCard> hidden;
    if (viewer.director) return hidden;
    const std::set<uint32_t> public_offers = PublicOfferBits(match);
    for (ecs::Entity card : match.Registries().cards) {
        if (!match::view::IsCardHiddenFrom(match, card, viewer)) continue;
        const std::optional<ecs::CompactCardV2> id =
            match.Registries().CardId(card);
        if (!id.has_value() || public_offers.count(id->bits) != 0) continue;
        hidden.push_back({card, id->bits});
    }
    return hidden;
}

int LeaksIn(const json& packet, const MatchInstance& match,
            const Viewer& viewer) {
    return static_cast<int>(
        leak_scanner::FindLeaks(packet, HiddenCardsFor(match, viewer)).size());
}

struct SeatSet {
    std::vector<Viewer> viewers;
    std::vector<EventSink> sinks;
};

/**
 * The viewers the session sends to, plus the shapes it can select:
 * a director seat, a privacy spectator, a public spectator and a player that
 * holds no seat.
 */
SeatSet MakeSeatSet(const std::vector<std::string>& names,
                    const std::string& director,
                    const std::string& private_seat) {
    SeatSet set;
    for (const std::string& name : names) {
        set.viewers.push_back(name == director
                                  ? Viewer::PlayerDirector(name)
                                  : Viewer::Player(name));
    }
    set.viewers.push_back(Viewer::Spectator());
    if (!private_seat.empty()) {
        set.viewers.push_back(Viewer::Spectator({private_seat}));
    }
    set.viewers.push_back(Viewer::PublicSpectator());
    set.viewers.push_back(Viewer::Player("watcher"));
    set.sinks.resize(set.viewers.size());
    // INFO: each stream sits at its own sequence, so the watermark slot and
    //       the last-event slot carry a different number per seat.
    for (std::size_t index = 0; index < set.sinks.size(); ++index) {
        for (std::size_t count = 0; count < index; ++count) {
            set.sinks[index].Wrap("noop", json::object());
        }
    }
    return set;
}

struct TickResult {
    int mismatches = 0;
    int leaks = 0;
    int frames = 0;
    bool saw_finished = false;
    bool saw_prompts = false;
    bool saw_card_state = false;
    bool saw_prompt_wait = false;
    bool saw_tail = false;
};

/** Compare every viewer against the reference; scan for hidden card data. */
TickResult CheckTick(const ViewBuilder& builder, const MatchInstance& match,
                     SeatSet& set, const SnapshotOptions& options,
                     bool check_leaks) {
    TickResult result;
    const auto base = builder.BuildSnapshotBase(options);
    const ViewBuilder::SnapshotTemplate snapshot_template =
        builder.BuildSnapshotTemplate(*base);
    std::string out;
    for (std::size_t index = 0; index < set.viewers.size(); ++index) {
        builder.WriteSeatSnapshot(snapshot_template, set.viewers[index],
                                  set.sinks[index], options, out);
        const json reference = builder.BuildSnapshotUnshared(
            set.viewers[index], set.sinks[index], options);
        if (out != reference.dump()) ++result.mismatches;
        const json parsed = json::parse(out, nullptr, false);
        if (parsed.is_discarded()) {
            ++result.mismatches;
            continue;
        }
        if (check_leaks &&
            LeaksIn(parsed, match, set.viewers[index]) != 0) {
            ++result.leaks;
        }
        const json& state = reference.at("match_state");
        result.saw_finished |=
            state.value("status", std::string()) == "finished";
        result.saw_prompts |= state.contains("prompts") &&
                              !state["prompts"].empty();
        result.saw_card_state |= state.contains("card_state") &&
                                 !state["card_state"].empty();
        result.saw_prompt_wait |= state.contains("prompt_wait");
        result.saw_tail |= state.contains("tail");
    }
    return result;
}

AppWebSocket* SocketOf(int index) {
    return reinterpret_cast<AppWebSocket*>(
        static_cast<std::uintptr_t>(0x400 + index));
}

/** The last `match_state_updated` payload sent to `socket`, if any. */
std::optional<std::string> LastSnapshotPayload(const FakeBroadcaster& frames,
                                               AppWebSocket* socket) {
    std::optional<std::string> last;
    for (const SentFrame& frame : frames.sent) {
        if (frame.to != socket) continue;
        const json packet = json::parse(frame.payload, nullptr, false);
        if (packet.is_discarded() || !packet.is_object()) continue;
        if (packet.value("action", std::string()) != "match_state_updated") {
            continue;
        }
        last = frame.payload;
    }
    return last;
}

/** A sink advanced to the watermark the production frame carries. */
EventSink SinkAt(const json& payload) {
    const uint32_t watermark =
        payload.at("match_state").at("seq_watermark").get<uint32_t>();
    EventSink sink;
    for (uint32_t sequence = 0; sequence < watermark; ++sequence) {
        sink.TakeSequence(json{{"event_id", static_cast<int64_t>(sequence)}});
    }
    return sink;
}

/**
 * Compare the frames `BroadcastSnapshot` actually sent, before they are
 * cleared. Returns the number of frames compared.
 */
int CheckBroadcast(const MatchSession& session,
                   const FakeBroadcaster& frames,
                   const SnapshotOptions& options, TickResult& result) {
    int checked = 0;
    const auto compare = [&](const std::string& username,
                             AppWebSocket* socket, const Viewer& viewer) {
        const std::optional<std::string> payload =
            LastSnapshotPayload(frames, socket);
        if (!payload.has_value()) {
            ++result.mismatches;
            return;
        }
        const json parsed = json::parse(*payload, nullptr, false);
        if (parsed.is_discarded()) {
            ++result.mismatches;
            return;
        }
        const EventSink sink = SinkAt(parsed);
        const json reference =
            session.View().BuildSnapshotUnshared(viewer, sink, options);
        if (*payload != reference.dump()) ++result.mismatches;
        if (LeaksIn(parsed, session.Engine(), viewer) != 0) ++result.leaks;
        ++result.frames;
        ++checked;
        (void)username;
    };
    for (const auto& [username, socket] : session.Sockets()) {
        if (socket == nullptr) continue;
        const Viewer viewer =
            session.IsDirector(username) ? Viewer::PlayerDirector(username)
                                         : Viewer::Player(username);
        compare(username, socket, viewer);
    }
    for (const auto& [username, socket] : session.Viewers()) {
        if (socket == nullptr) continue;
        compare(username, socket, session.SpectatorViewer());
    }
    return checked;
}

std::optional<ecs::Entity> FindCard(const MatchInstance& match,
                                    const std::string& color,
                                    const std::string& label,
                                    std::optional<ecs::Entity> excluded = {}) {
    for (ecs::Entity card : match.Registries().cards) {
        if (excluded.has_value() && card == *excluded) continue;
        const ecs::FaceSpec* face = match.Store().Get<ecs::FaceSpec>(card);
        if (face != nullptr && face->color == color && face->label == label) {
            return card;
        }
    }
    return std::nullopt;
}

std::vector<ecs::Entity> CardsByKind(MatchInstance& match,
                                     const std::string& kind) {
    std::vector<ecs::Entity> out;
    for (ecs::Entity card : match.Registries().cards) {
        const ecs::CardIdentity* identity =
            match.Store().Get<ecs::CardIdentity>(card);
        if (identity != nullptr && identity->kind_id == kind) {
            out.push_back(card);
        }
    }
    return out;
}

void ForceHand(MatchInstance& match, ecs::Entity player,
               const std::vector<ecs::Entity>& cards) {
    ecs::Hand* hand = match.Store().Get<ecs::Hand>(player);
    REQUIRE(hand != nullptr);
    const std::vector<ecs::Entity> existing = hand->cards;
    for (ecs::Entity card : existing) {
        match::ops::MoveCardToZone(
            match.Store(), card,
            ecs::ZoneRef{ecs::ZoneKind::kDrawPile, ecs::Entity{}});
    }
    for (ecs::Entity card : cards) {
        match::ops::MoveCardToZone(match.Store(), card,
                                   ecs::ZoneRef{ecs::ZoneKind::kHand, player});
    }
}

/** Top the draw pile with a coloured card and make it the active type. */
bool ArmPlayableDraw(MatchInstance& match) {
    for (ecs::Entity pile : match.Store().EntitiesWith<ecs::PileContents>()) {
        ecs::PileContents* draw = match.Store().Get<ecs::PileContents>(pile);
        if (draw == nullptr || draw->kind != ecs::PileKind::kDraw) continue;
        for (std::size_t index = 0; index < draw->cards.size(); ++index) {
            const ecs::FaceSpec* face =
                match.Store().Get<ecs::FaceSpec>(draw->cards[index]);
            if (face == nullptr || face->color == "white") continue;
            std::swap(draw->cards[index], draw->cards.back());
            for (std::size_t slot = 0; slot < draw->cards.size(); ++slot) {
                ecs::InZone* zone =
                    match.Store().Get<ecs::InZone>(draw->cards[slot]);
                if (zone != nullptr) {
                    zone->ordinal = static_cast<uint32_t>(slot);
                }
            }
            match.Store()
                .Get<ecs::ActiveTypeReq>(match.Registries().match)
                ->type = face->color;
            return true;
        }
    }
    return false;
}

/**
 * Put one non-default, publicly visible member on a card in a hand.
 *
 * The classic deck carries no card state, so the test creates the state the
 * view layer must splice instead of waiting for a mod to set it.
 */
bool ArmCardState(MatchInstance& match) {
    const auto& content = *match.Registries().content;
    const auto members = content.attribute_members.find("uni:color");
    if (members == content.attribute_members.end() || members->second.empty()) {
        return false;
    }
    for (ecs::Entity card : match.Registries().cards) {
        const ecs::InZone* zone = match.Store().Get<ecs::InZone>(card);
        if (zone == nullptr || zone->zone.kind != ecs::ZoneKind::kHand) {
            continue;
        }
        const ecs::CardIdentity* identity =
            match.Store().Get<ecs::CardIdentity>(card);
        if (identity == nullptr) continue;
        std::string dealt;
        const auto kind = content.kind_slot_members.find(identity->kind_id);
        if (kind != content.kind_slot_members.end()) {
            const auto slot = kind->second.find("color");
            if (slot != kind->second.end()) dealt = slot->second;
        }
        for (const auto& member : members->second) {
            if (member.identifier == dealt) continue;
            ecs::CardState state;
            state.member_overrides["color"] = member.identifier;
            if (match.Store().Add<ecs::CardState>(card, state) != nullptr) {
                return true;
            }
        }
    }
    return false;
}

/** One bot step on the pending prompt, the open window or the turn. */
bool BotStepOnce(MatchSession& session, HeuristicBotPolicy& policy) {
    MatchInstance& engine = session.Engine();
    const std::optional<json> pending = engine.PendingInput();
    if (pending.has_value()) {
        const std::string target = match::view::ResolvePlayer(
            engine, pending->value("target", json()));
        if (!target.empty()) return BotStep(session, policy, target);
    }
    if (engine.WindowOpen()) {
        bool acted = false;
        const json window = engine.ExportWindow();
        const json responders = window.value("responders", json::array());
        for (const json& responder : responders) {
            if (responder.is_string()) {
                acted = BotStep(session, policy, responder.get<std::string>())
                        || acted;
            }
        }
        return acted;
    }
    const std::string current = engine.GetCurrentPlayerUsername();
    return !current.empty() && BotStep(session, policy, current);
}

/** Give `viewer` every aspect in `mask` of `target` (a player entity). */
void AddHandGrant(MatchInstance& match, ecs::Entity target, ecs::Entity viewer,
                  std::uint32_t mask) {
    ecs::VisibilityGrant* grant =
        match.Store().Get<ecs::VisibilityGrant>(target);
    if (grant == nullptr) {
        match.Store().Add(target, ecs::VisibilityGrant{});
        grant = match.Store().Get<ecs::VisibilityGrant>(target);
    }
    REQUIRE(grant != nullptr);
    ecs::VisibilityGrant::Entry entry;
    entry.viewer = viewer;
    entry.aspect_mask = mask;
    entry.expires_ms = 0;
    grant->entries.push_back(entry);
}

/** The `players` row for `username` in a snapshot, or nullptr. */
const json* PlayerRow(const json& snapshot, const std::string& username) {
    for (const json& row : snapshot.at("match_state").at("players")) {
        if (row.value("username", std::string()) == username) return &row;
    }
    return nullptr;
}

/** Sum of the `match_state_updated` frame payloads in `frames`. */
std::uint64_t SnapshotBytes(const FakeBroadcaster& frames) {
    std::uint64_t bytes = 0;
    for (const SentFrame& frame : frames.sent) {
        const json packet = json::parse(frame.payload, nullptr, false);
        if (packet.is_discarded() || !packet.is_object()) continue;
        if (packet.value("action", std::string()) == "match_state_updated") {
            bytes += frame.payload.size();
        }
    }
    return bytes;
}

/** Run `steps` bot turns, comparing every broadcast frame to the reference. */
TickResult RunCheckedSteps(MatchSession& session, HeuristicBotPolicy& policy,
                           FakeBroadcaster& broadcaster,
                           std::shared_ptr<std::int64_t> now, int steps) {
    TickResult total;
    for (int step = 0; step < steps; ++step) {
        if (!BotStepOnce(session, policy)) *now += 1000;
        session.Tick();
        session.EmitEvents(broadcaster);
        session.BroadcastSnapshot(broadcaster);
        CheckBroadcast(session, broadcaster, SnapshotOptions{}, total);
        broadcaster.Clear();
    }
    return total;
}

}  // namespace

TEST_CASE("spliced seat snapshots equal the reference over a seeded match") {
    Content content;
    REQUIRE(LoadContent(content, {"uni", "draw_stacking", "jump_in"}));
    auto now = std::make_shared<int64_t>(0);
    const std::vector<std::string> names = SeatNames();
    auto engine = MakeEngine(content, now, names, kSeed);
    REQUIRE(ArmCardState(*engine));
    MatchSession::SocketMap sockets;
    for (int seat = 0; seat < kSeats; ++seat) {
        sockets[SeatName(seat)] = SocketOf(seat);
    }
    MatchSession session(std::move(engine), std::move(content.mods), sockets);
    session.SetDirector(names[1], true);
    session.SetSeatPrivacy(names[2], true);
    session.BindViewer("watcher", SocketOf(100));
    HeuristicBotPolicy policy(kSeed * 31 + 1, session.PromptSchemas());
    FakeBroadcaster broadcaster;
    session.EmitMatchStart(broadcaster);
    SeatSet set = MakeSeatSet(names, names[1], names[2]);

    const std::uint64_t fallbacks_before =
        ViewBuilder::SpliceFallbackSeatWrites();
    TickResult total;
    int ticks_with_window = 0;
    int prompt_ticks = 0;
    int card_state_ticks = 0;
    int frames_checked = 0;
    for (int step = 0;
         step < kSteps && !session.Engine().IsMatchOver(); ++step) {
        if (session.Engine().WindowOpen()) ++ticks_with_window;
        if (!BotStepOnce(session, policy)) *now += 1000;
        session.Tick();
        session.EmitEvents(broadcaster);
        session.BroadcastSnapshot(broadcaster);
        if (step % 25 == 0) {
            frames_checked += CheckBroadcast(session, broadcaster,
                                             SnapshotOptions{}, total);
        }
        broadcaster.Clear();
        const TickResult tick =
            CheckTick(session.View(), session.Engine(), set, SnapshotOptions{},
                      step % 5 == 0);
        total.mismatches += tick.mismatches;
        total.leaks += tick.leaks;
        prompt_ticks += tick.saw_prompts ? 1 : 0;
        card_state_ticks += tick.saw_card_state ? 1 : 0;
    }
    CHECK(total.mismatches == 0);
    CHECK(total.leaks == 0);
    CHECK(frames_checked > 0);
    CHECK(ticks_with_window > 0);
    CHECK(prompt_ticks > 0);
    CHECK(card_state_ticks > 0);
    // INFO: the common shape never takes the per-seat fallback.
    CHECK(ViewBuilder::SpliceFallbackSeatWrites() == fallbacks_before);
}

TEST_CASE("spliced snapshot hides another seat's pending drawn card") {
    Content content;
    REQUIRE(LoadContent(content, {}));
    auto now = std::make_shared<int64_t>(0);
    const std::vector<std::string> names = SeatNames();
    auto engine = MakeEngine(content, now, names, 4242);
    ViewBuilder builder(*engine, content.mods);
    const std::string holder = engine->GetCurrentPlayerUsername();
    REQUIRE(ArmPlayableDraw(*engine));
    REQUIRE(engine->DrawCard(holder));
    REQUIRE(engine->PendingPlayDrawnState().has_value());
    SeatSet set = MakeSeatSet(names, {}, {});
    for (int pass = 0; pass < 3; ++pass) {
        const TickResult tick =
            CheckTick(builder, *engine, set, SnapshotOptions{}, true);
        CHECK(tick.mismatches == 0);
        CHECK(tick.leaks == 0);
    }
}

TEST_CASE("spliced snapshot hides another seat's losing response card") {
    Content content;
    REQUIRE(LoadContent(content, {"uni", "draw_stacking", "jump_in"}));
    auto now = std::make_shared<int64_t>(0);
    const std::vector<std::string> names = SeatNames();
    auto engine = MakeEngine(content, now, names, 4242);
    ViewBuilder builder(*engine, content.mods);
    MatchInstance& match = *engine;
    const std::string actor = match.GetCurrentPlayerUsername();
    std::vector<std::string> others;
    for (const std::string& name : names) {
        if (name != actor) others.push_back(name);
    }
    const auto opening = FindCard(match, "red", "+2");
    REQUIRE(opening.has_value());
    const auto winning = FindCard(match, "red", "+2", opening);
    const auto losing = FindCard(match, "blue", "+2");
    REQUIRE(winning.has_value());
    REQUIRE(losing.has_value());
    const std::string loser = others.at(0);
    const std::string winner = others.at(1);
    ForceHand(match, *match.FindPlayer(actor), {*opening});
    ForceHand(match, *match.FindPlayer(winner), {*winning});
    ForceHand(match, *match.FindPlayer(loser), {*losing});
    match.Store()
        .Get<ecs::ActiveTypeReq>(match.Registries().match)
        ->type = "red";
    REQUIRE(match.PlayCard(actor, *opening));
    REQUIRE(match.RespondWindow(winner, *winning));
    REQUIRE(match.RespondWindow(loser, *losing));
    REQUIRE(match.WindowOpen());
    SeatSet set = MakeSeatSet(names, {}, {});
    const TickResult tick =
        CheckTick(builder, match, set, SnapshotOptions{}, true);
    CHECK(tick.mismatches == 0);
    CHECK(tick.leaks == 0);
}

TEST_CASE("spliced snapshot covers tail, skins and spectator counts") {
    Content content;
    REQUIRE(LoadContent(content, {"uni", "draw_stacking", "jump_in"}));
    auto now = std::make_shared<int64_t>(0);
    const std::vector<std::string> names = SeatNames();
    auto engine = MakeEngine(content, now, names, kSeed);
    MatchSession::SocketMap sockets;
    for (int seat = 0; seat < kSeats; ++seat) {
        sockets[SeatName(seat)] = SocketOf(seat);
    }
    MatchSession session(std::move(engine), std::move(content.mods), sockets);
    session.BindViewer("watcher", SocketOf(100));
    HeuristicBotPolicy policy(kSeed * 31 + 7, session.PromptSchemas());
    FakeBroadcaster broadcaster;
    session.EmitMatchStart(broadcaster);
    SeatSet set = MakeSeatSet(names, {}, {});

    EventTail tail;
    std::size_t tail_cursor = 0;
    SnapshotOptions options;
    options.spectator_count = 3;
    options.spectator_counts[names[0]] = 2;
    options.skin_overrides[names[1]] = "bot";
    options.tail = &tail;

    int ticks_with_tail = 0;
    TickResult total;
    for (int step = 0; step < 30; ++step) {
        if (!BotStepOnce(session, policy)) *now += 1000;
        session.Tick();
        session.EmitEvents(broadcaster);
        const std::vector<json>& events = session.Engine().Events();
        for (; tail_cursor < events.size(); ++tail_cursor) {
            tail.Record(events[tail_cursor]);
        }
        session.BroadcastSnapshot(broadcaster, options);
        CheckBroadcast(session, broadcaster, options, total);
        broadcaster.Clear();
        const TickResult tick = CheckTick(session.View(), session.Engine(), set,
                                          options, step % 5 == 0);
        total.mismatches += tick.mismatches;
        total.leaks += tick.leaks;
        ticks_with_tail += tick.saw_tail ? 1 : 0;
    }
    CHECK(total.mismatches == 0);
    CHECK(total.leaks == 0);
    CHECK(total.frames > 0);
    CHECK(ticks_with_tail > 0);
}

TEST_CASE("a username that holds a sentinel still dumps byte-equal") {
    // INFO: a username is the one user-chosen string in the shared base. One
    //       that carries a whole slot sentinel makes the split ambiguous, so
    //       the template falls back; one that carries only its control
    //       characters is harmless and splits normally.
    for (const bool whole_sentinel : {true, false}) {
        Content content;
        REQUIRE(LoadContent(content, {}));
        auto now = std::make_shared<int64_t>(0);
        std::vector<std::string> names = SeatNames();
        names[3] = whole_sentinel ? ViewBuilder::SpliceSentinel(3)
                                  : std::string("\x01\x02 raw");
        auto engine = MakeEngine(content, now, names, 4242);
        ViewBuilder builder(*engine, content.mods);
        SeatSet set = MakeSeatSet(names, names[3], names[2]);
        const SnapshotOptions options;
        {
            const auto base = builder.BuildSnapshotBase(options);
            const ViewBuilder::SnapshotTemplate snapshot_template =
                builder.BuildSnapshotTemplate(*base);
            CHECK(snapshot_template.IsSplittable() == !whole_sentinel);
        }
        const std::uint64_t before = ViewBuilder::SpliceFallbackSeatWrites();
        const TickResult tick =
            CheckTick(builder, *engine, set, options, true);
        CHECK(tick.mismatches == 0);
        CHECK(tick.leaks == 0);
        const std::uint64_t taken =
            ViewBuilder::SpliceFallbackSeatWrites() - before;
        if (whole_sentinel) {
            // INFO: one collision falls back for the whole base, so every
            //       recipient of the tick takes the per-seat build.
            CHECK(taken == set.viewers.size());
        } else {
            CHECK(taken == 0);
        }
    }
}

TEST_CASE("a fallback seat after a tail-writing seat has no stale tail") {
    Content content;
    REQUIRE(LoadContent(content, {}));
    auto now = std::make_shared<int64_t>(0);
    std::vector<std::string> names = SeatNames();
    names[3] = ViewBuilder::SpliceSentinel(3);
    auto engine = MakeEngine(content, now, names, 4242);
    ViewBuilder builder(*engine, content.mods);
    EventTail tail;
    SnapshotOptions with_tail;
    with_tail.tail = &tail;
    const EventSink sink;
    const auto base = builder.BuildSnapshotBase(with_tail);
    const json dirty =
        builder.BuildSnapshot(*base, Viewer::Player(names[0]), sink, with_tail);
    REQUIRE(dirty["match_state"].contains("tail"));
    const ViewBuilder::SnapshotTemplate snapshot_template =
        builder.BuildSnapshotTemplate(*base);
    REQUIRE_FALSE(snapshot_template.IsSplittable());

    SnapshotOptions without_tail;
    const std::uint64_t before = ViewBuilder::SpliceFallbackSeatWrites();
    std::string out;
    builder.WriteSeatSnapshot(snapshot_template, Viewer::Player(names[4]), sink,
                              without_tail, out);
    CHECK(ViewBuilder::SpliceFallbackSeatWrites() == before + 1);
    const json parsed = json::parse(out, nullptr, false);
    REQUIRE_FALSE(parsed.is_discarded());
    CHECK_FALSE(parsed["match_state"].contains("tail"));
    CHECK(out == builder
                      .BuildSnapshotUnshared(Viewer::Player(names[4]), sink,
                                             without_tail)
                      .dump());
}

TEST_CASE("spliced snapshot covers a pending colour prompt") {
    Content content;
    REQUIRE(LoadContent(content, {}));
    auto now = std::make_shared<int64_t>(0);
    const std::vector<std::string> names = SeatNames();
    auto engine = MakeEngine(content, now, names, 4242);
    ViewBuilder builder(*engine, content.mods);
    const std::vector<ecs::Entity> wilds = CardsByKind(*engine, "uni:wild");
    REQUIRE(!wilds.empty());
    const std::string actor = engine->GetCurrentPlayerUsername();
    ForceHand(*engine, *engine->FindPlayer(actor), {wilds.front()});
    REQUIRE(engine->PlayCard(actor, wilds.front()));
    REQUIRE(engine->PendingInput().has_value());
    SeatSet set = MakeSeatSet(names, {}, {});
    const TickResult tick =
        CheckTick(builder, *engine, set, SnapshotOptions{}, true);
    CHECK(tick.mismatches == 0);
    CHECK(tick.leaks == 0);
    CHECK(tick.saw_prompts);
    CHECK(tick.saw_prompt_wait);
}

TEST_CASE("spliced snapshot matches the reference in the finished state") {
    Content content;
    REQUIRE(LoadContent(content, {}));
    auto now = std::make_shared<int64_t>(0);
    const std::vector<std::string> names = {"finish0", "finish1"};
    auto engine = MakeEngine(content, now, names, 991);
    MatchSession::SocketMap sockets;
    for (std::size_t seat = 0; seat < names.size(); ++seat) {
        sockets[names[seat]] = SocketOf(static_cast<int>(seat));
    }
    MatchSession session(std::move(engine), std::move(content.mods), sockets);
    HeuristicBotPolicy policy(991, session.PromptSchemas());
    FakeBroadcaster broadcaster;
    session.EmitMatchStart(broadcaster);
    int steps = 0;
    int idle = 0;
    bool saw_match_over = false;
    std::uint64_t terminal_bytes = 0;
    std::uint64_t terminal_snapshots = 0;
    while (!session.Engine().IsMatchOver() && steps < 20000 && idle <= 300) {
        const bool acted = BotStepOnce(session, policy);
        if (!acted) *now += 1000;
        session.Tick();
        session.EmitEvents(broadcaster);
        const std::uint64_t reported =
            session.BroadcastSnapshot(broadcaster);
        bool over_frame = false;
        for (const SentFrame& frame : broadcaster.sent) {
            const json packet = json::parse(frame.payload, nullptr, false);
            if (packet.is_discarded() || !packet.is_object()) continue;
            if (packet.value("action", std::string()) == "match_over") {
                over_frame = true;
            }
        }
        if (over_frame) {
            saw_match_over = true;
            terminal_bytes = reported;
            terminal_snapshots = SnapshotBytes(broadcaster);
        }
        broadcaster.Clear();
        ++steps;
        idle = acted ? 0 : idle + 1;
    }
    REQUIRE(session.Engine().IsMatchOver());
    CHECK(saw_match_over);
    // INFO: the terminal frame is not a `match_state_updated`; it must not
    //       land in the reported snapshot bytes.
    CHECK(terminal_bytes == terminal_snapshots);
    session.BroadcastSnapshot(broadcaster);
    TickResult tick;
    CheckBroadcast(session, broadcaster, SnapshotOptions{}, tick);
    broadcaster.Clear();
    SeatSet set = MakeSeatSet(names, {}, {});
    const TickResult seam =
        CheckTick(session.View(), session.Engine(), set, SnapshotOptions{},
                  true);
    CHECK(tick.mismatches == 0);
    CHECK(tick.leaks == 0);
    CHECK(tick.frames > 0);
    CHECK(seam.mismatches == 0);
    CHECK(seam.leaks == 0);
    CHECK(seam.saw_finished);
}

TEST_CASE("broadcast byte count covers the snapshot frames only") {
    Content content;
    REQUIRE(LoadContent(content, {}));
    auto now = std::make_shared<int64_t>(0);
    const std::vector<std::string> names = SeatNames();
    auto engine = MakeEngine(content, now, names, 4242);
    MatchSession::SocketMap sockets;
    sockets[names[0]] = SocketOf(0);
    // INFO: this seat misses `match_start`, so the next broadcast sends it
    //       `defs`; those bytes must stay out of the snapshot count.
    sockets[names[1]] = nullptr;
    MatchSession session(std::move(engine), std::move(content.mods), sockets);
    FakeBroadcaster broadcaster;
    session.EmitMatchStart(broadcaster);
    REQUIRE(session.BindSocket(names[1], SocketOf(1)));
    broadcaster.Clear();

    const std::uint64_t reported = session.BroadcastSnapshot(broadcaster);
    int defs_frames = 0;
    for (const SentFrame& frame : broadcaster.sent) {
        const json packet = json::parse(frame.payload, nullptr, false);
        if (packet.is_discarded() || !packet.is_object()) continue;
        if (packet.value("id", std::string()) == "defs") ++defs_frames;
    }
    CHECK(defs_frames == 1);
    CHECK(reported == SnapshotBytes(broadcaster));
    CHECK(reported > 0);
}

TEST_CASE("a one-recipient broadcast stays byte-equal") {
    Content content;
    REQUIRE(LoadContent(content, {"uni", "draw_stacking", "jump_in"}));
    auto now = std::make_shared<int64_t>(0);
    const std::vector<std::string> names = SeatNames();
    auto engine = MakeEngine(content, now, names, kSeed);
    MatchSession::SocketMap sockets;
    sockets[names[0]] = SocketOf(0);
    MatchSession session(std::move(engine), std::move(content.mods), sockets);
    HeuristicBotPolicy policy(kSeed * 31 + 3, session.PromptSchemas());
    FakeBroadcaster broadcaster;
    session.EmitMatchStart(broadcaster);
    broadcaster.Clear();

    TickResult total;
    const std::uint64_t reported = session.BroadcastSnapshot(broadcaster);
    CHECK(reported == SnapshotBytes(broadcaster));
    for (int step = 0; step < 20; ++step) {
        if (!BotStepOnce(session, policy)) *now += 1000;
        session.Tick();
        session.EmitEvents(broadcaster);
        session.BroadcastSnapshot(broadcaster);
        CheckBroadcast(session, broadcaster, SnapshotOptions{}, total);
        broadcaster.Clear();
    }
    CHECK(total.mismatches == 0);
    CHECK(total.leaks == 0);
    CHECK(total.frames > 0);
}

TEST_CASE("spliced snapshot covers a visibility grant") {
    Content content;
    REQUIRE(LoadContent(content, {}));
    auto now = std::make_shared<int64_t>(0);
    const std::vector<std::string> names = SeatNames();
    auto engine = MakeEngine(content, now, names, 4242);
    const ecs::Entity grantee = *engine->FindPlayer(names[0]);
    const ecs::Entity owner = *engine->FindPlayer(names[1]);
    constexpr std::uint32_t kCardAspects =
        static_cast<std::uint32_t>(ecs::Aspect::kCount) |
        static_cast<std::uint32_t>(ecs::Aspect::kColor) |
        static_cast<std::uint32_t>(ecs::Aspect::kValue) |
        static_cast<std::uint32_t>(ecs::Aspect::kIdentity);
    AddHandGrant(*engine, owner, grantee, kCardAspects);
    ViewBuilder builder(*engine, content.mods);
    SeatSet set = MakeSeatSet(names, {}, {});
    const SnapshotOptions options;
    const json granted = builder.BuildSnapshotUnshared(
        Viewer::Player(names[0]), set.sinks.at(0), options);
    const json* owner_row = PlayerRow(granted, names[1]);
    REQUIRE(owner_row != nullptr);
    REQUIRE(owner_row->contains("hand"));
    CHECK(!(*owner_row)["hand"].empty());

    for (int pass = 0; pass < 3; ++pass) {
        const TickResult tick = CheckTick(builder, *engine, set, options, true);
        CHECK(tick.mismatches == 0);
        CHECK(tick.leaks == 0);
    }
}

TEST_CASE("a seat demoted mid-match keeps spliced snapshot bytes exact") {
    Content content;
    REQUIRE(LoadContent(content, {"uni", "draw_stacking", "jump_in"}));
    auto now = std::make_shared<int64_t>(0);
    const std::vector<std::string> names = SeatNames();
    auto engine = MakeEngine(content, now, names, kSeed);
    MatchSession::SocketMap sockets;
    for (int seat = 0; seat < kSeats; ++seat) {
        sockets[SeatName(seat)] = SocketOf(seat);
    }
    MatchSession session(std::move(engine), std::move(content.mods), sockets);
    HeuristicBotPolicy policy(kSeed * 31 + 5, session.PromptSchemas());
    FakeBroadcaster broadcaster;
    session.EmitMatchStart(broadcaster);
    broadcaster.Clear();

    RunCheckedSteps(session, policy, broadcaster, now, 10);
    REQUIRE(session.DemoteSeatToSpectator(names[5]));
    TickResult total;
    for (int step = 0; step < 10; ++step) {
        if (!BotStepOnce(session, policy)) *now += 1000;
        session.Tick();
        session.EmitEvents(broadcaster);
        session.BroadcastSnapshot(broadcaster);
        CheckBroadcast(session, broadcaster, SnapshotOptions{}, total);
        broadcaster.Clear();
    }
    CHECK(total.mismatches == 0);
    CHECK(total.leaks == 0);
    CHECK(total.frames > 0);
}
