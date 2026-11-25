#include <doctest/doctest.h>

#include <common/db_worker.hpp>

namespace {

// INFO: Every construction races the worker thread against the constructing
//       thread's own initialisation. A worker that loses stops recognising
//       itself, and then every Exec issued from a worker task enqueues onto the
//       worker's own queue and waits on its own future forever.
constexpr int kConstructions = 20000;

}  // namespace

TEST_CASE("db worker: a worker task always sees the worker thread") {
    int first_lost = -1;
    for (int round = 0; round < kConstructions && first_lost < 0; ++round) {
        DbWorker worker;
        bool sees_self = worker.Enqueue([&worker] {
            return worker.IsWorkerThread();
        }).get();
        if (!sees_self) first_lost = round;
    }
    CHECK_MESSAGE(first_lost < 0, "identity lost at construction ", first_lost);
}
