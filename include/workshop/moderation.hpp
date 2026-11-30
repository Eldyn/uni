#pragma once

#include <set>
#include <string_view>

/**
 * @file moderation.hpp
 * @brief Operator identity for the Workshop moderation routes.
 *
 * There is no admin role: an env allowlist names the accounts that may see the
 * review queue. An empty allowlist closes every moderation route.
 */

namespace workshop {

/**
 * @brief Parse `UNI_OPERATOR_USER_IDS` into the operator allowlist.
 *
 * The value is a comma-separated list of user ids. Whitespace around an entry
 * is ignored, empty entries are skipped, and an entry that is not a whole
 * non-negative number is skipped with a warning. An empty value yields an
 * empty set, so no account is an operator until the env names one.
 */
std::set<int> ParseOperatorUserIds(std::string_view raw);

}  // namespace workshop
