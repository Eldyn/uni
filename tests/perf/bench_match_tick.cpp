// tests/perf/bench_match_tick.cpp
// Real per-tick emit path for a 16-seat match: one seat-independent
// `ViewBuilder::BuildSnapshotBase` per tick, then per seat one
// `BuildSnapshot` from that base plus one `dump()` (as MatchSession::
// BroadcastSnapshot does), and per engine event one `Wrap` plus one `dump()`
// per seat into a reused scratch frame (as MatchSession::EmitEvents does).
// The fixture is assembled once outside the timer.
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include <match/engine/match_assembler.hpp>
#include <match/engine/match_instance.hpp>
#include <match/modload/mod_loader.hpp>
#include <match/view/event_sink.hpp>
#include <match/view/view_builder.hpp>

#include "bench.hpp"

namespace {

namespace fs = std::filesystem;
namespace engine = match::engine;
namespace modload = match::modload;
namespace view = match::view;
using nlohmann::json;

constexpr int kSeats = 16;
constexpr int kSnapshotIters = 200;
constexpr int kEventIters = 32;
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

struct TickFixture {
    std::vector<modload::LoadedMod> mods;
    std::unique_ptr<engine::MatchInstance> match;
    std::unique_ptr<view::ViewBuilder> builder;
    std::vector<view::Viewer> viewers;
    std::vector<view::EventSink> sinks;
    std::vector<json> events;
};

/** @brief The 16-seat match, built once on the first call. */
TickFixture* Fixture() {
    static std::unique_ptr<TickFixture> fixture;
    if (fixture) return fixture.get();

    const fs::path root = ProjectRoot();
    if (root.empty()) return nullptr;
    auto load = modload::ScanModsDirectory((root / "mods").string());
    if (!load.ok()) return nullptr;
    modload::DeckDef deck;
    for (const modload::LoadedMod& mod : load.mods) {
        for (const modload::DeckDef& candidate : mod.decks) {
            if (candidate.deck_id == "uni:classic") deck = candidate;
        }
    }
    if (deck.deck_id.empty()) return nullptr;

    auto out = std::make_unique<TickFixture>();
    out->mods = std::move(load.mods);
    engine::MatchAssemblyOptions options;
    options.seed = kSeed;
    for (int seat = 0; seat < kSeats; ++seat) {
        engine::MatchPlayerSpec spec;
        spec.username = "seat" + std::to_string(seat);
        options.players.push_back(spec);
    }
    engine::AssemblyResult assembled =
        engine::MatchAssembler::Assemble(out->mods, deck, options);
    if (!assembled.ok()) return nullptr;
    out->match =
        std::make_unique<engine::MatchInstance>(std::move(assembled.assembly));
    out->builder = std::make_unique<view::ViewBuilder>(*out->match, out->mods);
    for (int seat = 0; seat < kSeats; ++seat) {
        out->viewers.push_back(
            view::Viewer::Player("seat" + std::to_string(seat)));
        out->sinks.emplace_back();
    }
    out->events = out->match->Events();
    fixture = std::move(out);
    return fixture.get();
}

/** @brief One tick: 16 snapshot builds, 16 dumps. Bytes checked, not timed. */
Sample BenchTickSnapshot() {
    TickFixture* fixture = Fixture();
    if (fixture == nullptr) return {"tick_snapshot_16", -1.0, -1.0, -1};
    std::vector<double> ns;
    ns.reserve(kSnapshotIters);
    std::string scratch;
    scratch.reserve(65536);
    std::size_t bytes = 0;
    const view::SnapshotOptions options;
    for (int iteration = 0; iteration < kSnapshotIters; ++iteration) {
        bytes = 0;
        auto t0 = std::chrono::steady_clock::now();
        const auto base = fixture->builder->BuildSnapshotBase(options);
        for (int seat = 0; seat < kSeats; ++seat) {
            const json& snapshot = fixture->builder->BuildSnapshot(
                *base, fixture->viewers.at(seat), fixture->sinks.at(seat),
                options);
            scratch = snapshot.dump();
            bytes += scratch.size();
        }
        auto t1 = std::chrono::steady_clock::now();
        ns.push_back(std::chrono::duration<double, std::nano>(t1 - t0).count());
    }
    if (json::parse(scratch, nullptr, false).is_discarded()) {
        return {"tick_snapshot_16", -1.0, -1.0, -1};
    }
    std::fprintf(stderr, "tick_snapshot_bytes_16=%zu\n", bytes);
    return MakeSample("tick_snapshot_16", ns, 0);
}

/** @brief Split probe: the build half only (one base + 16 seats, no dump). */
Sample BenchTickSnapshotBuild() {
    TickFixture* fixture = Fixture();
    if (fixture == nullptr) return {"tick_snapshot_build_16", -1.0, -1.0, -1};
    std::vector<double> ns;
    ns.reserve(kSnapshotIters / 2);
    const view::SnapshotOptions options;
    std::size_t nodes = 0;
    for (int iteration = 0; iteration < kSnapshotIters / 2; ++iteration) {
        auto t0 = std::chrono::steady_clock::now();
        const auto base = fixture->builder->BuildSnapshotBase(options);
        for (int seat = 0; seat < kSeats; ++seat) {
            const json& snapshot = fixture->builder->BuildSnapshot(
                *base, fixture->viewers.at(seat), fixture->sinks.at(seat),
                options);
            nodes += snapshot.size();
        }
        auto t1 = std::chrono::steady_clock::now();
        ns.push_back(std::chrono::duration<double, std::nano>(t1 - t0).count());
    }
    if (nodes == 0) return {"tick_snapshot_build_16", -1.0, -1.0, -1};
    return MakeSample("tick_snapshot_build_16", ns, 0);
}

/** @brief Split probe: the dump half only, over prebuilt per-seat snapshots. */
Sample BenchTickSnapshotDump() {
    TickFixture* fixture = Fixture();
    if (fixture == nullptr) return {"tick_snapshot_dump_16", -1.0, -1.0, -1};
    static std::vector<json> built;
    if (built.empty()) {
        const view::SnapshotOptions options;
        const auto base = fixture->builder->BuildSnapshotBase(options);
        for (int seat = 0; seat < kSeats; ++seat) {
            built.push_back(fixture->builder->BuildSnapshot(
                *base, fixture->viewers.at(seat), fixture->sinks.at(seat),
                options));
        }
    }
    std::vector<double> ns;
    ns.reserve(kSnapshotIters);
    std::string scratch;
    scratch.reserve(65536);
    std::size_t bytes = 0;
    for (int iteration = 0; iteration < kSnapshotIters; ++iteration) {
        bytes = 0;
        auto t0 = std::chrono::steady_clock::now();
        for (int seat = 0; seat < kSeats; ++seat) {
            scratch = built.at(seat).dump();
            bytes += scratch.size();
        }
        auto t1 = std::chrono::steady_clock::now();
        ns.push_back(std::chrono::duration<double, std::nano>(t1 - t0).count());
    }
    if (json::parse(scratch, nullptr, false).is_discarded()) {
        return {"tick_snapshot_dump_16", -1.0, -1.0, -1};
    }
    return MakeSample("tick_snapshot_dump_16", ns, 0);
}

/** @brief One tick: every engine event wrapped and dumped per seat. */
Sample BenchTickEvents() {
    TickFixture* fixture = Fixture();
    if (fixture == nullptr) return {"tick_events_16", -1.0, -1.0, -1};
    if (fixture->events.empty()) return {"tick_events_16", -1.0, -1.0, -1};
    std::vector<double> ns;
    ns.reserve(kEventIters);
    std::string scratch;
    scratch.reserve(65536);
    std::size_t bytes = 0;
    std::size_t packets = 0;
    for (int iteration = 0; iteration < kEventIters; ++iteration) {
        bytes = 0;
        packets = 0;
        auto t0 = std::chrono::steady_clock::now();
        for (const json& event : fixture->events) {
            for (int seat = 0; seat < kSeats; ++seat) {
                std::optional<json> packet = fixture->builder->Wrap(
                    event, fixture->viewers.at(seat),
                    fixture->sinks.at(seat));
                if (!packet.has_value()) continue;
                (*packet)["action"] = "match_event";
                scratch = packet->dump();
                bytes += scratch.size();
                ++packets;
            }
        }
        auto t1 = std::chrono::steady_clock::now();
        ns.push_back(std::chrono::duration<double, std::nano>(t1 - t0).count());
    }
    if (packets == 0) return {"tick_events_16", -1.0, -1.0, -1};
    if (json::parse(scratch, nullptr, false).is_discarded()) {
        return {"tick_events_16", -1.0, -1.0, -1};
    }
    std::fprintf(stderr, "tick_events_16: events=%zu packets=%zu bytes=%zu\n",
                 fixture->events.size(), packets, bytes);
    return MakeSample("tick_events_16", ns, 0);
}

struct Reg {
    Reg() {
        RegisterBench(BenchTickSnapshot);
        RegisterBench(BenchTickSnapshotBuild);
        RegisterBench(BenchTickSnapshotDump);
        RegisterBench(BenchTickEvents);
    }
};
Reg kReg;

}  // namespace
