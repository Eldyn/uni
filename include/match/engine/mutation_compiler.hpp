#pragma once

#include <match/modload/artifacts.hpp>

#include <nlohmann/json.hpp>

#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

/**
 * @file mutation_compiler.hpp
 * @brief Assembly-time mutation compiler.
 *
 * The compiler is the other half of the ruling: mutations are applied when
 * the match is assembled, not when a graph is walked. For one target graph it
 * consumes the mutations naming that target, in the caller's (mod-list) order,
 * and returns the effective `BehaviorGraph` the Resolver walks. The Resolver
 * therefore needs no mutation awareness, and `call_original` becomes an
 * assembly-time splice marker rather than a runtime op.
 *
 * Two dialects are supported side by side:
 *
 * - Legacy whole-graph mutations: `replace`, `wrap` (before/after,
 *   `call_original` splice) and `veto`. `filter` and restriction-entry targets
 *   are deferred: they are inert and log a WARN.
 * - v1 step mutations: `replace_step`, `insert_before`, `insert_after`,
 *   `remove_step` and `wrap`, matched by step id or verb. Their `target` is a
 *   `$rule` expression evaluated per rule; the caller supplies the rule id and
 *   tags (see `MutationCompileOptions`). A v1 mutation therefore only takes
 *   effect when it is compiled for a rule.
 *
 * A malformed mutation is inert and warned about, never a crash.
 */

namespace match::engine {

/**
 * @struct MutationCompileOptions
 * @brief Out-of-band facts the compiler cannot read off a `MutationDef`.
 *
 * Whether a mutation `target` names a behavior kind or a play-restriction
 * entry is known only to the semantic validator, which tracks
 * `restriction_ids_`. The caller passes that set, so
 * a mutation aimed at a restriction entry is skipped with a WARN instead of
 * being folded into the wrong graph.
 *
 * A v1 step mutation binds `$rule` to the rule being compiled, so the caller
 * passes that rule's id, tags and expression schema here. Without a `rule_id`
 * the compiler has no rule to target and skips every v1 mutation.
 */
struct MutationCompileOptions {
    /** @brief Ids that name play-restriction entries, not behavior kinds. */
    std::set<std::string, std::less<>> restriction_targets;
    /** @brief Full `namespace:id` of the rule `$rule` binds to. */
    std::string rule_id;
    /** @brief Tags of that rule, for `has_tag($rule, ...)`. */
    std::vector<std::string> rule_tags;
    /**
     * @brief Schema v1 mutation step lists are compiled and checked against.
     *
     * The caller passes the target rule's schema. A missing schema still
     * compiles literal-only steps, but an expression argument fails and the
     * mutation is warned and skipped rather than silently no-op'd.
     */
    std::optional<match::expr::Schema> step_schema;
    /** @brief Source file used in mutation step diagnostics. */
    std::string file;
    /**
     * @brief Conflict pairs already reported, shared across one rule's hooks.
     *
     * The assembler compiles the ordered mutation list once per rule hook, so
     * without a shared sink a two-mutation `mutation.conflict` is logged once
     * per hook. The caller owns one set per rule and passes the same pointer to
     * every hook of that rule. A null pointer logs every pair.
     */
    std::shared_ptr<std::set<std::string>> reported_conflicts;
};

/**
 * @brief Fold `mutations` into one effective graph for `original`.
 *
 * @param original   Target graph as declared (its node list is the base).
 * @param mutations  Mutations naming this target, in fold order. Legacy
 *                   mutations keep the caller's mod-list order; v1 mutations
 *                   are filtered by their `target` expression and fold after
 *                   the whole-graph forms, in the order given (the assembler
 *                   orders them by `requires`, then mod id).
 * @param options    Out-of-band target/rule classification (see above).
 * @return A graph whose `nodes` is the compiled node list and whose `raw` is
 *         `{"nodes": <nodes>}`. The entry node is `nodes.front()`.
 *
 * Legacy ordering: execution order equals mod-list order in both directions.
 * Before-wraps and `replace` fold so the earliest mod is outermost
 * (`[A,B]` before -> `A_pre, B_pre, core`); after-wraps fold so the
 * earliest mod runs first after the core (`[A,B]` after -> `core, A_post,
 * B_post`). Every `veto` is applied after that fold, so it guards the
 * effective graph whichever side of a `replace`/`wrap` it appears on.
 *
 * v1 step ordering: a step mutation by `id` addresses the compiled verb node
 * (its `<id>#guard` too); by `verb` it addresses a *top-level* step only: the
 * graph's `step_chain` entries when present, otherwise nodes that no flow step
 * owns as a branch entry. A nested branch step and a synthetic veto head
 * (tagged by the compiler when a `veto` is folded) are never selectable by
 * verb. A verb that matches more than one top-level step is warned about and
 * the first is used; a verb that matches only a nested branch step is refused
 * with a diagnostic; when a chain-less graph has a single-route flow, whose
 * route may be an empty branch's fall-through, the by-verb match is refused
 * with a diagnostic rather than guessing. `insert_before`/
 * `insert_after` land outside the target's guard. A `remove_step` removes the
 * guard node and every route into it. `replace_step` keeps the replaced step's
 * public id on the first replacement node. Two v1 mutations that edit one step
 * warn (`mutation.conflict`) unless one sets the top-level `after` ordering
 * field; a pair is reported once even when a rule has several hooks.
 *
 * Flow continuation: a step list spliced *after* a step is compiled against a
 * sentinel and only then resolved to the step's continuation, so an injected
 * id can never capture the external edge. When the graph has no `step_chain`
 * and the target is a flow step whose continuation is a branch entry, the
 * splice is refused as inert rather than running on one branch only; that
 * refusal also covers `remove_step`, which would otherwise leave one branch
 * running. A `wrap` compiles and prepares both lists before applying either,
 * so an invalid list applies nothing. `$replaced` carries op arguments and
 * flow/string bodies (window options, `set`, `let`, `if` condition, `randomize`
 * branches); an object/array value may be substituted exactly but not inlined
 * into an expression, which rejects the mutation with a diagnostic. An
 * expression-valued argument stays unquoted when inlined into a larger
 * expression and unwraps to its source only for an exact `$replaced.<name>`.
 */
modload::BehaviorGraph CompileMutations(
    const modload::BehaviorGraph& original,
    const std::vector<const modload::MutationDef*>& mutations,
    const MutationCompileOptions& options = MutationCompileOptions{});

}  // namespace match::engine
