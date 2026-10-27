#pragma once

#include <ostream>
#include <string>
#include <string_view>
#include <vector>

namespace uni_mods {

/**
 * @brief One published contract schema.
 *
 * `name` is the file stem (`mod` for `mod.schema.json`); `content` is the
 * canonical document the tool writes. The checked-in `contract/schemas` files
 * are the generated copies and a drift test compares them byte for byte.
 */
struct SchemaDocument {
    std::string_view name;
    std::string_view content;
};

/** @brief The canonical schema documents, sorted by name. */
const std::vector<SchemaDocument>& SchemaDocuments();

// INFO: `uni_mods schema --out <dir>` writes every published contract schema to
// `<dir>`. Exit codes: 0 written; 2 usage; 3 an output file could not be
// written.
int RunSchemaCommand(const std::vector<std::string>& args, std::ostream& out,
                     std::ostream& err);

}  // namespace uni_mods
