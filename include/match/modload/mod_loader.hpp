#pragma once

#include "match/modload/artifacts.hpp"
#include "match/modload/rule_schema.hpp"

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

/**
 * @file mod_loader.hpp
 * @brief Scans a `mods/` root into the in-memory artifact model.
 *
 * Content store: one folder per mod, each with a `mod.json`
 * manifest and optional `cards.json` / `rules.json` / `mutations.json` /
 * `decks/*.json`. The loader enforces structural rules only (well-formed
 * JSON, required manifest fields, id syntax, api gate, duplicate ids, missing
 * referenced files). Semantic validation (references, arity, graph structure,
 * mutation conflicts) is the validator's job and runs over the model this
 * loader emits.
 */

namespace match::modload {

/**
 * @brief How a scan treats folders that are not mods.
 *
 * The server scan defaults: a folder without `mod.json` is a broken mod (it is
 * reported), and a symlinked folder is followed like any other directory.
 */
struct ScanOptions {
    /** @brief Skip a folder that holds no regular `mod.json` instead of
     *         reporting it. The verify tool uses this: an author's scratch
     *         folder is not a broken mod. */
    bool skip_folders_without_manifest = false;
    /** @brief Report a symlinked folder at its `#/` root instead of following
     *         it. The verify tool refuses to let a run depend on link targets. */
    bool reject_symlinked_folders = false;
};

/**
 * @brief Scans `root` for mod folders and parses every one it finds.
 *
 * Folders are visited in deterministic (sorted) order so the emitted
 * `LoadResult::mods` is stable across filesystems, and finally sorted by
 * manifest id (see `LoadModsFromDirectory`).
 *
 * @param root    Directory holding one folder per mod.
 * @param options Folder handling; see `ScanOptions`.
 * @return LoadResult  Parsed mods on success; structured errors otherwise.
 */
LoadResult ScanModsDirectory(const std::string& root,
                             const ScanOptions& options = {});

/**
 * @brief Reads only the manifest ids of the mods under `root`.
 *
 * Boot needs the official id set to refuse a colliding Workshop bundle, and
 * nothing else. A full `ScanModsDirectory` parses every schema and hashes
 * every asset for that one set; this reads each `mod.json` and stops. A folder
 * whose manifest does not parse is skipped, so a broken mod cannot become an
 * uploadable id.
 */
std::set<std::string> ScanOfficialModIds(const std::string& root);

/**
 * @brief Order mod ids by `requires`, then by id (spec §5.14).
 *
 * `requirements` maps every id to the ids it requires. A requirement that is
 * not a key in the map is not part of the order and is ignored (the verifier
 * reports it). The result is deterministic: among the ids whose requirements
 * are already emitted, the lowest id goes next. A cycle cannot be ordered; the
 * lowest remaining id is taken first so a malformed mod set never hangs.
 */
std::vector<std::string> TopologicalModOrder(
    const std::map<std::string, std::vector<std::string>>& requirements);

/**
 * @brief False in production builds (UNI_PROD_BUILD or UNI_ENV=production):
 *        dev-only mods and freestyle lobbies must not be reachable.
 */
bool IsDevContentAllowed();

/**
 * @brief Reads the `UNI_MODS_DIR` env var (default `mods/`) and scans it.
 */
LoadResult LoadModsFromEnv();

/**
 * @brief Parses a single mod folder; errors are tagged with this folder.
 *
 * @param folder_path Path of the mod folder.
 * @param folder_name Folder name (suggested id; manifest id wins).
 * @param out         Appended to on success.
 * @return true when the folder loaded without errors.
 */
bool ParseModFolder(const std::string& folder_path,
                    const std::string& folder_name,
                    LoadedMod& out,
                    std::vector<LoadError>& errors,
                    const ModSchemaLookup* required_schemas = nullptr);

/** @brief True when `id` matches `[a-z0-9_]+` in 1..32 chars. */
bool IsValidLocalId(const std::string& id);

/** @brief True when `id` matches `namespace:local` with both parts valid. */
bool IsValidKindId(const std::string& id);

/**
 * @brief True when every mod in `card.requires_mods` is in `active_mod_ids`.
 *
 * An empty `requires_mods` means the card is always active. A required mod that
 * is not in the active list makes the card inactive.
 */
bool CardActive(const CardDef& card,
                const std::vector<std::string>& active_mod_ids);

/**
 * @brief Expands the data deck `deck_id` ("uni:classic") for the active mods.
 *
 * Settings are the lobby count values by manifest id. Returns the `DeckDef`
 * the assembler takes. On a diagnostic, `error` holds the formatted first
 * diagnostic and the returned deck is default-constructed with no cards.
 *
 * An empty `active_mod_ids` expands with every loaded mod active, but the
 * returned deck then carries an empty mod list, which the assembler rejects.
 *
 * @param mods           The loaded mods that contribute schemas.
 * @param deck_id        Full deck id, e.g. `uni:classic`.
 * @param active_mod_ids The mods the match enables, in the order given.
 * @param settings       Already-merged settings by manifest setting id.
 * @param error          Set to the formatted first diagnostic on failure.
 */
DeckDef ExpandDeckDef(const std::vector<LoadedMod>& mods,
                      const std::string& deck_id,
                      const std::vector<std::string>& active_mod_ids,
                      const std::map<std::string, std::int64_t>& settings,
                      std::string& error);

/**
 * @brief Default settings of a mod: each manifest setting of type int, id to
 *        default. A setting without an id or an integer default is skipped.
 */
std::map<std::string, std::int64_t> DefaultSettings(const LoadedMod& mod);

/**
 * @brief The namespace rule: a mod defines ids only in its own namespace, and
 *        only the `uni` mod defines `uni:` ids.
 *
 * References to ids of another namespace are not definitions and are not
 * checked here.
 *
 * @param mod_id  The mod that defines the id.
 * @param full_id The defined id, expected as `namespace:name`.
 * @return An empty string when the id is allowed; else the reason.
 */
std::string NamespaceRuleViolation(const std::string& mod_id,
                                   const std::string& full_id);

/**
 * @brief The mod a cardschema diagnostic belongs to, read from its
 *        `mods/<id>/` file label; empty when the label is not mod-prefixed.
 *
 * @param file The diagnostic file label.
 */
std::string CatalogDiagnosticModId(const std::string& file);

/**
 * @brief The mods a cardschema diagnostic is charged to, read from its
 *        `mods/<id>/` file label.
 *
 * A catalog diagnostic carries the label of the file that caused it, so the
 * loader charges it to the mod the label names and drops that mod. A label
 * that does not name a mod folder is not attributable; the returned list then
 * holds every loaded mod id, which makes the caller fail closed: the
 * diagnostic goes to the flat report and every mod that contributed to the
 * catalog is dropped.
 *
 * @param file           The diagnostic file label.
 * @param loaded_mod_ids The mods that contributed to the catalog.
 * @return The owners; empty only when no mod contributed.
 */
std::vector<std::string> CatalogDiagnosticOwners(
    const std::string& file, const std::vector<std::string>& loaded_mod_ids);

}  // namespace match::modload
