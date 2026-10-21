#pragma once

#include <match/modload/artifacts.hpp>

#include <nlohmann/json.hpp>

#include <string>
#include <vector>

/**
 * @file defs_builder.hpp
 * @brief `defs` + `match_start` packets.
 *
 * Content-derived, identical for every recipient, built once from the frozen
 * `MatchRegistries` plus the loaded mods (faces and tags are not retained on
 * the assembly). The `defs_digest` is an FNV-1a hash over the frozen mod list
 * and kind table so a client can detect a stale face cache.
 */

namespace match::engine {
struct AssemblyContent;
struct MatchRegistries;
}  // namespace match::engine

namespace match::view {

/**
 * @class DefsBuilder
 * @brief Builds the `defs` kind table and the `match_start` packet.
 */
class DefsBuilder {
public:
    /**
     * @brief Build the `defs` packet from frozen registries.
     *
     * Shape: `{defs_digest, mods: [{id, version, hash, index}],
     * attributes, members, properties,
     * kinds: [{index, string_id, face, tags, slots, slot_members, contribute,
     * label_key, description_key, title_format}], events: [...]}`. `hash` is
     * the SHA-256 content hash of the mod folder (`mod_hash.hpp`); the client
     * cache is keyed by `version` and `hash`. `mods` follows the frozen
     * priority order; `kinds` is grouped by mod in that order and each kind's
     * `index` is its `kind_index` within its owning mod. The mod a
     * kind belongs to is the namespace prefix of `string_id`. The schema
     * sections hold declarative content only: member overrides and property
     * values stay on the server.
     *
     * @param registries Frozen match registries (mod list + kind table + defs).
     * @param mods       Loaded mods, for each kind's face and tags.
     * @return The `defs` payload, including its digest.
     */
    static nlohmann::json Build(
        const match::engine::MatchRegistries& registries,
        const std::vector<match::modload::LoadedMod>& mods);

    /**
    /**
     * @brief Build the `defs` packet from content shared between matches.
     *
     * Same bytes as the registries overload; callers that publish
     * `AssemblyContent` build the table once here and attach it to
     * `AssemblyContent::defs` so every session reuses it.
     *
     * @param content Frozen content (mod list + kind table + defs registries).
     * @param mods    Loaded mods, for each kind's face and tags.
     * @return The `defs` payload, including its digest.
     */
    static nlohmann::json Build(
        const match::engine::AssemblyContent& content,
        const std::vector<match::modload::LoadedMod>& mods);

    /**
     * @brief The text listing of the loaded mods, for use outside a match.
     *
     * The lobby shows glossary tooltips before any `defs` packet exists, so
     * the `metadata` response carries the same `texts` and `glossary`
     * listings that `Build` puts on each `mods` entry.
     *
     * @param mods Loaded mods.
     * @return Array of `{id, texts?, glossary?}`; a mod with neither is left out.
     */
    static nlohmann::json BuildTextListing(
        const std::vector<match::modload::LoadedMod>& mods);

    /**
     * @brief Recompute the FNV-1a digest a `defs` payload advertises.
     *
     * Digests the `mods` + `kinds` + `entities` + `presentations` + `events`
     * + `attributes` + `members` + `properties` subtrees only, so setting or
     * clearing `defs_digest` does not change the result.
     *
     * @param defs_payload A payload produced by `Build`.
     * @return 16-character lowercase hex digest, or empty on a bad shape.
     */
    static std::string Digest(const nlohmann::json& defs_payload);

    /**
     * @brief Build the `match_start` packet.
     *
     * Shape: `{defs_digest, mods, deck_id, deck_name, settings}`. Mods and the
     * digest are reused verbatim from `Build` so a client can correlate the
     * two packets. `deck_id` / `deck_name` / `settings` are caller-supplied;
     * the session reads them from the `MatchAssembly` deck snapshot retained
     * by the assembler (`MatchAssembly::Deck()`).
     *
     * @param registries Frozen match registries.
     * @param mods       Loaded mods (for the shared kind table digest).
     * @param deck_id    Deck `namespace:id`, or empty.
     * @param deck_name  Human-readable deck name, or empty.
     * @param settings   Lobby settings snapshot (defaults to `{}`).
     * @return The `match_start` payload.
     */
    static nlohmann::json BuildMatchStart(
        const match::engine::MatchRegistries& registries,
        const std::vector<match::modload::LoadedMod>& mods,
        const std::string& deck_id, const std::string& deck_name,
        const nlohmann::json& settings = nlohmann::json::object());

    /**
     * @brief Build the `match_start` packet from an already built `defs` table.
     *
     * Reuses the shared DOM instead of rebuilding it, so a match start costs
     * one `defs` build per content, not per match.
     *
     * @param defs      A payload produced by `Build`.
     * @param deck_id   Deck `namespace:id`, or empty.
     * @param deck_name Human-readable deck name, or empty.
     * @param settings  Lobby settings snapshot (defaults to `{}`).
     * @return The `match_start` payload.
     */
    static nlohmann::json BuildMatchStart(
        const nlohmann::json& defs, const std::string& deck_id,
        const std::string& deck_name,
        const nlohmann::json& settings = nlohmann::json::object());
};

}  // namespace match::view
