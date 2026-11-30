#pragma once
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include <database.hpp>
#include <result.hpp>

/**
 * @file user_service.hpp
 * @brief Domain layer for public account identity: a bounded username search
 *        for pickers, which never reads an email, an id or a balance.
 */

/**
 * @class UserService
 * @brief Reads the public identity of registered accounts.
 *
 * Only the `users` table is read and only its `username` column leaves this
 * class. Guests and AI bots never have a row (guests are DB-less, bot names are
 * reserved), so neither can appear in a result.
 */
class UserService {
public:
    /** @brief Rows returned when the caller does not ask for a count. */
    static constexpr int kDefaultLimit = 8;
    /** @brief Hard ceiling on rows, whatever `limit` asks for. */
    static constexpr int kMaxLimit = 20;
    /** @brief Shortest query that may reach the database. */
    static constexpr std::size_t kMinQueryLength = 2;

    /**
     * @param db Database to read accounts from.
     */
    explicit UserService(Database& db = Database::Get());

    /**
     * @brief Usernames that start with `query`, compared case-insensitively.
     *
     * Matching is a prefix, not a substring, so the search is a range on
     * `idx_users_username_nocase` instead of a table scan. A query shorter than
     * `kMinQueryLength`, longer than the username maximum, or holding a
     * character outside the username alphabet answers an empty list before any
     * statement runs: `%` and `_` are never wildcards here. `exclude_username`
     * is dropped from the result so a picker never offers the caller.
     */
    Result<std::vector<std::string>> SearchUsernames(std::string_view query, int limit,
                                                     std::string_view exclude_username) const;

private:
    Database& db_;
};
