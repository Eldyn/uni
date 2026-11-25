#pragma once

#include <match/modload/artifacts.hpp>

#include <string>
#include <string_view>
#include <vector>

namespace match::modload {

/**
 * @brief Resolve a status id by its declared role/tag.
 *
 * Scans every loaded mod's `statuses` for one whose `role` or `tags`
 * contains `role`; returns its full `namespace:id`, or an empty string when
 * no such status is declared. The first match in mod order wins.
 */
std::string StatusIdByRole(const std::vector<LoadedMod>& mods,
                           std::string_view role);

/**
 * @brief Convenience for the draw-debt status.
 */
std::string DrawDebtStatusId(const std::vector<LoadedMod>& mods);

}  // namespace match::modload
