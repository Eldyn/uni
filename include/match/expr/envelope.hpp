#pragma once

#include <array>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

#include <match/expr/diagnostic.hpp>

/**
 * @brief The one schema v1 envelope reader shared by every loader.
 *
 * A v1 file is `{format_version, <one root key>}`. The root key decides the
 * file type; the folder decides which root keys a loader accepts. The version
 * policy is major 1 (`1`, `1.2` and `1.2.3` all load), matching the loader
 * policy the spec records in §5.1 and C1.
 *
 * Every envelope problem is reported with a code, a JSON pointer and the same
 * message, whether the caller is the mod loader, the card-schema loader or the
 * verify tool:
 *
 * - `envelope.format_version` at `/format_version`
 * - `envelope.root.missing` at `/`
 * - `envelope.root.multiple` at `/`
 * - `envelope.root.unknown` at `/<root>`
 * - `envelope.root.folder` at `/<root>` (known root, wrong folder)
 * - `envelope.type` at `/<root>` (wrong root or a non-object body)
 */
namespace match::expr::envelope {

inline constexpr std::string_view kFormatVersionKey = "format_version";

/// @brief The manifest root key; every mod folder has one `mod.json`.
inline constexpr std::string_view kModRoot = "mod";

/// @brief The major version every v1 loader accepts.
inline constexpr int kSupportedMajor = 1;

/// @brief Every plain root key of schema v1 (spec §5.1), one source of truth.
inline constexpr std::array<std::string_view, 18> kRootKeys = {
    "attribute",     "attribute_member", "kind",          "deck",
    "property",      "status",           "rule",          "mutation",
    "presentation",  "binding",          "streak",        "derived_event",
    "glossary_entry", "table",           "entity",        "event",
    "settings",      "mod"};

/// @brief True when `key` is one of the v1 root keys.
bool IsRootKey(std::string_view key);

/**
 * @brief True when `text` is `major[.minor[.patch]]` with the supported major.
 *
 * Each part is one or more decimal digits; more than three parts is invalid.
 */
bool IsSupportedFormatVersion(std::string_view text);

/// @brief What one caller accepts: the folder roots and/or the expected root.
struct Spec {
    /// @brief The root key this file must declare; empty when the folder decides.
    std::string_view expected_root;
    /// @brief The roots this folder accepts; null accepts every root key.
    const std::vector<std::string_view>* allowed_roots = nullptr;
    /// @brief The folder label in `envelope.root.folder`; empty for no check.
    std::string_view folder;
};

/// @brief The outcome of reading one envelope.
struct ReadResult {
    bool ok = false;
    /// @brief The single root key when `ok`.
    std::string root;
    /// @brief The root value when `ok` is true; the caller reads it as its type.
    nlohmann::json body;
};

/**
 * @brief Read one v1 envelope from an already parsed JSON document.
 *
 * A non-object document is the caller's own shape error and yields
 * `ok == false` with no diagnostic. Version and root problems are collected
 * together, so a file with both a bad version and a wrong root reports both.
 * The document is not copied; only the one root body is.
 *
 * @param document Parsed JSON file.
 * @param spec     Accepted roots / expected root for this caller.
 * @param file     File label for the diagnostics.
 * @param diagnostics Appended to on error.
 */
ReadResult ReadEnvelope(const nlohmann::json& document, const Spec& spec,
                        const std::string& file,
                        std::vector<Diagnostic>& diagnostics);

}  // namespace match::expr::envelope
