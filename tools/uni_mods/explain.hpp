#pragma once

#include <ostream>
#include <string>
#include <vector>

namespace uni_mods {

// INFO: `uni_mods explain <mod|deck|kind|rule> <identifier>` prints a
// human-readable view of one loaded artifact. The content comes from the same
// scan and validator as `verify`, so a folder that does not load cannot be
// explained. JSON output is deferred (plan open question 4).
//
// The mods root defaults to `mods` and can be set with `--mods-root <dir>`.
//
// Exit codes: 0 printed; 1 the content or the identifier is bad; 2 usage;
// 3 the mods root or the schema directory cannot be read.
int RunExplain(const std::vector<std::string>& args, std::ostream& out,
               std::ostream& err);

}  // namespace uni_mods
