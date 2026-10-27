#include "uni_mods/content.hpp"

#include <cerrno>
#include <cstring>
#include <exception>
#include <filesystem>
#include <string>
#include <vector>

#include <common/env.hpp>
#include <match/modload/mod_loader.hpp>
#include <match/modload/semantic_validator.hpp>

namespace uni_mods {

namespace {

namespace fs = std::filesystem;

/** INFO: the running binary's own path, so the tool can find the shipped
 *        contract schemas without depending on the caller's cwd. Empty when
 *        the platform has no portable way to ask; callers then fall back to
 *        the cwd-relative path. */
std::string ExecutablePath() {
#if defined(__linux__)
    std::error_code error;
    const fs::path self = fs::read_symlink("/proc/self/exe", error);
    if (error) return {};
    return self.string();
#else
    return {};
#endif
}

// INFO: a loader error path is `file#pointer`; a root-level problem has no
// pointer. Split it back into the shared Diagnostic fields so the tool prints
// exactly one `path#/pointer: message` line per problem.
match::expr::Diagnostic ToDiagnostic(const std::string& check,
                                     const std::string& path,
                                     const std::string& message) {
    match::expr::Diagnostic diagnostic;
    diagnostic.code = check;

    /* INFO: a cardschema report is already formatted as
     *       `file#/pointer: message` with the file repeated in the message; the
     *       loader keeps the file label in `path`. Unpack it so the tool does
     *       not print the path twice. */
    if (check == "card_schema" && !path.empty()
        && message.rfind(path + "#", 0) == 0) {
        const std::string rest = message.substr(path.size() + 1);
        const std::size_t separator = rest.find(": ");
        if (separator != std::string::npos) {
            diagnostic.file = path;
            diagnostic.pointer = rest.substr(0, separator);
            diagnostic.message = rest.substr(separator + 2);
            return diagnostic;
        }
    }

    const std::size_t hash = path.find('#');
    if (hash == std::string::npos) {
        diagnostic.file = path;
        diagnostic.pointer = std::string(match::expr::kRootPointer);
    } else {
        diagnostic.file = path.substr(0, hash);
        diagnostic.pointer = path.substr(hash + 1);
    }
    diagnostic.message = message;
    return diagnostic;
}

match::expr::Diagnostic ToDiagnostic(const match::modload::LoadError& error) {
    return ToDiagnostic(error.check, error.path, error.message);
}

match::expr::Diagnostic ToDiagnostic(const match::modload::LoadWarning& warning) {
    return ToDiagnostic(warning.check, warning.path, warning.message);
}

bool ReportRootError(const std::string& root, const std::string& reason,
                     std::ostream& err) {
    err << "cannot read mods root \"" << root << "\": " << reason << "\n";
    return false;
}

}  // namespace

std::string SchemaDirectory(std::string& error) {
    /* INFO: the schemas ship at the repository root, but `uni_mods` is run
     *       from the repo root, from `build/Release`, or from an arbitrary
     *       directory with an absolute `--mods-root`. Probe the executable's
     *       own directory first so the tool does not depend on the caller's
     *       cwd, then keep the historical cwd-relative path as the fallback.
     *       `UNI_SCHEMA_DIR` always wins. */
    const std::string override_dir = Env::Get("UNI_SCHEMA_DIR", "");
    std::vector<fs::path> candidates;
    if (override_dir.empty()) {
        const std::string executable = ExecutablePath();
        if (!executable.empty()) {
            const fs::path dir = fs::path(executable).parent_path();
            candidates.push_back(dir / "contract" / "schemas");
            candidates.push_back(dir / ".." / "contract" / "schemas");
            candidates.push_back(dir / ".." / ".." / "contract" / "schemas");
            candidates.push_back(dir / ".." / ".." / ".." / "contract"
                                  / "schemas");
        }
        candidates.emplace_back("contract/schemas");
    } else {
        candidates.emplace_back(override_dir);
    }

    std::string tried;
    for (const fs::path& candidate : candidates) {
        std::error_code status_error;
        if (fs::is_directory(candidate, status_error) && !status_error) {
            return candidate.string();
        }
        if (!tried.empty()) tried += ", ";
        tried += "\"" + candidate.string() + "\"";
    }

    error = "cannot read schema directory: tried " + tried
            + " (set UNI_SCHEMA_DIR to override)";
    return {};
}

bool LoadContent(const std::string& root, LoadedContent& out, std::ostream& err) {
    std::error_code root_error;
    const fs::file_status root_status = fs::status(root, root_error);
    if (root_error && root_error != std::errc::no_such_file_or_directory) {
        return ReportRootError(root, root_error.message(), err);
    }
    if (!fs::exists(root_status)) {
        return ReportRootError(root, std::strerror(ENOENT), err);
    }
    if (!fs::is_directory(root_status)) {
        return ReportRootError(root, "not a directory", err);
    }

    match::modload::ScanOptions options;
    options.skip_folders_without_manifest = true;
    options.reject_symlinked_folders = true;
    out.result = match::modload::ScanModsDirectory(root, options);
    if (out.result.fatal()) {
        return ReportRootError(root, "not a readable directory", err);
    }

    std::string schema_error;
    const std::string schema_dir = SchemaDirectory(schema_error);
    if (schema_dir.empty()) {
        err << schema_error << "\n";
        return false;
    }
    const match::modload::SemanticValidator validator(schema_dir);
    match::modload::ValidateLoadedMods(out.result, validator);

    out.errors.reserve(out.result.errors.size());
    for (const match::modload::LoadError& error : out.result.errors) {
        out.errors.push_back(ToDiagnostic(error));
    }
    out.warnings.reserve(out.result.warnings.size());
    for (const match::modload::LoadWarning& warning : out.result.warnings) {
        out.warnings.push_back(ToDiagnostic(warning));
    }
    return true;
}

const match::modload::ModReport* OwnerOf(
    const std::string& path, const std::vector<match::modload::ModReport>& reports) {
    const match::modload::ModReport* owner = nullptr;
    std::size_t owner_length = 0;
    for (const match::modload::ModReport& report : reports) {
        if (report.folder.empty()) continue;
        const bool matches = path == report.folder
                             || (path.size() > report.folder.size()
                                 && path.compare(0, report.folder.size(),
                                                 report.folder)
                                        == 0
                                 && path[report.folder.size()] == '/');
        if (!matches || report.folder.size() < owner_length) continue;
        owner = &report;
        owner_length = report.folder.size();
    }
    return owner;
}

}  // namespace uni_mods
