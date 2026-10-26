#pragma once

#include <match/expr/types.hpp>
#include <match/modload/artifacts.hpp>

#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace match::modload {

using ExprTypeMap = std::map<std::string, match::expr::Type>;

match::expr::Schema RuleSchema(std::string_view hook,
                               const ExprTypeMap& settings = {},
                               const ExprTypeMap& card_properties = {},
                               const ExprTypeMap& card_slots = {},
                               const ExprTypeMap& match_properties = {});

ExprTypeMap SettingsSchema(const ModManifest& manifest);
/**
 * @brief The deck-bag key for a declared `@settings.<name>`.
 *
 * A rule declares `uni:<setting>` (spec §5.13) while the runtime bag stores the
 * bare `<setting>` (the manifest id); this is the one mapping between them.
 */
std::string RuntimeSettingKey(std::string_view declared);
ExprTypeMap CardPropertySchema(const cardschema::ModSchema& schema);
ExprTypeMap CardSlotSchema(const cardschema::ModSchema& schema);
/** @brief Every match-scoped property declaration (`@match.<id>` schema). */
ExprTypeMap MatchPropertySchema(const cardschema::ModSchema& schema);
std::optional<match::expr::Type> ExprTypeOfPropertyType(std::string_view type);

}  // namespace match::modload
