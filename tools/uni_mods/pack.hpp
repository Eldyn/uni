#pragma once

#include <iosfwd>
#include <string>
#include <vector>

namespace uni_mods {

/**
 * @brief `pack <folder> <out.json>`: build a Workshop bundle from a mod folder.
 *
 * The output is the same document the upload route accepts. Every file is
 * checked against the server caps before it is encoded, and the finished
 * document is parsed once with the server parser, so a packed bundle can never
 * differ from what the server will accept.
 *
 * @return 0 on success, 1 on a bad folder or cap, 2 on bad usage.
 */
int RunPackCommand(const std::vector<std::string>& args, std::ostream& out,
                   std::ostream& err);

}  // namespace uni_mods
