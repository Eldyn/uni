#include <services/user_service.hpp>

#include <common/contract.hpp>

#include <algorithm>
#include <optional>

namespace {

/** @brief True for one character the username pattern allows. */
bool IsUsernameChar(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_';
}

/** @brief ASCII lowercase, independent of the process locale. */
char ToLowerAscii(char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

/** @brief `raw` without leading and trailing spaces, tabs and line breaks. */
std::string_view TrimWhitespace(std::string_view raw) {
    constexpr std::string_view kSpace = " \t\r\n";
    const std::size_t first = raw.find_first_not_of(kSpace);
    if (first == std::string_view::npos) return {};
    const std::size_t last = raw.find_last_not_of(kSpace);
    return raw.substr(first, last - first + 1);
}

/**
 * @brief Lowercase form of a username-shaped query, or nullopt when it cannot
 *        match any account.
 *
 * Folding the query here is what makes PrefixUpperBound safe for an uppercase
 * tail (the NOCASE collation folds 'Z' to 'z', but a raw byte increment of 'Z'
 * would land on '[' and cut the range short).
 */
std::optional<std::string> NormalizePrefix(std::string_view raw) {
    const std::string_view trimmed = TrimWhitespace(raw);
    if (trimmed.size() < UserService::kMinQueryLength ||
        trimmed.size() > static_cast<std::size_t>(contract::kUsernameMax)) {
        return std::nullopt;
    }

    std::string prefix;
    prefix.reserve(trimmed.size());
    for (char c : trimmed) {
        if (!IsUsernameChar(c)) return std::nullopt;
        prefix.push_back(ToLowerAscii(c));
    }
    return prefix;
}

/**
 * @brief Exclusive upper bound of a lowercase username prefix under NOCASE.
 *
 * Every username that starts with `prefix` sorts at or after it and before the
 * same prefix with its last byte raised by one, so the pair is a half-open
 * range the NOCASE index can seek. The prefix holds only `[0-9a-z_]`, so the
 * increment never overflows and no carry can reach an earlier byte.
 */
std::string PrefixUpperBound(const std::string& prefix) {
    std::string upper = prefix;
    ++upper.back();
    return upper;
}

/** @brief `limit` bounded to one usable page. */
int BoundedLimit(int limit) {
    if (limit <= 0) return UserService::kDefaultLimit;
    return std::min(limit, UserService::kMaxLimit);
}

}  // namespace

UserService::UserService(Database& db) : db_(db) {}

Result<std::vector<std::string>> UserService::SearchUsernames(
    std::string_view query, int limit, std::string_view exclude_username) const {
    const std::optional<std::string> prefix = NormalizePrefix(query);
    if (!prefix) return std::vector<std::string>{};

    // INFO: `username <> ?` keeps the column's BINARY collation, so it drops
    //       the caller's exact name only and never a case variant that belongs
    //       to a different account.
    auto rows = db_.Query(
        "SELECT username FROM users "
        "WHERE username >= ? COLLATE NOCASE AND username < ? COLLATE NOCASE "
        "AND username <> ? "
        "ORDER BY username COLLATE NOCASE LIMIT ?;",
        {*prefix, PrefixUpperBound(*prefix), std::string(exclude_username),
         BoundedLimit(limit)});
    if (!rows) return std::unexpected(rows.error());

    std::vector<std::string> usernames;
    usernames.reserve(rows->size());
    for (const DbRow& row : *rows) {
        usernames.push_back(row.Get<std::string>("username"));
    }
    return usernames;
}
