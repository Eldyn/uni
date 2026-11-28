#include <doctest/doctest.h>

#include <match/ecs/components.hpp>
#include <match/engine/match_assembler.hpp>
#include <match/engine/match_instance.hpp>
#include <match/modload/mod_loader.hpp>
#include <match/ops/op_helpers.hpp>
#include <match/view/event_sink.hpp>
#include <match/view/view_builder.hpp>
#include <match/view/wire.hpp>

#include <nlohmann/json.hpp>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

/**
 * @file view_event_shared_bytes_test.cpp
 * @brief The shared-body event path must emit the same packet bytes as
 *        `ViewBuilder::Wrap` per recipient.
 *
 * `Wrap` is the single-recipient reference: one descriptor, one body, one
 * envelope, one `dump()`. The tick path prepares the recipient-shared half
 * once per event and writes each recipient's envelope around a reused body
 * (`WriteEventPacket`). A body that leaks a field, a dropped redaction or a
 * renamed envelope key shows up here as a string difference.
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
    std::vector<LoadedMod> mods;
    std::unique_ptr<MatchInstance> match;
    std::unique_ptr<ViewBuilder> builder;
    std::vector<Viewer> viewers;
    std::vector<EventSink> reference_sinks;
    std::vector<EventSink> shared_sinks;
};

/** @brief A seeded 16-seat `uni:classic` match plus the recipient list. */
std::optional<Scene> MakeScene() {
    Scene scene;
    const fs::path root = ProjectRoot();
    if (root.empty()) return std::nullopt;
    auto load = match::modload::ScanModsDirectory((root / "mods").string());
    if (!load.ok()) return std::nullopt;
    scene.mods = std::move(load.mods);
    DeckDef deck;
    for (const LoadedMod& mod : scene.mods) {
        for (const DeckDef& candidate : mod.decks) {
            if (candidate.deck_id == "uni:classic") deck = candidate;
        }
    }
    if (deck.deck_id.empty()) return std::nullopt;

    MatchAssemblyOptions options;
    options.seed = 4242;
    for (int seat = 0; seat < 16; ++seat) {
        MatchPlayerSpec spec;
        spec.username = "seat" + std::to_string(seat);
        options.players.push_back(spec);
    }
    auto assembled = MatchAssembler::Assemble(scene.mods, deck, options);
    if (!assembled.ok()) return std::nullopt;
    scene.match =
        std::make_unique<MatchInstance>(std::move(assembled.assembly));
    scene.builder =
        std::make_unique<ViewBuilder>(*scene.match, scene.mods);

    for (int seat = 0; seat < 16; ++seat) {
        scene.viewers.push_back(
            Viewer::Player("seat" + std::to_string(seat)));
    }
    // INFO: the three spectator classes the server can build: the anonymous
    //       spectator, the frozen public projection and a spectator that sees
    //       one private seat only.
    scene.viewers.push_back(Viewer::Spectator());
    scene.viewers.push_back(Viewer::PublicSpectator());
    scene.viewers.push_back(Viewer::Spectator({"seat0"}));
    scene.reference_sinks.resize(scene.viewers.size());
    scene.shared_sinks.resize(scene.viewers.size());
    return scene;
}

json EntityJson(const ecs::Entity entity) {
    return json{{"index", entity.index}, {"generation", entity.generation}};
}

/** @brief Append the redacted events the natural deal does not cover. */
void AddRedactedEvents(const Scene& scene) {
    const std::optional<ecs::Entity> seat0 =
        scene.match->FindPlayer("seat0");
    REQUIRE(seat0.has_value());
    const std::vector<ecs::Entity> hand =
        ops::HandOf(scene.match->Store(), *seat0);
    REQUIRE(hand.size() >= 2);

    json cards = json::array();
    cards.push_back(EntityJson(hand.at(0)));
    cards.push_back(EntityJson(hand.at(1)));
    scene.match->EmitServerEvent(
        "cards_drawn",
        json{{"player", EntityJson(*seat0)},
             {"count", 2},
             {"source", "draw_pile"},
             {"hand_size_after", hand.size()},
             {"from_debt", false},
             {"cards", std::move(cards)}});
    // INFO: an `owner` value on a hand card reaches its holder only, so this
    //       event produces one packet for seat0 and none for anyone else.
    scene.match->EmitServerEvent(
        "card_changed",
        json{{"card", EntityJson(hand.at(0))},
             {"visibility", "owner"},
             {"member", "rank"},
             {"value", 7},
             {"previous", 3},
             {"in_hand", true}});
}

/**
 * @brief Compare the shared-body composition to `Wrap`, packet by packet.
 *
 * Both paths consume the same events in the same order, so each recipient
 * stream builds the same `sequence` and cause memory.
 */
void RequireSameBytes(Scene& scene) {
    for (int pass = 0; pass < 2; ++pass) {
        for (const json& event : scene.match->Events()) {
            const auto prepared = scene.builder->PrepareEvent(event);
            const match::view::EventPacketFrame& frame =
                scene.builder->EventFrame(*prepared);
            const bool per_stream =
                scene.builder->EventBodyIsPerStream(*prepared);
            std::optional<json> last_body;
            std::string body_frame;
            std::string packet;
            for (std::size_t index = 0; index < scene.viewers.size();
                 ++index) {
                const Viewer& viewer = scene.viewers.at(index);
                EventSink& reference_sink = scene.reference_sinks.at(index);
                EventSink& shared_sink = scene.shared_sinks.at(index);

                std::optional<json> reference =
                    scene.builder->Wrap(event, viewer, reference_sink);
                if (reference.has_value()) {
                    (*reference)["action"] = "match_event";
                }

                if (per_stream) {
                    // INFO: the session keeps `Wrap` for a per-stream body.
                    std::optional<json> packet_json =
                        scene.builder->Wrap(event, viewer, shared_sink);
                    if (packet_json.has_value()) {
                        (*packet_json)["action"] = "match_event";
                    }
                    CHECK_MESSAGE(
                        reference.has_value() == packet_json.has_value(),
                        "pass ", pass, " viewer ", index);
                    if (reference.has_value() && packet_json.has_value()) {
                        CHECK_MESSAGE(reference->dump() == packet_json->dump(),
                                      "pass ", pass, " viewer ", index);
                    }
                    continue;
                }

                std::optional<json> body =
                    scene.builder->BuildEventBody(*prepared, viewer);
                if (body.has_value()) {
                    if (!last_body.has_value() || *last_body != *body) {
                        body_frame = body->dump();
                        last_body = std::move(body);
                    }
                    const uint32_t sequence = shared_sink.NextSeq();
                    const std::optional<uint32_t> cause =
                        shared_sink.CauseSequence(event);
                    match::view::WriteEventPacket(frame, body_frame, sequence,
                                                  cause, packet);
                    shared_sink.TakeSequence(event);
                }
                CHECK_MESSAGE(reference.has_value() == body.has_value(),
                              "pass ", pass, " viewer ", index,
                              " event ",
                              json(event).value("type", std::string()));
                if (!reference.has_value()) continue;
                CHECK_MESSAGE(reference->dump() == packet, "pass ", pass,
                              " viewer ", index, "\nreference ",
                              reference->dump(), "\nshared    ", packet);
            }
        }
    }
}

}  // namespace

TEST_CASE("shared event bytes: 16 seats, spectators, redacted events") {
    std::optional<Scene> scene = MakeScene();
    REQUIRE_MESSAGE(scene.has_value(), "16-seat uni:classic fixture");
    AddRedactedEvents(*scene);
    REQUIRE(scene->match->Events().size() >= 5);
    RequireSameBytes(*scene);
}

TEST_CASE("shared event bytes: envelope carries its own sequence and cause") {
    std::optional<Scene> scene = MakeScene();
    REQUIRE_MESSAGE(scene.has_value(), "16-seat uni:classic fixture");
    AddRedactedEvents(*scene);
    RequireSameBytes(*scene);

    // INFO: a second drain reuses the same sinks, so every packet carries a
    //       sequence above the first drain's and the cause lookup has history.
    for (std::size_t index = 0; index < scene->viewers.size(); ++index) {
        REQUIRE(scene->shared_sinks.at(index).NextSeq()
                == scene->reference_sinks.at(index).NextSeq());
        CHECK(scene->shared_sinks.at(index).NextSeq() > 0);
    }
}
