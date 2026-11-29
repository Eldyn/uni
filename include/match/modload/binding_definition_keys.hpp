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
 * A binding names ONE event id (`event`). A core event is named by its
 * wire type (`turn_skipped`); a mod event by its full id (`my_mod:apple_eaten`).
 * A binding has up to `kMaxCases` cases. Each case has a list of tests and a
 * `present` block. The client runs ALL cases whose tests are all true, in
 * file order. The tests are the matcher of the streak kind (`equals`, `in`,
 * `exists`, `has_tag`) plus `relation`, which only a binding may use:
 * `{ "test": "relation", "role": "actor", "relation": "self" }`.
 * The role `actor` is the envelope actor. The role `target` is the payload
 * field `target`. `self` means that the viewer holds that seat. `other` means
 * that the seat exists and the viewer does not hold it.
 *
 * A `present` block can add:
 *
 * - `beats`: animation beats. A beat is a list of steps. A step has the
 *   same keys as an animation IR step (`op`, `target`, `payload`, `atS`,
 *   `groupId`). The `op` must be in `kBeatOps`. A `target` that starts with
 *   `$payload.` names a payload field; the client replaces it with the value.
 * - `sounds`: sounds. `sound` is a core sound id (`kCoreSoundIds`) or
 *   a cue id of the same mod (`sound_definition_keys.hpp`). A `sound` asset
 *   slot is deprecated sugar for a cue; it loads with a warning.
 * - `log`: a play log line. `variants` lists text KEYS; the client
 *   picks one with the FNV-1a hash over the event `sequence` (the same picker
 *   as the reaction pools). `params` maps a parameter name to its source:
 *   `{ "field": "count" }`, `{ "value": "x" }`, or
 *   `{ "actor": true }`. A param can add `default` (string or
 *   number). The client uses it when the source gives no value. It is not a
 *   source. A `field` param can add `card_part` (`kind` or `color`):
 *   the field then holds a compact card integer, and the client decodes it
 *   through the loaded card defs to the kind id or the face color. It is a
 *   modifier of the field source, not a source. A field that is no card gives
 *   no param, so `default` can apply.
 * - A `field` param can add `cause: true`. The client then reads
 *   the field from the payload of the CAUSE event, not from the payload of
 *   the event. It needs a `caused_by` test in the same case, and the field
 *   must belong to the event of the first `caused_by` test. It combines with
 *   `card_part`. When the cause is absent or lacks the field, the param
 *   is absent and `default` can apply. With an ancestor `caused_by` test
 *   (see below) the client reads the field from the event the test matched.
 *   Example: a case with the test
 *   `caused_by card_played` on a mod event `my_mod:cut` can log
 *   "Ann played Sword and cut Eldyn" with the params
 *   `{ "card": { "field": "card", "cause": true,
 *   "card_part": "kind" }, "victim": { "field": "victim" } }`.
 * - A test of `exists`, `equals` or `in` can set `actor: true`. It then
 *   reads the envelope actor, not a payload field or a streak.
 * - The test `caused_by` holds when the event that caused this one has the
 *   id in `value`. The optional `tag` is a tag that the payload
 *   `tags` of the cause event must contain. It holds for no event when the
 *   cause is absent or no longer remembered by the client. It has no
 *   `field`, `streak`, `actor`, key or state. The id can name
 *   an event of another mod: the test only reads that event. The cause of a
 *   CORE event is the root `card_played` of the entry point (the first one
 *   of the chain, not the direct parent): a `cards_drawn` after a +4 is
 *   `caused_by card_played`, never `caused_by active_type_changed`, and an
 *   entry point with no `card_played` (for example a timeout draw) gives no
 *   cause. The cause of a MOD event is the previous mod event that the same
 *   causal scope admitted; a nested forced play starts its own scope and its
 *   own chain. The first mod event of a scope has the event that opened the
 *   entry point as its cause: the root `card_played` of a play, and nothing
 *   when the entry point has none.
 * - A `caused_by` test can set `ancestor: true`. It then walks the chain
 *   of causes instead of reading the direct cause: the direct cause is hop 1,
 *   and the test holds for the first remembered event of the chain whose id
 *   is `value`. `depth` caps the walk at 1 to `kMaxCauseDepth` hops;
 *   without it the walk reaches `kMaxCauseDepth` hops. A hop the client no
 *   longer remembers ends the walk, like a missing cause. The two markers
 *   belong to `caused_by` alone; any other test ignores them.
 * - `tag` belongs to `has_tag` and `caused_by`. On any other test the
 *   validator ignores it and reports the warning `binding.test.shape`.
 * - `glossary`: a keyword key for `[k=...]`.
 *
 * WARN: the cause source reads only what the viewer received. A choice that
 * only a private event carries posts no line for the other seats: emit a
 * public event if the log must name the choice. A private cause with a public
 * follow-up is absent for the seats that never got the cause, so their
 * follow-up line has no event for a `caused_by` test to match. A `cause: true`
 * param reads payload fields only: a line that needs the envelope actor or
 * the turn of the cause cannot express it (`actor` is not a payload field).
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
 *         "description": { "identifier": "my_mod:apple_shown" },
 *         "event": "my_mod:apple_eaten",
 *         "cases": [ {
 *           "tests": [ { "test": "relation", "role": "actor",
 *                            "relation": "self" } ],
 *           "present": {
 *             "beats": [ [ { "op": "shake", "target": "screen" } ] ],
 *             "sounds": [ { "sound": "sfx.ui.tick" } ],
 *             "log": { "variants": [ "my_log_you_ate" ],
 *                          "params": {
 *                            "count": { "field": "count" },
 *                            "run": { "streak": "uni:skip_run" } } },
 *             "glossary": "my_mod:apple"
 *           } } ]
 *       }
 *     }
 */

namespace match::modload::binding_keys {

/* INFO: the v1 envelope keys, and the bare payload keys inside `binding`.
 *       The client reads these spellings directly; `defs.presentations[]`
 *       publishes the file object unchanged (design §8). */
inline constexpr std::string_view kFormatVersion = "format_version";
inline constexpr std::string_view kBinding = "binding";

inline constexpr std::string_view kDescription = "description";
inline constexpr std::string_view kIdentifier = "identifier";
inline constexpr std::string_view kEvent = "event";
inline constexpr std::string_view kCases = "cases";
inline constexpr std::string_view kTests = "tests";
inline constexpr std::string_view kPresent = "present";

inline constexpr std::string_view kBeats = "beats";
inline constexpr std::string_view kSounds = "sounds";
inline constexpr std::string_view kSound = "sound";
inline constexpr std::string_view kVolume = "volume";
inline constexpr std::string_view kPitch = "pitch";
inline constexpr std::string_view kLog = "log";
inline constexpr std::string_view kVariants = "variants";
inline constexpr std::string_view kParams = "params";
inline constexpr std::string_view kGlossary = "glossary";

inline constexpr std::string_view kParamField = "field";
inline constexpr std::string_view kParamValue = "value";
inline constexpr std::string_view kParamActor = "actor";
inline constexpr std::string_view kParamStreak = "streak";
inline constexpr std::string_view kParamKey = "key";
inline constexpr std::string_view kParamKeyField = "key_field";
inline constexpr std::string_view kParamDefault = "default";
inline constexpr std::string_view kParamCardPart = "card_part";
inline constexpr std::string_view kParamCause = "cause";
inline constexpr std::string_view kCardPartKind = "kind";
inline constexpr std::string_view kCardPartColor = "color";
inline constexpr std::string_view kSelect = "select";
inline constexpr std::string_view kSelectAll = "all";
inline constexpr std::string_view kSelectFirst = "first";

inline constexpr std::string_view kGt = "gt";
inline constexpr std::string_view kGte = "gte";
inline constexpr std::string_view kLt = "lt";
inline constexpr std::string_view kLte = "lte";
inline constexpr std::string_view kCausedBy = "caused_by";
inline constexpr std::string_view kAncestor = "ancestor";
inline constexpr std::string_view kDepth = "depth";

/* INFO: the test keys that a binding shares with the streak matcher, in the
 *       bare spelling. `field`, `value`, `actor`, `streak`, `key`, `key_field`
 *       are the same words as the parameter sources above; a test and a param
 *       never share a JSON object, so one constant serves both. A streak file
 *       keeps the `uni:` spelling in `streak_definition_keys.hpp`. */
inline constexpr std::string_view kTest = "test";
inline constexpr std::string_view kState = "state";
inline constexpr std::string_view kValues = "values";
inline constexpr std::string_view kTag = "tag";
inline constexpr std::string_view kRelation = "relation";
inline constexpr std::string_view kNegate = "negate";

/** @brief Test words of a binding: the matcher words plus numeric compares. */
inline constexpr std::array<std::string_view, 10> kBindingTests = {
    "equals", "in",  "exists", "has_tag", "relation",
    kGt,      kGte,  kLt,      kLte,      kCausedBy};

inline constexpr std::string_view kRole = "role";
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
inline constexpr std::array<std::string_view, 16> kBeatOps = {
    "move",        "moveEntity",    "flip",          "shake",
    "screenEffect", "materialEffect", "impact",      "spawnEntity",
    "despawnEntity", "setEntityState", "animate",    "attachTo",
    "emitParticles", "emitSound",   "handJolt",      "screenFlash"};

/**
 * @brief The sound ids of the client catalog `SFX_CATALOG`
 *        (`audioCatalogs.ts`). A test compares this list with that file.
 */
inline constexpr std::array<std::string_view, 22> kCoreSoundIds = {
    "sfx.turn.start",        "sfx.action.play-card", "sfx.action.draw-card",
    "sfx.deal",              "sfx.invalid",          "sfx.ui.tick",
    "sfx.ui.untick",         "sfx.table.reverse",    "sfx.table.mat-color",
    "sfx.hands.swap",        "sfx.hands.pass",       "sfx.match.victory",
    "sfx.match.defeat",      "sfx.color.confirm",    "sfx.draw-stack.increase",
    "sfx.match.interrupted", "sfx.lobby.promote",    "sfx.lobby.kick",
    "sfx.lobby.start",       "sfx.lobby.create",     "sfx.lobby.join",
    "sfx.lobby.leave"};

}  // namespace match::modload::binding_keys
