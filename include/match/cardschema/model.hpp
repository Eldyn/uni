#pragma once
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>
#include <match/expr/diagnostic.hpp>

namespace match::cardschema {
using json = nlohmann::json;
using Diagnostic = match::expr::Diagnostic;

enum class Band { kBase = 0, kAttribute = 1, kOverride = 2, kRuntime = 3 };

// INFO: the deck budgets and the literal spellings of the selector forms and
// combine modes live in one place; the loader and later phases compare strings.
inline constexpr int kMinimumDeckCards = 1;
inline constexpr int kMaximumDeckCards = 1024;
inline constexpr int kMaximumDeckCopies = 1024;

namespace selector_mode {
inline constexpr const char* kAll = "all";
inline constexpr const char* kTag = "tag";
inline constexpr const char* kIdentifiers = "identifiers";
}  // namespace selector_mode

namespace combine_mode {
inline constexpr const char* kProduct = "product";
inline constexpr const char* kUniquePairs = "unique_pairs";
inline constexpr const char* kZip = "zip";
}  // namespace combine_mode

struct SurfaceDef { std::string mask; std::string channel; };  // channel: red|green|blue

/**
 * @struct PropertyRange
 * @brief A numeric property's inclusive `[low, high]` bounds.
 *
 * An `int` property keeps its bounds as 64-bit integers so a bound above 2^53
 * survives parsing, validation and the clamp without a double round-trip; a
 * `float` property keeps doubles. `is_integer` selects which pair is live, and
 * the loader sets it from the declared type, so a consumer never has to guess.
 */
struct PropertyRange {
    bool is_integer = false;
    std::int64_t int_low = 0;
    std::int64_t int_high = 0;
    double number_low = 0.0;
    double number_high = 0.0;

    /** @brief Integer bounds, clamped exactly (no double round-trip). */
    static PropertyRange Integer(std::int64_t low, std::int64_t high) {
        PropertyRange range;
        range.is_integer = true;
        range.int_low = low;
        range.int_high = high;
        return range;
    }

    /** @brief Floating-point bounds. */
    static PropertyRange Number(double low, double high) {
        PropertyRange range;
        range.number_low = low;
        range.number_high = high;
        return range;
    }

    /** @brief The wire/`defs` form: `[low, high]`, exact for integer bounds. */
    json ToJson() const {
        if (is_integer) return json::array({int_low, int_high});
        return json::array({number_low, number_high});
    }

    /**
     * @brief `value` clamped to the integer bounds.
     *
     * A non-integer range (a hand-built model) falls back to its rounded
     * double bounds; the loader never produces that mix.
     */
    std::int64_t ClampInteger(std::int64_t value) const {
        if (!is_integer) {
            const std::int64_t low = RoundInward(number_low, true);
            const std::int64_t high = RoundInward(number_high, false);
            return value < low ? low : (value > high ? high : value);
        }
        if (value < int_low) return int_low;
        if (value > int_high) return int_high;
        return value;
    }

    /** @brief `value` clamped to the floating-point bounds. */
    double ClampNumber(double value) const {
        if (is_integer) {
            if (value < static_cast<double>(int_low)) {
                return static_cast<double>(int_low);
            }
            if (value > static_cast<double>(int_high)) {
                return static_cast<double>(int_high);
            }
            return value;
        }
        if (value < number_low) return number_low;
        if (value > number_high) return number_high;
        return value;
    }

private:
    /** @brief A real bound as the int closest to it on its own side. */
    static std::int64_t RoundInward(double bound, bool round_up) {
        constexpr double kLowest =
            static_cast<double>(std::numeric_limits<std::int64_t>::min());
        constexpr double kPastHighest = 9223372036854775808.0;  // 2^63
        if (bound <= kLowest) return std::numeric_limits<std::int64_t>::min();
        if (bound >= kPastHighest) {
            return std::numeric_limits<std::int64_t>::max();
        }
        return static_cast<std::int64_t>(
            round_up ? std::ceil(bound) : std::floor(bound));
    }
};

struct Contribution {
    std::optional<std::string> sprite, tint, shader, when;
    json parameters = json::object();
    std::map<std::string, SurfaceDef> surfaces;
    Band band = Band::kBase;
    bool explicit_override = false;      // JSON key "explicit"
    std::string pointer;                 // JSON pointer of this contribution, for errors
};
using ContributionMap = std::map<std::string, Contribution>;  // slot name -> contribution

struct AttributeDef {
    std::string identifier;   // "uni:color"
    bool extensible = true;
    std::string visibility = "public";  // public|owner|strict_owner|hidden
    std::string file;
};

struct MemberDef {
    std::string attribute;    // "uni:color"
    std::string identifier;   // "uni:red"
    std::string display_name;
    std::vector<std::string> tags;
    int order = 0;
    ContributionMap contribute;
    json contribute_raw = json();       // parsed into `contribute` in a later step
    json properties = json::object();   // typed data, e.g. points
    std::string identifier_alias;
    std::string attribute_pointer;   // JSON pointer of "attribute", for errors
    std::string file;
};

struct SlotBinding {          // one entry of kind.attributes
    std::string attribute;    // "uni:color"
    std::string name;         // slot name; default: short attribute name
    std::string surface;      // optional
    std::string surface_pointer;   // JSON pointer of "surface", for errors
    std::string attribute_pointer;  // JSON pointer of "attribute", for errors
};

struct KindTemplate {
    std::string identifier;   // "uni:draw2"
    bool is_abstract = false;
    std::string extends;
    std::string extends_pointer;   // JSON pointer of the "extends" key, for diagnostics
    std::vector<std::string> tags;
    std::vector<SlotBinding> slots;
    std::vector<std::vector<std::string>> symmetric_groups;
    std::vector<std::string> slot_order;
    std::string identifier_format;      // empty: default format
    std::string title_format;           // empty: default title
    json face = json::object();         // transitional (Open question 5)
    json window = json();
    json auto_trigger = json();
    std::string label_key, description_key;
    json properties = json::object();
    ContributionMap contribute;
    json contribute_raw = json();       // parsed into `contribute` in a later step
    std::string file;
};

struct MemberSelector {
    std::string mode;                    // selector_mode::k*
    std::string tag;
    std::vector<std::string> identifiers;
    std::string pointer;
};

struct DeckEntry {
    std::string kind;                    // template identifier
    json copies;                         // integer or expression string
    std::map<std::string, MemberSelector> members;   // slot name -> selector
    std::string combine = combine_mode::kProduct;    // combine_mode::k*
    std::string pointer;
};

/** @brief How a deck deals its opening hands. */
struct DealSpec {
    bool declared = false;
    /** An int, or an int expression over `@settings`. Unset until declared. */
    json hand_size;
    /** `sequential` (all of seat 0, then seat 1, ...) or `round_robin`. */
    std::string order = "sequential";
    std::string pointer;  // JSON pointer of the "deal" object, for errors
};

struct DeckSpec {
    std::string identifier;
    std::string name;
    int max_cards = kMaximumDeckCards;
    ContributionMap contribute;          // back side
    std::vector<DeckEntry> cards;
    DealSpec deal;
    std::vector<std::string> mods;       // optional "mods" list, copied to DeckDef.mods
    std::string file;
};

struct PropertyDef {
    std::string identifier;
    std::string scope;                   // card|seat|match
    std::string type;                    // int|float|boolean|string|member
    json default_value;
    std::optional<PropertyRange> range;
    std::string visibility = "public";  // public|owner|strict_owner|hidden
    bool sync_to_clients = true;
    std::vector<std::string> writable_by;   // empty means "owner"
    std::vector<std::string> values;        // string enum
    std::string member_attribute;           // type member
    std::string type_pointer;               // JSON pointer of "type", for errors
    std::string attribute_pointer;          // JSON pointer of "attribute", for errors
    std::string file;
};

struct ModSchema {
    std::string mod_id;
    std::string directory;
    std::vector<AttributeDef> attributes;
    std::vector<MemberDef> members;
    std::vector<KindTemplate> kinds;
    std::vector<DeckSpec> decks;
    std::vector<PropertyDef> properties;
};

std::string NamespaceOf(const std::string& identifier);   // "uni:red" -> "uni"
std::string LocalNameOf(const std::string& identifier);   // "uni:red" -> "red"
bool IsValidLocalName(const std::string& local);          // [a-z0-9_]{1,32}
bool IsValidIdentifier(const std::string& identifier);    // "<ns>:<local>"
}  // namespace match::cardschema
