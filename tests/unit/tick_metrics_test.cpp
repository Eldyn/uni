#include <doctest/doctest.h>

#include <common/env.hpp>
#include <common/tick_metrics.hpp>
#include <transport/itimer_service.hpp>

#include <chrono>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

using uni::metrics::BucketHistogram;
using uni::metrics::SendOutcome;
using uni::metrics::TickMetrics;

namespace {

// INFO: the action histogram edges from the perf design, section 2.4.
const std::vector<uint64_t> kActionEdgesUs = {50,   100,  250,   500,   1000,
                                              2500, 5000, 10000, 25000, 50000};

// Records what Install arms, so the test can fire nothing and still check.
class FakeTimers : public ITimerService {
public:
    struct Armed {
        std::string key;
        int ms = 0;
        bool repeat = false;
    };

    void Schedule(const std::string& key, int ms, bool repeat,
                  std::function<void()> cb) override {
        armed.push_back({key, ms, repeat});
        callbacks.push_back(std::move(cb));
    }

    void Cancel(const std::string& key) override { cancelled.push_back(key); }

    std::vector<Armed> armed;
    std::vector<std::function<void()>> callbacks;
    std::vector<std::string> cancelled;
};

}  // namespace

TEST_CASE("BucketHistogram: a value lands in the first bucket whose edge holds it") {
    BucketHistogram histogram(kActionEdgesUs);
    histogram.Record(0);
    histogram.Record(50);   // edge is inclusive
    histogram.Record(51);
    histogram.Record(100);
    histogram.Record(49999);
    histogram.Record(50000);

    REQUIRE(histogram.Counts().size() == 11);
    CHECK(histogram.Counts()[0] == 2);   // 0, 50
    CHECK(histogram.Counts()[1] == 2);   // 51, 100
    CHECK(histogram.Counts()[9] == 2);   // 49999, 50000
    CHECK(histogram.Counts()[10] == 0);
    CHECK(histogram.Total() == 6);
}

TEST_CASE("BucketHistogram: a value past the last edge goes to +Inf") {
    BucketHistogram histogram(kActionEdgesUs);
    histogram.Record(50001);
    histogram.Record(9000000);

    CHECK(histogram.Counts()[10] == 2);
    CHECK(histogram.Max() == 9000000);
}

TEST_CASE("BucketHistogram: Reset zeroes counts, total and max") {
    BucketHistogram histogram(kActionEdgesUs);
    histogram.Record(70);
    histogram.Record(70000);
    histogram.Reset();

    for (uint64_t count : histogram.Counts()) CHECK(count == 0);
    CHECK(histogram.Total() == 0);
    CHECK(histogram.Max() == 0);
    histogram.Record(10);
    CHECK(histogram.Counts()[0] == 1);
}

TEST_CASE("TickMetrics: loop lag uses the 1..100 ms edges plus +Inf") {
    TickMetrics metrics(true);
    metrics.RecordLoopLag(0);
    metrics.RecordLoopLag(1);
    metrics.RecordLoopLag(3);
    metrics.RecordLoopLag(100);
    metrics.RecordLoopLag(101);

    const auto& counts = metrics.LoopLag().Counts();
    REQUIRE(counts.size() == 8);
    CHECK(counts[0] == 2);   // <= 1 ms
    CHECK(counts[2] == 1);   // <= 5 ms
    CHECK(counts[6] == 1);   // <= 100 ms
    CHECK(counts[7] == 1);   // +Inf
}

TEST_CASE("TickMetrics: the lag clamp floors a short gap at 0") {
    CHECK(TickMetrics::LagMsFromGap(0) == 0);
    CHECK(TickMetrics::LagMsFromGap(40) == 0);     // early fire
    CHECK(TickMetrics::LagMsFromGap(100) == 0);    // on time
    CHECK(TickMetrics::LagMsFromGap(350) == 250);  // 250 ms late
    CHECK(TickMetrics::LagMsFromGap(1000) == 900);
}

TEST_CASE("TickMetrics: send outcomes and the max buffered amount are counted") {
    TickMetrics metrics(true);
    metrics.RecordSend(SendOutcome::kSuccess, 10);
    metrics.RecordSend(SendOutcome::kSuccess, 4096);
    metrics.RecordSend(SendOutcome::kBackpressure, 900);
    metrics.RecordSend(SendOutcome::kDropped, 600000);

    CHECK(metrics.SendCount(SendOutcome::kSuccess) == 2);
    CHECK(metrics.SendCount(SendOutcome::kBackpressure) == 1);
    CHECK(metrics.SendCount(SendOutcome::kDropped) == 1);
    CHECK(metrics.MaxBuffered() == 600000);
}

TEST_CASE("TickMetrics: broadcast bytes group under the action kind in scope") {
    TickMetrics metrics(true);
    {
        TickMetrics::ActionScope scope(metrics, "match_play_card");
        metrics.RecordBroadcast(1000);
        metrics.RecordBroadcast(500);
    }
    metrics.RecordAction("match_play_card", 120);
    metrics.RecordBroadcast(200);   // outside any action

    const auto* played = metrics.Kind("match_play_card");
    REQUIRE(played != nullptr);
    CHECK(played->actions == 1);
    CHECK(played->broadcasts == 2);
    CHECK(played->state_bytes == 1500);
    const auto* other = metrics.Kind(TickMetrics::kNoAction);
    REQUIRE(other != nullptr);
    CHECK(other->broadcasts == 1);
    CHECK(other->state_bytes == 200);
}

TEST_CASE("TickMetrics: a nested ActionScope restores the outer kind") {
    TickMetrics metrics(true);
    {
        TickMetrics::ActionScope outer(metrics, "match_play_card");
        metrics.RecordBroadcast(10);
        {
            TickMetrics::ActionScope inner(metrics, "match_window_response");
            metrics.RecordBroadcast(20);
        }
        metrics.RecordBroadcast(30);
    }

    const auto* outer = metrics.Kind("match_play_card");
    REQUIRE(outer != nullptr);
    CHECK(outer->broadcasts == 2);
    CHECK(outer->state_bytes == 40);
    const auto* inner = metrics.Kind("match_window_response");
    REQUIRE(inner != nullptr);
    CHECK(inner->broadcasts == 1);
    CHECK(inner->state_bytes == 20);
}

TEST_CASE("TickMetrics: a TurnScope times the bot histogram and owns the kind") {
    TickMetrics metrics(true);
    {
        const TickMetrics::TurnScope turn(&metrics, "bot_turn");
        metrics.RecordBroadcast(700);
    }
    metrics.RecordBroadcast(11);

    CHECK(metrics.BotTurn().Total() == 1);
    CHECK(metrics.Action().Total() == 0);
    const auto* bot = metrics.Kind("bot_turn");
    REQUIRE(bot != nullptr);
    CHECK(bot->broadcasts == 1);
    CHECK(bot->state_bytes == 700);
    CHECK(metrics.Kind(TickMetrics::kNoAction)->broadcasts == 1);
}

TEST_CASE("TickMetrics: a TurnScope on null metrics records nothing") {
    TickMetrics metrics(true);
    {
        const TickMetrics::TurnScope turn(nullptr, "bot_turn");
        metrics.RecordBroadcast(700);
    }
    CHECK(metrics.BotTurn().Total() == 0);
}

TEST_CASE("TickMetrics: FormatAndReset prints the exact window then clears it") {
    TickMetrics metrics(true);
    metrics.RecordAction("match_draw_card", 75);
    metrics.RecordLoopLag(2);
    metrics.RecordSend(SendOutcome::kSuccess, 4096);
    metrics.AddBytesSent(1234);

    const std::string expected =
        "[Metrics] window=10s uni_match_tick_us{n=1 le50=0 le100=1 le250=0 "
        "le500=0 le1000=0 le2500=0 le5000=0 le10000=0 le25000=0 le50000=0 "
        "le+Inf=0 max=75} uni_bot_turn_us{n=0 le50=0 le100=0 le250=0 le500=0 "
        "le1000=0 le2500=0 le5000=0 le10000=0 le25000=0 le50000=0 le+Inf=0 "
        "max=0} uni_loop_lag_ms{n=1 le1=0 le2=1 le5=0 le10=0 le20=0 le50=0 "
        "le100=0 le+Inf=0 max=2} sends{ok=1 backpressure=0 dropped=0 "
        "max_buffered=4096 bytes=1234} "
        "kinds{match_draw_card:actions=1,broadcasts=0,state_bytes=0} "
        "uni_pass_burst_us{n=0 le50=0 le100=0 le250=0 le500=0 le1000=0 "
        "le2500=0 le5000=0 le10000=0 le25000=0 le50000=0 le+Inf=0 max=0} "
        "pass_actions{passes=0 max=0 actions=0}";
    CHECK(metrics.FormatAndReset() == expected);

    CHECK(metrics.Action().Total() == 0);
    CHECK(metrics.Action().Max() == 0);
    CHECK(metrics.BotTurn().Total() == 0);
    CHECK(metrics.LoopLag().Total() == 0);
    CHECK(metrics.SendCount(SendOutcome::kSuccess) == 0);
    CHECK(metrics.MaxBuffered() == 0);
    CHECK(metrics.BytesSent() == 0);
    CHECK(metrics.Kind("match_draw_card") == nullptr);
}

TEST_CASE("TickMetrics: FormatAndResetHistograms drops the send and lag fields") {
    TickMetrics metrics(true);
    metrics.RecordAction("soak_step", 60);

    const std::string line = metrics.FormatAndResetHistograms();
    CHECK(line.find("uni_match_tick_us{") != std::string::npos);
    CHECK(line.find("uni_bot_turn_us{") != std::string::npos);
    CHECK(line.find("kinds{soak_step:") != std::string::npos);
    CHECK(line.find("sends{") == std::string::npos);
    CHECK(line.find("uni_loop_lag_ms") == std::string::npos);
    CHECK(metrics.Action().Total() == 0);
}

TEST_CASE("TickMetrics: the disabled path records nothing") {
    TickMetrics metrics(false);
    {
        TickMetrics::ActionScope scope(metrics, "match_play_card");
        metrics.RecordBroadcast(1000);
    }
    {
        const TickMetrics::TurnScope turn(&metrics, "bot_turn");
        metrics.RecordBroadcast(1000);
    }
    metrics.RecordAction("match_play_card", 75);
    metrics.RecordLoopLag(5);
    metrics.RecordSend(SendOutcome::kDropped, 99);

    CHECK_FALSE(metrics.Enabled());
    CHECK(metrics.Action().Total() == 0);
    CHECK(metrics.BotTurn().Total() == 0);
    CHECK(metrics.LoopLag().Total() == 0);
    CHECK(metrics.SendCount(SendOutcome::kDropped) == 0);
    CHECK(metrics.MaxBuffered() == 0);
    CHECK(metrics.Kind("match_play_card") == nullptr);
    CHECK(metrics.BytesSent() == 0);
}

TEST_CASE("TickMetrics: Install arms nothing when off") {
    FakeTimers timers;
    TickMetrics metrics(false);
    TickMetrics::Install(timers, metrics);

    CHECK(timers.armed.empty());
    CHECK(timers.cancelled.empty());
}

TEST_CASE("TickMetrics: Install arms the 100 ms probe and the 10 s log when on") {
    FakeTimers timers;
    TickMetrics metrics(true);
    TickMetrics::Install(timers, metrics);

    REQUIRE(timers.armed.size() == 2);
    CHECK(timers.armed[0].key == "uni_loop_lag");
    CHECK(timers.armed[0].ms == 100);
    CHECK(timers.armed[0].repeat);
    CHECK(timers.armed[1].key == "uni_tick_metrics_log");
    CHECK(timers.armed[1].ms == 10000);
    CHECK(timers.armed[1].repeat);
}

TEST_CASE("TickMetrics: the loop lag probe records the clamped lateness") {
    FakeTimers timers;
    TickMetrics metrics(true);
    TickMetrics::Install(timers, metrics);
    REQUIRE(timers.armed.size() == 2);

    timers.callbacks[0]();
    CHECK(metrics.LoopLag().Total() == 1);
}

TEST_CASE("TickMetrics: Initialize reads the env at each call, never a cached first look") {
    Env::SetEnv("UNI_TICK_METRICS", "0");
    TickMetrics::Initialize();
    CHECK_FALSE(uni::metrics::g_tick_metrics_enabled);
    CHECK_FALSE(TickMetrics::Global().Enabled());

    // The real process reads the flag after Env::Load, so a value that
    // appears later must be seen; a static cached read keeps the first one.
    Env::SetEnv("UNI_TICK_METRICS", "1");
    TickMetrics::Initialize();
    CHECK(uni::metrics::g_tick_metrics_enabled);
    CHECK(TickMetrics::Global().Enabled());

    Env::SetEnv("UNI_TICK_METRICS", "");
    TickMetrics::Initialize();
    CHECK_FALSE(uni::metrics::g_tick_metrics_enabled);
    CHECK_FALSE(TickMetrics::Global().Enabled());
}

namespace {

using PassClock = std::chrono::steady_clock;

PassClock::time_point AtMicros(int64_t micros) {
    return PassClock::time_point{} + std::chrono::microseconds(micros);
}

}  // namespace

TEST_CASE("TickMetrics: first action opens a burst, later ones join it") {
    TickMetrics metrics(true);
    CHECK(metrics.NoteActionInPass(AtMicros(1000)));
    CHECK_FALSE(metrics.NoteActionInPass(AtMicros(1200)));
    CHECK_FALSE(metrics.NoteActionInPass(AtMicros(1300)));
    // Nothing is recorded until the close.
    CHECK(metrics.PassBurst().Total() == 0);

    metrics.ClosePass(AtMicros(1900));
    CHECK(metrics.PassBurst().Total() == 1);
    CHECK(metrics.PassBurst().Max() == 900);
    CHECK(metrics.PassBurst().Counts()[4] == 1);  // 900 <= le1000
    CHECK(metrics.PassActionsMax() == 3);
    CHECK(metrics.PassActionsTotal() == 3);
}

TEST_CASE("TickMetrics: a closed burst lets the next action open a new one") {
    TickMetrics metrics(true);
    CHECK(metrics.NoteActionInPass(AtMicros(0)));
    metrics.ClosePass(AtMicros(40));
    CHECK(metrics.NoteActionInPass(AtMicros(500)));
    CHECK_FALSE(metrics.NoteActionInPass(AtMicros(510)));
    metrics.ClosePass(AtMicros(30500));

    CHECK(metrics.PassBurst().Total() == 2);
    CHECK(metrics.PassBurst().Max() == 30000);
    CHECK(metrics.PassBurst().Counts()[0] == 1);   // 40 <= le50
    CHECK(metrics.PassBurst().Counts()[9] == 1);   // 30000 <= le50000
    CHECK(metrics.PassActionsMax() == 2);
    CHECK(metrics.PassActionsTotal() == 3);
}

TEST_CASE("TickMetrics: close without an open burst does nothing") {
    TickMetrics metrics(true);
    metrics.ClosePass(AtMicros(5000));
    CHECK(metrics.PassBurst().Total() == 0);
    CHECK(metrics.PassActionsMax() == 0);
    CHECK(metrics.PassActionsTotal() == 0);

    CHECK(metrics.NoteActionInPass(AtMicros(10)));
    metrics.ClosePass(AtMicros(20));
    metrics.ClosePass(AtMicros(9000));  // second close of the same burst
    CHECK(metrics.PassBurst().Total() == 1);
    CHECK(metrics.PassBurst().Max() == 10);
}

TEST_CASE("TickMetrics: a disabled probe opens nothing and records nothing") {
    TickMetrics metrics(false);
    CHECK_FALSE(metrics.NoteActionInPass(AtMicros(0)));
    metrics.ClosePass(AtMicros(100));
    CHECK(metrics.PassBurst().Total() == 0);
    CHECK(metrics.PassActionsTotal() == 0);
}

TEST_CASE("TickMetrics: pass fields reset per window, an open burst survives") {
    TickMetrics metrics(true);
    CHECK(metrics.NoteActionInPass(AtMicros(0)));
    metrics.ClosePass(AtMicros(100));
    CHECK(metrics.NoteActionInPass(AtMicros(200)));  // burst open at the log

    const std::string line = metrics.FormatAndReset();
    CHECK(line.find("uni_pass_burst_us{n=1 ") != std::string::npos);
    CHECK(line.find("pass_actions{passes=1 max=1 actions=1}") != std::string::npos);
    CHECK(metrics.PassBurst().Total() == 0);
    CHECK(metrics.PassActionsMax() == 0);

    // The open burst still counts in the next window; a second action joins
    // it, so no second defer is owed.
    CHECK_FALSE(metrics.NoteActionInPass(AtMicros(210)));
    metrics.ClosePass(AtMicros(300));
    CHECK(metrics.PassBurst().Total() == 1);
    CHECK(metrics.PassActionsMax() == 2);
}

TEST_CASE("TickMetrics: the soak histogram line has no pass fields") {
    TickMetrics metrics(true);
    CHECK(metrics.NoteActionInPass(AtMicros(0)));
    metrics.ClosePass(AtMicros(10));
    const std::string line = metrics.FormatAndResetHistograms();
    CHECK(line.find("uni_pass_burst_us") == std::string::npos);
    CHECK(line.find("pass_actions") == std::string::npos);
}

TEST_CASE("TickMetrics: a bot turn opens a pass burst and a client action joins it") {
    TickMetrics metrics(true);
    int queued = 0;
    metrics.SetPassCloser([&queued] { ++queued; });

    // The turn is the first action of its pass: it opens the burst and owes
    // the one close.
    {
        const TickMetrics::TurnScope turn(&metrics, "bot_turn");
    }
    CHECK(queued == 1);

    // A client action handled in the same pass joins the open burst: two
    // actions total, still one close.
    CHECK_FALSE(metrics.NoteActionInPass(AtMicros(200)));
    CHECK(queued == 1);
    metrics.ClosePass(AtMicros(900));

    CHECK(metrics.PassBurst().Total() == 1);
    CHECK(metrics.PassActionsMax() == 2);
    CHECK(metrics.PassActionsTotal() == 2);
}

TEST_CASE("TickMetrics: a client action and the turn it arms are two actions") {
    TickMetrics metrics(true);
    int queued = 0;
    metrics.SetPassCloser([&queued] { ++queued; });

    // The router owns the client action's count.
    CHECK(metrics.NoteActionInPass(AtMicros(0)));
    metrics.ClosePass(AtMicros(100));

    // The timer it armed fires in a later pass: TurnScope owns that count.
    {
        const TickMetrics::TurnScope turn(&metrics, "bot_turn");
    }
    CHECK(queued == 2);
    metrics.ClosePass(AtMicros(200));

    CHECK(metrics.PassBurst().Total() == 2);
    CHECK(metrics.PassActionsMax() == 1);
    CHECK(metrics.PassActionsTotal() == 2);
}

TEST_CASE("TickMetrics: a loop with no action queues no close") {
    TickMetrics metrics(true);
    int queued = 0;
    metrics.SetPassCloser([&queued] { ++queued; });

    metrics.RecordAction("match_snapshot_request", 20);
    metrics.RecordLoopLag(1);
    CHECK(queued == 0);
    CHECK(metrics.PassBurst().Total() == 0);
}

TEST_CASE("TickMetrics: a disabled probe queues no close from a turn") {
    TickMetrics metrics(false);
    int queued = 0;
    metrics.SetPassCloser([&queued] { ++queued; });

    {
        const TickMetrics::TurnScope turn(&metrics, "bot_turn");
    }
    CHECK(queued == 0);
    CHECK(metrics.PassActionsTotal() == 0);
}
