#include <doctest/doctest.h>
#include <database.hpp>
#include <common/db_worker.hpp>
#include <common/env.hpp>
#include <chrono>
#include <cstdlib>
#include <future>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

TEST_CASE("db worker serializes 100 concurrent writes") {
    std::vector<std::future<VoidResult>> futs;
    futs.reserve(100);
    for (int i = 0; i < 100; ++i) futs.push_back(Database::Get().ExecAsync("SELECT 1;", {}));
    for (auto& f : futs) CHECK(f.get().has_value());
}

TEST_CASE("db worker QueryOneAsync round-trips a row") {
    auto row = Database::Get().QueryOneAsync("SELECT 1 AS one;", {}).get();
    REQUIRE(row.has_value());
    REQUIRE(row->has_value());
    CHECK(row->value().Get<int>("one") == 1);
}

TEST_CASE("db worker RunInTxn commits and reads back inside one txn") {
    auto drop = Database::Get().Exec("DROP TABLE IF EXISTS test_db_worker_scratch;");
    REQUIRE(drop.has_value());
    auto create = Database::Get().Exec(
        "CREATE TABLE test_db_worker_scratch (id INTEGER PRIMARY KEY, val TEXT);");
    REQUIRE(create.has_value());

    auto fut = Database::Get().RunInTxn([](Database& db) -> Result<int> {
        auto w = db.Exec("INSERT INTO test_db_worker_scratch (id, val) VALUES (1, 'txn');");
        if (!w) return std::unexpected(w.error());
        auto r = db.QueryOne("SELECT val FROM test_db_worker_scratch WHERE id = ?;", {1});
        if (!r) return std::unexpected(r.error());
        if (!r->has_value()) return std::unexpected(Error::DatabaseFail("row missing in txn"));
        return r->value().Get<std::string>("val") == "txn" ? 1 : 0;
    });
    auto res = fut.get();
    REQUIRE(res.has_value());
    CHECK(*res == 1);

    auto rows = Database::Get().Query("SELECT * FROM test_db_worker_scratch;", {});
    REQUIRE(rows.has_value());
    REQUIRE(rows->size() == 1);

    auto cleanup = Database::Get().Exec("DROP TABLE IF EXISTS test_db_worker_scratch;");
    CHECK(cleanup.has_value());
}

namespace {

/** @brief Sets an environment variable for the scope and restores it after. */
class ScopedEnv {
public:
    ScopedEnv(const char* key, const char* value) : key_(key) {
        if (const char* previous = std::getenv(key)) {
            had_previous_ = true;
            previous_ = previous;
        }
        Env::SetEnv(key_, value);
    }
    ~ScopedEnv() { Env::SetEnv(key_, had_previous_ ? previous_ : ""); }

    ScopedEnv(const ScopedEnv&)            = delete;
    ScopedEnv& operator=(const ScopedEnv&) = delete;

private:
    std::string key_;
    std::string previous_;
    bool had_previous_ = false;
};

size_t CountOccurrences(const std::string& text, const std::string& needle) {
    size_t count = 0;
    for (size_t at = text.find(needle); at != std::string::npos;
         at = text.find(needle, at + needle.size())) {
        ++count;
    }
    return count;
}

constexpr const char* kStillRunning = "still running after ";

}  // namespace

TEST_CASE("db worker warns once for a task past the stall threshold") {
    ScopedEnv stall("UNI_DB_WORKER_STALL_MS", "100");
    std::ostringstream captured;
    std::streambuf* saved = std::cout.rdbuf(captured.rdbuf());
    {
        DbWorker worker;
        // INFO: The scope ends before the buffer is read: destroying the
        //       worker joins the watcher, so its warning is already written.
        auto ran = worker.Enqueue([] {
            std::this_thread::sleep_for(std::chrono::milliseconds(400));
            return 7;
        }, "slow_task").get();
        CHECK(ran == 7);
    }
    std::cout.rdbuf(saved);

    const std::string log = captured.str();
    CHECK(log.find("WARN") != std::string::npos);
    CHECK(CountOccurrences(log, "slow_task") == 1);
    const size_t at = log.find(kStillRunning);
    REQUIRE(at != std::string::npos);
    const long long reported = std::stoll(log.substr(at + std::string(kStillRunning).size()));
    CHECK(reported >= 100);
}

TEST_CASE("db worker stays quiet for a task under the stall threshold") {
    ScopedEnv stall("UNI_DB_WORKER_STALL_MS", "5000");
    std::ostringstream captured;
    std::streambuf* saved = std::cout.rdbuf(captured.rdbuf());
    {
        DbWorker worker;
        CHECK(worker.Enqueue([] { return 1; }, "quick_task").get() == 1);
    }
    std::cout.rdbuf(saved);

    CHECK(captured.str().find("[DbWorker]") == std::string::npos);
}

TEST_CASE("db worker warns while a task waits on a task only it can run") {
    ScopedEnv stall("UNI_DB_WORKER_STALL_MS", "100");
    std::ostringstream captured;
    std::streambuf* saved = std::cout.rdbuf(captured.rdbuf());
    {
        DbWorker worker;
        // INFO: The nested task sits on the same queue, so this is the wedge
        //       shape; the bounded wait only lets the test clean up.
        auto outer = worker.Enqueue([&worker] {
            auto inner = worker.Enqueue([] { return 1; });
            inner.wait_for(std::chrono::milliseconds(400));
            return 2;
        }, "outer_wait");
        CHECK(outer.get() == 2);
    }
    std::cout.rdbuf(saved);

    const std::string log = captured.str();
    CHECK(CountOccurrences(log, "outer_wait") == 1);
    CHECK(CountOccurrences(log, kStillRunning) == 1);
}

TEST_CASE("db worker transaction hides its uncommitted row from an inline read") {
    auto drop = Database::Get().Exec("DROP TABLE IF EXISTS test_db_worker_scratch;");
    REQUIRE(drop.has_value());
    auto create = Database::Get().Exec(
        "CREATE TABLE test_db_worker_scratch (id INTEGER PRIMARY KEY, val TEXT);");
    REQUIRE(create.has_value());

    // INFO: the closure holds the transaction open until the reader has made
    //       its attempt, so the read happens against an uncommitted row that
    //       the closure then rolls back.
    std::promise<void> inserted;
    std::shared_future<void> row_written = inserted.get_future().share();
    std::promise<void> release;
    std::shared_future<void> may_finish = release.get_future().share();

    auto txn = Database::Get().RunInTxn([&](Database& db) -> VoidResult {
        auto write = db.Exec(
            "INSERT INTO test_db_worker_scratch (id, val) VALUES (9, 'open');");
        if (!write) return std::unexpected(write.error());
        inserted.set_value();
        may_finish.wait();
        return std::unexpected(Error::DatabaseFail("roll back"));
    });
    row_written.wait();

    std::promise<bool> finished;
    std::future<bool> saw_row = finished.get_future();
    std::thread reader([&] {
        auto read = Database::Get().QueryOne(
            "SELECT val FROM test_db_worker_scratch WHERE id = 9;", {});
        finished.set_value(read.has_value() && read->has_value());
    });

    const std::future_status status = saw_row.wait_for(std::chrono::milliseconds(250));
    release.set_value();
    // INFO: the read may not run inside the transaction, so it stays on the
    //       worker queue until the rollback; only then does it answer.
    CHECK_MESSAGE(status == std::future_status::timeout,
                  "inline read entered the open transaction");
    CHECK_MESSAGE(saw_row.get() == false, "read saw an uncommitted row");
    reader.join();
    CHECK_FALSE(txn.get().has_value());

    auto rows = Database::Get().Query("SELECT * FROM test_db_worker_scratch;", {});
    REQUIRE(rows.has_value());
    CHECK(rows->empty());

    auto cleanup = Database::Get().Exec("DROP TABLE IF EXISTS test_db_worker_scratch;");
    CHECK(cleanup.has_value());
}

TEST_CASE("db worker RunInTxn rolls back when the closure fails") {
    auto drop = Database::Get().Exec("DROP TABLE IF EXISTS test_db_worker_scratch;");
    REQUIRE(drop.has_value());
    auto create = Database::Get().Exec(
        "CREATE TABLE test_db_worker_scratch (id INTEGER PRIMARY KEY, val TEXT);");
    REQUIRE(create.has_value());

    auto fut = Database::Get().RunInTxn([](Database& db) -> VoidResult {
        auto w = db.Exec("INSERT INTO test_db_worker_scratch (id, val) VALUES (1, 'doomed');");
        if (!w) return std::unexpected(w.error());
        return std::unexpected(Error::DatabaseFail("boom"));
    });
    auto res = fut.get();
    CHECK_FALSE(res.has_value());

    auto rows = Database::Get().Query("SELECT * FROM test_db_worker_scratch;", {});
    REQUIRE(rows.has_value());
    CHECK(rows->empty());

    auto cleanup = Database::Get().Exec("DROP TABLE IF EXISTS test_db_worker_scratch;");
    CHECK(cleanup.has_value());
}
