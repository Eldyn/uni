// tests/perf/bench_payload.cpp
// Wire-payload measurement: the `defs` table and one mid-match 16-seat
// snapshot, broken down by top-level key, with the most repeated tokens and
// the per-seat snapshot delta. Reads the shipped `uni` mod from the working
// directory, so run it from the repo root.
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include <match/engine/match_assembler.hpp>
#include <match/engine/match_instance.hpp>
#include <match/modload/mod_loader.hpp>
#include <match/modload/semantic_validator.hpp>
#include <match/server/bot_policy.hpp>
#include <match/server/match_session.hpp>
#include <match/timers.hpp>
#include <match/view/defs_builder.hpp>
#include <match/view/view_util.hpp>
#include <transport/ibroadcaster.hpp>

#include "bench.hpp"

namespace {
using match::engine::MatchAssembler;
using match::engine::MatchAssemblyOptions;
using match::engine::MatchInstance;
using match::engine::MatchPlayerSpec;
using match::modload::DeckDef;
using match::modload::LoadedMod;
using match::server::HeuristicBotPolicy;
using match::server::MatchSession;
using nlohmann::json;

constexpr const char* kDeckId = "uni:classic";
constexpr int kSeats = 16;
constexpr int kSteps = 16;
constexpr int64_t kStalledStepMs = 1000;
constexpr std::size_t kMinTokenLength = 8;
constexpr std::size_t kTopRepeats = 15;

class RecordingBroadcaster : public IBroadcaster {
public:
    bool recording = false;
    std::unordered_map<AppWebSocket*, std::vector<std::string>> frames;

    bool Send(AppWebSocket* socket, const std::string& message,
              uWS::OpCode = uWS::OpCode::TEXT, bool = true,
              bool = false) override {
        if (recording) frames[socket].push_back(message);
        return true;
    }
    void Publish(const std::string&, const std::string&, uWS::OpCode = uWS::OpCode::TEXT,
                 bool = true) override {}
    void Subscribe(AppWebSocket*, const std::string&) override {}
    void Unsubscribe(AppWebSocket*, const std::string&) override {}
};

struct FakeClock {
    int64_t now = 0;
    match::NowMs Fn() {
        return [this]() { return now; };
    }
};

AppWebSocket* SocketOf(std::size_t index) {
    return reinterpret_cast<AppWebSocket*>(static_cast<std::uintptr_t>(0x900 + index));
}

std::vector<std::pair<std::string, std::size_t>> KeyBytes(const json& object) {
    std::vector<std::pair<std::string, std::size_t>> rows;
    if (!object.is_object()) return rows;
    for (auto it = object.begin(); it != object.end(); ++it) {
        rows.emplace_back(it.key(), it.value().dump().size());
    }
    std::sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) {
        if (a.second != b.second) return a.second > b.second;
        return a.first < b.first;
    });
    return rows;
}

bool TokenChar(unsigned char value) {
    return std::isalnum(value) != 0 || value == '_' || value == ':' || value == '.'
           || value == '-';
}

std::map<std::string, int> TokenCounts(const std::string& text) {
    std::map<std::string, int> counts;
    std::size_t index = 0;
    while (index < text.size()) {
        if (!TokenChar(static_cast<unsigned char>(text[index]))) {
            ++index;
            continue;
        }
        const std::size_t start = index;
        while (index < text.size() && TokenChar(static_cast<unsigned char>(text[index])))
            ++index;
        if (index - start >= kMinTokenLength) ++counts[text.substr(start, index - start)];
    }
    return counts;
}

void PrintRepeats(const char* label, const std::string& text) {
    const std::map<std::string, int> counts = TokenCounts(text);
    std::size_t all_bytes = 0;
    std::size_t unique_bytes = 0;
    std::size_t occurrences = 0;
    for (const auto& [token, count] : counts) {
        all_bytes += token.size() * static_cast<std::size_t>(count);
        unique_bytes += token.size();
        occurrences += static_cast<std::size_t>(count);
    }
    // Upper bound for a string table: each distinct token once plus a 2-byte
    // reference per occurrence.
    const std::size_t references = occurrences > counts.size() ? occurrences - counts.size() : 0;
    std::printf("%s_token_bytes_total=%zu %s_token_bytes_unique=%zu %s_token_dictionary_saved=%zu\n",
                label, all_bytes, label, unique_bytes, label,
                all_bytes - unique_bytes - references * 2);
    std::vector<std::pair<std::string, int>> rows;
    for (const auto& [token, count] : counts) {
        if (count > 1) rows.emplace_back(token, count);
    }
    std::sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) {
        if (a.second != b.second) return a.second > b.second;
        if (a.first.size() != b.first.size()) return a.first.size() > b.first.size();
        return a.first < b.first;
    });
    if (rows.size() > kTopRepeats) rows.resize(kTopRepeats);
    int rank = 0;
    for (const auto& [token, count] : rows) {
        ++rank;
        std::printf("%s_repeat rank=%d count=%d bytes=%zu token=%s\n", label, rank, count,
                    token.size() * static_cast<std::size_t>(count), token.c_str());
    }
}

std::size_t ChangedSpan(const std::string& before, const std::string& after) {
    std::size_t prefix = 0;
    const std::size_t limit = std::min(before.size(), after.size());
    while (prefix < limit && before[prefix] == after[prefix]) ++prefix;
    std::size_t suffix = 0;
    while (suffix < limit - prefix
           && before[before.size() - 1 - suffix] == after[after.size() - 1 - suffix])
        ++suffix;
    return after.size() - prefix - suffix;
}

std::size_t MatchedTokenBytes(const std::string& before, const std::string& after) {
    const std::map<std::string, int> previous = TokenCounts(before);
    const std::map<std::string, int> current = TokenCounts(after);
    std::size_t matched = 0;
    for (const auto& [token, count] : current) {
        const auto it = previous.find(token);
        if (it == previous.end()) continue;
        matched += token.size() * static_cast<std::size_t>(std::min(count, it->second));
    }
    return matched;
}

bool BotsAct(MatchSession& session, HeuristicBotPolicy& policy) {
    bool acted = false;
    const std::optional<json> pending = session.Engine().PendingInput();
    if (pending.has_value()) {
        const std::string target =
            match::view::ResolvePlayer(session.Engine(), pending->value("target", json()));
        if (!target.empty()) acted = match::server::BotStep(session, policy, target);
    } else if (session.Engine().WindowOpen()) {
        const json open_window = session.Engine().ExportWindow();
        for (const json& responder : open_window.value("responders", json::array())) {
            if (!responder.is_string()) continue;
            acted = match::server::BotStep(session, policy, responder.get<std::string>())
                    || acted;
        }
    } else {
        const std::string current = session.Engine().GetCurrentPlayerUsername();
        if (!current.empty()) acted = match::server::BotStep(session, policy, current);
    }
    return acted;
}

std::string LastFrame(RecordingBroadcaster& broadcaster, AppWebSocket* socket) {
    const auto it = broadcaster.frames.find(socket);
    if (it == broadcaster.frames.end() || it->second.empty()) return std::string();
    return it->second.back();
}

Sample BenchPayload() {
    auto load = match::modload::ScanModsDirectory("mods");
    if (!load.ok()) {
        std::fprintf(stderr, "payload: cannot load mods under .\n");
        return {"payload", -1.0, -1.0, -1, 0, false};
    }
    const match::modload::SemanticValidator validator("contract/schemas");
    match::modload::ValidateLoadedMods(load, validator);
    if (!load.ok()) {
        std::fprintf(stderr, "payload: shipped mods failed validation\n");
        return {"payload", -1.0, -1.0, -1, 0, false};
    }
    std::vector<LoadedMod> mods = std::move(load.mods);
    DeckDef deck;
    for (const LoadedMod& mod : mods) {
        for (const DeckDef& candidate : mod.decks) {
            if (candidate.deck_id == kDeckId) deck = candidate;
        }
    }
    if (deck.deck_id.empty()) {
        std::fprintf(stderr, "payload: deck %s not found\n", kDeckId);
        return {"payload", -1.0, -1.0, -1, 0, false};
    }

    auto prepared = MatchAssembler::PrepareContent(mods, deck);
    if (!prepared.ok()) {
        std::fprintf(stderr, "payload: PrepareContent failed\n");
        return {"payload", -1.0, -1.0, -1, 0, false};
    }
    const json defs = match::view::DefsBuilder::Build(*prepared.content, mods);
    const std::string defs_dump = defs.dump();
    std::printf("payload_defs_bytes=%zu\n", defs_dump.size());
    for (const auto& [key, bytes] : KeyBytes(defs)) {
        std::printf("defs_key %s=%zu\n", key.c_str(), bytes);
    }
    PrintRepeats("defs", defs_dump);

    MatchAssemblyOptions options;
    options.seed = 7;
    MatchSession::SocketMap sockets;
    std::vector<AppWebSocket*> seat_sockets;
    for (int seat = 0; seat < kSeats; ++seat) {
        MatchPlayerSpec spec;
        spec.username = "bot" + std::to_string(seat);
        options.players.push_back(spec);
        AppWebSocket* socket = SocketOf(static_cast<std::size_t>(seat));
        seat_sockets.push_back(socket);
        sockets[spec.username] = socket;
    }
    auto shared_mods = std::make_shared<const std::vector<LoadedMod>>(mods);
    auto assembly = MatchAssembler::Assemble(prepared.content, deck, options);
    if (!assembly.ok()) {
        std::fprintf(stderr, "payload: Assemble failed\n");
        return {"payload", -1.0, -1.0, -1, 0, false};
    }
    FakeClock clock;
    match::WindowConfig window;
    window.window_ms = 7000;
    window.mode = match::WindowMode::kFixed;
    auto engine =
        std::make_unique<MatchInstance>(std::move(assembly.assembly), window, clock.Fn());
    MatchSession session(std::move(engine), shared_mods, sockets);
    RecordingBroadcaster broadcaster;
    session.EmitMatchStart(broadcaster);
    session.BroadcastSnapshot(broadcaster);

    HeuristicBotPolicy policy(7 * 31 + 1);
    for (int step = 0; step < kSteps; ++step) {
        if (!BotsAct(session, policy)) clock.now += kStalledStepMs;
        session.Tick();
        session.EmitEvents(broadcaster);
    }

    std::vector<std::string> frames;
    for (int tick = 0; tick < 3; ++tick) {
        broadcaster.frames.clear();
        broadcaster.recording = true;
        session.BroadcastSnapshot(broadcaster);
        broadcaster.recording = false;
        frames.push_back(LastFrame(broadcaster, seat_sockets[0]));
        if (!BotsAct(session, policy)) clock.now += kStalledStepMs;
        session.Tick();
        session.EmitEvents(broadcaster);
    }
    if (frames.empty() || frames[0].empty()) {
        std::fprintf(stderr, "payload: no snapshot captured\n");
        return {"payload", -1.0, -1.0, -1, 0, false};
    }

    const std::string& frame = frames[0];
    std::printf("payload_snapshot_bytes=%zu seats=%d\n", frame.size(), kSeats);
    const json snapshot = json::parse(frame, nullptr, false);
    if (!snapshot.is_discarded()) {
        for (const auto& [key, bytes] : KeyBytes(snapshot)) {
            std::printf("snapshot_key %s=%zu\n", key.c_str(), bytes);
        }
        if (snapshot.contains("match_state") && snapshot["match_state"].is_object()) {
            for (const auto& [key, bytes] : KeyBytes(snapshot["match_state"])) {
                std::printf("snapshot_state_key %s=%zu\n", key.c_str(), bytes);
            }
        }
    }
    PrintRepeats("snapshot", frame);

    std::vector<std::string> seat_frames;
    std::vector<std::size_t> sizes;
    broadcaster.frames.clear();
    broadcaster.recording = true;
    session.BroadcastSnapshot(broadcaster);
    broadcaster.recording = false;
    for (AppWebSocket* socket : seat_sockets) {
        seat_frames.push_back(LastFrame(broadcaster, socket));
        sizes.push_back(seat_frames.back().size());
    }
    std::size_t distinct = 0;
    for (std::size_t index = 0; index < seat_frames.size(); ++index) {
        if (std::find(seat_frames.begin(), seat_frames.begin() + index, seat_frames[index])
            == seat_frames.begin() + index)
            ++distinct;
    }
    const std::string& seat0 = seat_frames[0];
    const std::string& seat1 = seat_frames[1];
    const long delta = static_cast<long>(seat0.size()) - static_cast<long>(seat1.size());
    std::printf(
        "snapshot_viewers_equal=%s sextets=s0:%zu,s1:%zu bytes_delta=%ld "
        "changed_bytes=%zu distinct_frames=%zu/%d min_bytes=%zu max_bytes=%zu\n",
        seat0 == seat1 ? "yes" : "no", seat0.size(), seat1.size(), delta,
        ChangedSpan(seat0, seat1), distinct, kSeats,
        *std::min_element(sizes.begin(), sizes.end()),
        *std::max_element(sizes.begin(), sizes.end()));
    for (std::size_t index = 1; index < frames.size(); ++index) {
        std::printf("snapshot_tick_delta tick=%zu changed_bytes=%zu matched_token_bytes=%zu\n",
                    index, ChangedSpan(frames[index - 1], frames[index]),
                    MatchedTokenBytes(frames[index - 1], frames[index]));
    }
    return {"payload", -1.0, -1.0, 0, 0, false};
}

struct Reg {
    Reg() { RegisterBenchNamed("payload", BenchPayload); }
};
Reg kReg;
}  // namespace
