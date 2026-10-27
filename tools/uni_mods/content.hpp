#pragma once

#include <ostream>
#include <string>
#include <vector>

#include <match/expr/diagnostic.hpp>
#include <match/modload/artifacts.hpp>

namespace uni_mods {

/**
 * @brief The result of scanning and validating one mods root.
 *
 * `result.reports` holds one report per discovered folder (loaded or not);
 * `errors` and `warnings` are the same diagnostics converted to the shared
 * `path#/pointer: message` form, ready to print. Warnings never fail a run.
 */
struct LoadedContent {
    match::modload::LoadResult result;
    std::vector<match::expr::Diagnostic> errors;
    std::vector<match::expr::Diagnostic> warnings;
};

/**
 * @brief Scan `root` through the shared content loader and validator.
 *
 * @param root Mods folder.
 * @param out  Filled on success and on a content error.
 * @param err  Set when the root, a file or the schema directory cannot be read.
 * @return false only for an IO-level failure (exit code 3); content errors are
 *         returned in `out.errors`.
 */
bool LoadContent(const std::string& root, LoadedContent& out, std::ostream& err);

/**
 * @brief The schema directory the validator reads (`UNI_SCHEMA_DIR`, default
 *        `contract/schemas`). Empty when the directory cannot be read.
 */
std::string SchemaDirectory(std::string& error);

/**
 * @brief Find the folder a diagnostic path belongs to.
 *
 * The loader charges every diagnostic to a real file path, so the owner is the
 * report whose `folder` is the longest prefix of the path. `nullptr` means the
 * path belongs to no discovered mod (a set-level or root-level problem).
 */
const match::modload::ModReport* OwnerOf(
    const std::string& path, const std::vector<match::modload::ModReport>& reports);

}  // namespace uni_mods
