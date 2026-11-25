#include <common/db_worker.hpp>

#include <common/env.hpp>
#include <logger.hpp>

namespace {
// INFO: The identity is thread-local, not a member. The constructing thread
//       completes its own member initialisation after the worker thread has
//       already started, so a stored id can be overwritten before the first
//       task runs; the worker then stops recognising itself and every nested
//       Exec waits on its own queue. Only the worker thread reads or writes
//       this marker.
thread_local const DbWorker* t_worker = nullptr;

// INFO: 10 s is ~700x the measured 13.5 ms stage walk at 1000 copies and
//       ~2600x the 3.8 ms economy burst of 64 grants, so no measured task can
//       reach it; it is twice the 5 s SQLite busy_timeout, so no single
//       statement explains it; and it is far below the point where a stuck
//       request reads as a hung server.
constexpr int kDefaultStallMs = 10000;

}  // namespace

DbWorker::DbWorker() : th_(&DbWorker::Run, this) {
    // INFO: Started in the body, after every member is initialised, so the
    //       watcher cannot read half-built state. 0 disables it and no thread
    //       is created.
    const int stall_ms = Env::GetInt("UNI_DB_WORKER_STALL_MS", kDefaultStallMs);
    if (stall_ms > 0) {
        stall_ = std::chrono::milliseconds(stall_ms);
        th_stall_ = std::thread(&DbWorker::Watch, this);
    }
}

DbWorker::~DbWorker() {
    {
        std::lock_guard<std::mutex> lock(m_);
        stop_ = true;
    }
    cv_.notify_all();
    {
        std::lock_guard<std::mutex> lock(task_m_);
        stop_stall_ = true;
    }
    task_cv_.notify_all();
    if (th_.joinable()) th_.join();
    if (th_stall_.joinable()) th_stall_.join();
}

bool DbWorker::IsWorkerThread() const {
    return t_worker == this;
}

void DbWorker::BeginTask(const char* name) {
    if (stall_.count() == 0) return;
    std::lock_guard<std::mutex> lock(task_m_);
    task_name_ = name;
    task_start_ = std::chrono::steady_clock::now();
    busy_ = true;
    ++task_seq_;
    task_cv_.notify_all();
}

void DbWorker::EndTask() {
    if (stall_.count() == 0) return;
    std::lock_guard<std::mutex> lock(task_m_);
    busy_ = false;
    ++task_seq_;
    task_cv_.notify_all();
}

void DbWorker::Run() {
    t_worker = this;
    while (true) {
        Task task;
        {
            std::unique_lock<std::mutex> lock(m_);
            cv_.wait(lock, [this] { return stop_ || !q_.empty(); });
            if (q_.empty()) {
                if (stop_) return;
                continue;
            }
            task = std::move(q_.front());
            q_.pop_front();
        }
        BeginTask(task.name);
        task.fn();
        EndTask();
    }
}

void DbWorker::Watch() {
    std::unique_lock<std::mutex> lock(task_m_);
    while (true) {
        task_cv_.wait(lock, [this] { return stop_stall_ || busy_; });
        if (stop_stall_) return;

        const std::uint64_t seq = task_seq_;
        const char* name = task_name_;
        const auto start = task_start_;
        const auto ended = [this, seq] { return stop_stall_ || task_seq_ != seq; };

        if (task_cv_.wait_until(lock, start + stall_, ended)) continue;

        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start);
        // INFO: Logged outside the lock: a blocked stdout must not stall the
        //       worker publishing the end of its next task.
        lock.unlock();
        Logger::Warn("[DbWorker] task '", name, "' still running after ", elapsed.count(),
                     " ms");
        lock.lock();

        // INFO: One warning per task; wait for this one to end before arming
        //       again, so a long task is never reported twice.
        task_cv_.wait(lock, ended);
    }
}
