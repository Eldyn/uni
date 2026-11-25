#include <common/db_worker.hpp>

namespace {
// INFO: The identity is thread-local, not a member. The constructing thread
//       completes its own member initialisation after the worker thread has
//       already started, so a stored id can be overwritten before the first
//       task runs; the worker then stops recognising itself and every nested
//       Exec waits on its own queue. Only the worker thread reads or writes
//       this marker.
thread_local const DbWorker* t_worker = nullptr;
}  // namespace

DbWorker::DbWorker() : th_(&DbWorker::Run, this) {}

DbWorker::~DbWorker() {
    {
        std::lock_guard<std::mutex> lock(m_);
        stop_ = true;
    }
    cv_.notify_all();
    if (th_.joinable()) th_.join();
}

bool DbWorker::IsWorkerThread() const {
    return t_worker == this;
}

void DbWorker::Run() {
    t_worker = this;
    while (true) {
        std::function<void()> task;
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
        task();
    }
}
