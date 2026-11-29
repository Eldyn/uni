#pragma once
#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

class ITimerService;

namespace uni::metrics {

// Result of one `ws->send`: the uWS status, plus the guard drop.
enum class SendOutcome : std::size_t { kSuccess, kBackpressure, kDropped };

// `UNI_TICK_METRICS`, set once by `TickMetrics::Initialize()` after
// `Env::Load`. The hot paths read it directly: one load, one branch, no call.
inline bool g_tick_metrics_enabled = false;

// Fixed-edge histogram: plain counters, loop thread only, no atomics.
// Edges are inclusive upper bounds; one extra bucket (+Inf) takes everything
// above the last edge. Tracks the max value of the window.
class BucketHistogram {
public:
    explicit BucketHistogram(std::vector<uint64_t> upper_edges);

    void Record(uint64_t value);
    void Reset();

    const std::vector<uint64_t>& Edges() const { return edges_; }
    const std::vector<uint64_t>& Counts() const { return counts_; }
    uint64_t Total() const { return total_; }
    uint64_t Max() const { return max_; }

    // `n=3 le50=3 le100=1 ... le+Inf=0 max=...` for the window log. The
    // counts are per bucket, not cumulative: a value lands once, in the first
    // bucket whose edge holds it.
    std::string Format() const;

private:
    std::vector<uint64_t> edges_;
    std::vector<uint64_t> counts_;
    uint64_t total_ = 0;
    uint64_t max_ = 0;
};

// Per action kind totals for one log window.
struct KindStats {
    uint64_t actions = 0;
    uint64_t broadcasts = 0;
    // Payload bytes of the match_state snapshots this kind caused: the
    // BroadcastSnapshot fan-out, uncompressed, dropped frames excluded.
    // Events frames and a snapshot_request answer count elsewhere.
    uint64_t state_bytes = 0;
};

// Env-gated server metrics, read and written on the uWS loop thread only:
// `UwsBroadcaster::Send` and `FormatAndReset` must not run on another thread.
// Every Record* call returns at once when disabled, so the off path costs one
// predicted branch and no clock read.
class TickMetrics {
public:
    // Bucket label for broadcasts that no client action caused.
    static constexpr const char* kNoAction = "(no_action)";

    explicit TickMetrics(bool enabled);

    // Reads `UNI_TICK_METRICS`, once, after `Env::Load`. One INFO line when
    // on, silent when off.
    static void Initialize();
    // The production instance, gated by the flag read in Initialize().
    static TickMetrics& Global();
    // `Global()` when the flag is on, else nullptr, without touching Global().
    static TickMetrics* MaybeGlobal();

    bool Enabled() const { return enabled_; }

    void RecordAction(std::string_view kind, uint64_t micros);
    void RecordLoopLag(uint64_t millis);
    void RecordSend(SendOutcome outcome, uint64_t buffered_bytes);
    // One state broadcast of `bytes` total, grouped by the current kind.
    void RecordBroadcast(uint64_t bytes);
    void AddBytesSent(uint64_t bytes);

    // Pass-burst probe. A burst is the actions handled inside one uWS loop
    // pass: the router counts a client action, TurnScope counts a timer turn
    // (bot, AFK, window tick). No action runs through both paths, so none is
    // counted twice. The first action opens the burst and queues exactly one
    // close through the installed closer; later actions join it. Returns true
    // when this call opened it. Disabled: false, nothing recorded, no call.
    bool NoteActionInPass(std::chrono::steady_clock::time_point now);
    // The closer owns the defer: it runs `ClosePass` after the loop pass's
    // handlers, once per burst. Unset (a harness with no loop): nothing is
    // queued, so an idle loop is never woken.
    void SetPassCloser(std::function<void()> queue_close);
    // Closes the open burst: its duration goes to `uni_pass_burst_us`, its
    // action count to `pass_actions`. No open burst: does nothing.
    void ClosePass(std::chrono::steady_clock::time_point now);

    // Marks the action kind that owns broadcasts made in its scope.
    class ActionScope {
    public:
        ActionScope(TickMetrics& metrics, std::string_view kind);
        ~ActionScope();
        ActionScope(const ActionScope&) = delete;
        ActionScope& operator=(const ActionScope&) = delete;

    private:
        TickMetrics& metrics_;
        std::string_view previous_;
    };

    // One timer-driven turn: its time goes to `uni_bot_turn_us` and its
    // broadcasts to `kind`. Null metrics means off: no clock read. The span
    // covers everything the fire does, including the nested OnTurnStarted
    // arming and the AFK log line. The turn is also one action of its loop
    // pass, so the constructor notes it in the pass burst.
    class TurnScope {
    public:
        TurnScope(TickMetrics* metrics, std::string_view kind);
        ~TurnScope();
        TurnScope(const TurnScope&) = delete;
        TurnScope& operator=(const TurnScope&) = delete;

    private:
        TickMetrics* metrics_;
        std::string_view previous_;
        std::chrono::steady_clock::time_point started_;
    };

    const BucketHistogram& Action() const { return action_; }
    const BucketHistogram& BotTurn() const { return bot_turn_; }
    const BucketHistogram& LoopLag() const { return loop_lag_; }
    const BucketHistogram& PassBurst() const { return pass_burst_; }
    uint64_t PassActionsMax() const { return pass_actions_max_; }
    uint64_t PassActionsTotal() const { return pass_actions_total_; }
    uint64_t SendCount(SendOutcome outcome) const;
    uint64_t MaxBuffered() const { return max_buffered_; }
    uint64_t BytesSent() const { return bytes_sent_; }
    const KindStats* Kind(std::string_view kind) const;

    // Lateness of one loop-lag fire from the gap between two fires:
    // `max(0, gap - 100 ms)`. The probe callback itself is excluded; an
    // earlier timer in the same loop pass is included.
    static uint64_t LagMsFromGap(int64_t gap_ms);

    // One INFO line for the window, then every counter resets.
    std::string FormatAndReset();
    // The two action histograms and the kind table only, then a reset. For a
    // harness with no server send path and no lag probe (uni_soak), so it
    // prints no counter that is always zero by construction.
    std::string FormatAndResetHistograms();

    // Arms the 100 ms lag probe and the 10 s log line. No-op when disabled,
    // so an off server schedules nothing.
    static void Install(ITimerService& timers, TickMetrics& metrics);

private:
    void Reset();
    KindStats& FindOrAdd(std::string_view kind);
    std::string FormatWindow(bool with_sends) const;

    bool enabled_;
    BucketHistogram action_;
    BucketHistogram bot_turn_;
    BucketHistogram loop_lag_;
    BucketHistogram pass_burst_;
    uint64_t pass_actions_max_ = 0;
    uint64_t pass_actions_total_ = 0;
    // Open burst: survives a window reset, so its close lands in the next one.
    bool burst_open_ = false;
    uint64_t burst_actions_ = 0;
    std::chrono::steady_clock::time_point burst_opened_;
    std::function<void()> queue_pass_close_;
    std::array<uint64_t, 3> send_counts_{};
    uint64_t max_buffered_ = 0;
    uint64_t bytes_sent_ = 0;
    std::string_view current_kind_ = kNoAction;
    std::map<std::string, KindStats, std::less<>> kinds_;
};

}  // namespace uni::metrics
