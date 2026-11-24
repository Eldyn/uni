#include "economy/payout.hpp"

#include <economy/economy_service.hpp>
#include <services/auth_service.hpp>

#include <ctime>
#include <string>

/**
 * @file payout.cpp
 * @brief Implements the match-end payout. Everything the function decides comes
 *        from `PayoutInput`; the ledger keys make each credit idempotent.
 */

namespace uni::economy {

namespace {

/** @brief Payout amounts, per the economy design (section 3). */
constexpr std::int64_t kBase = 20;
constexpr std::int64_t kWin = 30;
constexpr std::int64_t kDaily = 50;

/** @brief The UTC calendar day of `now_unix`, as `yyyy-mm-dd`. */
std::string UtcDay(std::int64_t now_unix) {
    const std::time_t seconds = static_cast<std::time_t>(UtcDayStart(now_unix));
    std::tm utc {};
    gmtime_r(&seconds, &utc);
    char day[11] = {};
    std::strftime(day, sizeof(day), "%Y-%m-%d", &utc);
    return day;
}

}  // namespace

PayoutEarnings PayMatch(EconomyService& economy, const PayoutInput& in) {
    PayoutEarnings earned;
    if (in.creative) return earned;

    /* INFO: a match pays only when at least two registered humans took part.
     *       A guest has no account, so Balance() is empty for them. An
     *       unverified account is not a participant either: counting it let
     *       throwaway registrations farm the daily payout. */
    int registered_humans = 0;
    for (const PayoutParticipant& participant : in.participants) {
        if (participant.is_bot) continue;
        if (AuthService::IsFullMember(participant.username) &&
            economy.Balance(participant.username).has_value()) {
            ++registered_humans;
        }
    }
    if (registered_humans < 2) return earned;

    const std::string daily_ref = "daily:" + UtcDay(in.now);

    for (const PayoutParticipant& participant : in.participants) {
        if (participant.is_bot || participant.quit) continue;
        if (!AuthService::IsFullMember(participant.username)) continue;
        if (!economy.Balance(participant.username).has_value()) continue;

        std::int64_t total = 0;
        if (economy.Credit(participant.username, kBase, "match_base",
                           in.match_id, in.now)) {
            total += kBase;
        }
        if (participant.username == in.winner) {
            if (economy.Credit(participant.username, kWin, "match_win",
                               in.match_id, in.now)) {
                total += kWin;
            }
            /* The day in the ref makes the unique key pay the bonus once a day. */
            if (economy.Credit(participant.username, kDaily, "match_daily",
                               daily_ref, in.now)) {
                total += kDaily;
            }
        }
        if (total > 0) earned[participant.username] = total;
    }
    return earned;
}

}  // namespace uni::economy
