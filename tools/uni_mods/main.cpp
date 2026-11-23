#include <exception>
#include <iostream>
#include <string>
#include <vector>

#include <logger.hpp>

#include "uni_mods/explain.hpp"
#include "uni_mods/pack.hpp"
#include "uni_mods/schema_export.hpp"
#include "uni_mods/verify_mods.hpp"

namespace {

constexpr const char* kUsage =
    "usage: uni_mods <command> [options]\n"
    "  verify --mods-root <dir> [--mod <id>] [--deck <identifier>]\n"
    "  verify --schema <file> --expression <text> [--expect <type>]\n"
    "  explain <mod|deck|kind|rule> <identifier> [--mods-root <dir>]\n"
    "  pack <folder> <out.json>\n"
    "  schema --out <dir>\n";

int Dispatch(const std::vector<std::string>& args) {
    if (args.empty()) {
        std::cerr << kUsage;
        return 2;
    }
    const std::string& command = args[0];
    if (command == "verify") {
        return uni_mods::RunVerifyCommand(args, std::cout, std::cerr);
    }
    if (command == "explain") {
        return uni_mods::RunExplain(args, std::cout, std::cerr);
    }
    if (command == "pack") {
        return uni_mods::RunPackCommand(args, std::cout, std::cerr);
    }
    if (command == "schema") {
        return uni_mods::RunSchemaCommand(args, std::cout, std::cerr);
    }
    std::cerr << "unknown command \"" << command << "\"\n" << kUsage;
    return 2;
}

}  // namespace

int main(int argc, char** argv) {
    // INFO: stdout is the tool's contract (`ok`, deck lines, diagnostics); a
    //       loader log line must not interleave with it.
    Logger::SetLevel(LogLevel::Silent);
    try {
        std::vector<std::string> args;
        args.reserve(static_cast<std::size_t>(argc));
        for (int index = 1; index < argc; ++index) {
            args.emplace_back(argv[index]);
        }
        return Dispatch(args);
    } catch (const std::exception& error) {
        std::cerr << "internal error: " << error.what() << "\n";
        return 3;
    }
}
