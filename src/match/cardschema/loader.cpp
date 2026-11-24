#include <match/cardschema/loader.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <match/cardschema/identifier.hpp>
#include <match/cardschema/internal.hpp>
#include <match/expr/condition.hpp>
#include <match/expr/diagnostic.hpp>
#include <match/expr/envelope.hpp>
#include <match/expr/parser.hpp>
#include <match/expr/schema_json.hpp>

namespace match::cardschema {

namespace {

namespace fs = std::filesystem;

using internal::AddError;

// INFO: the loader reads at most this many bytes per file; a larger file is
// rejected before it is read, and the read is capped one byte past the limit so
// a file that grows between the size check and the read cannot slip through.
constexpr std::uintmax_t kMaximumCardFileBytes = 1048576;

// INFO: a kind orders its slots in `slot_order`; a longer list is rejected so a
// hostile kind cannot make the resolver walk an unbounded slot list.
constexpr std::size_t kMaximumSlotsPerKind = 64;

const std::vector<std::string_view>& AllowedRootsFor(const std::string& folder) {
    static const std::vector<std::string_view> attributes = {"attribute",
                                                             "attribute_member"};
    static const std::vector<std::string_view> kinds = {"kind"};
    static const std::vector<std::string_view> decks = {"deck"};
    static const std::vector<std::string_view> properties = {"property"};
    static const std::vector<std::string_view> none;
    if (folder == "attributes") {
        return attributes;
    }
    if (folder == "kinds") {
        return kinds;
    }
    if (folder == "decks") {
        return decks;
    }
    if (folder == "properties") {
        return properties;
    }
    return none;
}

bool Contains(const std::vector<std::string>& values, const std::string& value) {
    return std::find(values.begin(), values.end(), value) != values.end();
}

std::string PointerFor(const std::string& key) {
    return match::expr::AppendPointerToken(match::expr::kRootPointer, key);
}

std::string PathLabel(const std::string& mod_id, const fs::path& relative) {
    return "mods/" + mod_id + "/" + relative.generic_string();
}

std::string RelativeLabel(const std::string& mod_id, const fs::path& mod_directory,
                          const fs::path& path) {
    return PathLabel(mod_id, path.lexically_relative(mod_directory));
}

void CheckUnknownKeys(const json& object, const std::vector<std::string>& known,
                      const std::string& file, const std::string& pointer,
                      std::vector<Diagnostic>& diagnostics) {
    for (const auto& entry : object.items()) {
        if (Contains(known, entry.key())) {
            continue;
        }
        AddError(diagnostics, file,
                 match::expr::AppendPointerToken(pointer, entry.key()),
                 "unknown key \"" + entry.key() + "\"",
                 match::expr::SuggestClosest(entry.key(), known));
    }
}

std::optional<std::string> ReadString(const json& object, const char* key,
                                      const std::string& file, const std::string& pointer,
                                      std::vector<Diagnostic>& diagnostics,
                                      bool required) {
    const auto entry = object.find(key);
    const std::string key_pointer = match::expr::AppendPointerToken(pointer, key);
    if (entry == object.end()) {
        if (required) {
            AddError(diagnostics, file, key_pointer,
                     "missing required key \"" + std::string(key) + "\"");
        }
        return std::nullopt;
    }
    if (!entry->is_string()) {
        AddError(diagnostics, file, key_pointer,
                 "key \"" + std::string(key) + "\" must be a string");
        return std::nullopt;
    }
    return entry->get<std::string>();
}

std::string QuotedValues(const std::vector<std::string>& values) {
    std::string text;
    for (std::size_t index = 0; index < values.size(); ++index) {
        if (index != 0) {
            text += ", ";
        }
        text += "\"" + values[index] + "\"";
    }
    return text;
}

// INFO: `%.15g` prints a whole-number bound as `0` and `5` while keeping 15
// significant digits, so a large bound does not lose precision below its value.
std::string FormatNumber(double value) {
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%.15g", value);
    return buffer;
}

std::optional<std::string> ReadEnum(const json& object, const char* key,
                                    const std::vector<std::string>& candidates,
                                    const std::string& file, const std::string& pointer,
                                    std::vector<Diagnostic>& diagnostics, bool required = false) {
    const std::optional<std::string> value =
        ReadString(object, key, file, pointer, diagnostics, required);
    if (!value) {
        return std::nullopt;
    }
    if (!Contains(candidates, *value)) {
        AddError(diagnostics, file, match::expr::AppendPointerToken(pointer, key),
                 "key \"" + std::string(key) + "\" must be one of " +
                     QuotedValues(candidates),
                 match::expr::SuggestClosest(*value, candidates));
        return std::nullopt;
    }
    return value;
}

bool ValidateIdentifier(const std::string& identifier, const std::string& mod_id,
                        const std::string& file, const std::string& pointer,
                        const char* what, std::vector<Diagnostic>& diagnostics) {
    if (!IsValidIdentifier(identifier)) {
        AddError(diagnostics, file, pointer,
                 std::string(what) + " \"" + identifier +
                     "\" is not a valid identifier; a local name uses [a-z0-9_] "
                     "(1 to 32 characters)");
        return false;
    }
    if (NamespaceOf(identifier) != mod_id) {
        AddError(diagnostics, file, pointer,
                 std::string(what) + " \"" + identifier + "\" must use the namespace \"" +
                     mod_id + "\"");
        return false;
    }
    return true;
}

// INFO: an id declared by a file must keep the file greppable: the local name of
// the declared identifier equals the file stem, so `attributes/color.json`
// declares `uni:color` and `attributes/color/red.json` declares `uni:red`.
void CheckIdentifierMatchesFile(const std::string& identifier, const std::string& stem,
                                const std::string& file, const std::string& id_pointer,
                                std::vector<Diagnostic>& diagnostics) {
    if (LocalNameOf(identifier) == stem) {
        return;
    }
    AddError(diagnostics, file, id_pointer,
             "identifier \"" + identifier + "\" does not match the file name \"" + stem +
                 ".json\"");
}

const std::vector<std::string>& ContributionKeys() {
    static const std::vector<std::string> keys = {"sprite", "tint", "shader", "parameters",
                                                  "band", "when", "explicit", "surfaces"};
    return keys;
}

const std::vector<std::string>& BandNames() {
    static const std::vector<std::string> names = {"base", "attribute", "override", "runtime"};
    return names;
}

Band BandFromName(const std::string& name) {
    if (name == "attribute") {
        return Band::kAttribute;
    }
    if (name == "override") {
        return Band::kOverride;
    }
    if (name == "runtime") {
        return Band::kRuntime;
    }
    return Band::kBase;
}

// INFO: a tint is `#rrggbb`: a leading `#` and exactly six hexadecimal digits.
bool IsValidTint(const std::string& tint) {
    if (tint.size() != 7 || tint.front() != '#') {
        return false;
    }
    for (std::size_t index = 1; index < tint.size(); ++index) {
        const char character = tint[index];
        const bool digit = character >= '0' && character <= '9';
        const bool lower = character >= 'a' && character <= 'f';
        const bool upper = character >= 'A' && character <= 'F';
        if (!digit && !lower && !upper) {
            return false;
        }
    }
    return true;
}

const std::vector<std::string>& SurfaceKeys() {
    static const std::vector<std::string> keys = {"mask", "channel"};
    return keys;
}

const std::vector<std::string>& SurfaceChannels() {
    static const std::vector<std::string> channels = {"red", "green", "blue"};
    return channels;
}

// INFO: a surface is a mask image plus the channel the slot reads from it: one
// of `red`, `green`, `blue`.
void ParseSurfaces(const json& value, const std::string& file, const std::string& pointer,
                   std::vector<Diagnostic>& diagnostics,
                   std::map<std::string, SurfaceDef>& surfaces) {
    if (!value.is_object()) {
        AddError(diagnostics, file, pointer, "key \"surfaces\" must be an object");
        return;
    }
    for (const auto& entry : value.items()) {
        const std::string surface_pointer = match::expr::AppendPointerToken(pointer, entry.key());
        const json& surface = entry.value();
        if (!surface.is_object()) {
            AddError(diagnostics, file, surface_pointer, "surface must be an object");
            continue;
        }
        CheckUnknownKeys(surface, SurfaceKeys(), file, surface_pointer, diagnostics);
        SurfaceDef definition;
        if (const std::optional<std::string> mask =
                ReadString(surface, "mask", file, surface_pointer, diagnostics, true)) {
            definition.mask = *mask;
        }
        if (const std::optional<std::string> channel =
                ReadEnum(surface, "channel", SurfaceChannels(), file, surface_pointer, diagnostics,
                         true)) {
            definition.channel = *channel;
        }
        surfaces[entry.key()] = definition;
    }
}

void ParseContribution(const json& value, Band default_band, const std::string& file,
                       const std::string& pointer, std::vector<Diagnostic>& diagnostics,
                       Contribution& contribution) {
    if (!value.is_object()) {
        AddError(diagnostics, file, pointer, "contribution must be an object");
        return;
    }
    CheckUnknownKeys(value, ContributionKeys(), file, pointer, diagnostics);

    contribution.band = default_band;
    contribution.pointer = pointer;

    if (const std::optional<std::string> sprite =
            ReadString(value, "sprite", file, pointer, diagnostics, false)) {
        contribution.sprite = *sprite;
    }
    if (const std::optional<std::string> shader =
            ReadString(value, "shader", file, pointer, diagnostics, false)) {
        contribution.shader = *shader;
    }
    if (const std::optional<std::string> tint =
            ReadString(value, "tint", file, pointer, diagnostics, false)) {
        if (IsValidTint(*tint)) {
            contribution.tint = *tint;
        } else {
            AddError(diagnostics, file, match::expr::AppendPointerToken(pointer, "tint"),
                     "key \"tint\" must be a \"#rrggbb\" color");
        }
    }
    if (const std::optional<std::string> band =
            ReadEnum(value, "band", BandNames(), file, pointer, diagnostics, false)) {
        contribution.band = BandFromName(*band);
    }
    if (const std::optional<std::string> when =
            ReadString(value, "when", file, pointer, diagnostics, false)) {
        contribution.when = *when;
        // INFO: `when` is an expression. Parse it here for its syntax and node
        // budget; the schema-aware check runs in task 13.
        const match::expr::ConditionParseResult parsed = match::expr::ParseCondition(
            *when, file, match::expr::AppendPointerToken(pointer, "when"));
        for (const Diagnostic& diagnostic : parsed.diagnostics) {
            AddError(diagnostics, diagnostic.file, diagnostic.pointer, diagnostic.message,
                     diagnostic.suggestion);
        }
    }

    const auto explicit_override = value.find("explicit");
    if (explicit_override != value.end()) {
        if (!explicit_override->is_boolean()) {
            AddError(diagnostics, file, match::expr::AppendPointerToken(pointer, "explicit"),
                     "key \"explicit\" must be a boolean");
        } else {
            contribution.explicit_override = explicit_override->get<bool>();
        }
    }

    const auto parameters = value.find("parameters");
    if (parameters != value.end()) {
        bool valid = parameters->is_array() && parameters->size() <= 8;
        if (valid) {
            for (const auto& row : *parameters) {
                if (!row.is_array() || row.size() > 4) {
                    valid = false;
                    break;
                }
                for (const auto& component : row) {
                    if (!component.is_number()) {
                        valid = false;
                        break;
                    }
                }
                if (!valid) break;
            }
        }
        if (!valid) {
            AddError(diagnostics, file, match::expr::AppendPointerToken(pointer, "parameters"),
                     "key \"parameters\" must be an array of at most 8 rows of at most 4 numbers");
        } else {
            contribution.parameters = *parameters;
        }
    }

    const auto surfaces = value.find("surfaces");
    if (surfaces != value.end()) {
        ParseSurfaces(*surfaces, file, match::expr::AppendPointerToken(pointer, "surfaces"),
                      diagnostics, contribution.surfaces);
    }
}

// INFO: `contribute` maps a slot name or `all` to a contribution. The default
// band depends on the owner: a kind and a deck back contribute at `base`, a
// member at `attribute`.
void ParseContributionMap(const json& contribute, Band default_band, const std::string& file,
                          const std::string& pointer, std::vector<Diagnostic>& diagnostics,
                          ContributionMap& out) {
    if (!contribute.is_object()) {
        AddError(diagnostics, file, pointer, "key \"contribute\" must be an object");
        return;
    }
    for (const auto& entry : contribute.items()) {
        Contribution contribution;
        ParseContribution(entry.value(), default_band, file,
                          match::expr::AppendPointerToken(pointer, entry.key()), diagnostics,
                          contribution);
        out[entry.key()] = std::move(contribution);
    }
}

const std::vector<std::string>& MemberKeys(bool allow_attribute) {
    static const std::vector<std::string> standalone = {
        "attribute", "identifier", "display_name", "tags", "order",
        "contribute", "properties", "identifier_alias"};
    static const std::vector<std::string> inline_keys = {
        "identifier", "display_name", "tags", "order",
        "contribute", "properties", "identifier_alias"};
    return allow_attribute ? standalone : inline_keys;
}

const std::vector<std::string>& KindKeys() {
    static const std::vector<std::string> keys = {
        "identifier", "abstract", "extends", "tags", "attributes", "symmetric",
        "slot_order", "identifier_format", "title_format", "face",
        "window", "auto_trigger", "label_key", "description_key", "properties",
        "contribute"};
    return keys;
}

const std::vector<std::string>& SlotKeys() {
    static const std::vector<std::string> keys = {"attribute", "name", "surface"};
    return keys;
}

void ReadStringArray(const json& object, const char* key, const char* element_error,
                     const char* duplicate_prefix, const std::string& file,
                     const std::string& pointer, std::vector<Diagnostic>& diagnostics,
                     std::vector<std::string>& out) {
    const auto entry = object.find(key);
    if (entry == object.end()) {
        return;
    }
    const std::string array_pointer = match::expr::AppendPointerToken(pointer, key);
    if (!entry->is_array()) {
        AddError(diagnostics, file, array_pointer,
                 "key \"" + std::string(key) + "\" must be an array");
        return;
    }
    std::set<std::string> seen;
    for (std::size_t index = 0; index < entry->size(); ++index) {
        const json& item = (*entry)[index];
        const std::string element_pointer =
            match::expr::AppendPointerToken(array_pointer, std::to_string(index));
        if (!item.is_string() || item.get<std::string>().empty()) {
            AddError(diagnostics, file, element_pointer, element_error);
            continue;
        }
        const std::string text = item.get<std::string>();
        if (!seen.insert(text).second) {
            AddError(diagnostics, file, element_pointer,
                     std::string(duplicate_prefix) + " \"" + text + "\"");
            continue;
        }
        out.push_back(text);
    }
}

void ParseKindSlots(const json& value, const std::string& file, const std::string& pointer,
                    std::vector<Diagnostic>& diagnostics, KindTemplate& kind,
                    std::set<std::string>& declared_slot_names) {
    const auto attributes = value.find("attributes");
    if (attributes == value.end()) {
        return;
    }
    const std::string attributes_pointer =
        match::expr::AppendPointerToken(pointer, "attributes");
    if (!attributes->is_array()) {
        AddError(diagnostics, file, attributes_pointer, "key \"attributes\" must be an array");
        return;
    }

    std::set<std::string> names;
    for (std::size_t index = 0; index < attributes->size(); ++index) {
        const json& binding = (*attributes)[index];
        const std::string binding_pointer =
            match::expr::AppendPointerToken(attributes_pointer, std::to_string(index));
        if (!binding.is_object()) {
            AddError(diagnostics, file, binding_pointer,
                     "attribute binding must be an object");
            continue;
        }
        CheckUnknownKeys(binding, SlotKeys(), file, binding_pointer, diagnostics);

        const std::optional<std::string> attribute =
            ReadString(binding, "attribute", file, binding_pointer, diagnostics, true);
        const std::optional<std::string> declared_name =
            ReadString(binding, "name", file, binding_pointer, diagnostics, false);

        // INFO: the intended slot name is recorded even when a later check
        // rejects the binding, so a symmetric group that names it does not
        // report a second, cascading "unknown slot" error for a slot the author
        // did declare.
        if (declared_name) {
            declared_slot_names.insert(*declared_name);
        } else if (attribute) {
            declared_slot_names.insert(LocalNameOf(*attribute));
        }

        if (!attribute) {
            continue;
        }
        if (!IsValidIdentifier(*attribute)) {
            AddError(diagnostics, file,
                     match::expr::AppendPointerToken(binding_pointer, "attribute"),
                     "attribute \"" + *attribute + "\" is not a valid identifier");
            continue;
        }

        const std::string slot_name = declared_name ? *declared_name : LocalNameOf(*attribute);
        if (declared_name && !IsValidLocalName(*declared_name)) {
            AddError(diagnostics, file,
                     match::expr::AppendPointerToken(binding_pointer, "name"),
                     "slot name \"" + *declared_name +
                         "\" must use [a-z0-9_] (1 to 32 characters)");
            continue;
        }
        if (!names.insert(slot_name).second) {
            AddError(diagnostics, file, binding_pointer,
                     "duplicate slot name \"" + slot_name + "\"");
            continue;
        }

        SlotBinding slot;
        slot.attribute = *attribute;
        slot.name = slot_name;
        slot.attribute_pointer = match::expr::AppendPointerToken(binding_pointer, "attribute");
        if (const std::optional<std::string> surface =
                ReadString(binding, "surface", file, binding_pointer, diagnostics, false)) {
            if (!IsValidLocalName(*surface)) {
                AddError(diagnostics, file,
                         match::expr::AppendPointerToken(binding_pointer, "surface"),
                         "surface name \"" + *surface +
                             "\" must use [a-z0-9_] (1 to 32 characters)");
                continue;
            }
            slot.surface = *surface;
            slot.surface_pointer =
                match::expr::AppendPointerToken(binding_pointer, "surface");
        }
        kind.slots.push_back(std::move(slot));
    }
}

void ParseKindSymmetric(const json& value, const std::string& file, const std::string& pointer,
                        std::vector<Diagnostic>& diagnostics, KindTemplate& kind) {
    const auto symmetric = value.find("symmetric");
    if (symmetric == value.end()) {
        return;
    }
    const std::string symmetric_pointer =
        match::expr::AppendPointerToken(pointer, "symmetric");
    if (!symmetric->is_array()) {
        AddError(diagnostics, file, symmetric_pointer, "key \"symmetric\" must be an array");
        return;
    }
    std::set<std::string> grouped_slots;
    for (std::size_t group_index = 0; group_index < symmetric->size(); ++group_index) {
        const json& group = (*symmetric)[group_index];
        const std::string group_pointer =
            match::expr::AppendPointerToken(symmetric_pointer, std::to_string(group_index));
        if (!group.is_array()) {
            AddError(diagnostics, file, group_pointer,
                     "symmetric entry must be an array");
            continue;
        }
        std::vector<std::string> names;
        std::set<std::string> names_in_group;
        bool group_valid = true;
        for (std::size_t name_index = 0; name_index < group.size(); ++name_index) {
            const json& name = group[name_index];
            const std::string name_pointer =
                match::expr::AppendPointerToken(group_pointer, std::to_string(name_index));
            if (!name.is_string() || name.get<std::string>().empty()) {
                AddError(diagnostics, file, name_pointer,
                         "symmetric group entry must be a non-empty string");
                group_valid = false;
                continue;
            }
            const std::string text = name.get<std::string>();
            if (!names_in_group.insert(text).second) {
                AddError(diagnostics, file, name_pointer,
                         "duplicate slot name \"" + text + "\" in symmetric group");
                group_valid = false;
                continue;
            }
            if (grouped_slots.count(text) != 0) {
                AddError(diagnostics, file, name_pointer,
                         "slot \"" + text + "\" appears in more than one symmetric group");
                group_valid = false;
                continue;
            }
            names.push_back(text);
        }
        // INFO: a group with a bad entry is dropped; pushing it would trigger a
        // second, misleading "at least 2 slots" error for the same group.
        if (!group_valid) {
            continue;
        }
        if (names.size() < 2) {
            AddError(diagnostics, file, group_pointer,
                     "symmetric group must name at least 2 slots");
            continue;
        }
        for (const std::string& name : names) {
            grouped_slots.insert(name);
        }
        kind.symmetric_groups.push_back(std::move(names));
    }
}

void CheckSymmetricSlots(const std::string& file, const std::string& pointer,
                         std::vector<Diagnostic>& diagnostics, const KindTemplate& kind,
                         const std::set<std::string>& declared_slot_names) {
    const std::string symmetric_pointer =
        match::expr::AppendPointerToken(pointer, "symmetric");
    for (std::size_t group_index = 0; group_index < kind.symmetric_groups.size();
         ++group_index) {
        const std::vector<std::string>& group = kind.symmetric_groups[group_index];
        for (std::size_t name_index = 0; name_index < group.size(); ++name_index) {
            if (declared_slot_names.count(group[name_index]) != 0) {
                continue;
            }
            AddError(diagnostics, file,
                     match::expr::AppendPointerToken(
                         match::expr::AppendPointerToken(symmetric_pointer,
                                                         std::to_string(group_index)),
                         std::to_string(name_index)),
                     "symmetric group names unknown slot \"" + group[name_index] + "\"");
        }
    }
}

// INFO: a format string is checked before the kind is used: the placeholder
// grammar first, then every placeholder name against the kind's declared slots.
// A syntax error is the only diagnostic for that field, so a malformed format
// does not also report each name inside it as unknown.
void CheckKindFormat(const std::string& format, const char* key, const std::string& file,
                     const std::string& pointer, const std::set<std::string>& declared_slots,
                     std::vector<Diagnostic>& diagnostics) {
    const std::string field_pointer = match::expr::AppendPointerToken(pointer, key);
    if (const std::optional<std::string> syntax = ValidateFormatSyntax(format); syntax) {
        AddError(diagnostics, file, field_pointer, *syntax);
        return;
    }
    const std::vector<std::string> candidates(declared_slots.begin(), declared_slots.end());
    for (const std::string& name : FormatPlaceholderNames(format)) {
        if (declared_slots.count(name) != 0) {
            continue;
        }
        AddError(diagnostics, file, field_pointer,
                 "unknown placeholder \"" + name + "\"",
                 match::expr::SuggestClosest(name, candidates));
    }
}

bool ParseKind(const json& value, const std::string& mod_id, const std::string& file,
               const std::string& pointer, std::vector<Diagnostic>& diagnostics,
               KindTemplate& kind) {
    if (!value.is_object()) {
        AddError(diagnostics, file, pointer, "kind must be an object");
        return false;
    }
    const std::size_t initial_diagnostics = diagnostics.size();
    CheckUnknownKeys(value, KindKeys(), file, pointer, diagnostics);

    bool usable = false;
    const std::optional<std::string> identifier =
        ReadString(value, "identifier", file, pointer, diagnostics, true);
    if (identifier) {
        kind.identifier = *identifier;
        usable = ValidateIdentifier(*identifier, mod_id, file,
                                    match::expr::AppendPointerToken(pointer, "identifier"),
                                    "kind identifier", diagnostics);
    }

    const auto abstract = value.find("abstract");
    if (abstract != value.end()) {
        if (!abstract->is_boolean()) {
            AddError(diagnostics, file,
                     match::expr::AppendPointerToken(pointer, "abstract"),
                     "key \"abstract\" must be a boolean");
        } else {
            kind.is_abstract = abstract->get<bool>();
        }
    }

    if (const std::optional<std::string> parent =
            ReadString(value, "extends", file, pointer, diagnostics, false)) {
        kind.extends = *parent;
        kind.extends_pointer = match::expr::AppendPointerToken(pointer, "extends");
        if (!IsValidIdentifier(*parent)) {
            AddError(diagnostics, file,
                     match::expr::AppendPointerToken(pointer, "extends"),
                     "extends \"" + *parent +
                         "\" is not a valid identifier; a local name uses [a-z0-9_] "
                         "(1 to 32 characters)");
        } else if (*parent == kind.identifier) {
            AddError(diagnostics, file,
                     match::expr::AppendPointerToken(pointer, "extends"),
                     "a kind cannot extend itself");
        }
    }

    ReadStringArray(value, "tags", "tag must be a non-empty string", "duplicate tag", file,
                    pointer, diagnostics, kind.tags);
    std::set<std::string> declared_slot_names;
    ParseKindSlots(value, file, pointer, diagnostics, kind, declared_slot_names);
    ParseKindSymmetric(value, file, pointer, diagnostics, kind);
    CheckSymmetricSlots(file, pointer, diagnostics, kind, declared_slot_names);

    ReadStringArray(value, "slot_order", "slot_order entry must be a non-empty string",
                    "duplicate slot_order entry", file, pointer, diagnostics, kind.slot_order);
    if (kind.slot_order.size() > kMaximumSlotsPerKind) {
        AddError(diagnostics, file, match::expr::AppendPointerToken(pointer, "slot_order"),
                 "a kind may have at most " + std::to_string(kMaximumSlotsPerKind) + " slots");
    }

    if (const std::optional<std::string> format =
            ReadString(value, "identifier_format", file, pointer, diagnostics, false)) {
        kind.identifier_format = *format;
        CheckKindFormat(*format, "identifier_format", file, pointer, declared_slot_names,
                        diagnostics);
    }
    if (const std::optional<std::string> format =
            ReadString(value, "title_format", file, pointer, diagnostics, false)) {
        kind.title_format = *format;
        CheckKindFormat(*format, "title_format", file, pointer, declared_slot_names,
                        diagnostics);
    }
    if (const std::optional<std::string> label_key =
            ReadString(value, "label_key", file, pointer, diagnostics, false)) {
        kind.label_key = *label_key;
    }
    if (const std::optional<std::string> description_key =
            ReadString(value, "description_key", file, pointer, diagnostics, false)) {
        kind.description_key = *description_key;
    }

    const auto face = value.find("face");
    if (face != value.end()) {
        const std::string face_pointer = match::expr::AppendPointerToken(pointer, "face");
        if (!face->is_object()) {
            AddError(diagnostics, file, face_pointer, "key \"face\" must be an object");
        } else {
            kind.face = *face;
        }
    }

    if (const auto entry = value.find("window"); entry != value.end()) {
        kind.window = *entry;
    }
    if (const auto entry = value.find("auto_trigger"); entry != value.end()) {
        kind.auto_trigger = *entry;
    }

    const auto properties = value.find("properties");
    if (properties != value.end()) {
        if (!properties->is_object()) {
            AddError(diagnostics, file,
                     match::expr::AppendPointerToken(pointer, "properties"),
                     "key \"properties\" must be an object");
        } else {
            kind.properties = *properties;
        }
    }

    const auto contribute = value.find("contribute");
    if (contribute != value.end()) {
        if (contribute->is_object()) {
            kind.contribute_raw = *contribute;
        }
        ParseContributionMap(*contribute, Band::kBase, file,
                             match::expr::AppendPointerToken(pointer, "contribute"),
                             diagnostics, kind.contribute);
    }

    kind.file = file;
    return usable && diagnostics.size() == initial_diagnostics;
}

const std::vector<std::string>& DeckKeys() {
    static const std::vector<std::string> keys = {"identifier", "name", "max_cards", "mods",
                                                  "contribute", "cards", "deal"};
    return keys;
}

const std::vector<std::string>& DeckEntryKeys() {
    static const std::vector<std::string> keys = {"kind", "copies", "members", "combine"};
    return keys;
}

const std::vector<std::string>& CombineModes() {
    static const std::vector<std::string> modes = {
        combine_mode::kProduct, combine_mode::kUniquePairs, combine_mode::kZip};
    return modes;
}

// INFO: a member selector is one of the three forms in spec 5.4: the string
// "all", an object with "tag", or an object with "identifiers". Any other shape
// is a diagnostic naming the selector so the author can see the form list.
void ParseMemberSelector(const json& value, const std::string& file, const std::string& pointer,
                         std::vector<Diagnostic>& diagnostics, MemberSelector& selector) {
    static const std::vector<std::string> selector_keys = {selector_mode::kTag,
                                                           selector_mode::kIdentifiers};
    static const std::string kSelectorMessage =
        "member selector must be \"all\", {\"tag\": ...}, or {\"identifiers\": [...]}";

    selector.pointer = pointer;

    if (value.is_string()) {
        if (value.get<std::string>() == selector_mode::kAll) {
            selector.mode = selector_mode::kAll;
            return;
        }
        AddError(diagnostics, file, pointer, kSelectorMessage);
        return;
    }
    if (!value.is_object()) {
        AddError(diagnostics, file, pointer, kSelectorMessage);
        return;
    }

    // INFO: an unknown key is reported at its own pointer first, so a typo such
    // as "tagg" is not hidden behind the generic selector message.
    CheckUnknownKeys(value, selector_keys, file, pointer, diagnostics);

    const bool has_tag = value.find(selector_mode::kTag) != value.end();
    const bool has_identifiers = value.find(selector_mode::kIdentifiers) != value.end();
    if (has_tag == has_identifiers) {
        AddError(diagnostics, file, pointer, kSelectorMessage);
        return;
    }

    if (has_tag) {
        const std::optional<std::string> tag =
            ReadString(value, selector_mode::kTag, file, pointer, diagnostics, true);
        if (!tag) {
            return;
        }
        const std::string tag_pointer =
            match::expr::AppendPointerToken(pointer, selector_mode::kTag);
        if (tag->empty()) {
            AddError(diagnostics, file, tag_pointer,
                     "selector tag must be a non-empty string");
            return;
        }
        if (!IsValidIdentifier(*tag) && !IsValidLocalName(*tag)) {
            AddError(diagnostics, file, tag_pointer,
                     "selector tag \"" + *tag +
                         "\" is not a valid identifier; a local name uses [a-z0-9_] "
                         "(1 to 32 characters)");
            return;
        }
        selector.mode = selector_mode::kTag;
        selector.tag = *tag;
        return;
    }

    const std::string identifiers_pointer =
        match::expr::AppendPointerToken(pointer, selector_mode::kIdentifiers);
    const auto identifiers = value.find(selector_mode::kIdentifiers);
    if (!identifiers->is_array()) {
        AddError(diagnostics, file, identifiers_pointer,
                 "key \"identifiers\" must be an array");
        return;
    }
    if (identifiers->empty()) {
        AddError(diagnostics, file, identifiers_pointer, "identifiers must not be empty");
        return;
    }
    std::set<std::string> seen;
    for (std::size_t index = 0; index < identifiers->size(); ++index) {
        const json& item = (*identifiers)[index];
        const std::string item_pointer =
            match::expr::AppendPointerToken(identifiers_pointer, std::to_string(index));
        if (!item.is_string() || item.get<std::string>().empty()) {
            AddError(diagnostics, file, item_pointer, "identifier must be a non-empty string");
            continue;
        }
        const std::string text = item.get<std::string>();
        if (!IsValidIdentifier(text)) {
            AddError(diagnostics, file, item_pointer,
                     "identifier \"" + text +
                         "\" is not a valid identifier; a local name uses [a-z0-9_] "
                         "(1 to 32 characters)");
            continue;
        }
        if (!seen.insert(text).second) {
            AddError(diagnostics, file, item_pointer, "duplicate identifier \"" + text + "\"");
            continue;
        }
        selector.identifiers.push_back(text);
    }
    selector.mode = selector_mode::kIdentifiers;
}

void ParseDeckMembers(const json& value, const std::string& file, const std::string& pointer,
                      std::vector<Diagnostic>& diagnostics, DeckEntry& entry) {
    const auto members = value.find("members");
    if (members == value.end()) {
        return;
    }
    const std::string members_pointer = match::expr::AppendPointerToken(pointer, "members");
    if (!members->is_object()) {
        AddError(diagnostics, file, members_pointer, "key \"members\" must be an object");
        return;
    }
    for (const auto& item : members->items()) {
        const std::string member_pointer =
            match::expr::AppendPointerToken(members_pointer, item.key());
        if (!IsValidLocalName(item.key())) {
            AddError(diagnostics, file, member_pointer,
                     "slot name \"" + item.key() +
                         "\" must use [a-z0-9_] (1 to 32 characters)");
            continue;
        }
        MemberSelector selector;
        ParseMemberSelector(item.value(), file, member_pointer, diagnostics, selector);
        entry.members[item.key()] = std::move(selector);
    }
}

void ParseDeckCopies(const json& value, const std::string& file, const std::string& pointer,
                     std::vector<Diagnostic>& diagnostics, DeckEntry& entry) {
    const auto copies = value.find("copies");
    const std::string copies_pointer = match::expr::AppendPointerToken(pointer, "copies");
    if (copies == value.end()) {
        AddError(diagnostics, file, copies_pointer, "missing required key \"copies\"");
        return;
    }
    if (copies->is_string()) {
        const std::string text = copies->get<std::string>();
        if (text.empty()) {
            AddError(diagnostics, file, copies_pointer,
                     "key \"copies\" must be a non-empty string");
            return;
        }
        // INFO: only the syntax is checked here; the schema-aware check that
        // knows the settings names and types runs in Task 12.
        const match::expr::ParseResult parsed = match::expr::ParseExpression(text);
        if (parsed.error) {
            AddError(diagnostics, file, copies_pointer,
                     match::expr::FormatParseError(*parsed.error));
            return;
        }
        const std::size_t node_count = match::expr::CountNodes(*parsed.root);
        if (node_count > match::expr::kMaximumExpressionNodes) {
            AddError(diagnostics, file, copies_pointer,
                     "expression has " + std::to_string(node_count) +
                         " nodes; the limit is " +
                         std::to_string(match::expr::kMaximumExpressionNodes));
            return;
        }
        // INFO: the syntax and the node budget are checked here; the
        // schema-aware check that knows the settings names and types runs in
        // ExpandDeck, where the settings are known.
        entry.copies = *copies;
        return;
    }
    if (copies->is_number_integer()) {
        const bool below_minimum =
            !copies->is_number_unsigned() && copies->get<std::int64_t>() < 0;
        const bool above_maximum =
            copies->is_number_unsigned()
                ? copies->get<std::uint64_t>() >
                      static_cast<std::uint64_t>(kMaximumDeckCopies)
                : copies->get<std::int64_t>() > kMaximumDeckCopies;
        if (below_minimum || above_maximum) {
            AddError(diagnostics, file, copies_pointer,
                     "key \"copies\" must be between 0 and " +
                         std::to_string(kMaximumDeckCopies));
            return;
        }
        entry.copies = *copies;
        return;
    }
    AddError(diagnostics, file, copies_pointer,
             "key \"copies\" must be an integer or a non-empty string");
}

void ParseDeckCombine(const json& value, const std::string& file, const std::string& pointer,
                      std::vector<Diagnostic>& diagnostics, DeckEntry& entry) {
    const auto combine = value.find("combine");
    if (combine == value.end()) {
        return;
    }
    const std::string combine_pointer = match::expr::AppendPointerToken(pointer, "combine");
    if (!combine->is_string()) {
        AddError(diagnostics, file, combine_pointer, "key \"combine\" must be a string");
        return;
    }
    const std::string text = combine->get<std::string>();
    if (!Contains(CombineModes(), text)) {
        std::string suggestion = match::expr::SuggestClosest(text, CombineModes());
        if (suggestion.empty()) {
            suggestion = combine_mode::kProduct;
        }
        AddError(diagnostics, file, combine_pointer,
                 "key \"combine\" must be one of " + QuotedValues(CombineModes()), suggestion);
        return;
    }
    entry.combine = text;
}

bool ParseDeckEntry(const json& value, const std::string& file, const std::string& pointer,
                    std::vector<Diagnostic>& diagnostics, DeckEntry& entry) {
    if (!value.is_object()) {
        AddError(diagnostics, file, pointer, "deck entry must be an object");
        return false;
    }
    const std::size_t initial_diagnostics = diagnostics.size();
    CheckUnknownKeys(value, DeckEntryKeys(), file, pointer, diagnostics);

    const std::optional<std::string> kind =
        ReadString(value, "kind", file, pointer, diagnostics, true);
    if (kind) {
        entry.kind = *kind;
        if (!IsValidIdentifier(*kind)) {
            AddError(diagnostics, file, match::expr::AppendPointerToken(pointer, "kind"),
                     "kind \"" + *kind +
                         "\" is not a valid identifier; a local name uses [a-z0-9_] "
                         "(1 to 32 characters)");
        }
    }

    ParseDeckCopies(value, file, pointer, diagnostics, entry);
    ParseDeckMembers(value, file, pointer, diagnostics, entry);
    ParseDeckCombine(value, file, pointer, diagnostics, entry);
    entry.pointer = pointer;
    return diagnostics.size() == initial_diagnostics;
}

void ParseDeckMaxCards(const json& value, const std::string& file, const std::string& pointer,
                       std::vector<Diagnostic>& diagnostics, DeckSpec& deck) {
    const auto max_cards = value.find("max_cards");
    if (max_cards == value.end()) {
        return;
    }
    const std::string max_cards_pointer =
        match::expr::AppendPointerToken(pointer, "max_cards");
    if (!max_cards->is_number_integer()) {
        AddError(diagnostics, file, max_cards_pointer, "key \"max_cards\" must be an integer");
        return;
    }
    const std::int64_t number = max_cards->is_number_unsigned()
                                 ? static_cast<std::int64_t>(max_cards->get<std::uint64_t>())
                                 : max_cards->get<std::int64_t>();
    if (number < kMinimumDeckCards || number > kMaximumDeckCards) {
        AddError(diagnostics, file, max_cards_pointer,
                 "key \"max_cards\" must be between " + std::to_string(kMinimumDeckCards) +
                     " and " + std::to_string(kMaximumDeckCards));
        return;
    }
    deck.max_cards = static_cast<int>(number);
}

const std::vector<std::string>& DealKeys() {
    static const std::vector<std::string> keys = {"hand_size", "order"};
    return keys;
}

const std::vector<std::string>& DealOrders() {
    static const std::vector<std::string> orders = {"sequential", "round_robin"};
    return orders;
}

void ParseDeckDeal(const json& value, const std::string& file, const std::string& pointer,
                   std::vector<Diagnostic>& diagnostics, DeckSpec& deck) {
    const auto deal = value.find("deal");
    if (deal == value.end()) {
        return;
    }
    const std::string deal_pointer = match::expr::AppendPointerToken(pointer, "deal");
    if (!deal->is_object()) {
        AddError(diagnostics, file, deal_pointer, "key \"deal\" must be an object");
        return;
    }
    CheckUnknownKeys(*deal, DealKeys(), file, deal_pointer, diagnostics);
    deck.deal.declared = true;
    deck.deal.pointer = deal_pointer;

    const auto hand_size = deal->find("hand_size");
    const std::string hand_pointer = match::expr::AppendPointerToken(deal_pointer, "hand_size");
    if (hand_size == deal->end()) {
        AddError(diagnostics, file, hand_pointer, "key \"hand_size\" is required");
    } else if (hand_size->is_number_integer() || hand_size->is_string()) {
        deck.deal.hand_size = *hand_size;
    } else {
        AddError(diagnostics, file, hand_pointer,
                 "key \"hand_size\" must be an integer or an expression string");
    }

    const auto order = deal->find("order");
    if (order != deal->end()) {
        const std::string order_pointer = match::expr::AppendPointerToken(deal_pointer, "order");
        if (!order->is_string() ||
            std::find(DealOrders().begin(), DealOrders().end(), order->get<std::string>()) ==
                DealOrders().end()) {
            AddError(diagnostics, file, order_pointer,
                     "key \"order\" must be \"sequential\" or \"round_robin\"");
        } else {
            deck.deal.order = order->get<std::string>();
        }
    }
}

bool ParseDeck(const json& value, const std::string& mod_id, const std::string& file,
               const std::string& pointer, std::vector<Diagnostic>& diagnostics, DeckSpec& deck) {
    if (!value.is_object()) {
        AddError(diagnostics, file, pointer, "deck must be an object");
        return false;
    }
    const std::size_t initial_diagnostics = diagnostics.size();
    CheckUnknownKeys(value, DeckKeys(), file, pointer, diagnostics);

    bool usable = false;
    const std::optional<std::string> identifier =
        ReadString(value, "identifier", file, pointer, diagnostics, true);
    if (identifier) {
        deck.identifier = *identifier;
        usable = ValidateIdentifier(*identifier, mod_id, file,
                                    match::expr::AppendPointerToken(pointer, "identifier"),
                                    "deck identifier", diagnostics);
    }

    if (const std::optional<std::string> name =
            ReadString(value, "name", file, pointer, diagnostics, false)) {
        deck.name = *name;
    }

    ParseDeckMaxCards(value, file, pointer, diagnostics, deck);
    ParseDeckDeal(value, file, pointer, diagnostics, deck);

    ReadStringArray(value, "mods", "mod entry must be a non-empty string",
                    "duplicate mod entry", file, pointer, diagnostics, deck.mods);

    const auto contribute = value.find("contribute");
    if (contribute != value.end()) {
        ParseContributionMap(*contribute, Band::kBase, file,
                             match::expr::AppendPointerToken(pointer, "contribute"),
                             diagnostics, deck.contribute);
    }

    const auto cards = value.find("cards");
    if (cards != value.end()) {
        const std::string cards_pointer = match::expr::AppendPointerToken(pointer, "cards");
        if (!cards->is_array()) {
            AddError(diagnostics, file, cards_pointer, "key \"cards\" must be an array");
        } else {
            for (std::size_t index = 0; index < cards->size(); ++index) {
                DeckEntry entry;
                const std::string entry_pointer =
                    match::expr::AppendPointerToken(cards_pointer, std::to_string(index));
                if (ParseDeckEntry((*cards)[index], file, entry_pointer, diagnostics, entry)) {
                    deck.cards.push_back(std::move(entry));
                }
            }
        }
    }

    deck.file = file;
    return usable && diagnostics.size() == initial_diagnostics;
}

const std::vector<std::string>& PropertyKeys() {
    static const std::vector<std::string> keys = {
        "identifier", "scope", "type", "default", "range", "visibility",
        "sync_to_clients", "writable_by", "values", "attribute"};
    return keys;
}

const std::vector<std::string>& PropertyScopes() {
    static const std::vector<std::string> scopes = {"card", "seat", "match"};
    return scopes;
}

const std::vector<std::string>& PropertyTypes() {
    static const std::vector<std::string> types = {"int", "float", "boolean", "string",
                                                   "member"};
    return types;
}

bool PropertyDefaultFitsType(const json& value, const std::string& type) {
    if (type == "int") {
        return value.is_number_integer();
    }
    if (type == "float") {
        return value.is_number();
    }
    if (type == "boolean") {
        return value.is_boolean();
    }
    if (type == "string" || type == "member") {
        return value.is_string();
    }
    return true;
}

// INFO: an int bound must be a 64-bit integer; the loader rejects a fractional
// or out-of-range bound here so the default check can compare whole numbers.
bool IntBoundsFit64Bits(const json& range) {
    for (std::size_t index = 0; index < range.size(); ++index) {
        const json& bound = range[index];
        if (!bound.is_number_integer()) {
            return false;
        }
        if (bound.is_number_unsigned() &&
            bound.get<std::uint64_t>() >
                static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
            return false;
        }
    }
    return true;
}

void ParsePropertyRange(const json& value, const std::string& file, const std::string& pointer,
                        std::vector<Diagnostic>& diagnostics, PropertyDef& property,
                        bool type_known) {
    const auto range = value.find("range");
    if (range == value.end()) {
        return;
    }
    const std::string range_pointer = match::expr::AppendPointerToken(pointer, "range");
    // INFO: when `type` itself is missing or unreadable, the type diagnostic is
    // the one that matters; a second "range is only allowed ..." error would only
    // restate it.
    if (!type_known) {
        return;
    }
    if (property.type != "int" && property.type != "float") {
        AddError(diagnostics, file, range_pointer,
                 "key \"range\" is only allowed when \"type\" is \"int\" or \"float\"");
        return;
    }
    if (!range->is_array() || range->size() != 2 || !(*range)[0].is_number() ||
        !(*range)[1].is_number()) {
        AddError(diagnostics, file, range_pointer,
                 "key \"range\" must be an array of two numbers");
        return;
    }
    if (property.type == "int") {
        if (!IntBoundsFit64Bits(*range)) {
            AddError(diagnostics, file, range_pointer,
                     "key \"range\" must be an array of two 64-bit integers");
            return;
        }
        const std::int64_t low = (*range)[0].get<std::int64_t>();
        const std::int64_t high = (*range)[1].get<std::int64_t>();
        if (low > high) {
            AddError(diagnostics, file, range_pointer, "key \"range\" must have low <= high");
            return;
        }
        property.range = PropertyRange::Integer(low, high);
        return;
    }
    const double low = (*range)[0].get<double>();
    const double high = (*range)[1].get<double>();
    if (low > high) {
        AddError(diagnostics, file, range_pointer, "key \"range\" must have low <= high");
        return;
    }
    property.range = PropertyRange::Number(low, high);
}

// INFO: an int default is compared with its int range as 64-bit integers. Going
// through double would round a value above 2^53 to a neighbour, so a default that
// sits just outside the range could pass the check.
void CheckPropertyIntDefaultRange(const json& default_value, const json& value,
                                  const std::string& file, const std::string& pointer,
                                  std::vector<Diagnostic>& diagnostics) {
    const auto range = value.find("range");
    if (range == value.end() || !range->is_array() || range->size() != 2 ||
        !(*range)[0].is_number_integer() || !(*range)[1].is_number_integer()) {
        return;
    }
    const std::int64_t number = default_value.get<std::int64_t>();
    const std::int64_t low = (*range)[0].get<std::int64_t>();
    const std::int64_t high = (*range)[1].get<std::int64_t>();
    if (number < low || number > high) {
        AddError(diagnostics, file, pointer,
                 "key \"default\" is outside the range [" + std::to_string(low) + ", " +
                     std::to_string(high) + "]");
    }
}

void ParsePropertyDefault(const json& value, const std::string& file, const std::string& pointer,
                          std::vector<Diagnostic>& diagnostics, PropertyDef& property) {
    const auto entry = value.find("default");
    if (entry == value.end()) {
        return;
    }
    const std::string default_pointer = match::expr::AppendPointerToken(pointer, "default");
    property.default_value = *entry;

    if (!PropertyDefaultFitsType(*entry, property.type)) {
        AddError(diagnostics, file, default_pointer,
                 "key \"default\" must be of type \"" + property.type + "\"");
        return;
    }
    if (property.type == "int" && entry->is_number_unsigned() &&
        entry->get<std::uint64_t>() >
            static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
        AddError(diagnostics, file, default_pointer, "key \"default\" must be a 64-bit integer");
        return;
    }
    if (property.type == "member") {
        // TODO(task 13): check that the member exists in the named attribute.
        const std::string text = entry->get<std::string>();
        if (!IsValidIdentifier(text)) {
            AddError(diagnostics, file, default_pointer,
                     "key \"default\" \"" + text +
                         "\" is not a valid identifier; a local name uses [a-z0-9_] "
                         "(1 to 32 characters)");
            return;
        }
    }
    if (property.type == "string" && !property.values.empty() &&
        !Contains(property.values, entry->get<std::string>())) {
        AddError(diagnostics, file, default_pointer,
                 "key \"default\" must be one of " + QuotedValues(property.values));
        return;
    }
    if (!property.range) {
        return;
    }
    if (property.type == "int") {
        CheckPropertyIntDefaultRange(*entry, value, file, default_pointer, diagnostics);
        return;
    }
    const double number = entry->get<double>();
    if (number < property.range->number_low
        || number > property.range->number_high) {
        AddError(diagnostics, file, default_pointer,
                 "key \"default\" is outside the range [" +
                     FormatNumber(property.range->number_low) + ", " +
                     FormatNumber(property.range->number_high) + "]");
    }
}

// INFO: `writable_by` defaults to "owner"; the string "owner" leaves
// `property.writable_by` empty, which is also how an absent key reads, and the
// model does not need to tell the two apart. An explicit empty array is a
// mistake, not a way to spell "nobody".
void ParsePropertyWritableBy(const json& value, const std::string& file,
                             const std::string& pointer, std::vector<Diagnostic>& diagnostics,
                             PropertyDef& property) {
    const auto entry = value.find("writable_by");
    if (entry == value.end()) {
        return;
    }
    const std::string writable_pointer =
        match::expr::AppendPointerToken(pointer, "writable_by");
    if (entry->is_string()) {
        if (entry->get<std::string>() == "owner") {
            return;
        }
        AddError(diagnostics, file, writable_pointer,
                 "key \"writable_by\" must be \"owner\" or an array of mod ids");
        return;
    }
    if (!entry->is_array()) {
        AddError(diagnostics, file, writable_pointer,
                 "key \"writable_by\" must be \"owner\" or an array of mod ids");
        return;
    }
    if (entry->empty()) {
        AddError(diagnostics, file, writable_pointer, "key \"writable_by\" must not be empty");
        return;
    }
    std::set<std::string> seen;
    for (std::size_t index = 0; index < entry->size(); ++index) {
        const json& item = (*entry)[index];
        const std::string item_pointer =
            match::expr::AppendPointerToken(writable_pointer, std::to_string(index));
        if (!item.is_string() || item.get<std::string>().empty()) {
            AddError(diagnostics, file, item_pointer, "mod id must be a non-empty string");
            continue;
        }
        const std::string text = item.get<std::string>();
        if (!IsValidLocalName(text)) {
            AddError(diagnostics, file, item_pointer,
                     "mod id \"" + text + "\" must use [a-z0-9_] (1 to 32 characters)");
            continue;
        }
        if (!seen.insert(text).second) {
            AddError(diagnostics, file, item_pointer, "duplicate mod id \"" + text + "\"");
            continue;
        }
        property.writable_by.push_back(text);
    }
}

void ParsePropertyValues(const json& value, const std::string& file, const std::string& pointer,
                         std::vector<Diagnostic>& diagnostics, PropertyDef& property,
                         bool type_known) {
    const auto entry = value.find("values");
    if (entry == value.end()) {
        return;
    }
    const std::string values_pointer = match::expr::AppendPointerToken(pointer, "values");
    // INFO: a missing or unreadable `type` already produced its own diagnostic;
    // "values is only allowed when type is string" would only restate it.
    if (!type_known) {
        return;
    }
    if (property.type != "string") {
        AddError(diagnostics, file, values_pointer,
                 "key \"values\" is only allowed when \"type\" is \"string\"");
        return;
    }
    if (!entry->is_array()) {
        AddError(diagnostics, file, values_pointer, "key \"values\" must be an array");
        return;
    }
    if (entry->empty()) {
        AddError(diagnostics, file, values_pointer, "key \"values\" must not be empty");
        return;
    }
    std::set<std::string> seen;
    for (std::size_t index = 0; index < entry->size(); ++index) {
        const json& item = (*entry)[index];
        const std::string item_pointer =
            match::expr::AppendPointerToken(values_pointer, std::to_string(index));
        if (!item.is_string() || item.get<std::string>().empty()) {
            AddError(diagnostics, file, item_pointer, "value must be a non-empty string");
            continue;
        }
        const std::string text = item.get<std::string>();
        if (!seen.insert(text).second) {
            AddError(diagnostics, file, item_pointer, "duplicate value \"" + text + "\"");
            continue;
        }
        property.values.push_back(text);
    }
}

// INFO: `attribute` names the attribute whose members a `member` property holds.
// It is required for that type and rejected for every other one. A `type` that
// failed to parse already has its own diagnostic, so this adds no cascade.
void ParsePropertyAttribute(const json& value, const std::string& mod_id,
                            const std::string& file, const std::string& pointer,
                            std::vector<Diagnostic>& diagnostics, PropertyDef& property,
                            bool type_known) {
    const auto entry = value.find("attribute");
    const std::string attribute_pointer = match::expr::AppendPointerToken(pointer, "attribute");
    const bool type_is_member = type_known && property.type == "member";
    if (entry == value.end()) {
        if (type_is_member) {
            AddError(diagnostics, file, attribute_pointer, "missing required key \"attribute\"");
        }
        return;
    }
    if (!type_known) {
        return;
    }
    if (!type_is_member) {
        AddError(diagnostics, file, attribute_pointer,
                 "key \"attribute\" is only allowed when \"type\" is \"member\"");
        return;
    }
    if (const std::optional<std::string> attribute =
            ReadString(value, "attribute", file, pointer, diagnostics, true)) {
        if (ValidateIdentifier(*attribute, mod_id, file, attribute_pointer,
                               "property attribute", diagnostics)) {
            property.member_attribute = *attribute;
        }
    }
}

bool ParseProperty(const json& value, const std::string& mod_id, const std::string& file,
                   const std::string& pointer, std::vector<Diagnostic>& diagnostics,
                   PropertyDef& property) {
    if (!value.is_object()) {
        AddError(diagnostics, file, pointer, "property must be an object");
        return false;
    }
    const std::size_t initial_diagnostics = diagnostics.size();
    CheckUnknownKeys(value, PropertyKeys(), file, pointer, diagnostics);

    bool usable = false;
    const std::optional<std::string> identifier =
        ReadString(value, "identifier", file, pointer, diagnostics, true);
    if (identifier) {
        property.identifier = *identifier;
        usable = ValidateIdentifier(*identifier, mod_id, file,
                                    match::expr::AppendPointerToken(pointer, "identifier"),
                                    "property identifier", diagnostics);
    }

    if (const std::optional<std::string> scope =
            ReadEnum(value, "scope", PropertyScopes(), file, pointer, diagnostics, true)) {
        property.scope = *scope;
    }
    bool type_known = false;
    if (const std::optional<std::string> type =
            ReadEnum(value, "type", PropertyTypes(), file, pointer, diagnostics, true)) {
        property.type = *type;
        type_known = true;
    }

    // INFO: `range` and `values` shape the `default` check that follows, so they
    // are read first: a `values` list lets the default-membership check run and a
    // `range` lets the numeric check run.
    ParsePropertyRange(value, file, pointer, diagnostics, property, type_known);
    ParsePropertyValues(value, file, pointer, diagnostics, property, type_known);
    ParsePropertyDefault(value, file, pointer, diagnostics, property);

    if (const std::optional<std::string> visibility =
            ReadEnum(value, "visibility",
                     {"public", "owner", "strict_owner", "hidden"}, file, pointer,
                     diagnostics)) {
        property.visibility = *visibility;
    }

    const auto sync_to_clients = value.find("sync_to_clients");
    if (sync_to_clients != value.end()) {
        if (!sync_to_clients->is_boolean()) {
            AddError(diagnostics, file,
                     match::expr::AppendPointerToken(pointer, "sync_to_clients"),
                     "key \"sync_to_clients\" must be a boolean");
        } else {
            property.sync_to_clients = sync_to_clients->get<bool>();
        }
    }

    ParsePropertyWritableBy(value, file, pointer, diagnostics, property);
    ParsePropertyAttribute(value, mod_id, file, pointer, diagnostics, property, type_known);

    property.type_pointer = match::expr::AppendPointerToken(pointer, "type");
    property.attribute_pointer = match::expr::AppendPointerToken(pointer, "attribute");
    property.file = file;
    return usable && diagnostics.size() == initial_diagnostics;
}

void ReadTags(const json& value, const std::string& file, const std::string& pointer,
              std::vector<Diagnostic>& diagnostics, MemberDef& member) {
    const auto tags = value.find("tags");
    if (tags == value.end()) {
        return;
    }
    const std::string tags_pointer = match::expr::AppendPointerToken(pointer, "tags");
    if (!tags->is_array()) {
        AddError(diagnostics, file, tags_pointer, "key \"tags\" must be an array");
        return;
    }
    for (std::size_t index = 0; index < tags->size(); ++index) {
        const json& tag = (*tags)[index];
        if (!tag.is_string() || tag.get<std::string>().empty()) {
            AddError(diagnostics, file,
                     match::expr::AppendPointerToken(tags_pointer, std::to_string(index)),
                     "tag must be a non-empty string");
        } else {
            member.tags.push_back(tag.get<std::string>());
        }
    }
}

void ReadOrder(const json& value, const std::string& file, const std::string& pointer,
               std::vector<Diagnostic>& diagnostics, MemberDef& member) {
    const auto order = value.find("order");
    if (order == value.end()) {
        return;
    }
    const std::string order_pointer = match::expr::AppendPointerToken(pointer, "order");
    if (!order->is_number_integer()) {
        AddError(diagnostics, file, order_pointer, "key \"order\" must be an integer");
        return;
    }
    if (order->is_number_unsigned()) {
        const std::uint64_t order_value = order->get<std::uint64_t>();
        if (order_value > static_cast<std::uint64_t>(std::numeric_limits<int>::max())) {
            AddError(diagnostics, file, order_pointer, "key \"order\" is out of range");
            return;
        }
        member.order = static_cast<int>(order_value);
        return;
    }
    const std::int64_t order_value = order->get<std::int64_t>();
    if (order_value < std::numeric_limits<int>::min() ||
        order_value > std::numeric_limits<int>::max()) {
        AddError(diagnostics, file, order_pointer, "key \"order\" is out of range");
        return;
    }
    member.order = static_cast<int>(order_value);
}

bool ParseMember(const json& value, const std::string& default_attribute,
                 bool allow_attribute, const std::string& mod_id,
                 const std::string& file, const std::string& pointer,
                 std::vector<Diagnostic>& diagnostics, MemberDef& member) {
    if (!value.is_object()) {
        AddError(diagnostics, file, pointer, "attribute_member must be an object");
        return false;
    }
    const std::size_t initial_diagnostics = diagnostics.size();
    CheckUnknownKeys(value, MemberKeys(allow_attribute), file, pointer, diagnostics);

    std::string attribute = default_attribute;
    if (allow_attribute) {
        const std::optional<std::string> declared =
            ReadString(value, "attribute", file, pointer, diagnostics, true);
        if (declared) {
            attribute = *declared;
            if (!IsValidIdentifier(*declared)) {
                AddError(diagnostics, file,
                         match::expr::AppendPointerToken(pointer, "attribute"),
                         "attribute \"" + *declared + "\" is not a valid identifier");
            }
        }
    }

    const std::optional<std::string> identifier =
        ReadString(value, "identifier", file, pointer, diagnostics, true);
    if (identifier) {
        member.identifier = *identifier;
        ValidateIdentifier(*identifier, mod_id, file,
                           match::expr::AppendPointerToken(pointer, "identifier"),
                           "member identifier", diagnostics);
    }

    if (const std::optional<std::string> display_name =
            ReadString(value, "display_name", file, pointer, diagnostics, false)) {
        member.display_name = *display_name;
    }

    ReadTags(value, file, pointer, diagnostics, member);
    ReadOrder(value, file, pointer, diagnostics, member);

    const auto contribute = value.find("contribute");
    if (contribute != value.end()) {
        if (contribute->is_object()) {
            member.contribute_raw = *contribute;
        }
        ParseContributionMap(*contribute, Band::kAttribute, file,
                             match::expr::AppendPointerToken(pointer, "contribute"),
                             diagnostics, member.contribute);
    }

    const auto properties = value.find("properties");
    if (properties != value.end()) {
        if (!properties->is_object()) {
            AddError(diagnostics, file,
                     match::expr::AppendPointerToken(pointer, "properties"),
                     "key \"properties\" must be an object");
        } else {
            member.properties = *properties;
        }
    }

    if (const std::optional<std::string> alias =
            ReadString(value, "identifier_alias", file, pointer, diagnostics, false)) {
        if (!IsValidLocalName(*alias)) {
            AddError(diagnostics, file,
                     match::expr::AppendPointerToken(pointer, "identifier_alias"),
                     "identifier_alias \"" + *alias +
                         "\" must use [a-z0-9_] (1 to 32 characters)");
        } else {
            member.identifier_alias = *alias;
        }
    }

    member.attribute = attribute;
    member.attribute_pointer =
        allow_attribute ? match::expr::AppendPointerToken(pointer, "attribute") : std::string{};
    member.file = file;
    return diagnostics.size() == initial_diagnostics;
}

void RegisterMember(MemberDef member, const std::string& file,
                    const std::string& duplicate_pointer,
                    std::vector<Diagnostic>& diagnostics,
                    std::map<std::string, std::string>& member_files,
                    std::vector<MemberDef>& members) {
    const auto existing = member_files.find(member.identifier);
    if (existing != member_files.end()) {
        AddError(diagnostics, file, duplicate_pointer,
                 "duplicate member identifier \"" + member.identifier + "\" in " + file +
                     "; first declared in " + existing->second);
        return;
    }
    member_files.emplace(member.identifier, file);
    members.push_back(std::move(member));
}

struct PendingMember {
    MemberDef member;
    std::string pointer;
};

bool ParseAttribute(const json& value, const std::string& mod_id, const std::string& file,
                    const std::string& pointer, std::vector<Diagnostic>& diagnostics,
                    std::vector<PendingMember>& pending_members, AttributeDef& attribute) {
    if (!value.is_object()) {
        AddError(diagnostics, file, pointer, "attribute must be an object");
        return false;
    }
    static const std::vector<std::string> keys = {"identifier", "extensible", "visibility",
                                                  "members"};
    CheckUnknownKeys(value, keys, file, pointer, diagnostics);

    bool usable = false;
    const std::optional<std::string> identifier =
        ReadString(value, "identifier", file, pointer, diagnostics, true);
    if (identifier) {
        attribute.identifier = *identifier;
        usable = ValidateIdentifier(*identifier, mod_id, file,
                                    match::expr::AppendPointerToken(pointer, "identifier"),
                                    "attribute identifier", diagnostics);
    }

    const auto extensible = value.find("extensible");
    if (extensible != value.end()) {
        if (!extensible->is_boolean()) {
            AddError(diagnostics, file,
                     match::expr::AppendPointerToken(pointer, "extensible"),
                     "key \"extensible\" must be a boolean");
        } else {
            attribute.extensible = extensible->get<bool>();
        }
    }

    if (const std::optional<std::string> visibility =
            ReadEnum(value, "visibility",
                     {"public", "owner", "strict_owner", "hidden"}, file, pointer,
                     diagnostics)) {
        attribute.visibility = *visibility;
    }

    const auto inline_members = value.find("members");
    if (inline_members != value.end()) {
        const std::string members_pointer =
            match::expr::AppendPointerToken(pointer, "members");
        if (!inline_members->is_array()) {
            AddError(diagnostics, file, members_pointer, "key \"members\" must be an array");
        } else if (identifier && IsValidIdentifier(*identifier)) {
            // INFO: a bad inline member is skipped, but the attribute it belongs
            // to is still registered so later cross-reference checks do not
            // cascade "unknown attribute" errors. The parsed members are held
            // back until the caller accepts the attribute itself.
            for (std::size_t index = 0; index < inline_members->size(); ++index) {
                MemberDef member;
                const std::string member_pointer =
                    match::expr::AppendPointerToken(members_pointer, std::to_string(index));
                if (!ParseMember((*inline_members)[index], *identifier, false, mod_id, file,
                                 member_pointer, diagnostics, member)) {
                    continue;
                }
                // INFO: an inline member does not carry its own `attribute` key;
                // its attribute is the enclosing attribute's identifier, so the
                // member error pointer points at that identifier.
                member.attribute_pointer =
                    match::expr::AppendPointerToken(pointer, "identifier");
                pending_members.push_back(PendingMember{std::move(member), member_pointer});
            }
        }
    }

    attribute.file = file;
    return usable;
}

// INFO: reads a card file into a capped string. The size is checked first so an
// oversized file is never read whole; the read itself stops one byte past the
// limit, so a file that grows between the two calls is still caught.
std::optional<std::string> ReadCardFileText(const fs::path& path, const std::string& label,
                                            std::vector<Diagnostic>& diagnostics) {
    std::error_code error;
    const std::uintmax_t size = fs::file_size(path, error);
    if (error) {
        AddError(diagnostics, label, std::string(match::expr::kRootPointer),
                 "cannot read file: " + error.message());
        return std::nullopt;
    }
    if (size > kMaximumCardFileBytes) {
        AddError(diagnostics, label, std::string(match::expr::kRootPointer),
                 "file is too large (more than 1048576 bytes)");
        return std::nullopt;
    }
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        AddError(diagnostics, label, std::string(match::expr::kRootPointer),
                 "cannot open file");
        return std::nullopt;
    }
    std::string text(static_cast<std::size_t>(size) + 1, '\0');
    input.read(text.data(), static_cast<std::streamsize>(text.size()));
    text.resize(static_cast<std::size_t>(input.gcount()));
    if (text.size() > kMaximumCardFileBytes) {
        AddError(diagnostics, label, std::string(match::expr::kRootPointer),
                 "file is too large (more than 1048576 bytes)");
        return std::nullopt;
    }
    return text;
}

}  // namespace

namespace internal {

std::optional<json> ReadCardDocument(const fs::path& path, const std::string& label,
                                     std::vector<Diagnostic>& diagnostics) {
    const std::optional<std::string> text = ReadCardFileText(path, label, diagnostics);
    if (!text) {
        return std::nullopt;
    }

    match::expr::SchemaScan scan;
    const std::optional<json> parsed = match::expr::ParseSchemaJson(*text, scan);
    for (const match::expr::DuplicateKey& duplicate : scan.duplicates) {
        AddError(diagnostics, label, duplicate.pointer,
                 "duplicate key \"" + duplicate.key + "\"");
    }
    if (scan.duplicates_truncated) {
        AddError(diagnostics, label, std::string(match::expr::kRootPointer),
                 "more duplicate keys not shown");
    }
    if (!parsed.has_value()) {
        AddError(diagnostics, label, std::string(match::expr::kRootPointer), "invalid JSON");
        return std::nullopt;
    }
    if (scan.nested_too_deep) {
        AddError(diagnostics, label, std::string(match::expr::kRootPointer),
                 "schema is nested too deeply (more than " +
                     std::to_string(match::expr::kMaximumSchemaDepth) + " levels)");
        return std::nullopt;
    }
    if (!parsed->is_object()) {
        AddError(diagnostics, label, std::string(match::expr::kRootPointer),
                 "file must be a JSON object");
        return std::nullopt;
    }
    return parsed;
}

}  // namespace internal

namespace {

void LoadFileImpl(const fs::path& path, const std::string& folder, const std::string& label,
                  const std::string& mod_id, LoadOutcome& outcome,
                  std::map<std::string, std::string>& attribute_files,
                  std::map<std::string, std::string>& member_files,
                  std::map<std::string, std::string>& kind_files,
                  std::map<std::string, std::string>& deck_files,
                  std::map<std::string, std::string>& property_files) {
    std::vector<Diagnostic>& diagnostics = outcome.diagnostics;

    const std::optional<json> document = internal::ReadCardDocument(path, label, diagnostics);
    if (!document) {
        return;
    }

    const match::expr::envelope::Spec spec{std::string_view(),
                                           &AllowedRootsFor(folder), folder};
    const match::expr::envelope::ReadResult envelope =
        match::expr::envelope::ReadEnvelope(*document, spec, label, diagnostics);
    if (!envelope.ok) {
        return;
    }

    const std::string& root = envelope.root;
    const std::string pointer = PointerFor(root);
    const json& value = envelope.body;

    if (root == "attribute") {
        AttributeDef attribute;
        std::vector<PendingMember> pending_members;
        if (!ParseAttribute(value, mod_id, label, pointer, diagnostics, pending_members,
                            attribute)) {
            return;
        }
        const std::string identifier_pointer =
            match::expr::AppendPointerToken(pointer, "identifier");
        CheckIdentifierMatchesFile(attribute.identifier, path.stem().string(), label,
                                   identifier_pointer, diagnostics);
        const auto existing = attribute_files.find(attribute.identifier);
        if (existing != attribute_files.end()) {
            AddError(diagnostics, label, identifier_pointer,
                     "duplicate attribute identifier \"" + attribute.identifier + "\" in " +
                         label + "; first declared in " + existing->second);
            return;
        }
        attribute_files.emplace(attribute.identifier, label);
        outcome.schema.attributes.push_back(std::move(attribute));
        for (PendingMember& pending : pending_members) {
            RegisterMember(std::move(pending.member), label, pending.pointer, diagnostics,
                           member_files, outcome.schema.members);
        }
        return;
    }

    if (root == "attribute_member") {
        MemberDef member;
        if (!ParseMember(value, "", true, mod_id, label, pointer, diagnostics, member)) {
            return;
        }
        const std::string identifier_pointer =
            match::expr::AppendPointerToken(pointer, "identifier");
        CheckIdentifierMatchesFile(member.identifier, path.stem().string(), label,
                                   identifier_pointer, diagnostics);
        RegisterMember(std::move(member), label, identifier_pointer, diagnostics, member_files,
                       outcome.schema.members);
        return;
    }

    if (root == "kind") {
        KindTemplate kind;
        if (!ParseKind(value, mod_id, label, pointer, diagnostics, kind)) {
            return;
        }
        const std::string identifier_pointer =
            match::expr::AppendPointerToken(pointer, "identifier");
        CheckIdentifierMatchesFile(kind.identifier, path.stem().string(), label,
                                   identifier_pointer, diagnostics);
        const auto existing = kind_files.find(kind.identifier);
        if (existing != kind_files.end()) {
            AddError(diagnostics, label, identifier_pointer,
                     "duplicate kind identifier \"" + kind.identifier + "\" in " + label +
                         "; first declared in " + existing->second);
            return;
        }
        kind_files.emplace(kind.identifier, label);
        outcome.schema.kinds.push_back(std::move(kind));
        return;
    }

    if (root == "deck") {
        DeckSpec deck;
        if (!ParseDeck(value, mod_id, label, pointer, diagnostics, deck)) {
            return;
        }
        const std::string identifier_pointer =
            match::expr::AppendPointerToken(pointer, "identifier");
        CheckIdentifierMatchesFile(deck.identifier, path.stem().string(), label,
                                   identifier_pointer, diagnostics);
        const auto existing = deck_files.find(deck.identifier);
        if (existing != deck_files.end()) {
            AddError(diagnostics, label, identifier_pointer,
                     "duplicate deck identifier \"" + deck.identifier + "\" in " + label +
                         "; first declared in " + existing->second);
            return;
        }
        deck_files.emplace(deck.identifier, label);
        outcome.schema.decks.push_back(std::move(deck));
        return;
    }

    if (root == "property") {
        PropertyDef property;
        if (!ParseProperty(value, mod_id, label, pointer, diagnostics, property)) {
            return;
        }
        const std::string identifier_pointer =
            match::expr::AppendPointerToken(pointer, "identifier");
        CheckIdentifierMatchesFile(property.identifier, path.stem().string(), label,
                                   identifier_pointer, diagnostics);
        const auto existing = property_files.find(property.identifier);
        if (existing != property_files.end()) {
            AddError(diagnostics, label, identifier_pointer,
                     "duplicate property identifier \"" + property.identifier + "\" in " +
                         label + "; first declared in " + existing->second);
            return;
        }
        property_files.emplace(property.identifier, label);
        outcome.schema.properties.push_back(std::move(property));
    }
}

void LoadFile(const fs::path& path, const std::string& folder, const std::string& label,
              const std::string& mod_id, LoadOutcome& outcome,
              std::map<std::string, std::string>& attribute_files,
              std::map<std::string, std::string>& member_files,
              std::map<std::string, std::string>& kind_files,
              std::map<std::string, std::string>& deck_files,
              std::map<std::string, std::string>& property_files) {
    try {
        LoadFileImpl(path, folder, label, mod_id, outcome, attribute_files, member_files,
                     kind_files, deck_files, property_files);
    } catch (const std::exception& error) {
        AddError(outcome.diagnostics, label, std::string(match::expr::kRootPointer),
                 std::string("internal error: ") + error.what());
    }
}

void ReportDirectoryError(const std::string& label, const std::error_code& error,
                          std::vector<Diagnostic>& diagnostics) {
    AddError(diagnostics, label, std::string(match::expr::kRootPointer),
             "cannot read directory \"" + label + "\": " + error.message());
}

void CollectJsonFiles(const fs::path& mod_directory, const std::string& mod_id,
                      const std::string& folder, bool recursive, std::vector<fs::path>& files,
                      std::vector<Diagnostic>& diagnostics) {
    const fs::path folder_path = mod_directory / folder;

    std::error_code error;
    const fs::file_status folder_status = fs::symlink_status(folder_path, error);
    if (error == std::errc::no_such_file_or_directory) {
        return;
    }
    if (error) {
        ReportDirectoryError(RelativeLabel(mod_id, mod_directory, folder_path), error,
                             diagnostics);
        return;
    }
    if (!fs::exists(folder_status)) {
        return;
    }
    if (fs::is_symlink(folder_status)) {
        AddError(diagnostics, RelativeLabel(mod_id, mod_directory, folder_path),
                 std::string(match::expr::kRootPointer), "symbolic links are not allowed");
        return;
    }
    if (!fs::is_directory(folder_status)) {
        AddError(diagnostics, RelativeLabel(mod_id, mod_directory, folder_path),
                 std::string(match::expr::kRootPointer),
                 "cannot read directory \"" + folder + "\": not a directory");
        return;
    }

    const auto consider = [&](const fs::path& path) {
        std::error_code status_error;
        const fs::file_status status = fs::symlink_status(path, status_error);
        const std::string label = RelativeLabel(mod_id, mod_directory, path);
        if (status_error == std::errc::no_such_file_or_directory) {
            return;
        }
        if (status_error) {
            ReportDirectoryError(label, status_error, diagnostics);
            return;
        }
        if (fs::is_symlink(status)) {
            AddError(diagnostics, label, std::string(match::expr::kRootPointer),
                     "symbolic links are not allowed");
            return;
        }
        if (fs::is_directory(status)) {
            if (!recursive) {
                AddError(diagnostics, label, std::string(match::expr::kRootPointer),
                         "subdirectories are not allowed in " + folder + "/");
            }
            return;
        }
        if (!fs::is_regular_file(status) || path.extension() != ".json") {
            AddError(diagnostics, label, std::string(match::expr::kRootPointer),
                     "only .json files are allowed in " + folder + "/");
            return;
        }
        files.push_back(path);
    };

    if (recursive) {
        fs::recursive_directory_iterator iterator(folder_path, error);
        if (error) {
            ReportDirectoryError(RelativeLabel(mod_id, mod_directory, folder_path), error,
                                 diagnostics);
            return;
        }
        const fs::recursive_directory_iterator end;
        while (iterator != end) {
            consider(iterator->path());
            iterator.increment(error);
            if (error) {
                ReportDirectoryError(RelativeLabel(mod_id, mod_directory, folder_path), error,
                                     diagnostics);
                break;
            }
        }
    } else {
        fs::directory_iterator iterator(folder_path, error);
        if (error) {
            ReportDirectoryError(RelativeLabel(mod_id, mod_directory, folder_path), error,
                                 diagnostics);
            return;
        }
        const fs::directory_iterator end;
        while (iterator != end) {
            consider(iterator->path());
            iterator.increment(error);
            if (error) {
                ReportDirectoryError(RelativeLabel(mod_id, mod_directory, folder_path), error,
                                     diagnostics);
                break;
            }
        }
    }
}

}  // namespace

LoadOutcome LoadModSchema(const fs::path& mod_directory, const std::string& mod_id) {
    LoadOutcome outcome;
    try {
        outcome.schema.mod_id = mod_id;
        outcome.schema.directory = mod_directory.generic_string();

        if (!IsValidLocalName(mod_id)) {
            AddError(outcome.diagnostics, "", std::string(match::expr::kRootPointer),
                     "invalid mod id \"" + mod_id + "\"");
            return outcome;
        }

        std::vector<fs::path> files;
        CollectJsonFiles(mod_directory, mod_id, "attributes", true, files, outcome.diagnostics);
        CollectJsonFiles(mod_directory, mod_id, "kinds", false, files, outcome.diagnostics);
        CollectJsonFiles(mod_directory, mod_id, "decks", false, files, outcome.diagnostics);
        CollectJsonFiles(mod_directory, mod_id, "properties", false, files,
                         outcome.diagnostics);
        std::sort(files.begin(), files.end(),
                  [](const fs::path& left, const fs::path& right) {
                      return left.generic_string() < right.generic_string();
                  });

        std::map<std::string, std::string> attribute_files;
        std::map<std::string, std::string> member_files;
        std::map<std::string, std::string> kind_files;
        std::map<std::string, std::string> deck_files;
        std::map<std::string, std::string> property_files;

        for (const fs::path& file : files) {
            const fs::path relative = file.lexically_relative(mod_directory);
            // INFO: every collected file comes from a subfolder of the mod
            // directory, so an empty relative path is a loader bug, not user
            // input; report it instead of dropping the file silently.
            if (relative.empty()) {
                AddError(outcome.diagnostics, PathLabel(mod_id, file),
                         std::string(match::expr::kRootPointer),
                         "file is not inside the mod directory");
                continue;
            }
            const std::string folder = relative.begin()->string();
            const std::string label = PathLabel(mod_id, relative);
            LoadFile(file, folder, label, mod_id, outcome, attribute_files, member_files,
                     kind_files, deck_files, property_files);
        }

        std::stable_sort(outcome.schema.members.begin(), outcome.schema.members.end(),
                         [](const MemberDef& left, const MemberDef& right) {
                             if (left.order != right.order) {
                                 return left.order < right.order;
                             }
                             return left.identifier < right.identifier;
                         });
    } catch (const std::exception& error) {
        AddError(outcome.diagnostics, "", std::string(match::expr::kRootPointer),
                 std::string("internal error: ") + error.what());
    }
    return outcome;
}

}  // namespace match::cardschema
