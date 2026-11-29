// tests/perf/bench_match_tick.cpp
// Real per-tick emit path for a 16-seat match: one seat-independent
// `ViewBuilder::BuildSnapshotBase` per tick, one `BuildSnapshotTemplate`
// dump, then per seat one spliced write (as MatchSession::BroadcastSnapshot
// does), and per engine event one `PrepareEvent` plus one `BuildEventBody`
// per seat, the body serialized once per distinct body and the envelope
// written per recipient (as MatchSession::EmitEvents does).
//
// Probe labels: `tick_snapshot_16` is end to end. `tick_snapshot_build_16`
// is one base plus 16 value builds with no serialisation.
// `tick_snapshot_join_16` is one template build plus 16 joins of precomputed
// values: it measures the serialisation half under a new definition and is
// not comparable to the old binary's `tick_snapshot_dump_16`.
// The fixture is assembled once outside the timer.
#include <chrono>
#include <cstddef>
#include <cstdint>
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

/**
 * @brief One tick end to end: one base, one template dump, 16 seat writes.
 *
 * This is the honest A/B figure against the old binary: both time the whole
 * per-tick snapshot path (base + per-seat values + serialisation).
 */
Sample BenchTickSnapshot() {
    TickFixture* fixture = Fixture();
    if (fixture == nullptr) return {"tick_snapshot_16", -1.0, -1.0, -1};
    std::vector<double> ns;
    ns.reserve(kSnapshotIters);
    std::string scratch;
    scratch.reserve(65536);
    std::size_t bytes = 0;
    const view::SnapshotOptions options;
    // INFO: checked once outside the timer: the spliced frames must carry the
    //       same bytes as the per-seat reference.
    std::size_t reference_bytes = 0;
    for (int seat = 0; seat < kSeats; ++seat) {
        reference_bytes +=
            fixture->builder
                ->BuildSnapshotUnshared(fixture->viewers.at(seat),
                                         fixture->sinks.at(seat), options)
                .dump()
                .size();
    }
    const std::uint64_t fallbacks_before =
        view::ViewBuilder::SpliceFallbackSeatWrites();
    for (int iteration = 0; iteration < kSnapshotIters; ++iteration) {
        bytes = 0;
        auto t0 = std::chrono::steady_clock::now();
        const auto base = fixture->builder->BuildSnapshotBase(options);
        const view::ViewBuilder::SnapshotTemplate snapshot_template =
            fixture->builder->BuildSnapshotTemplate(*base);
        for (int seat = 0; seat < kSeats; ++seat) {
            fixture->builder->WriteSeatSnapshot(
                snapshot_template, fixture->viewers.at(seat),
                fixture->sinks.at(seat), options, scratch);
            bytes += scratch.size();
        }
        auto t1 = std::chrono::steady_clock::now();
        ns.push_back(std::chrono::duration<double, std::nano>(t1 - t0).count());
    }
    if (json::parse(scratch, nullptr, false).is_discarded()) {
        return {"tick_snapshot_16", -1.0, -1.0, -1};
    }
    if (bytes != reference_bytes) {
        std::fprintf(stderr,
                     "tick_snapshot_16: spliced bytes %zu != reference %zu\n",
                     bytes, reference_bytes);
        return {"tick_snapshot_16", -1.0, -1.0, -1};
    }
    if (view::ViewBuilder::SpliceFallbackSeatWrites() != fallbacks_before) {
        std::fprintf(stderr,
                     "tick_snapshot_16: unexpected per-seat fallback\n");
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

/**
 * @brief Split probe of the join half: one template build plus 16 joins.
 *
 * Not the old `tick_snapshot_dump_16` metric: the old probe timed 16 dumps of
 * prebuilt documents, while this one also builds the template (mark, dump and
 * split) and only joins precomputed values. Quote it as "template + join",
 * never as the old dump number or as an end-to-end ratio.
 */
Sample BenchTickSnapshotDump() {
    TickFixture* fixture = Fixture();
    if (fixture == nullptr) return {"tick_snapshot_join_16", -1.0, -1.0, -1};
    const view::SnapshotOptions options;
    const auto base = fixture->builder->BuildSnapshotBase(options);
    std::vector<view::ViewBuilder::SeatValues> values;
    for (int seat = 0; seat < kSeats; ++seat) {
        values.push_back(fixture->builder->ComputeSeatValues(
            *base, fixture->viewers.at(seat), fixture->sinks.at(seat),
            options));
    }
    std::vector<double> ns;
    ns.reserve(kSnapshotIters);
    std::string scratch;
    scratch.reserve(65536);
    for (int iteration = 0; iteration < kSnapshotIters; ++iteration) {
        auto t0 = std::chrono::steady_clock::now();
        const view::ViewBuilder::SnapshotTemplate snapshot_template =
            fixture->builder->BuildSnapshotTemplate(*base);
        for (int seat = 0; seat < kSeats; ++seat) {
            fixture->builder->WriteSeatValues(
                snapshot_template, values.at(seat), fixture->viewers.at(seat),
                fixture->sinks.at(seat), options, scratch);
        }
        auto t1 = std::chrono::steady_clock::now();
        ns.push_back(std::chrono::duration<double, std::nano>(t1 - t0).count());
    }
    if (json::parse(scratch, nullptr, false).is_discarded()) {
        return {"tick_snapshot_join_16", -1.0, -1.0, -1};
    }
    return MakeSample("tick_snapshot_join_16", ns, 0);
}

/** Median of `values`, copied and sorted. */
double MedianOf(std::vector<double> values) {
    std::sort(values.begin(), values.end());
    return values.at(values.size() / 2);
}

/**
 * Recipient-count crossover: both serialisers, 1 to 16 seats, interleaved.
 *
 * A bot-heavy match binds one socket seat, so the template splice's fixed
 * cost is not repaid there. Three interleaved rounds (per-seat then splice,
 * reversed on alternate rounds) report the median tick per count; every
 * sample's bytes must equal the per-seat reference for that count. The
 * returned sample is `tick_snapshot_1`, the fast path a one-seat match takes.
 */
Sample BenchTickSnapshotCrossover() {
    TickFixture* fixture = Fixture();
    if (fixture == nullptr) return {"tick_snapshot_1", -1.0, -1.0, -1};
    const view::SnapshotOptions options;
    constexpr int kRounds = 3;
    const std::vector<int> counts = {1, 2, 4, 8, 16};
    std::vector<std::vector<double>> seat_medians(counts.size());
    std::vector<std::vector<double>> splice_medians(counts.size());
    std::vector<std::size_t> reference_bytes(counts.size(), 0);
    for (std::size_t index = 0; index < counts.size(); ++index) {
        for (int seat = 0; seat < counts[index]; ++seat) {
            reference_bytes[index] +=
                fixture->builder
                    ->BuildSnapshotUnshared(fixture->viewers.at(seat),
                                             fixture->sinks.at(seat), options)
                    .dump()
                    .size();
        }
    }

    std::string scratch;
    scratch.reserve(65536);
    bool bytes_ok = true;
    const auto measure = [&](std::size_t index, bool splice) -> double {
        std::vector<double> ns;
        ns.reserve(kSnapshotIters);
        for (int iteration = 0; iteration < kSnapshotIters; ++iteration) {
            std::size_t bytes = 0;
            auto t0 = std::chrono::steady_clock::now();
            const auto base = fixture->builder->BuildSnapshotBase(options);
            if (splice) {
                const view::ViewBuilder::SnapshotTemplate snapshot_template =
                    fixture->builder->BuildSnapshotTemplate(*base);
                for (int seat = 0; seat < counts[index]; ++seat) {
                    fixture->builder->WriteSeatSnapshot(
                        snapshot_template, fixture->viewers.at(seat),
                        fixture->sinks.at(seat), options, scratch);
                    bytes += scratch.size();
                }
            } else {
                for (int seat = 0; seat < counts[index]; ++seat) {
                    scratch = fixture->builder
                                  ->BuildSnapshot(*base,
                                                  fixture->viewers.at(seat),
                                                  fixture->sinks.at(seat),
                                                  options)
                                  .dump();
                    bytes += scratch.size();
                }
            }
            auto t1 = std::chrono::steady_clock::now();
            ns.push_back(
                std::chrono::duration<double, std::nano>(t1 - t0).count());
            bytes_ok = bytes_ok && bytes == reference_bytes[index];
        }
        return MedianOf(ns);
    };

    for (int round = 0; round < kRounds; ++round) {
        for (std::size_t index = 0; index < counts.size(); ++index) {
            const bool splice_first = round % 2 == 1;
            if (splice_first) {
                splice_medians[index].push_back(measure(index, true));
                seat_medians[index].push_back(measure(index, false));
            } else {
                seat_medians[index].push_back(measure(index, false));
                splice_medians[index].push_back(measure(index, true));
            }
        }
    }
    if (!bytes_ok) {
        std::fprintf(stderr,
                     "tick_snapshot_crossover: bytes differ from the reference\n");
        return {"tick_snapshot_1", -1.0, -1.0, -1};
    }

    std::fprintf(stderr,
                 "tick_snapshot_crossover (median of %d interleaved rounds, "
                 "%d ticks each, us, equal bytes)\n"
                 "recipients per-seat splice splice/per-seat bytes\n",
                 kRounds, kSnapshotIters);
    for (std::size_t index = 0; index < counts.size(); ++index) {
        const double seat = MedianOf(seat_medians[index]) / 1000.0;
        const double splice = MedianOf(splice_medians[index]) / 1000.0;
        std::fprintf(stderr, "%10d %8.1f %6.1f %8.2f %zu\n", counts[index],
                     seat, splice, splice / seat, reference_bytes[index]);
    }
    return MakeSample("tick_snapshot_1", seat_medians.front(), 0);
}

/** @brief One tick: every engine event prepared once, one body per seat. */
Sample BenchTickEvents() {
    TickFixture* fixture = Fixture();
    if (fixture == nullptr) return {"tick_events_16", -1.0, -1.0, -1};
    if (fixture->events.empty()) return {"tick_events_16", -1.0, -1.0, -1};
    std::vector<double> ns;
    ns.reserve(kEventIters);
    std::string scratch;
    scratch.reserve(65536);
    std::string body_frame;
    body_frame.reserve(4096);
    std::size_t bytes = 0;
    std::size_t packets = 0;
    std::size_t bodies = 0;
    std::size_t dumps = 0;
    for (int iteration = 0; iteration < kEventIters; ++iteration) {
        bytes = 0;
        packets = 0;
        bodies = 0;
        dumps = 0;
        auto t0 = std::chrono::steady_clock::now();
        for (const json& event : fixture->events) {
            const auto prepared = fixture->builder->PrepareEvent(event);
            const view::EventPacketFrame& frame =
                fixture->builder->EventFrame(*prepared);
            std::optional<json> last_body;
            for (int seat = 0; seat < kSeats; ++seat) {
                std::optional<json> body = fixture->builder->BuildEventBody(
                    *prepared, fixture->viewers.at(seat));
                if (!body.has_value()) continue;
                ++bodies;
                if (!last_body.has_value() || *last_body != *body) {
                    body_frame = body->dump();
                    last_body = std::move(body);
                    ++dumps;
                }
                view::EventSink& sink = fixture->sinks.at(seat);
                const uint32_t sequence = sink.NextSeq();
                const std::optional<uint32_t> cause = sink.CauseSequence(event);
                view::WriteEventPacket(frame, body_frame, sequence, cause,
                                       scratch);
                sink.TakeSequence(event);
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
    std::fprintf(stderr,
                 "tick_events_16: events=%zu packets=%zu bytes=%zu bodies=%zu "
                 "dumps=%zu\n",
                 fixture->events.size(), packets, bytes, bodies, dumps);
    return MakeSample("tick_events_16", ns, 0);
}

/** @brief Split probe: prepare + per-seat body, no envelope, no dump. */
Sample BenchTickEventsBuild() {
    TickFixture* fixture = Fixture();
    if (fixture == nullptr) return {"tick_events_build_16", -1.0, -1.0, -1};
    if (fixture->events.empty()) {
        return {"tick_events_build_16", -1.0, -1.0, -1};
    }
    std::vector<double> ns;
    ns.reserve(kEventIters);
    std::size_t bodies = 0;
    for (int iteration = 0; iteration < kEventIters; ++iteration) {
        bodies = 0;
        auto t0 = std::chrono::steady_clock::now();
        for (const json& event : fixture->events) {
            const auto prepared = fixture->builder->PrepareEvent(event);
            for (int seat = 0; seat < kSeats; ++seat) {
                if (fixture->builder
                        ->BuildEventBody(*prepared, fixture->viewers.at(seat))
                        .has_value()) {
                    ++bodies;
                }
            }
        }
        auto t1 = std::chrono::steady_clock::now();
        ns.push_back(std::chrono::duration<double, std::nano>(t1 - t0).count());
    }
    if (bodies == 0) return {"tick_events_build_16", -1.0, -1.0, -1};
    return MakeSample("tick_events_build_16", ns, 0);
}

/**
 * @brief Split probe: the envelope half only, over prebuilt per-seat bodies.
 *
 * One prepared event and one serialized body per seat are built outside the
 * timer, so the samples measure the per-recipient envelope write alone.
 */
Sample BenchTickEventsDump() {
    TickFixture* fixture = Fixture();
    if (fixture == nullptr) return {"tick_events_dump_16", -1.0, -1.0, -1};
    if (fixture->events.empty()) {
        return {"tick_events_dump_16", -1.0, -1.0, -1};
    }
    struct BuiltEvent {
        std::shared_ptr<const view::ViewBuilder::PreparedEvent> prepared;
        std::vector<std::string> bodies;
    };
    static std::vector<BuiltEvent> built;
    if (built.empty()) {
        for (const json& event : fixture->events) {
            BuiltEvent entry;
            entry.prepared = fixture->builder->PrepareEvent(event);
            for (int seat = 0; seat < kSeats; ++seat) {
                std::optional<json> body = fixture->builder->BuildEventBody(
                    *entry.prepared, fixture->viewers.at(seat));
                entry.bodies.push_back(
                    body.has_value() ? body->dump() : std::string());
            }
            built.push_back(std::move(entry));
        }
    }
    std::vector<double> ns;
    ns.reserve(kEventIters);
    std::string scratch;
    scratch.reserve(65536);
    std::size_t bytes = 0;
    for (int iteration = 0; iteration < kEventIters; ++iteration) {
        bytes = 0;
        uint32_t sequence = 0;
        auto t0 = std::chrono::steady_clock::now();
        for (const BuiltEvent& entry : built) {
            const view::EventPacketFrame& frame =
                fixture->builder->EventFrame(*entry.prepared);
            for (const std::string& body : entry.bodies) {
                if (body.empty()) continue;
                view::WriteEventPacket(frame, body, sequence, std::nullopt,
                                       scratch);
                bytes += scratch.size();
            }
            ++sequence;
        }
        auto t1 = std::chrono::steady_clock::now();
        ns.push_back(std::chrono::duration<double, std::nano>(t1 - t0).count());
    }
    if (bytes == 0) return {"tick_events_dump_16", -1.0, -1.0, -1};
    if (json::parse(scratch, nullptr, false).is_discarded()) {
        return {"tick_events_dump_16", -1.0, -1.0, -1};
    }
    return MakeSample("tick_events_dump_16", ns, 0);
}

struct Reg {
    Reg() {
        RegisterBench(BenchTickSnapshot);
        RegisterBench(BenchTickSnapshotBuild);
        RegisterBench(BenchTickSnapshotDump);
        RegisterBench(BenchTickSnapshotCrossover);
        RegisterBench(BenchTickEvents);
        RegisterBench(BenchTickEventsBuild);
        RegisterBench(BenchTickEventsDump);
    }
};
Reg kReg;

}  // namespace
