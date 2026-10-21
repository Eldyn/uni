#pragma once

#include <string>
#include <vector>

/**
 * @file mod_access.hpp
 * @brief Pure rule resolution for a lobby: which mods the host may enable.
 *
 * The seam takes plain lists only. It holds no socket, controller or database
 * type, so the lobby can call it and a unit test can exercise it without a
 * live server. The caller supplies the loaded mod ids from the mods scan and
 * the provider list.
 */

namespace uni::lobby {

/**
 * @brief The mods that one source makes available to a lobby.
 *
 * A source is the official content, the host, or (in a later phase) a lobby
 * member. An entry is either a loaded mod id or a rule-set id:
 *
 * - a loaded mod id makes that one mod available;
 * - a rule-set id makes the whole item available, subject to its
 *   `requires_mods`.
 */
struct ModProvider {
    std::vector<std::string> mods;
};

/**
 * @brief The sorted, deduplicated mods a lobby may enable.
 *
 * The result starts with the official mods and the provider mods, then
 * resolves every rule-set item to a fixpoint. An item that is starter or
 * named by a provider grants its mods when all its `requires_mods` are
 * already available. A mod id outside `loaded_mod_ids` never enters the
 * result, so a stale catalogue entry cannot enable a missing mod.
 *
 * The loop only adds mods, so it always terminates, and the output is sorted
 * and deduplicated, so the result is deterministic.
 *
 * @note `RuleCatalogue::LoadGlobal` must run before this call.
 *
 * @param loaded_mod_ids The mods the current scan loaded.
 * @param providers      Every source that contributes mods to this lobby.
 * @return The available mod ids, sorted.
 */
std::vector<std::string> AvailableMods(
    const std::vector<std::string>& loaded_mod_ids,
    const std::vector<ModProvider>& providers);

/**
 * @brief Drop every mod from `active` that `available` does not list.
 *
 * Order is preserved, so a lobby keeps the remaining mods in their original
 * order when a provider leaves and a dependent item turns off.
 *
 * @param active    The mods the lobby has enabled.
 * @param available The mods the lobby may enable.
 * @return The enabled mods that remain available, in `active` order.
 */
std::vector<std::string> Reconcile(const std::vector<std::string>& active,
                                   const std::vector<std::string>& available);

}  // namespace uni::lobby
