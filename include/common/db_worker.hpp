#pragma once
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <future>
#include <mutex>
#include <thread>
#include <type_traits>
#include <utility>

/**
 * @file db_worker.hpp
 * @brief Single-threaded serial executor for SQLite work.
 *
 * Mirrors the EmailQueue pattern (`src/common/email_queue.cpp`): one
 * background thread drains a queue of closures. All `sqlite3_*` calls for a
 * connection must happen on this thread — SQLite connections are not safe
 * for concurrent use from multiple threads, so the loop thread only
 * enqueues and (for the sync API) blocks on the returned future.
 *
 * A second, idle watchdog thread names any task that runs past
 * `UNI_DB_WORKER_STALL_MS` (default 10000, 0 disables). It observes only: it
 * cancels nothing and retries nothing. A task that blocks forever — a worker
 * task waiting on a future only it can run — still gets its one warning.
 */
class DbWorker {
public:
    DbWorker();
    ~DbWorker();

    DbWorker(const DbWorker&)            = delete;
    DbWorker& operator=(const DbWorker&) = delete;

    /**
     * @brief Enqueues `fn` to run on the worker thread.
     * @param name Short static label the stall watchdog reports; keep it a
     *             string literal so the hot path copies no string.
     * @return Future holding `fn`'s return value (or its exception).
     * @note Never block on the returned future from inside another worker
     * task — use `IsWorkerThread()` + inline execution for nesting
     * (see `Database::RunInTxn`).
     */
    template <typename F>
    auto Enqueue(F&& fn, const char* name = "task") -> std::future<std::invoke_result_t<F>> {
        using R = std::invoke_result_t<F>;
        auto task = std::make_shared<std::packaged_task<R()>>(std::forward<F>(fn));
        std::future<R> fut = task->get_future();
        {
            std::lock_guard<std::mutex> lock(m_);
            q_.push_back(Task{[task]() { (*task)(); }, name});
        }
        cv_.notify_one();
        return fut;
    }

    /** @brief True when called on the worker thread itself. */
    bool IsWorkerThread() const;

private:
    struct Task {
        std::function<void()> fn;
        const char* name = nullptr;
    };

    void Run();
    void Watch();
    void BeginTask(const char* name);
    void EndTask();

    mutable std::mutex m_;
    std::condition_variable cv_;
    std::deque<Task> q_;
    bool stop_ = false;
    std::thread th_;

    // INFO: Watchdog state. `task_seq_` changes on every start and every end,
    //       so the watcher can tell "still the same task" from "another task
    //       with the same label" without holding a pointer to the task.
    std::mutex task_m_;
    std::condition_variable task_cv_;
    std::chrono::milliseconds stall_{0};
    bool stop_stall_ = false;
    bool busy_ = false;
    std::uint64_t task_seq_ = 0;
    const char* task_name_ = nullptr;
    std::chrono::steady_clock::time_point task_start_{};
    std::thread th_stall_;
};
