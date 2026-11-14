#pragma once

#include <match/expr/types.hpp>
#include <match/modload/artifacts.hpp>

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace match::modload {

using ExprTypeMap = std::map<std::string, match::expr::Type>;

match::expr::Schema RuleSchema(std::string_view hook,
                               const ExprTypeMap& settings = {},
                               const ExprTypeMap& card_properties = {},
                               const ExprTypeMap& card_slots = {},
                               const ExprTypeMap& match_properties = {});

/** @brief The card schema of the mod named by `mod_id`, or nullptr. */
using ModSchemaLookup =
    std::function<const cardschema::ModSchema*(const std::string& mod_id)>;

/**
 * @brief `own` plus the property declarations of every mod `manifest` requires.
 *
 * A rule may read a card or match property declared by a mod it requires, so
 * its expressions check against this view instead of the mod's own schema. A
 * property the mod declares itself wins over a required one with the same id.
 */
/**
 * @brief A lookup over `mods`; the vector must outlive the returned callable.
 */
ModSchemaLookup LookupModSchemas(const std::vector<LoadedMod>& mods);

cardschema::ModSchema RuleViewSchema(const cardschema::ModSchema& own,
                                     const ModManifest& manifest,
                                     const ModSchemaLookup& lookup);

ExprTypeMap SettingsSchema(const ModManifest& manifest);
ExprTypeMap CardPropertySchema(const cardschema::ModSchema& schema);
ExprTypeMap CardSlotSchema(const cardschema::ModSchema& schema);
/** @brief Every match-scoped property declaration (`@match.<id>` schema). */
ExprTypeMap MatchPropertySchema(const cardschema::ModSchema& schema);
std::optional<match::expr::Type> ExprTypeOfPropertyType(std::string_view type);

}  // namespace match::modload
