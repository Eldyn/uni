#include <doctest/doctest.h>

#include <match/ecs/compact_card.hpp>
#include <match/ecs/components.hpp>
#include <match/engine/match_assembler.hpp>
#include <match/engine/match_instance.hpp>
#include <match/modload/mod_loader.hpp>
#include <match/ops/op_helpers.hpp>
#include <match/status.hpp>
#include <match/timers.hpp>
#include <match/view/event_sink.hpp>
#include <match/view/view_builder.hpp>

#include <nlohmann/json.hpp>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

/**
 * @file view_snapshot_shared_bytes_test.cpp
 * @brief The seat-independent snapshot build must emit the same bytes as the
 *        single-viewer build, for every seat and every state of the matrix.
 *
 * `ViewBuilder::BuildSnapshotUnshared` is the reference: it assembles one
 * viewer's snapshot from live state. The tick path builds one
 * `BuildSnapshotBase` and fills a seat at a time. A discarded field, a stale
 * value or a wrong redaction shows up here as a string difference.
 */

namespace fs = std::filesystem;
namespace ecs = match::ecs;
namespace ops = match::ops;
using match::engine::MatchAssembler;
using match::engine::MatchAssemblyOptions;
using match::engine::MatchInstance;
using match::engine::MatchPlayerSpec;
using match::modload::DeckDef;
using match::modload::LoadedMod;
using match::view::EventSink;
using match::view::SnapshotOptions;
using match::view::ViewBuilder;
using match::view::Viewer;
using nlohmann::json;

namespace {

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

struct Scene {
    std::shared_ptr<int64_t> now;
    std::vector<LoadedMod> mods;
    std::unique_ptr<MatchInstance> match;
    std::unique_ptr<ViewBuilder> builder;
    /** Seat viewers in seat order. */
    std::vector<Viewer> viewers;
    std::vector<EventSink> sinks;
    /** Spectator viewers compared alongside the seats. */
    std::vector<Viewer> spectators;
    std::vector<EventSink> spectator_sinks;
};

std::vector<LoadedMod> LoadMods() {
    const fs::path root = ProjectRoot();
    if (root.empty()) return {};
    auto load = match::modload::ScanModsDirectory((root / "mods").string());
    if (!load.ok()) return {};
    return std::move(load.mods);
}

DeckDef ClassicDeck(const std::vector<LoadedMod>& mods) {
    DeckDef deck;
    for (const LoadedMod& mod : mods) {
        for (const DeckDef& candidate : mod.decks) {
            if (candidate.deck_id == "uni:classic") deck = candidate;
        }
    }
    return deck;
}

/**
 * @brief A fixed-clock match of `seats` players on `uni:classic`.
 *
 * `extra_mods` selects the deck's mod set; `draw_stacking` opens the
 * response-window rules.
 */
std::optional<Scene> MakeScene(int seats, std::vector<std::string> extra_mods,
                               uint64_t seed = 4242) {
    Scene scene;
    scene.mods = LoadMods();
    if (scene.mods.empty()) return std::nullopt;
    DeckDef deck = ClassicDeck(scene.mods);
    if (deck.deck_id.empty()) return std::nullopt;
    deck.mods = std::move(extra_mods);

    MatchAssemblyOptions options;
    options.seed = seed;
    for (int seat = 0; seat < seats; ++seat) {
        MatchPlayerSpec spec;
        spec.username = "seat" + std::to_string(seat);
        options.players.push_back(spec);
    }
    auto assembled = MatchAssembler::Assemble(scene.mods, deck, options);
    if (!assembled.ok()) return std::nullopt;

    scene.now = std::make_shared<int64_t>(0);
    std::shared_ptr<int64_t> now = scene.now;
    match::WindowConfig window;
    window.window_ms = 7000;
    window.mode = match::WindowMode::kFixed;
    scene.match = std::make_unique<MatchInstance>(
        std::move(assembled.assembly), window,
        match::NowMs([now]() { return *now; }));
    scene.builder = std::make_unique<ViewBuilder>(*scene.match, scene.mods);
    for (int seat = 0; seat < seats; ++seat) {
        scene.viewers.push_back(
            Viewer::Player("seat" + std::to_string(seat)));
        scene.sinks.emplace_back();
    }
    scene.spectators = {Viewer::Spectator(), Viewer::PublicSpectator()};
    scene.spectator_sinks.resize(scene.spectators.size());
    return scene;
}

ecs::Entity Player(const Scene& scene, const std::string& username) {
    const std::optional<ecs::Entity> found = scene.match->FindPlayer(username);
    REQUIRE_MESSAGE(found.has_value(), username);
    return *found;
}

std::optional<ecs::Entity> FindCard(const Scene& scene,
                                    const std::string& color,
                                    const std::string& label) {
    for (ecs::Entity card : scene.match->Registries().cards) {
        const ecs::FaceSpec* face = scene.match->Store().Get<ecs::FaceSpec>(card);
        if (face != nullptr && face->color == color && face->label == label) {
            return card;
        }
    }
    return std::nullopt;
}

std::vector<ecs::Entity> HandCards(const Scene& scene, ecs::Entity player) {
    const ecs::Hand* hand = scene.match->Store().Get<ecs::Hand>(player);
    if (hand == nullptr) return {};
    return hand->cards;
}

/** @brief Move `player`'s hand to exactly `cards`. */
void ForceHand(const Scene& scene, ecs::Entity player,
               const std::vector<ecs::Entity>& cards) {
    ecs::Hand* hand = scene.match->Store().Get<ecs::Hand>(player);
    REQUIRE(hand != nullptr);
    const std::vector<ecs::Entity> existing = hand->cards;
    for (ecs::Entity card : existing) {
        ops::MoveCardToZone(scene.match->Store(), card,
                            ecs::ZoneRef{ecs::ZoneKind::kDrawPile,
                                         ecs::Entity{}});
    }
    for (ecs::Entity card : cards) {
        ops::MoveCardToZone(scene.match->Store(), card,
                            ecs::ZoneRef{ecs::ZoneKind::kHand, player});
    }
}

/** @brief Give `viewer` every aspect of `target`. */
void AddGrant(const Scene& scene, ecs::Entity target, ecs::Entity viewer,
              uint32_t mask) {
    ecs::VisibilityGrant* grant =
        scene.match->Store().Get<ecs::VisibilityGrant>(target);
    if (grant == nullptr) {
        scene.match->Store().Add(target, ecs::VisibilityGrant{});
        grant = scene.match->Store().Get<ecs::VisibilityGrant>(target);
    }
    REQUIRE(grant != nullptr);
    ecs::VisibilityGrant::Entry entry;
    entry.viewer = viewer;
    entry.aspect_mask = mask;
    entry.expires_ms = 0;
    grant->entries.push_back(entry);
}

/** @brief Apply one status instance with an explicit hidden flag. */
void ApplyStatus(const Scene& scene, ecs::Entity entity,
                 const std::string& status_id, bool hidden) {
    match::status::ApplyRequest request;
    request.status_id = status_id;
    request.magnitude = 2;
    request.has_hidden = true;
    request.hidden = hidden;
    REQUIRE(match::status::Apply(scene.match->Store(), entity, request).applied);
}

/**
 * @brief Compare the reference bytes and the shared-path bytes, twice.
 *
 * The second pass reuses the same base: a field that a seat leaves behind
 * from the previous seat shows up as a difference.
 */
void RequireSameBytes(Scene& scene) {
    const SnapshotOptions options;
    const auto base = scene.builder->BuildSnapshotBase(options);
    for (int pass = 0; pass < 2; ++pass) {
        for (std::size_t seat = 0; seat < scene.viewers.size(); ++seat) {
            const json reference = scene.builder->BuildSnapshotUnshared(
                scene.viewers.at(seat), scene.sinks.at(seat), options);
            const json& shared = scene.builder->BuildSnapshot(
                *base, scene.viewers.at(seat), scene.sinks.at(seat), options);
            CHECK_MESSAGE(reference.dump() == shared.dump(), "pass ", pass,
                          " seat ", seat, "\nreference ", reference.dump(),
                          "\nshared    ", shared.dump());
        }
        for (std::size_t index = 0; index < scene.spectators.size(); ++index) {
            const json reference = scene.builder->BuildSnapshotUnshared(
                scene.spectators.at(index), scene.spectator_sinks.at(index),
                options);
            const json& shared = scene.builder->BuildSnapshot(
                *base, scene.spectators.at(index),
                scene.spectator_sinks.at(index), options);
            CHECK_MESSAGE(reference.dump() == shared.dump(), "pass ", pass,
                          " spectator ", index, "\nreference ",
                          reference.dump(), "\nshared    ", shared.dump());
        }
    }
}

}  // namespace

TEST_CASE("shared snapshot bytes: 16 seats, natural hand") {
    std::optional<Scene> scene = MakeScene(16, {"uni"});
    REQUIRE_MESSAGE(scene.has_value(), "16-seat uni:classic fixture");
    RequireSameBytes(*scene);
}

TEST_CASE("shared snapshot bytes: hand of seven and an empty hand") {
    std::optional<Scene> scene = MakeScene(16, {"uni"});
    REQUIRE_MESSAGE(scene.has_value(), "16-seat uni:classic fixture");
    const ecs::Entity seat0 = Player(*scene, "seat0");
    const ecs::Entity seat1 = Player(*scene, "seat1");
    // INFO: the 16-seat deal reduces the hand below seven, so the seven-card
    //       row is forced from the draw pile.
    std::vector<ecs::Entity> seven = HandCards(*scene, seat0);
    for (ecs::Entity card : scene->match->Registries().cards) {
        if (seven.size() >= 7) break;
        const ecs::InZone* zone = scene->match->Store().Get<ecs::InZone>(card);
        if (zone == nullptr || zone->zone.kind != ecs::ZoneKind::kDrawPile) {
            continue;
        }
        seven.push_back(card);
    }
    REQUIRE(seven.size() == 7);
    ForceHand(*scene, seat0, seven);
    ForceHand(*scene, seat1, {});
    RequireSameBytes(*scene);
}

TEST_CASE("shared snapshot bytes: open window") {
    std::optional<Scene> scene = MakeScene(2, {"uni", "draw_stacking"});
    REQUIRE_MESSAGE(scene.has_value(), "2-seat draw_stacking fixture");
    const ecs::Entity seat0 = Player(*scene, "seat0");
    const std::optional<ecs::Entity> draw2 = FindCard(*scene, "red", "+2");
    REQUIRE(draw2.has_value());
    ForceHand(*scene, seat0, {*draw2});
    scene->match->Store()
        .Get<ecs::ActiveTypeReq>(scene->match->Registries().match)
        ->type = "red";
    REQUIRE(scene->match->PlayCard("seat0", *draw2));
    REQUIRE(scene->match->WindowOpen());
    RequireSameBytes(*scene);
}

TEST_CASE("shared snapshot bytes: pending prompt and wild colour") {
    std::optional<Scene> scene = MakeScene(2, {"uni"});
    REQUIRE_MESSAGE(scene.has_value(), "2-seat uni:classic fixture");
    const ecs::Entity seat0 = Player(*scene, "seat0");
    const std::vector<ecs::Entity> wilds = [&] {
        std::vector<ecs::Entity> out;
        for (ecs::Entity card : scene->match->Registries().cards) {
            const ecs::CardIdentity* identity =
                scene->match->Store().Get<ecs::CardIdentity>(card);
            if (identity != nullptr && identity->kind_id == "uni:wild") {
                out.push_back(card);
            }
        }
        return out;
    }();
    REQUIRE_FALSE(wilds.empty());
    ForceHand(*scene, seat0, {wilds.front()});
    REQUIRE(scene->match->PlayCard("seat0", wilds.front()));
    REQUIRE(scene->match->PendingInput().has_value());
    scene->match->Store()
        .Get<ecs::ActiveTypeReq>(scene->match->Registries().match)
        ->type = "blue";
    RequireSameBytes(*scene);
}

TEST_CASE("shared snapshot bytes: grants, hidden status, discard pile") {
    std::optional<Scene> scene = MakeScene(16, {"uni"});
    REQUIRE_MESSAGE(scene.has_value(), "16-seat uni:classic fixture");
    const ecs::Entity seat0 = Player(*scene, "seat0");
    const ecs::Entity seat1 = Player(*scene, "seat1");
    const ecs::Entity seat2 = Player(*scene, "seat2");
    // INFO: seat1 and a privacy-off spectator of seat1 see seat0's whole
    //       hand, which is the shape the per-seat fill has to redact.
    AddGrant(*scene, seat0, seat1, 0x1Fu);
    ApplyStatus(*scene, seat1, "uni:draw_debt", true);
    ApplyStatus(*scene, seat2, "uni:draw_debt", false);
    // INFO: a non-empty discard pile puts a `top` entry on a seat the draw
    //       pile still hides.
    for (ecs::Entity card : scene->match->Registries().cards) {
        const ecs::InZone* zone = scene->match->Store().Get<ecs::InZone>(card);
        if (zone == nullptr || zone->zone.kind != ecs::ZoneKind::kDrawPile) {
            continue;
        }
        ops::MoveCardToZone(scene->match->Store(), card,
                            ecs::ZoneRef{ecs::ZoneKind::kDiscardPile,
                                         ecs::Entity{}});
        break;
    }
    REQUIRE_FALSE(HandCards(*scene, seat0).empty());
    RequireSameBytes(*scene);
}
