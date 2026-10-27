#pragma once

#include <ostream>
#include <string>
#include <vector>

namespace uni_mods {

// INFO: runs `uni_mods verify` for a mods folder. The same `ScanModsDirectory`
// and `SemanticValidator` path the server uses loads the content, so the tool
// cannot accept a folder the engine would reject.
//   verify --mods-root <dir> [--mod <id>] [--deck <identifier>]
//
// INFO: `--mod` restricts which mods are reported and which decks are printed
// (every mod still loads and validates, so a cross-mod problem is visible). A
// diagnostic is reported when it is charged to the selected mod, when it names
// the selected mod's namespace, or when it belongs to no mod folder. `--deck`
// prints only the deck with that identifier.
//
// INFO: the exit codes are:
//   0  clean; prints `ok`, then one `deck <id>: <total> cards` line per deck.
//   1  diagnostics; prints every formatted diagnostic, one per line, then one
//      `more diagnostics not shown` line when the report is capped. A warning
//      does not change the exit code and is printed as `warning: <path>: ...`.
//   2  usage error; prints the message when there is one, then the usage line.
//   3  IO error; prints `cannot read mods root "<dir>": <reason>`, a manifest
//      read failure, or an unreadable schema directory, without a usage line.
int RunVerifyMods(const std::vector<std::string>& args, std::ostream& out,
                  std::ostream& err);

// INFO: the entry point of the `uni_mods verify` command. Only the flag-bearing
// positions of `args` select the verifier: the first argument and every second
// one after it. `--mods-root` runs the mods-folder verifier, `--schema` runs
// the phase-1 expression verifier, and the two together are a usage error.
int RunVerifyCommand(const std::vector<std::string>& args, std::ostream& out,
                     std::ostream& err);

}  // namespace uni_mods
