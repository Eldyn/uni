#include <doctest/doctest.h>

#include <match/ecs/compact_card.hpp>
#include <match/ecs/components.hpp>
#include <match/engine/match_assembler.hpp>
#include <match/engine/match_instance.hpp>
#include <match/modload/mod_loader.hpp>
#include <match/ops/op_helpers.hpp>
#include <match/timers.hpp>
#include <match/view/event_sink.hpp>
#include <match/view/view_builder.hpp>

#include <nlohmann/json.hpp>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/**
 * @file view_snapshot_seat_privacy_golden_test.cpp
 * @brief The gate for any shared snapshot build: a seat sees no other hand,
 *        and the 16-seat snapshot set stays byte-identical to its golden.
 *
 * The digest pins the exact bytes `ViewBuilder::BuildSnapshot` + `dump()`
 * produce for a seeded 16-seat match. A change that shares the
 * seat-independent work may be faster; its output must still match the
 * digest, and a seat's row for another seat must still carry no `hand`.
 */

namespace fs = std::filesystem;
namespace ecs = match::ecs;
using match::engine::MatchAssembler;
using match::engine::MatchAssemblyOptions;
using match::engine::MatchInstance;
using match::engine::MatchPlayerSpec;
using match::modload::DeckDef;
using match::modload::LoadedMod;
using match::view::EventSink;
using match::view::SnapshotOptions;
using match::view::StableDigest;
using match::view::ViewBuilder;
using match::view::Viewer;
using nlohmann::json;

namespace {

constexpr int kSeats = 16;
constexpr uint64_t kSeed = 4242;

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

struct Fixture {
    std::shared_ptr<int64_t> now;
    std::vector<LoadedMod> mods;
    std::unique_ptr<MatchInstance> match;
    std::unique_ptr<ViewBuilder> builder;
    std::vector<Viewer> viewers;
    std::vector<EventSink> sinks;
};

std::optional<Fixture> MakeFixture(std::vector<std::string> extra_mods = {}) {
    const fs::path root = ProjectRoot();
    if (root.empty()) return std::nullopt;
    auto load = match::modload::ScanModsDirectory((root / "mods").string());
    if (!load.ok()) return std::nullopt;
    Fixture fixture;
    fixture.mods = std::move(load.mods);
    DeckDef deck;
    for (const LoadedMod& mod : fixture.mods) {
        for (const DeckDef& candidate : mod.decks) {
            if (candidate.deck_id == "uni:classic") deck = candidate;
        }
    }
    if (deck.deck_id.empty()) return std::nullopt;
    if (!extra_mods.empty()) deck.mods = std::move(extra_mods);
    MatchAssemblyOptions options;
    options.seed = kSeed;
    for (int seat = 0; seat < kSeats; ++seat) {
        MatchPlayerSpec spec;
        spec.username = "seat" + std::to_string(seat);
        options.players.push_back(spec);
    }
    auto assembled = MatchAssembler::Assemble(fixture.mods, deck, options);
    if (!assembled.ok()) return std::nullopt;
    // INFO: a fixed clock keeps `server_now_ms` and the turn deadline stable,
    //       so the golden digest pins the snapshot bytes, not the wall clock.
    fixture.now = std::make_shared<int64_t>(0);
    std::shared_ptr<int64_t> now = fixture.now;
    match::WindowConfig window;
    window.window_ms = 7000;
    window.mode = match::WindowMode::kFixed;
    fixture.match = std::make_unique<MatchInstance>(
        std::move(assembled.assembly), window,
        match::NowMs([now]() { return *now; }));
    fixture.builder =
        std::make_unique<ViewBuilder>(*fixture.match, fixture.mods);
    for (int seat = 0; seat < kSeats; ++seat) {
        fixture.viewers.push_back(
            Viewer::Player("seat" + std::to_string(seat)));
        fixture.sinks.emplace_back();
    }
    return fixture;
}

/** @brief Card bits held by `username`, read from the live engine state. */
std::vector<uint32_t> HandBits(const Fixture& fixture,
                               const std::string& username) {
    std::vector<uint32_t> bits;
    for (ecs::Entity card : fixture.match->Registries().cards) {
        const ecs::InZone* zone = fixture.match->Store().Get<ecs::InZone>(card);
        if (zone == nullptr || zone->zone.kind != ecs::ZoneKind::kHand) {
            continue;
        }
        const ecs::PlayerInfo* info =
            fixture.match->Store().Get<ecs::PlayerInfo>(zone->zone.owner);
        if (info == nullptr || info->username != username) continue;
        const std::optional<ecs::CompactCardV2> id =
            fixture.match->Registries().CardId(card);
        if (id.has_value()) bits.push_back(id->bits);
    }
    return bits;
}

/** @brief True when any JSON value below `node` equals one of `bits`. */
bool ContainsAnyCard(const json& node, const std::vector<uint32_t>& bits) {
    if (node.is_number_unsigned() || node.is_number_integer()) {
        const int64_t value = node.is_number_unsigned()
                                  ? static_cast<int64_t>(node.get<uint64_t>())
                                  : node.get<int64_t>();
        for (uint32_t card : bits) {
            if (value == static_cast<int64_t>(card)) return true;
        }
        return false;
    }
    if (node.is_array()) {
        for (const json& element : node) {
            if (ContainsAnyCard(element, bits)) return true;
        }
        return false;
    }
    if (node.is_object()) {
        for (const auto& [key, value] : node.items()) {
            if (ContainsAnyCard(value, bits)) return true;
        }
    }
    return false;
}

std::vector<json> BuildAll(const Fixture& fixture) {
    std::vector<json> snapshots;
    const SnapshotOptions options;
    // INFO: one seat-independent base for the whole tick, as the session
    //       broadcasts it.
    const auto base = fixture.builder->BuildSnapshotBase(options);
    for (int seat = 0; seat < kSeats; ++seat) {
        const json& snapshot = fixture.builder->BuildSnapshot(
            *base, fixture.viewers.at(seat), fixture.sinks.at(seat), options);
        snapshots.push_back(snapshot);
    }
    return snapshots;
}

/** @brief The single-viewer reference bytes, per seat. */
std::vector<json> BuildAllUnshared(const Fixture& fixture) {
    std::vector<json> snapshots;
    const SnapshotOptions options;
    for (int seat = 0; seat < kSeats; ++seat) {
        snapshots.push_back(fixture.builder->BuildSnapshotUnshared(
            fixture.viewers.at(seat), fixture.sinks.at(seat), options));
    }
    return snapshots;
}

/** @brief The row `viewer`'s snapshot carries for `username`. */
const json* RowOf(const json& snapshot, const std::string& username) {
    for (const json& row : snapshot.at("match_state").at("players")) {
        if (row.value("username", std::string()) == username) return &row;
    }
    return nullptr;
}

/** @brief The seat index `seat<N>` names. */
int SeatIndex(const std::string& username) {
    return std::stoi(username.substr(std::string("seat").size()));
}

std::optional<ecs::Entity> FindCard(const Fixture& fixture,
                                    std::string_view color,
                                    std::string_view label,
                                    std::optional<ecs::Entity> excluded = {}) {
    for (ecs::Entity card : fixture.match->Registries().cards) {
        if (excluded.has_value() && card == *excluded) continue;
        const ecs::FaceSpec* face = fixture.match->Store().Get<ecs::FaceSpec>(card);
        if (face != nullptr && face->color == color && face->label == label) {
            return card;
        }
    }
    return std::nullopt;
}

/** @brief Move `player`'s hand to exactly `cards`. */
void ForceHand(const Fixture& fixture, ecs::Entity player,
               const std::vector<ecs::Entity>& cards) {
    ecs::Hand* hand = fixture.match->Store().Get<ecs::Hand>(player);
    REQUIRE(hand != nullptr);
    const std::vector<ecs::Entity> existing = hand->cards;
    for (ecs::Entity card : existing) {
        match::ops::MoveCardToZone(
            fixture.match->Store(), card,
            ecs::ZoneRef{ecs::ZoneKind::kDrawPile, ecs::Entity{}});
    }
    for (ecs::Entity card : cards) {
        match::ops::MoveCardToZone(
            fixture.match->Store(), card,
            ecs::ZoneRef{ecs::ZoneKind::kHand, player});
    }
}

/** @brief Top the draw pile with a colored card and make it the active color. */
std::optional<ecs::Entity> ArmPlayableDraw(const Fixture& fixture) {
    for (ecs::Entity pile : fixture.match->Store().EntitiesWith<ecs::PileContents>()) {
        ecs::PileContents* draw = fixture.match->Store().Get<ecs::PileContents>(pile);
        if (draw == nullptr || draw->kind != ecs::PileKind::kDraw) continue;
        for (std::size_t index = 0; index < draw->cards.size(); ++index) {
            const ecs::FaceSpec* face =
                fixture.match->Store().Get<ecs::FaceSpec>(draw->cards[index]);
            if (face == nullptr || face->color == "white") continue;
            std::swap(draw->cards[index], draw->cards.back());
            for (std::size_t slot = 0; slot < draw->cards.size(); ++slot) {
                ecs::InZone* zone =
                    fixture.match->Store().Get<ecs::InZone>(draw->cards[slot]);
                if (zone != nullptr) zone->ordinal = static_cast<uint32_t>(slot);
            }
            fixture.match->Store()
                .Get<ecs::ActiveTypeReq>(fixture.match->Registries().match)
                ->type = face->color;
            return draw->cards.back();
        }
    }
    return std::nullopt;
}

/** @brief The wire identity of one card: suit and value in one number. */
std::optional<uint32_t> CardBits(const Fixture& fixture, ecs::Entity card) {
    const std::optional<ecs::CompactCardV2> id =
        fixture.match->Registries().CardId(card);
    if (!id.has_value()) return std::nullopt;
    return id->bits;
}

/** @brief The window response `player` made in `snapshot`, if any. */
const json* ResponseOf(const json& snapshot, const std::string& player) {
    const json& window = snapshot.at("match_state").at("window");
    if (!window.is_object() || !window.contains("responses")) return nullptr;
    for (const json& entry : window.at("responses")) {
        if (entry.value("player", std::string()) == player) return &entry;
    }
    return nullptr;
}

}  // namespace

TEST_CASE("seat snapshot hides every other hand and keeps the golden bytes") {
    std::optional<Fixture> fixture = MakeFixture();
    REQUIRE_MESSAGE(fixture.has_value(), "16-seat uni:classic fixture");

    const std::vector<json> snapshots = BuildAll(*fixture);
    REQUIRE(snapshots.size() == kSeats);

    // INFO: the shared build is byte-identical to the single-viewer build for
    //       every seat, which is what lets the tick path share one base.
    const std::vector<json> reference = BuildAllUnshared(*fixture);
    REQUIRE(reference.size() == kSeats);
    for (int seat = 0; seat < kSeats; ++seat) {
        CHECK_MESSAGE(snapshots.at(seat).dump() == reference.at(seat).dump(),
                      "seat ", seat, " shared bytes differ");
    }

    for (int viewer = 0; viewer < kSeats; ++viewer) {
        const std::string viewer_name = "seat" + std::to_string(viewer);
        const json& own_row = *RowOf(snapshots.at(viewer), viewer_name);
        CHECK_MESSAGE(own_row.contains("hand"), viewer_name, " own hand");
        for (int other = 0; other < kSeats; ++other) {
            if (other == viewer) continue;
            const std::string other_name = "seat" + std::to_string(other);
            const json* other_row = RowOf(snapshots.at(viewer), other_name);
            REQUIRE(other_row != nullptr);
            CHECK_MESSAGE(!other_row->contains("hand"), viewer_name,
                          " sees the hand of ", other_name);
            const std::vector<uint32_t> hidden = HandBits(*fixture, other_name);
            REQUIRE(!hidden.empty());
            CHECK_MESSAGE(!ContainsAnyCard(*other_row, hidden), viewer_name,
                          " sees a card of ", other_name);
            const json& state = snapshots.at(viewer).at("match_state");
            if (state.contains("card_state")) {
                CHECK_MESSAGE(!ContainsAnyCard(state.at("card_state"), hidden),
                              viewer_name, " sees card state of ", other_name);
            }
        }
    }

    std::string golden;
    for (const json& snapshot : snapshots) golden += snapshot.dump();
    // Pins the exact bytes of the 16-seat snapshot set for seed 4242.
    CHECK(StableDigest(golden) == "fffa7db6cdbc00e9");
}

TEST_CASE("seat snapshot hides another seat's pending drawn card") {
    std::optional<Fixture> fixture = MakeFixture();
    REQUIRE_MESSAGE(fixture.has_value(), "16-seat uni:classic fixture");
    MatchInstance& match = *fixture->match;
    const std::string holder = match.GetCurrentPlayerUsername();
    REQUIRE_FALSE(holder.empty());
    REQUIRE(ArmPlayableDraw(*fixture).has_value());
    REQUIRE(match.DrawCard(holder));
    const std::optional<match::engine::PendingPlayDrawn>& pending =
        match.PendingPlayDrawnState();
    REQUIRE(pending.has_value());
    const std::optional<uint32_t> bits = CardBits(*fixture, pending->card);
    REQUIRE(bits.has_value());

    const std::vector<json> snapshots = BuildAll(*fixture);
    REQUIRE(snapshots.size() == kSeats);

    // INFO: the owner keeps the card in both nodes that carry the parked
    //       choice; every other seat must see neither node's `card`.
    const json& own = snapshots.at(SeatIndex(holder)).at("match_state");
    CHECK(own.at("context").at("hold").at("card").get<uint32_t>() == *bits);
    CHECK(own.at("pending_play_drawn").at("card").get<uint32_t>() == *bits);
    CHECK(ContainsAnyCard(snapshots.at(SeatIndex(holder)), {*bits}));

    for (int seat = 0; seat < kSeats; ++seat) {
        const std::string name = "seat" + std::to_string(seat);
        if (name == holder) continue;
        const json& snapshot = snapshots.at(seat);
        const json& hold = snapshot.at("match_state").at("context").at("hold");
        const json& drawn = snapshot.at("match_state").at("pending_play_drawn");
        REQUIRE(hold.is_object());
        REQUIRE(drawn.is_object());
        CHECK_MESSAGE(!hold.contains("card"), name, " sees the pending drawn card");
        CHECK_MESSAGE(!drawn.contains("card"), name,
                      " sees the pending drawn card");
        CHECK_MESSAGE(!ContainsAnyCard(snapshot, {*bits}), name,
                      " holds the identity of ", holder, "'s drawn card");
    }
}

TEST_CASE("seat snapshot hides another seat's losing response card") {
    std::optional<Fixture> fixture =
        MakeFixture({"uni", "draw_stacking", "jump_in"});
    REQUIRE_MESSAGE(fixture.has_value(), "16-seat draw_stacking fixture");
    MatchInstance& match = *fixture->match;
    const std::string actor = match.GetCurrentPlayerUsername();
    REQUIRE_FALSE(actor.empty());
    std::vector<std::string> others;
    for (int seat = 0; seat < kSeats; ++seat) {
        const std::string name = "seat" + std::to_string(seat);
        if (name != actor) others.push_back(name);
    }
    REQUIRE(others.size() == kSeats - 1);

    // INFO: the played draw card opens the stack window, which admits a second
    //       stackable card of another colour as a losing offer. The winner's
    //       offer is public, so the two cards carry different wire bits.
    const std::optional<ecs::Entity> opening = FindCard(*fixture, "red", "+2");
    REQUIRE(opening.has_value());
    const std::optional<ecs::Entity> winning =
        FindCard(*fixture, "red", "+2", opening);
    const std::optional<ecs::Entity> losing = FindCard(*fixture, "blue", "+2");
    REQUIRE(opening.has_value());
    REQUIRE(winning.has_value());
    REQUIRE(losing.has_value());
    // INFO: the stack window answers only for the debt victim, which is the
    //       seat after the actor; the jump-in member answers for every other
    //       seat, so the winner is a seat in between and the loser is the
    //       victim whose offer arrives second.
    const std::string loser = others.at(0);
    const std::string winner = others.at(1);
    ForceHand(*fixture, *match.FindPlayer(actor), {*opening});
    ForceHand(*fixture, *match.FindPlayer(winner), {*winning});
    ForceHand(*fixture, *match.FindPlayer(loser), {*losing});
    match.Store()
        .Get<ecs::ActiveTypeReq>(match.Registries().match)
        ->type = "red";
    REQUIRE(match.PlayCard(actor, *opening));
    REQUIRE(match.WindowOpen());
    REQUIRE(match.RespondWindow(winner, *winning));
    REQUIRE(match.RespondWindow(loser, *losing));
    REQUIRE(match.WindowOpen());

    const std::optional<uint32_t> bits = CardBits(*fixture, *losing);
    REQUIRE(bits.has_value());
    REQUIRE(CardBits(*fixture, *winning) != bits);

    const std::vector<json> snapshots = BuildAll(*fixture);
    REQUIRE(snapshots.size() == kSeats);

    // INFO: a lost offer stays in its owner's hand, so only that seat may see
    //       which card it was.
    const json* own = ResponseOf(snapshots.at(SeatIndex(loser)), loser);
    REQUIRE(own != nullptr);
    CHECK(own->value("outcome", std::string()) == "lost");
    CHECK(own->at("card").get<uint32_t>() == *bits);
    CHECK(ContainsAnyCard(snapshots.at(SeatIndex(loser)), {*bits}));

    for (int seat = 0; seat < kSeats; ++seat) {
        const std::string name = "seat" + std::to_string(seat);
        if (name == loser) continue;
        const json& snapshot = snapshots.at(seat);
        const json* entry = ResponseOf(snapshot, loser);
        REQUIRE(entry != nullptr);
        CHECK_MESSAGE(!entry->contains("card"), name,
                      " sees the losing response of ", loser);
        CHECK_MESSAGE(!ContainsAnyCard(snapshot, {*bits}), name,
                      " holds the identity of ", loser, "'s losing card");
    }
}
