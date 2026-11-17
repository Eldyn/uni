#include <match/modload/rule_schema.hpp>

#include <match/modload/event_catalogue.hpp>

#include <set>

namespace match::modload {

std::optional<match::expr::Type> ExprTypeOfPropertyType(std::string_view type) {
    using match::expr::Type;
    if (type == "int") return Type::kInt;
    if (type == "float" || type == "number") return Type::kFloat;
    if (type == "bool" || type == "boolean") return Type::kBool;
    if (type == "string") return Type::kString;
    if (type == "member") return Type::kMemberSet;
    return std::nullopt;
}

ExprTypeMap SettingsSchema(const ModManifest& manifest) {
    ExprTypeMap out;
    for (const SettingDecl& setting : manifest.settings) {
        if (const std::optional<match::expr::Type> type =
                ExprTypeOfPropertyType(setting.type);
            type.has_value()) {
            out[manifest.id + ":" + setting.id] = *type;
        }
    }
    return out;
}

ExprTypeMap CardPropertySchema(const cardschema::ModSchema& schema) {
    ExprTypeMap out;
    for (const cardschema::PropertyDef& property : schema.properties) {
        if (property.scope != "card") continue;
        if (const std::optional<match::expr::Type> type =
                ExprTypeOfPropertyType(property.type);
            type.has_value()) {
            out[property.identifier] = *type;
        }
    }
    return out;
}

ExprTypeMap CardSlotSchema(const cardschema::ModSchema& schema) {
    ExprTypeMap out;
    for (const cardschema::KindTemplate& kind : schema.kinds) {
        for (const cardschema::SlotBinding& slot : kind.slots) {
            const std::string name =
                !slot.name.empty()
                    ? slot.name
                    : slot.attribute.substr(slot.attribute.find(':') + 1);
            if (!name.empty()) out[name] = match::expr::Type::kMemberSet;
        }
    }
    return out;
}

ExprTypeMap MatchPropertySchema(const cardschema::ModSchema& schema) {
    ExprTypeMap out;
    for (const cardschema::PropertyDef& property : schema.properties) {
        if (property.scope != "match") continue;
        if (const std::optional<match::expr::Type> type =
                ExprTypeOfPropertyType(property.type);
            type.has_value()) {
            out[property.identifier] = *type;
        }
    }
    return out;
}

ModSchemaLookup LookupModSchemas(const std::vector<LoadedMod>& mods) {
    return [&mods](const std::string& mod_id) -> const cardschema::ModSchema* {
        for (const LoadedMod& mod : mods) {
            if (mod.manifest.id == mod_id) return &mod.card_schema;
        }
        return nullptr;
    };
}

cardschema::ModSchema RuleViewSchema(const cardschema::ModSchema& own,
                                     const ModManifest& manifest,
                                     const ModSchemaLookup& lookup) {
    cardschema::ModSchema view = own;
    std::set<std::string> declared;
    for (const cardschema::PropertyDef& property : view.properties) {
        declared.insert(property.identifier);
    }
    for (const ModRequirement& requirement : manifest.requirements) {
        const cardschema::ModSchema* required = lookup(requirement.mod);
        if (required == nullptr) continue;
        for (const cardschema::PropertyDef& property : required->properties) {
            if (declared.insert(property.identifier).second) {
                view.properties.push_back(property);
            }
        }
    }
    return view;
}

match::expr::Schema RuleSchema(std::string_view hook, const ExprTypeMap& settings,
                               const ExprTypeMap& card_properties,
                               const ExprTypeMap& card_slots,
                               const ExprTypeMap& match_properties) {
    using match::expr::Type;
    match::expr::Schema schema;
    schema.variables["event"] = match::expr::VariableInfo{Type::kString, false};
    if (const EventBinding* binding = FindEventBinding(hook); binding != nullptr) {
        for (const EventVariable& variable : binding->variables) {
            schema.variables[variable.name] =
                match::expr::VariableInfo{variable.type, variable.optional};
        }
    }
    schema.seat_properties = {
        {"hand_size", Type::kInt}, {"seat", Type::kInt},
        {"name", Type::kString}, {"hand", Type::kCardSet}};
    // INFO: the uni slots stay as fallbacks until every shipped kind is read
    //       from the mod card schema. The tables below are fallbacks only, so a
    //       caller entry overwrites a colliding built-in name.
    schema.card_slots = {{"color", Type::kMemberSet}, {"value", Type::kMemberSet}};
    schema.card_properties = {{"kind", Type::kString}};
    // INFO: `uni:active_color` is a match property declared by the `uni`
    //       property file, so it reaches this table through the caller's
    //       schema like every other match property; no hardcoded row remains.
    schema.match_properties = {{"top", Type::kCard},
                               {"direction", Type::kString},
                               {"turn", Type::kInt},
                               {"deck_size", Type::kInt},
                               {"discard_size", Type::kInt}};
    auto overwrite = [](std::map<std::string, Type>& target,
                        const ExprTypeMap& declared) {
        for (const auto& [name, type] : declared) {
            target.insert_or_assign(name, type);
        }
    };
    overwrite(schema.card_properties, card_properties);
    overwrite(schema.card_slots, card_slots);
    overwrite(schema.match_properties, match_properties);
    schema.settings = settings;
    return schema;
}

}  // namespace match::modload
