#pragma once

#include <doctest/doctest.h>

#include <database.hpp>

#include <atomic>
#include <chrono>
#include <string>
#include <thread>

namespace txn_window {

constexpr int kContendedCalls = 400;

/**
 * @brief Run `call` repeatedly while a second thread commits one single-
 *        statement `RunInTxn` per iteration on an unrelated row.
 *
 * A caller whose BEGIN..COMMIT spans several DB-worker tasks leaves a window in
 * which the other thread's own BEGIN nests inside it and fails, and it leaves a
 * write that misses the window able to join a transaction that may roll back.
 * Every bystander statement must therefore succeed and survive.
 */
template <typename Call>
void ExpectNoRefusedGuard(const std::string& bystander, Call call) {
    std::atomic<bool> finished{false};
    std::atomic<int> refused{0};
    std::atomic<int> committed{0};
    std::thread bystander_thread([&] {
        while (!finished.load()) {
            auto write = Database::Get()
                             .RunInTxn([&](Database& db) -> VoidResult {
                                 return db.Exec(
                                     "UPDATE users SET cash_balance = "
                                     "cash_balance + 1 WHERE username = ?;",
                                     {bystander});
                             })
                             .get();
            if (!write.has_value()) {
                refused.fetch_add(1);
                continue;
            }
            committed.fetch_add(1);
        }
    });
    // INFO: a loaded machine can starve the writer, so wait for one commit
    //       before the calls start; the floor below then cannot race them.
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (committed.load() == 0 && refused.load() == 0
           && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    for (int index = 0; index < kContendedCalls; ++index) call(index);
    finished.store(true);
    bystander_thread.join();

    CHECK(committed.load() > 0);
    CHECK(refused.load() == 0);
    auto balance = Database::Get().QueryOne(
        "SELECT cash_balance AS balance FROM users WHERE username = ?;",
        {bystander});
    REQUIRE(balance.has_value());
    REQUIRE(balance->has_value());
    CHECK(balance.value()->Get<int>("balance") == committed.load());
}

}  // namespace txn_window
