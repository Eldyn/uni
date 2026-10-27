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
ExprTypeMap CardPropertySchema(const cardschema::ModSchema& schema);
ExprTypeMap CardSlotSchema(const cardschema::ModSchema& schema);
/** @brief Every match-scoped property declaration (`@match.<id>` schema). */
ExprTypeMap MatchPropertySchema(const cardschema::ModSchema& schema);
std::optional<match::expr::Type> ExprTypeOfPropertyType(std::string_view type);

}  // namespace match::modload
