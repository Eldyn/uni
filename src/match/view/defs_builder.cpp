#include <match/view/defs_builder.hpp>

#include <match/engine/match_assembler.hpp>
#include <match/modload/asset_index.hpp>
#include <match/modload/asset_tokens.hpp>
#include <match/modload/glossary_entries.hpp>
#include <match/view/event_sink.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstddef>
#include <string>
#include <unordered_map>
#include <vector>

/**
 * @file defs_builder.cpp
 * @brief `defs` / `match_start` builder.
 */

namespace match::view {

namespace {

using nlohmann::json;

/** @brief Serialize a declarative face for the defs table. */
json FaceJson(const match::modload::FaceSpec& face) {
    json out = json::object();
    out["kind"] = match::modload::ToString(face.kind);
    if (face.color.has_value()) out["color"] = *face.color;
    if (face.label.has_value()) out["label"] = *face.label;
    out["art_version"] = face.art_version;
    return out;
}

/** @brief Resolve one card's `face.slots` from its asset bundle. */
json SlotsJson(const match::modload::LoadedMod& mod,
               const std::string& bundle_id,
               const match::modload::AssetIndex& index) {
    const match::modload::AssetBundleDef* bundle = nullptr;
    for (const auto& candidate : mod.assets) {
        if (candidate.id == bundle_id) {
            bundle = &candidate;
            break;
        }
    }
    if (bundle == nullptr) return json::object();

    json slots = json::object();
    for (const match::modload::AssetSlot& slot : bundle->slots) {
        json variants = json::array();
        for (const match::modload::AssetVariant& variant : slot.variants) {
            if (variant.value.has_value()) {
                variants.push_back(
                    {{"tier", match::modload::ToString(variant.tier)},
                     {"value", *variant.value}});
                continue;
            }
            const match::modload::AssetEntry* entry = index.Find(
                mod.manifest.id, bundle_id, slot.name, variant.tier);
            if (entry == nullptr) continue;
            variants.push_back(
                {{"tier", match::modload::ToString(entry->tier)},
                 {"url", match::modload::AssetIndex::Url(
                             entry->mod_id, entry->bundle_id, entry->slot,
                             entry->tier, entry->hash)},
                 {"hash", entry->hash}});
        }
        if (!variants.empty()) slots[slot.name] = std::move(variants);
    }
    return slots;
}

/** @brief A face plus the resolved slots of its asset bundle, if any. */
json FaceJsonWithSlots(const match::modload::FaceSpec& face,
                       const match::modload::LoadedMod* mod,
                       const match::modload::AssetIndex& index) {
    json out = FaceJson(face);
    if (face.art.has_value()) out["art"] = *face.art;
    out["art_mode"] = face.art_mode;
    out["art_fit"] = face.art_fit;
    if (!face.keep.empty()) out["keep"] = face.keep;
    if (mod != nullptr && face.art.has_value()) {
        json slots = SlotsJson(*mod, *face.art, index);
        if (!slots.empty()) out["slots"] = std::move(slots);
    }
    return out;
}

/**
 * @brief One hash-addressed `defs` manifest entry.
 *
 * Shape `{id: "namespace:local", def_hash, ...full def}`: the def's verbatim
 * JSON with its local `id` replaced by the full `namespace:id`. `def_hash` is
 * the existing stable digest over that canonical JSON (minus the hash itself),
 * so the client caches by content and reloads only what changed.
 */
json ManifestEntry(const nlohmann::json& raw, const std::string& full_id) {
    json entry = raw.is_object() ? raw : json::object();
    entry["id"] = full_id;
    entry.erase("def_hash");
    entry["def_hash"] = StableDigest(entry.dump());
    return entry;
}

/** @brief The `defs` manifest array for a `full-id -> def` registry. */
template <typename Registry>
json ManifestArray(const Registry& registry) {
    json out = json::array();
    for (const auto& [full_id, def] : registry) {
        out.push_back(ManifestEntry(def.raw, full_id));
    }
    return out;
}

/** @brief True when `path` is `relative` or ends with it at a path boundary. */
bool PathEndsWith(const std::string& path, const std::string& relative) {
    if (relative.empty() || relative.size() > path.size()) return false;
    if (path.compare(path.size() - relative.size(), relative.size(), relative)
        != 0) {
        return false;
    }
    return path.size() == relative.size()
        || path[path.size() - relative.size() - 1] == '/';
}

/* INFO: only a file variant can become a URL: a glyph `value` variant is a
 *       validator-only spelling with no file to serve. The file-variant
 *       spellings come from `modload` so this matches validation exactly. */
/**
 * @brief The richest matching `slot_name` file entry of a mod, or nullptr.
 *
 * The owning mod's bundles are searched high, medium, low; the first variant
 * that answers to the token and has a servable file wins. A sprite and a model
 * differ only by slot, so the same lookup serves both.
 */
const match::modload::AssetEntry* ResolveAssetEntry(
    const match::modload::LoadedMod& mod, const std::string& slot_name,
    const std::string& token, const match::modload::AssetIndex& index) {
    static constexpr match::modload::AssetTier kRichestFirst[] = {
        match::modload::AssetTier::kHigh,
        match::modload::AssetTier::kMedium,
        match::modload::AssetTier::kLow,
    };
    for (const match::modload::AssetTier tier : kRichestFirst) {
        for (const match::modload::AssetBundleDef& bundle : mod.assets) {
            for (const match::modload::AssetSlot& slot : bundle.slots) {
                if (slot.name != slot_name) continue;
                for (const match::modload::AssetVariant& variant :
                     slot.variants) {
                    if (variant.tier != tier || !variant.file.has_value()) {
                        continue;
                    }
                    if (!match::modload::AssetFileMatchesToken(
                            *variant.file, token)) {
                        continue;
                    }
                    for (const match::modload::AssetEntry& entry :
                         index.entries()) {
                        if (entry.mod_id != mod.manifest.id
                            || entry.bundle_id != bundle.id
                            || entry.slot != slot_name || entry.tier != tier) {
                            continue;
                        }
                        if (!PathEndsWith(entry.path, *variant.file)) continue;
                        return &entry;
                    }
                }
            }
        }
    }
    return nullptr;
}

/**
 * @brief Stamp server-owned `url` and `hash` onto one visual component.
 *
 * The token stays verbatim; `url` and `hash` are always dropped first, so an
 * authored pair can never point the client at an unverified address when the
 * token does not resolve. A missing component or a null mod is a no-op.
 */
void ResolveVisualComponent(json& components, const std::string& component_name,
                            const std::string& slot_name,
                            const char* token_key,
                            const match::modload::LoadedMod* mod,
                            const match::modload::AssetIndex& index,
                            const char* url_key = "url",
                            const char* hash_key = "hash") {
    auto component = components.find(component_name);
    if (component == components.end() || !component->is_object()) return;
    component->erase(url_key);
    component->erase(hash_key);
    auto token = component->find(token_key);
    if (mod == nullptr || token == component->end() || !token->is_string()) {
        return;
    }
    const match::modload::AssetEntry* resolved = ResolveAssetEntry(
        *mod, slot_name, token->get<std::string>(), index);
    if (resolved == nullptr) return;
    (*component)[url_key] = match::modload::AssetIndex::Url(
        resolved->mod_id, resolved->bundle_id, resolved->slot, resolved->tier,
        resolved->hash);
    (*component)[hash_key] = resolved->full_hash;
}

/**
 * @brief One entity manifest entry with visual asset URLs resolved.
 *
 * Both `visual.sprite` and `visual.model` tokens are resolved to the owning
 * mod's richest servable variant; an authored `size` and `animation` are kept
 * verbatim. An entity with no visual component is returned unchanged, so
 * emoji-only defs keep their old bytes and hash.
 */
json EntityManifestEntry(const match::modload::EntityDef& def,
                         const std::string& full_id,
                         const match::modload::LoadedMod* mod,
                         const match::modload::AssetIndex& index) {
    json raw = def.raw.is_object() ? def.raw : json::object();
    auto components = raw.find("components");
    if (components != raw.end() && components->is_object()) {
        ResolveVisualComponent(*components, "visual.sprite", "sprite",
                               "sprite", mod, index);
        ResolveVisualComponent(*components, "visual.model", "model", "model",
                               mod, index);
        ResolveVisualComponent(*components, "visual.shader", "shader",
                               "shader", mod, index);
        // INFO: the optional sprite a shader samples as `uFace`.
        ResolveVisualComponent(*components, "visual.shader", "sprite", "face",
                               mod, index, "face_url", "face_hash");
    }
    return ManifestEntry(raw, full_id);
}

/** @brief The `defs` entity array, with sprite URLs resolved per owning mod. */
json EntityManifestArray(const match::modload::EntityRegistry& entities,
                         const std::vector<match::modload::LoadedMod>& mods,
                         const match::modload::AssetIndex& index) {
    std::unordered_map<std::string, const match::modload::LoadedMod*> by_mod;
    by_mod.reserve(mods.size());
    for (const match::modload::LoadedMod& mod : mods) {
        by_mod[mod.manifest.id] = &mod;
    }
    json out = json::array();
    for (const auto& [full_id, def] : entities) {
        const auto it = by_mod.find(def.namespace_id);
        out.push_back(EntityManifestEntry(
            def, full_id, it == by_mod.end() ? nullptr : it->second, index));
    }
    return out;
}

/**
 * @brief The `defs` manifest entry of an event definition.
 *
 * The client needs the id, the retention, and the field types. The field
 * audiences are server policy and stay on the server.
 */
json EventManifestEntry(const match::modload::EventDef& event) {
    json fields = json::array();
    for (const match::modload::EventFieldDef& field : event.fields) {
        fields.push_back(json{{"name", field.name}, {"type", field.type}});
    }
    json entry = json{{"id", event.event_id},
                      {"retention", event.retention},
                      {"fields", std::move(fields)},
                      {"context", event.context}};
    entry["def_hash"] = StableDigest(entry.dump());
    return entry;
}

/**
 * @brief The `glossary` listing of one mod: the id, the two translation keys,
 *        and the source (`card` or `explicit`) of each entry. It holds keys
 *        only, no text and no hidden state; the texts come from the texts
 *        files.
 */
json GlossaryListing(const std::vector<match::modload::LoadedMod>& mods,
                     const std::string& mod_id,
                     const std::vector<std::string>& active_mod_ids) {
    json listing = json::array();
    for (const match::modload::LoadedMod& loaded : mods) {
        if (loaded.manifest.id != mod_id) continue;
        for (const match::modload::GlossaryEntryView& entry :
             match::modload::BuildGlossaryEntries(loaded, active_mod_ids)) {
            const std::string source(
                match::modload::GlossarySourceName(entry.source));
            listing.push_back(json{{"id", entry.id},
                                   {"label_key", entry.label_key},
                                   {"description_key", entry.description_key},
                                   {"source", source}});
        }
    }
    return listing;
}

/**
 * @brief The `texts` listing of one mod: the locale, the SHA-256 of the
 *        bytes, and the size of each texts file. The client fetches only the
 *        files that it needs and checks each hash before it parses the file.
 */
json TextsListing(const std::vector<match::modload::LoadedMod>& mods,
                  const std::string& mod_id) {
    json listing = json::array();
    for (const match::modload::LoadedMod& loaded : mods) {
        if (loaded.manifest.id != mod_id) continue;
        for (const match::modload::TextsFileDef& texts : loaded.texts) {
            listing.push_back(json{{"locale", texts.locale},
                                   {"hash", texts.hash},
                                   {"size", texts.size}});
        }
    }
    return listing;
}

/**
 * @brief The `sounds` listing of one mod: every cue with its takes, server
 *        URLs, full SHA-256, codec and mix settings. A cue with no audio file
 *        is omitted; it would play nothing.
 */
json SoundsListing(const std::vector<match::modload::LoadedMod>& mods,
                   const std::string& mod_id,
                   const match::modload::AssetIndex& asset_index) {
    json listing = json::array();
    for (const match::modload::LoadedMod& loaded : mods) {
        if (loaded.manifest.id != mod_id) continue;
        for (const match::modload::AssetBundleDef& bundle : loaded.assets) {
            for (const match::modload::SoundCueDef& cue : bundle.sounds) {
                json takes = json::array();
                for (const match::modload::AssetEntry& entry :
                     asset_index.entries()) {
                    if (entry.mod_id != mod_id
                        || entry.bundle_id != bundle.id
                        || entry.sound_cue != cue.id) {
                        continue;
                    }
                    takes.push_back(json{
                        {"url", match::modload::AssetIndex::Url(
                                    entry.mod_id, entry.bundle_id, entry.slot,
                                    entry.tier, entry.hash)},
                        {"hash", entry.full_hash},
                        {"codec", entry.codec},
                        {"bytes", entry.size},
                        {"duration_ms", entry.duration_ms}});
                }
                if (takes.empty()) continue;
                listing.push_back(json{
                    {"id", mod_id + ":" + cue.id},
                    {"takes", std::move(takes)},
                    {"gain", cue.gain},
                    {"pitch_range", json::array({cue.pitch_min, cue.pitch_max})},
                    {"channel", cue.channel == match::modload::SoundChannel::kUi
                                    ? "ui"
                                    : "board"},
                    {"cooldown_ms", cue.cooldown_ms},
                    {"max_concurrent", cue.max_concurrent},
                    {"priority", cue.priority}});
            }
        }
    }
    return listing;
}

bool ModActive(const std::string& mod_id,
               const std::vector<std::string>& active_mod_ids) {
    return std::find(active_mod_ids.begin(), active_mod_ids.end(), mod_id)
           != active_mod_ids.end();
}

/** @brief Wire token of a contribution band. */
const char* BandName(match::cardschema::Band band) {
    switch (band) {
        case match::cardschema::Band::kAttribute:
            return "attribute";
        case match::cardschema::Band::kOverride:
            return "override";
        case match::cardschema::Band::kRuntime:
            return "runtime";
        case match::cardschema::Band::kBase:
            break;
    }
    return "base";
}

/**
 * @brief One contribution, minus its server-side error pointer.
 *
 * Only the keys a compositor reads are published: absent strings and empty
 * maps are left out, and `band` is always stated so the client needs no
 * owner-specific default.
 */
json ContributionJson(const match::cardschema::Contribution& contribution,
                      const match::modload::LoadedMod* mod,
                      const match::modload::AssetIndex& index) {
    json out = json::object();
    if (contribution.sprite.has_value()) out["sprite"] = *contribution.sprite;
    if (contribution.tint.has_value()) out["tint"] = *contribution.tint;
    if (contribution.shader.has_value()) {
        out["shader"] = *contribution.shader;
        if (mod != nullptr) {
            const match::modload::AssetEntry* resolved =
                ResolveAssetEntry(*mod, "shader", *contribution.shader, index);
            if (resolved != nullptr) {
                out["shader_url"] = match::modload::AssetIndex::Url(
                    resolved->mod_id, resolved->bundle_id, resolved->slot,
                    resolved->tier, resolved->hash);
                out["shader_hash"] = resolved->full_hash;
            }
        }
    }
    if (contribution.when.has_value()) out["when"] = *contribution.when;
    if (!contribution.parameters.empty()) {
        out["parameters"] = contribution.parameters;
    }
    if (!contribution.surfaces.empty()) {
        json surfaces = json::object();
        for (const auto& [slot, surface] : contribution.surfaces) {
            surfaces[slot] =
                json{{"mask", surface.mask}, {"channel", surface.channel}};
        }
        out["surfaces"] = std::move(surfaces);
    }
    out["band"] = BandName(contribution.band);
    if (contribution.explicit_override) out["explicit_override"] = true;
    return out;
}

/** @brief A slot-to-contribution map, or null when nothing contributes. */
json ContributionMapJson(
    const match::cardschema::ContributionMap& contributions,
    const match::modload::LoadedMod* mod,
    const match::modload::AssetIndex& index) {
    if (contributions.empty()) return json(nullptr);
    json out = json::object();
    for (const auto& [slot, contribution] : contributions) {
        out[slot] = ContributionJson(contribution, mod, index);
    }
    return out;
}

/** @brief The template a generated card came from, or null. */
const match::cardschema::KindTemplate* FindTemplate(
    const match::modload::LoadedMod* mod, const std::string& template_id) {
    if (mod == nullptr) return nullptr;
    for (const match::cardschema::KindTemplate& kind : mod->card_schema.kinds) {
        if (kind.identifier == template_id) return &kind;
    }
    return nullptr;
}

/** @brief One top-level `attributes` entry. */
json AttributeJson(const match::cardschema::AttributeDef& attribute) {
    return json{{"id", attribute.identifier},
                {"visibility", attribute.visibility},
                {"extensible", attribute.extensible}};
}

/** @brief One top-level `members` entry. */
json MemberJson(const match::cardschema::MemberDef& member,
                const match::modload::LoadedMod* mod,
                const match::modload::AssetIndex& index) {
    return json{{"id", member.identifier},
                {"attribute", member.attribute},
                {"display_name", member.display_name},
                {"order", member.order},
                {"tags", member.tags},
                {"properties", member.properties},
                {"contribute", ContributionMapJson(member.contribute, mod,
                                                   index)}};
}

/** @brief One top-level `properties` entry. */
json PropertyJson(const match::cardschema::PropertyDef& property) {
    json out{{"id", property.identifier},
             {"scope", property.scope},
             {"type", property.type},
             {"default", property.default_value},
             {"visibility", property.visibility},
             {"sync_to_clients", property.sync_to_clients}};
    if (property.range.has_value()) {
        out["range"] = property.range->ToJson();
    }
    if (!property.values.empty()) out["values"] = property.values;
    if (!property.member_attribute.empty()) {
        out["member_attribute"] = property.member_attribute;
    }
    return out;
}

/** @brief The per-kind schema slot bindings. */
json SchemaSlotsJson(const match::cardschema::KindTemplate* kind) {
    json slots = json::array();
    if (kind == nullptr) return slots;
    for (const match::cardschema::SlotBinding& binding : kind->slots) {
        json slot{{"name", binding.name}, {"attribute", binding.attribute}};
        if (!binding.surface.empty()) slot["surface"] = binding.surface;
        slots.push_back(std::move(slot));
    }
    return slots;
}

}  // namespace

nlohmann::json DefsBuilder::BuildTextListing(
    const std::vector<match::modload::LoadedMod>& mods) {
    json listing = json::array();
    std::vector<std::string> active_mod_ids;
    active_mod_ids.reserve(mods.size());
    for (const match::modload::LoadedMod& loaded : mods) {
        active_mod_ids.push_back(loaded.manifest.id);
    }
    for (const match::modload::LoadedMod& loaded : mods) {
        const std::string& mod_id = loaded.manifest.id;
        json mod_json = json{{"id", mod_id}};
        json texts = TextsListing(mods, mod_id);
        json glossary = GlossaryListing(mods, mod_id, active_mod_ids);
        if (texts.empty() && glossary.empty()) continue;
        if (!texts.empty()) mod_json["texts"] = std::move(texts);
        if (!glossary.empty()) mod_json["glossary"] = std::move(glossary);
        listing.push_back(std::move(mod_json));
    }
    return listing;
}

nlohmann::json DefsBuilder::Build(
    const match::engine::MatchRegistries& registries,
    const std::vector<match::modload::LoadedMod>& mods) {
    return Build(*registries.content, mods);
}

nlohmann::json DefsBuilder::Build(
    const match::engine::AssemblyContent& content,
    const std::vector<match::modload::LoadedMod>& mods) {
    using match::modload::CardDef;
    using match::modload::LoadedMod;

    // INFO: faces and tags are not carried on the assembly, so the loaded mod
    //       content is the source; index it by the full kind id. The owning mod
    //       is kept so the face's asset slots can be resolved.
    struct KindSource {
        const LoadedMod* mod = nullptr;
        const CardDef* card = nullptr;
    };
    const match::modload::AssetIndex asset_index =
        match::modload::AssetIndex::BuildFromMods(mods);
    std::vector<std::string> active_mod_ids;
    active_mod_ids.reserve(content.mods.size());
    for (const match::ecs::ModRef& mod : content.mods) {
        active_mod_ids.push_back(mod.id);
    }
    std::unordered_map<std::string, KindSource> by_kind;
    for (const LoadedMod& mod : mods) {
        for (const CardDef& card : mod.cards) {
            // TODO(2a-2 T1): LoadedMod.cards still holds foreign cards; only
            // index the ones whose mods are active.
            if (!match::modload::CardActive(card, active_mod_ids)) continue;
            by_kind[card.kind_id] = KindSource{&mod, &card};
        }
    }

    json mods_json = json::array();
    for (std::size_t i = 0; i < content.mods.size(); ++i) {
        const match::ecs::ModRef& mod = content.mods[i];
        std::string content_hash;
        for (const LoadedMod& loaded : mods) {
            if (loaded.manifest.id == mod.id) {
                content_hash = loaded.content_hash;
            }
        }
        json mod_json = json{{"id", mod.id},
                             {"version", mod.version},
                             {"hash", content_hash},
                             {"index", static_cast<int>(i)}};
        json texts = TextsListing(mods, mod.id);
        if (!texts.empty()) mod_json["texts"] = std::move(texts);
        json glossary = GlossaryListing(mods, mod.id, active_mod_ids);
        if (!glossary.empty()) mod_json["glossary"] = std::move(glossary);
        json sounds = SoundsListing(mods, mod.id, asset_index);
        if (!sounds.empty()) mod_json["sounds"] = std::move(sounds);
        mods_json.push_back(std::move(mod_json));
    }

    // INFO: the card-schema sections are content, not viewer state. Only active
    //       mods contribute, so an inactive mod's members never reach a match.
    json attributes_json = json::array();
    json members_json = json::array();
    json properties_json = json::array();
    for (const LoadedMod& mod : mods) {
        if (!ModActive(mod.manifest.id, active_mod_ids)) continue;
        for (const match::cardschema::AttributeDef& attribute :
             mod.card_schema.attributes) {
            attributes_json.push_back(AttributeJson(attribute));
        }
        for (const match::cardschema::MemberDef& member :
             mod.card_schema.members) {
            members_json.push_back(MemberJson(member, &mod, asset_index));
        }
        for (const match::cardschema::PropertyDef& property :
             mod.card_schema.properties) {
            properties_json.push_back(PropertyJson(property));
        }
    }

    json kinds_json = json::array();
    for (std::size_t mod_index = 0;
         mod_index < content.kinds_by_mod.size(); ++mod_index) {
        const std::vector<std::string>& kinds =
            content.kinds_by_mod[mod_index];
        for (std::size_t kind_index = 0; kind_index < kinds.size();
             ++kind_index) {
            const std::string& kind_id = kinds[kind_index];
            json face = json::object();
            json tags = json::array();
            json slots = json::array();
            json slot_members = json::object();
            json contribute = json(nullptr);
            std::string label_key;
            std::string description_key;
            std::string title_format;
            const auto it = by_kind.find(kind_id);
            if (it != by_kind.end() && it->second.card != nullptr) {
                face = FaceJsonWithSlots(it->second.card->face, it->second.mod,
                                         asset_index);
                tags = it->second.card->tags;
                for (const auto& [slot, member] :
                     it->second.card->slot_members) {
                    slot_members[slot] = member;
                }
                const match::cardschema::KindTemplate* kind =
                    FindTemplate(it->second.mod,
                                 it->second.card->template_id);
                slots = SchemaSlotsJson(kind);
                if (kind != nullptr) {
                    contribute = ContributionMapJson(
                        kind->contribute, it->second.mod, asset_index);
                    label_key = kind->label_key;
                    description_key = kind->description_key;
                    title_format = kind->title_format;
                }
            } else {
                // WARN: a frozen kind with no loaded def is a content
                //       inconsistency; keep the index slot with a blank face
                //       so kind_index alignment survives.
                face["kind"] = match::modload::ToString(
                    match::modload::FaceKind::kBlank);
                face["art_version"] = 1;
            }
            kinds_json.push_back(
                json{{"index", static_cast<int>(kind_index)},
                     {"string_id", kind_id},
                     {"face", face},
                     {"tags", tags},
                     {"slots", slots},
                     {"slot_members", slot_members},
                     {"contribute", contribute},
                     {"label_key", label_key},
                     {"description_key", description_key},
                     {"title_format", title_format}});
        }
    }

    json defs = json::object();
    defs["defs_digest"] = std::string();
    defs["mods"] = mods_json;
    defs["kinds"] = kinds_json;
    defs["attributes"] = std::move(attributes_json);
    defs["members"] = std::move(members_json);
    defs["properties"] = std::move(properties_json);
    // INFO: entities/presentations are client-consumed, so unlike
    //       tables they are published here, hash-addressed per def.
    defs["entities"] = EntityManifestArray(content.entities, mods, asset_index);
    // INFO: a presentation binding (v1 file root `binding`) shares the
    //       `presentations` array with the old kind. The old kind has a
    //       `target`; the client tells them apart by the bare `binding` root
    //       key. A binding is static: it holds no audience and no event value,
    //       and the client reads its v1 keys directly.
    json presentations = ManifestArray(content.presentations);
    for (const auto& entry : content.bindings) {
        presentations.push_back(
            ManifestEntry(entry.second.raw, entry.second.binding_id));
    }
    defs["presentations"] = std::move(presentations);
    json events_json = json::array();
    for (const auto& [event_id, event] : content.events) {
        events_json.push_back(EventManifestEntry(event));
    }
    defs["events"] = std::move(events_json);
    defs["defs_digest"] = Digest(defs);
    return defs;
}

std::string DefsBuilder::Digest(const nlohmann::json& defs_payload) {
    if (!defs_payload.is_object()) return std::string();
    json basis = json::object();
    basis["mods"] = defs_payload.contains("mods")
                        ? defs_payload["mods"]
                        : nlohmann::json::array();
    basis["kinds"] = defs_payload.contains("kinds")
                         ? defs_payload["kinds"]
                         : nlohmann::json::array();
    // INFO: entities/presentations are client-consumed content, so they
    //       participate in the stale-cache digest alongside mods/kinds.
    basis["entities"] = defs_payload.contains("entities")
                            ? defs_payload["entities"]
                            : nlohmann::json::array();
    basis["presentations"] = defs_payload.contains("presentations")
                                 ? defs_payload["presentations"]
                                 : nlohmann::json::array();
    basis["events"] = defs_payload.contains("events")
                          ? defs_payload["events"]
                          : nlohmann::json::array();
    // INFO: the card-schema sections are client-consumed content too: a changed
    //       attribute, member or property must invalidate a stale defs cache.
    basis["attributes"] = defs_payload.contains("attributes")
                              ? defs_payload["attributes"]
                              : nlohmann::json::array();
    basis["members"] = defs_payload.contains("members")
                           ? defs_payload["members"]
                           : nlohmann::json::array();
    basis["properties"] = defs_payload.contains("properties")
                              ? defs_payload["properties"]
                              : nlohmann::json::array();
    return StableDigest(basis.dump());
}

nlohmann::json DefsBuilder::BuildMatchStart(
    const match::engine::MatchRegistries& registries,
    const std::vector<match::modload::LoadedMod>& mods,
    const std::string& deck_id, const std::string& deck_name,
    const nlohmann::json& settings) {
    return BuildMatchStart(Build(registries, mods), deck_id, deck_name,
                           settings);
}

nlohmann::json DefsBuilder::BuildMatchStart(
    const nlohmann::json& defs, const std::string& deck_id,
    const std::string& deck_name, const nlohmann::json& settings) {
    json out = json::object();
    out["defs_digest"] = defs["defs_digest"];
    out["mods"] = defs["mods"];
    out["deck_id"] = deck_id;
    out["deck_name"] = deck_name;
    out["settings"] =
        settings.is_object() ? settings : nlohmann::json::object();
    return out;
}

}  // namespace match::view
