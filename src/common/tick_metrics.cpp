#include <common/tick_metrics.hpp>

#include <common/env.hpp>
#include <logger.hpp>
#include <transport/itimer_service.hpp>

#include <algorithm>
#include <chrono>
#include <memory>
#include <utility>

namespace uni::metrics {

namespace {

constexpr int kLagProbeMs = 100;
constexpr int kLogWindowMs = 10000;

std::vector<uint64_t> ActionEdgesMicros() {
    return {50, 100, 250, 500, 1000, 2500, 5000, 10000, 25000, 50000};
}

std::vector<uint64_t> LoopLagEdgesMillis() { return {1, 2, 5, 10, 20, 50, 100}; }

}  // namespace

BucketHistogram::BucketHistogram(std::vector<uint64_t> upper_edges)
    : edges_(std::move(upper_edges)), counts_(edges_.size() + 1, 0) {}

void BucketHistogram::Record(uint64_t value) {
    const auto edge = std::lower_bound(edges_.begin(), edges_.end(), value);
    ++counts_[static_cast<std::size_t>(edge - edges_.begin())];
    ++total_;
    max_ = std::max(max_, value);
}

void BucketHistogram::Reset() {
    std::fill(counts_.begin(), counts_.end(), uint64_t{0});
    total_ = 0;
    max_ = 0;
}

std::string BucketHistogram::Format() const {
    std::string out = "n=" + std::to_string(total_);
    for (std::size_t bucket = 0; bucket < counts_.size(); ++bucket) {
        out += bucket < edges_.size() ? " le" + std::to_string(edges_[bucket])
                                      : std::string(" le+Inf");
        out += "=" + std::to_string(counts_[bucket]);
    }
    out += " max=" + std::to_string(max_);
    return out;
}

TickMetrics::TickMetrics(bool enabled)
    : enabled_(enabled),
      action_(ActionEdgesMicros()),
      bot_turn_(ActionEdgesMicros()),
      loop_lag_(LoopLagEdgesMillis()),
      pass_burst_(ActionEdgesMicros()) {}

void TickMetrics::Initialize() {
    g_tick_metrics_enabled = Env::Flag("UNI_TICK_METRICS");
    Global().enabled_ = g_tick_metrics_enabled;
    if (!g_tick_metrics_enabled) return;
    Logger::Info("[Metrics] UNI_TICK_METRICS on: 100 ms loop lag probe, 10 s window line");
}

TickMetrics& TickMetrics::Global() {
    static TickMetrics metrics(g_tick_metrics_enabled);
    return metrics;
}

TickMetrics* TickMetrics::MaybeGlobal() {
    return g_tick_metrics_enabled ? &Global() : nullptr;
}

void TickMetrics::RecordAction(std::string_view kind, uint64_t micros) {
    if (!enabled_) return;
    action_.Record(micros);
    ++FindOrAdd(kind).actions;
}

void TickMetrics::RecordLoopLag(uint64_t millis) {
    if (!enabled_) return;
    loop_lag_.Record(millis);
}

void TickMetrics::RecordSend(SendOutcome outcome, uint64_t buffered_bytes) {
    if (!enabled_) return;
    ++send_counts_[static_cast<std::size_t>(outcome)];
    max_buffered_ = std::max(max_buffered_, buffered_bytes);
}

void TickMetrics::RecordBroadcast(uint64_t bytes) {
    if (!enabled_) return;
    KindStats& stats = FindOrAdd(current_kind_);
    ++stats.broadcasts;
    stats.state_bytes += bytes;
}

void TickMetrics::AddBytesSent(uint64_t bytes) {
    if (!enabled_) return;
    bytes_sent_ += bytes;
}

bool TickMetrics::NoteActionInPass(std::chrono::steady_clock::time_point now) {
    if (!enabled_) return false;
    ++burst_actions_;
    if (burst_open_) return false;
    burst_open_ = true;
    burst_opened_ = now;
    if (queue_pass_close_) queue_pass_close_();
    return true;
}

void TickMetrics::SetPassCloser(std::function<void()> queue_close) {
    queue_pass_close_ = std::move(queue_close);
}

void TickMetrics::ClosePass(std::chrono::steady_clock::time_point now) {
    if (!enabled_ || !burst_open_) return;
    const auto micros =
        std::chrono::duration_cast<std::chrono::microseconds>(now - burst_opened_)
            .count();
    pass_burst_.Record(static_cast<uint64_t>(std::max<int64_t>(0, micros)));
    pass_actions_max_ = std::max(pass_actions_max_, burst_actions_);
    pass_actions_total_ += burst_actions_;
    burst_open_ = false;
    burst_actions_ = 0;
}

KindStats& TickMetrics::FindOrAdd(std::string_view kind) {
    const auto found = kinds_.find(kind);
    if (found != kinds_.end()) return found->second;
    return kinds_.emplace(kind, KindStats{}).first->second;
}

TickMetrics::ActionScope::ActionScope(TickMetrics& metrics, std::string_view kind)
    : metrics_(metrics), previous_(metrics.current_kind_) {
    if (metrics_.enabled_) metrics_.current_kind_ = kind;
}

TickMetrics::ActionScope::~ActionScope() {
    if (metrics_.enabled_) metrics_.current_kind_ = previous_;
}

TickMetrics::TurnScope::TurnScope(TickMetrics* metrics, std::string_view kind)
    : metrics_(metrics != nullptr && metrics->enabled_ ? metrics : nullptr),
      previous_(metrics_ == nullptr ? std::string_view() : metrics_->current_kind_),
      started_() {
    if (metrics_ == nullptr) return;
    metrics_->current_kind_ = kind;
    started_ = std::chrono::steady_clock::now();
    // INFO: a timer turn never passes the router, so the turn itself is the
    //       one action the pass counts for it.
    metrics_->NoteActionInPass(started_);
}

TickMetrics::TurnScope::~TurnScope() {
    if (metrics_ == nullptr) return;
    metrics_->current_kind_ = previous_;
    const auto micros = std::chrono::duration_cast<std::chrono::microseconds>(
                            std::chrono::steady_clock::now() - started_)
                            .count();
    metrics_->bot_turn_.Record(static_cast<uint64_t>(micros));
}

uint64_t TickMetrics::SendCount(SendOutcome outcome) const {
    return send_counts_[static_cast<std::size_t>(outcome)];
}

const KindStats* TickMetrics::Kind(std::string_view kind) const {
    const auto found = kinds_.find(kind);
    return found == kinds_.end() ? nullptr : &found->second;
}

uint64_t TickMetrics::LagMsFromGap(int64_t gap_ms) {
    return static_cast<uint64_t>(std::max<int64_t>(0, gap_ms - kLagProbeMs));
}

void TickMetrics::Reset() {
    action_.Reset();
    bot_turn_.Reset();
    loop_lag_.Reset();
    pass_burst_.Reset();
    pass_actions_max_ = 0;
    pass_actions_total_ = 0;
    send_counts_.fill(0);
    max_buffered_ = 0;
    bytes_sent_ = 0;
    kinds_.clear();
}

std::string TickMetrics::FormatWindow(bool with_sends) const {
    std::string line = "[Metrics] window=" + std::to_string(kLogWindowMs / 1000) +
                       "s uni_match_tick_us{" + action_.Format() +
                       "} uni_bot_turn_us{" + bot_turn_.Format() + "}";
    if (with_sends) {
        line += " uni_loop_lag_ms{" + loop_lag_.Format() + "} sends{ok=" +
                std::to_string(SendCount(SendOutcome::kSuccess)) +
                " backpressure=" +
                std::to_string(SendCount(SendOutcome::kBackpressure)) +
                " dropped=" + std::to_string(SendCount(SendOutcome::kDropped)) +
                " max_buffered=" + std::to_string(max_buffered_) +
                " bytes=" + std::to_string(bytes_sent_) + "}";
    }
    line += " kinds{";
    bool first = true;
    for (const auto& [kind, stats] : kinds_) {
        if (!first) line += ";";
        first = false;
        line += kind + ":actions=" + std::to_string(stats.actions) +
                ",broadcasts=" + std::to_string(stats.broadcasts) +
                ",state_bytes=" + std::to_string(stats.state_bytes);
    }
    line += "}";
    if (with_sends) {
        // INFO: after kinds{}, so every older field keeps its place.
        line += " uni_pass_burst_us{" + pass_burst_.Format() +
                "} pass_actions{passes=" + std::to_string(pass_burst_.Total()) +
                " max=" + std::to_string(pass_actions_max_) +
                " actions=" + std::to_string(pass_actions_total_) + "}";
    }
    return line;
}

std::string TickMetrics::FormatAndReset() {
    std::string line = FormatWindow(true);
    Reset();
    return line;
}

std::string TickMetrics::FormatAndResetHistograms() {
    std::string line = FormatWindow(false);
    Reset();
    return line;
}

void TickMetrics::Install(ITimerService& timers, TickMetrics& metrics) {
    if (!metrics.enabled_) return;
    // INFO: one sample per fired period. `gap - 100 ms` is the lateness of
    //       this fire: it excludes the probe callback itself (trivial) and
    //       includes any earlier timer in the same loop pass. It is not a
    //       count of missed ticks. With a timerfd the expirations coalesce,
    //       so a 1 s stall gives one sample (about 900 ms, +Inf), and a
    //       stall that delays every fire equally reads 0.
    auto last_fire = std::make_shared<std::chrono::steady_clock::time_point>(
        std::chrono::steady_clock::now());
    timers.Schedule("uni_loop_lag", kLagProbeMs, true, [&metrics, last_fire] {
        const auto now = std::chrono::steady_clock::now();
        const auto gap = std::chrono::duration_cast<std::chrono::milliseconds>(
                             now - *last_fire)
                             .count();
        *last_fire = now;
        metrics.RecordLoopLag(LagMsFromGap(gap));
    });
    timers.Schedule("uni_tick_metrics_log", kLogWindowMs, true,
                    [&metrics] { Logger::Info(metrics.FormatAndReset()); });
}

}  // namespace uni::metrics
