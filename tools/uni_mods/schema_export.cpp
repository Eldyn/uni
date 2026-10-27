#include "uni_mods/schema_export.hpp"

#include <cstddef>
#include <exception>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace uni_mods {

namespace {

namespace fs = std::filesystem;

constexpr std::string_view kUsage = "usage: uni-mods schema --out <dir>\n";

bool WriteDocument(const fs::path& directory, const SchemaDocument& document,
                   std::ostream& err) {
    const fs::path path = directory / (std::string(document.name) + ".schema.json");
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    if (!stream) {
        err << "cannot write \"" << path.generic_string() << "\"\n";
        return false;
    }
    stream.write(document.content.data(),
                 static_cast<std::streamsize>(document.content.size()));
    if (!stream) {
        err << "cannot write \"" << path.generic_string() << "\"\n";
        return false;
    }
    return true;
}

int RunSchemaCommandImpl(const std::vector<std::string>& args, std::ostream& out,
                         std::ostream& err) {
    if (args.empty() || args[0] != "schema") {
        err << kUsage;
        return 2;
    }
    std::string output;
    bool has_output = false;
    for (std::size_t index = 1; index < args.size(); ++index) {
        const std::string& arg = args[index];
        if (arg != "--out") {
            err << "unknown flag \"" << arg << "\"\n" << kUsage;
            return 2;
        }
        if (has_output) {
            err << "flag \"--out\" given twice\n" << kUsage;
            return 2;
        }
        if (index + 1 >= args.size()) {
            err << "--out needs a value\n" << kUsage;
            return 2;
        }
        output = args[++index];
        has_output = true;
    }
    if (!has_output) {
        err << kUsage;
        return 2;
    }

    std::error_code error;
    fs::create_directories(output, error);
    if (error) {
        err << "cannot create \"" << output << "\": " << error.message() << "\n";
        return 3;
    }
    const std::vector<SchemaDocument>& documents = SchemaDocuments();
    for (const SchemaDocument& document : documents) {
        if (!WriteDocument(output, document, err)) {
            return 3;
        }
    }
    out << "wrote " << documents.size() << " schema(s) to " << output << "\n";
    return 0;
}

}  // namespace

int RunSchemaCommand(const std::vector<std::string>& args, std::ostream& out,
                     std::ostream& err) {
    try {
        return RunSchemaCommandImpl(args, out, err);
    } catch (const std::exception& error) {
        err << "internal error: " << error.what() << "\n";
        return 3;
    }
}

}  // namespace uni_mods
