#pragma once

#include "match/modload/artifacts.hpp"
#include "match/modload/restriction.hpp"
#include "match/modload/rule_schema.hpp"

#include <array>
#include <map>
#include <string>
#include <string_view>
#include <vector>

/**
 * @file semantic_validator.hpp
 * @brief Semantic validation of the artifact model.
 *
 * Runs the ordered checks 1-8 over `LoadedMod` values (never re-reading JSON):
 * schema conformance, id syntax/uniqueness, reference resolution, op
 * arity/type, graph structure, mutation conflicts, deck validation and
 * selector sanity. The first failing check's errors are returned; the shape is
 * always `{check, artifact, path, message}`.
 *
 * Check ids (stable short strings):
 *   schema.invalid, schema.unsupported, schema.missing   (check 1)
 *   id.syntax, id.duplicate                              (check 2)
 *   ref.kind, ref.status, ref.tag, ref.restriction,
 *   ref.graph                                            (check 3)
 *   op.unknown, op.arity, op.type, op.bounds, graph.node,
 *   hook.name                                            (check 4)
 *   graph.cycle, graph.unreachable, graph.call_original,
 *   window.default                                       (check 5)
 *   mutation.conflict, manifest.requires, manifest.modifies,
 *   manifest.tags, tag.undefined                         (check 6)
 *   property.writable_by                                 (check 6)
 *   rule.event, rule.when, step.invalid, mutation.target,
 *   mutation.selector, mutation.steps, mutation.action,
 *   mutation.form                                        (check 4)
 *   status.stack, status.scope, status.duration,
 *   status.visibility                                     (load-time)
 *   deck.kind, deck.count, deck.mod, deck.setting        (check 7)
 *   selector.unknown, selector.scope                     (check 8)
 */

namespace match::modload {

/** @brief Schema filenames inside the contract schema directory. */
namespace schema_files {
inline constexpr const char* kMod = "mod.schema.json";
inline constexpr const char* kRules = "rules.schema.json";
inline constexpr const char* kMutations = "mutations.schema.json";
inline constexpr const char* kDeck = "deck.schema.json";
inline constexpr const char* kTables = "tables.schema.json";
inline constexpr const char* kEntities = "entities.schema.json";
inline constexpr const char* kPresentations = "presentations.schema.json";
inline constexpr const char* kEvents = "events.schema.json";
inline constexpr const char* kStreaks = "streaks.schema.json";
inline constexpr const char* kDerived = "derived.schema.json";
inline constexpr const char* kBindings = "bindings.schema.json";
inline constexpr const char* kGlossary = "glossary.schema.json";
}  // namespace schema_files

/**
 * @brief The order of the validation stages. The first stage that reports an
 *        error ends the run.
 *
 * "uni" holds the checks of the old-style kinds; the errors of the `uni` mod
 * come first inside every stage. "texts" also holds the glossary checks: they
 * need the texts files.
 */
inline constexpr std::array<std::string_view, 6> kValidationStageOrder = {
    "uni", "events", "streaks", "derived", "presentations", "texts"};

/**
 * @struct SchemaViolation
 * @brief One schema failure: instance JSON path + human reason.
 */
struct SchemaViolation {
    std::string path;     /**< JSON-pointer-ish path into the instance. */
    std::string message;  /**< human-readable reason. */
};

/**
 * @class JsonSchemaSubsetValidator
 * @brief In-process draft-2020-12 SUBSET validator (no new dependency).
 *
 * Supported validation keywords: `type`, `required`, `properties`,
 * `additionalProperties`, `items`, `enum`, `const`, `pattern`,
 * `minLength`, `maxLength`, `minimum`, `maximum`, `oneOf`, `propertyNames`,
 * `$ref` (same-document `#/...` only). Structural/annotation keywords are
 * accepted and ignored: `$schema`, `$id`, `$defs`, `title`, `description`,
 * `default`, `examples`, `deprecated`, `readOnly`, `writeOnly`.
 *
 * NOTE: `propertyNames` is not in the brief's minimal list, but
 * `contract/schemas/deck.schema.json` uses it; without support every deck
 * would be rejected as an unsupported-schema error. It is therefore supported.
 *
 * Any other keyword makes `Compile` fail loudly ( check 1: an
 * unsupported keyword must never silently pass). Array-form `items` and
 * external `$ref` are unsupported and fail compilation.
 */
class JsonSchemaSubsetValidator {
   public:
    /** @brief Keywords this validator understands (validation + structural). */
    static const std::vector<std::string>& SupportedKeywords();

    /**
     * @brief Compile a schema document.
     * @return false with `error` set when a keyword is unsupported/malformed.
     */
    static bool Compile(const nlohmann::json& schema,
                        JsonSchemaSubsetValidator& out,
                        std::string& error);

    /** @brief Validate an instance; empty result means conformant. */
    std::vector<SchemaViolation> Validate(const nlohmann::json& instance) const;

   private:
    nlohmann::json root_ = nlohmann::json::object();
};

/**
 * @class SemanticValidator
 * @brief Ordered semantic checks over the loaded artifact model.
 */
class SemanticValidator {
   public:
    /** @brief A compiled schema (or the reason it could not compile). */
    struct CompiledSchema {
        bool ok = false;
        bool missing = false;
        std::string error;
        JsonSchemaSubsetValidator validator;
    };

    /** @brief Errors and warnings of a set-level check. */
    struct SetValidation {
        std::vector<LoadError> errors;
        std::vector<LoadWarning> warnings;
    };

    /**
     * @param schema_dir Directory holding `contract/schemas/*.schema.json`.
     *                   An empty or unreadable directory makes check 1 emit
     *                   `schema.missing`.
     */
    explicit SemanticValidator(std::string schema_dir);

    /**
     * @brief Checks 1-6 and 8 for one mod folder (check 7 runs on a deck).
     *
     * Cross-namespace references are deferred here (the active set is
     * unknown); local-namespace references resolve. `ValidateMatchSet`
     * resolves the full set.
     *
     * @return Errors of the first failing check; empty when valid.
     */
    std::vector<LoadError> ValidateMod(
        const LoadedMod& mod,
        const ModSchemaLookup* required_schemas = nullptr) const;

    /**
     * @brief The warnings of the checks for one mod (a binding that reads a
     *        field with a partial audience). A warning never removes a mod.
     */
    std::vector<LoadWarning> WarningsOf(
        const LoadedMod& mod,
        const ModSchemaLookup* required_schemas = nullptr) const;

    /**
     * @brief The warnings of a whole active set, including cross-mod tag
     *        definer checks that a single-mod scan must defer.
     */
    std::vector<LoadWarning> WarningsOfSet(
        const std::vector<LoadedMod>& mods) const;

    /**
     * @brief Cross-mod checks over a loaded set, without a deck.
     *
     * Runs `requires` satisfiability, tag definers, `modifies` coverage and
     * mutation conflicts for the set as if every mod were active. The load path
     * uses this so a missing requirement or cross-mod conflict cannot be
     * silently dropped.
     */
    SetValidation ValidateSet(const std::vector<LoadedMod>& mods) const;

    /**
     * @brief Checks 1-8 across the active mod set plus the selected deck,
     *        returning both errors and warnings.
     *
     * The match-start path uses this so an unsatisfied `requires` is an error
     * and a cross-mod mutation conflict is surfaced as a warning.
     */
    SetValidation ValidateMatchSetDetailed(
        const std::vector<LoadedMod>& mods,
        const DeckDef& deck) const;

    /**
     * @brief Semantic checks across an active set and deck, without re-running
     *        the JSON schemas.
     *
     * Used at match start, where the mods were schema-checked at load and the
     * deck is a lobby snapshot rather than a `decks/*.json` file.
     */
    SetValidation ValidateMatchSetChecks(
        const std::vector<LoadedMod>& mods,
        const DeckDef& deck) const;

    /**
     * @brief Checks 1-8 across the active mod set plus the selected deck.
     *
     * @param mods The active mods, in lobby priority order.
     * @param deck The selected deck snapshot.
     * @return Errors of the first failing check; empty when valid.
     */
    std::vector<LoadError> ValidateMatchSet(
        const std::vector<LoadedMod>& mods,
        const DeckDef& deck) const;

    /** @brief Load + compile a schema by filename, caching the result. */
    const CompiledSchema& Schema(const std::string& filename) const;

   private:
    std::string schema_dir_;
    mutable std::map<std::string, CompiledSchema> schema_cache_;
};

/**
 * @brief Runs the ordered validation stages on every loaded mod and removes
 *        the mods that fail.
 *
 * A failing mod leaves `result.mods`; its errors join `result.errors` and its
 * report turns `ok = false`. A schema directory that cannot be read is logged
 * and the stages are skipped (the loader checks stay in force), so a
 * deployment mistake cannot remove every mod.
 *
 * @param result    The scan result to check; changed in place.
 * @param validator The validator with the schema directory.
 */
void ValidateLoadedMods(LoadResult& result,
                        const SemanticValidator& validator);

}  // namespace match::modload
