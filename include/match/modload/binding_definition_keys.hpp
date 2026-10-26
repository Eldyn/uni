#pragma once

#include <array>
#include <cstddef>
#include <string_view>

/**
 * @file binding_definition_keys.hpp
 * @brief The key names and the closed word lists of a presentation binding
 *        file.
 *
 * ONE table. The loader, the validator, the defs builder, and the tests read
 * the names from here. The JSON schema
 * `contract/schemas/bindings.schema.json` repeats the names; a test fails when
 * the schema and this table differ.
 *
 * DESIGN DECISION (ticket 16): the mod graphics programme already ships a
 * presentation kind in `presentations/<id>.json`. It binds a modifier list to a
 * HOOK or a trigger name (an affliction on a status event). That kind has no
 * event id, no matcher, and no output other than modifiers. A binding is a
 * second, new kind in version 1 style. It lives in the same directory
 * `presentations/`, because a modder looks there for presentations. The top
 * level key `binding` tells the two kinds apart. The old kind stays
 * unchanged. The new kind needs no change of the old client code: the `defs`
 * packet lists both kinds in `presentations[]`, and the affliction store
 * skips an entry that has no `target`.
 *
 * A binding names ONE event id (`uni:event`). A core event is named by its
 * wire type (`turn_skipped`); a mod event by its full id (`my_mod:apple_eaten`).
 * A binding has up to `kMaxCases` cases. Each case has a list of tests and a
 * `uni:present` block. The client runs ALL cases whose tests are all true, in
 * file order. The tests are the matcher of the streak kind (`equals`, `in`,
 * `exists`, `has_tag`) plus `relation`, which only a binding may use:
 * `{ "uni:test": "relation", "uni:role": "actor", "uni:relation": "self" }`.
 * The role `actor` is the envelope actor. The role `target` is the payload
 * field `target`. `self` means that the viewer holds that seat. `other` means
 * that the seat exists and the viewer does not hold it.
 *
 * A `uni:present` block can add:
 *
 * - `uni:beats`: animation beats. A beat is a list of steps. A step has the
 *   same keys as an animation IR step (`op`, `target`, `payload`, `atS`,
 *   `groupId`). The `op` must be in `kBeatOps`. A `target` that starts with
 *   `$payload.` names a payload field; the client replaces it with the value.
 * - `uni:sounds`: sounds. `uni:sound` is a core sound id (`kCoreSoundIds`) or
 *   a cue id of the same mod (`sound_definition_keys.hpp`). A `sound` asset
 *   slot is deprecated sugar for a cue; it loads with a warning.
 * - `uni:log`: a play log line. `uni:variants` lists text KEYS; the client
 *   picks one with the FNV-1a hash over the event `sequence` (the same picker
 *   as the reaction pools). `uni:params` maps a parameter name to its source:
 *   `{ "uni:field": "count" }`, `{ "uni:value": "x" }`, or
 *   `{ "uni:actor": true }`. A param can add `uni:default` (string or
 *   number). The client uses it when the source gives no value. It is not a
 *   source. A `uni:field` param can add `uni:card_part` (`kind` or `color`):
 *   the field then holds a compact card integer, and the client decodes it
 *   through the loaded card defs to the kind id or the face color. It is a
 *   modifier of the field source, not a source. A field that is no card gives
 *   no param, so `uni:default` can apply.
 * - A `uni:field` param can add `uni:cause: true`. The client then reads
 *   the field from the payload of the CAUSE event, not from the payload of
 *   the event. It needs a `caused_by` test in the same case, and the field
 *   must belong to the event of the first `caused_by` test. It combines with
 *   `uni:card_part`. When the cause is absent or lacks the field, the param
 *   is absent and `uni:default` can apply. With an ancestor `caused_by` test
 *   (see below) the client reads the field from the event the test matched.
 *   Example: a case with the test
 *   `caused_by card_played` on a mod event `my_mod:cut` can log
 *   "Ann played Sword and cut Eldyn" with the params
 *   `{ "card": { "uni:field": "card", "uni:cause": true,
 *   "uni:card_part": "kind" }, "victim": { "uni:field": "victim" } }`.
 * - A test of `exists`, `equals` or `in` can set `uni:actor: true`. It then
 *   reads the envelope actor, not a payload field or a streak.
 * - The test `caused_by` holds when the event that caused this one has the
 *   id in `uni:value`. The optional `uni:tag` is a tag that the payload
 *   `tags` of the cause event must contain. It holds for no event when the
 *   cause is absent or no longer remembered by the client. It has no
 *   `uni:field`, `uni:streak`, `uni:actor`, key or state. The id can name
 *   an event of another mod: the test only reads that event. The cause of a
 *   CORE event is the root `card_played` of the entry point (the first one
 *   of the chain, not the direct parent): a `cards_drawn` after a +4 is
 *   `caused_by card_played`, never `caused_by active_type_changed`. The
 *   cause of a MOD event is the previous mod event that the same entry
 *   point admitted. The first mod event of an entry point has the root
 *   `card_played` as its cause, like a core event.
 * - A `caused_by` test can set `uni:ancestor: true`. It then walks the chain
 *   of causes instead of reading the direct cause: the direct cause is hop 1,
 *   and the test holds for the first remembered event of the chain whose id
 *   is `uni:value`. `uni:depth` caps the walk at 1 to `kMaxCauseDepth` hops;
 *   without it the walk reaches `kMaxCauseDepth` hops. A hop the client no
 *   longer remembers ends the walk, like a missing cause. The two markers
 *   belong to `caused_by` alone; any other test ignores them.
 * - `uni:tag` belongs to `has_tag` and `caused_by`. On any other test the
 *   validator ignores it and reports the warning `binding.test.shape`.
 * - `uni:glossary`: a keyword key for `[k=...]`.
 *
 * WARN: the matcher and the parameters run on the CLIENT, on the event as the
 * server PROJECTED it for that viewer. A field with the audience `none` never
 * reaches a client, so a binding cannot read it (error). A field with the
 * audience `actor`, `target`, or `owner` is absent for some viewers (warning).
 * The binding file itself is static and public: do not put a secret in it.
 *
 * INFO: texts. Ticket 20 builds the mod text layer. Until then a log line
 * carries KEYS and parameters only. The client looks the key up in the
 * Paraglide log text layer and shows the raw key when no text exists.
 *
 * Example file (format version 1):
 *
 *     {
 *       "format_version": "1.0.0",
 *       "binding": {
 *         "uni:description": { "uni:identifier": "my_mod:apple_shown" },
 *         "uni:event": "my_mod:apple_eaten",
 *         "uni:cases": [ {
 *           "uni:tests": [ { "uni:test": "relation", "uni:role": "actor",
 *                            "uni:relation": "self" } ],
 *           "uni:present": {
 *             "uni:beats": [ [ { "op": "shake", "target": "screen" } ] ],
 *             "uni:sounds": [ { "uni:sound": "sfx.ui.tick" } ],
 *             "uni:log": { "uni:variants": [ "my_log_you_ate" ],
 *                          "uni:params": {
 *                            "count": { "uni:field": "count" },
 *                            "run": { "uni:streak": "uni:skip_run" } } },
 *             "uni:glossary": "my_mod:apple"
 *           } } ]
 *       }
 *     }
 */

namespace match::modload::binding_keys {

/* INFO: the v1 envelope keys. The payload inside `binding` keeps the `uni:`
 *       spelling until Task 9, because the client reads that spelling and
 *       moves with it (design §8, ruling D2). */
inline constexpr std::string_view kFormatVersion = "format_version";
inline constexpr std::string_view kBinding = "binding";

/* INFO: the envelope keys of the `defs` compatibility projection. They keep
 *       the legacy spelling until Task 9 deletes the projection along with
 *       the payload `uni:` keys. */
inline constexpr std::string_view kProjectedFormatVersion =
    "uni:format_version";
inline constexpr std::string_view kProjectedBinding = "uni:binding";

inline constexpr std::string_view kDescription = "uni:description";
inline constexpr std::string_view kIdentifier = "uni:identifier";
inline constexpr std::string_view kEvent = "uni:event";
inline constexpr std::string_view kCases = "uni:cases";
inline constexpr std::string_view kTests = "uni:tests";
inline constexpr std::string_view kPresent = "uni:present";

inline constexpr std::string_view kBeats = "uni:beats";
inline constexpr std::string_view kSounds = "uni:sounds";
inline constexpr std::string_view kSound = "uni:sound";
inline constexpr std::string_view kVolume = "uni:volume";
inline constexpr std::string_view kPitch = "uni:pitch";
inline constexpr std::string_view kLog = "uni:log";
inline constexpr std::string_view kVariants = "uni:variants";
inline constexpr std::string_view kParams = "uni:params";
inline constexpr std::string_view kGlossary = "uni:glossary";

inline constexpr std::string_view kParamField = "uni:field";
inline constexpr std::string_view kParamValue = "uni:value";
inline constexpr std::string_view kParamActor = "uni:actor";
inline constexpr std::string_view kParamStreak = "uni:streak";
inline constexpr std::string_view kParamKey = "uni:key";
inline constexpr std::string_view kParamKeyField = "uni:key_field";
inline constexpr std::string_view kParamDefault = "uni:default";
inline constexpr std::string_view kParamCardPart = "uni:card_part";
inline constexpr std::string_view kParamCause = "uni:cause";
inline constexpr std::string_view kCardPartKind = "kind";
inline constexpr std::string_view kCardPartColor = "color";
inline constexpr std::string_view kSelect = "uni:select";
inline constexpr std::string_view kSelectAll = "all";
inline constexpr std::string_view kSelectFirst = "first";

inline constexpr std::string_view kGt = "gt";
inline constexpr std::string_view kGte = "gte";
inline constexpr std::string_view kLt = "lt";
inline constexpr std::string_view kLte = "lte";
inline constexpr std::string_view kCausedBy = "caused_by";
inline constexpr std::string_view kAncestor = "uni:ancestor";
inline constexpr std::string_view kDepth = "uni:depth";

/** @brief Test words of a binding: the matcher words plus numeric compares. */
inline constexpr std::array<std::string_view, 10> kBindingTests = {
    "equals", "in",  "exists", "has_tag", "relation",
    kGt,      kGte,  kLt,      kLte,      kCausedBy};

inline constexpr std::string_view kRole = "uni:role";
inline constexpr std::string_view kActorRole = "actor";
inline constexpr std::string_view kTargetRole = "target";
inline constexpr std::string_view kSelf = "self";
inline constexpr std::string_view kOther = "other";

/** @brief The prefix of a step target that names a payload field. */
inline constexpr std::string_view kPayloadTargetPrefix = "$payload.";

inline constexpr std::size_t kMaxCases = 8;
inline constexpr std::size_t kMaxBeats = 8;
inline constexpr std::size_t kMaxStepsPerBeat = 16;
inline constexpr std::size_t kMaxSounds = 4;
inline constexpr std::size_t kMaxVariants = 8;
inline constexpr std::size_t kMaxParams = 8;
inline constexpr std::size_t kMaxCauseDepth = 8;

/**
 * @brief The animation IR ops of the client (the renderer registry of
 *        `cardRegistry.svelte.ts`). A test compares this list with that file.
 */
inline constexpr std::array<std::string_view, 12> kBeatOps = {
    "move",        "flip",          "shake",        "screenEffect",
    "materialEffect", "impact",     "spawnEntity",  "despawnEntity",
    "setEntityState", "attachTo",   "emitParticles", "emitSound"};

/**
 * @brief The sound ids of the client catalog `SFX_CATALOG`
 *        (`audioCatalogs.ts`). A test compares this list with that file.
 */
inline constexpr std::array<std::string_view, 13> kCoreSoundIds = {
    "sfx.turn.start",   "sfx.action.play-card", "sfx.action.draw-card",
    "sfx.deal",         "sfx.invalid",          "sfx.ui.tick",
    "sfx.ui.untick",    "sfx.table.reverse",    "sfx.table.mat-color",
    "sfx.hands.swap",   "sfx.hands.pass",       "sfx.match.victory",
    "sfx.match.defeat"};

}  // namespace match::modload::binding_keys
