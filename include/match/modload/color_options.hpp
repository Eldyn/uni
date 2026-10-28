#pragma once

#include <match/modload/artifacts.hpp>

#include <string>
#include <vector>

namespace match::modload {

/**
 * @brief Local names of the `uni:color` attribute members, in declared order.
 *
 * The colour vocabulary is data: `mods/uni/attributes/color/` declares the four
 * members, each with an `order`, and a deck selects them by tag. The prompt
 * enum, the scene validator and the bot's answer all read this list so a mod
 * that adds a colour needs no C++ change.
 *
 * A colour member must declare a unique `order`; an omitted `order` defaults to
 * 0 and therefore ties `uni:red`, so a new member whose identifier sorts before
 * `uni:red` would take the prompt enum's leading slot (the bot's last-resort
 * answer) without anyone noticing.
 *
 * @param mods Loaded mods backing the match.
 * @return Local member names, ascending `order` then identifier; empty when no
 *         loaded mod declares the attribute.
 */
std::vector<std::string> ColorMemberLocals(
    const std::vector<LoadedMod>& mods);

}  // namespace match::modload
