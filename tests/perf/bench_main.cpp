// tests/perf/bench_main.cpp
#include <chrono>
#include <cstdio>
#include <string>
#include <vector>
#include <algorithm>
#include "bench.hpp"
#include "mem_track.hpp"

struct BenchEntry {
    const char* name;
    Sample (*fn)();
};

static std::vector<BenchEntry> g_benches;
void RegisterBench(Sample (*fn)()) { g_benches.push_back({nullptr, fn}); }
void RegisterBenchNamed(const char* name, Sample (*fn)()) { g_benches.push_back({name, fn}); }
int main(int argc, char** argv) {
    std::string filter = argc > 1 ? argv[1] : "";
    // Plan interface is `uni_bench --bench=<name>`; also accept a bare name.
    const std::string kPrefix = "--bench=";
    if (filter.rfind(kPrefix, 0) == 0) filter = filter.substr(kPrefix.size());
    // A name that belongs to a registered entry runs only that entry; the other
    // benches may print their own lines and would pollute the report.
    bool named = false;
    for (const BenchEntry& entry : g_benches) {
        if (entry.name != nullptr && filter == entry.name) named = true;
    }
    for (const BenchEntry& entry : g_benches) {
        if (!filter.empty() && entry.name != nullptr && filter != entry.name) continue;
        if (named && entry.name == nullptr) continue;
        Sample s = entry.fn();
        if (!filter.empty() && filter != s.name) continue;
        s.rss_kb = RssKb();
        if (!s.report) continue;
        std::printf("%s median=%.0fns p95=%.0fns allocs=%ld rss_kb=%ld\n", s.name, s.median_ns, s.p95_ns, s.allocs, s.rss_kb);
    }
    return 0;
}
