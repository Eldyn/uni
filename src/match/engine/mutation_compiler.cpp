#include "match/engine/mutation_compiler.hpp"

#include <match/expr/evaluator.hpp>
#include <match/expr/parser.hpp>
#include <match/modload/step_catalogue.hpp>
#include <match/modload/step_compiler.hpp>

#include <logger.hpp>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

/**
 * @file mutation_compiler.cpp
 * @brief Assembly-time mutation compiler.
 *
 * Node-id scheme: every node spliced in from a mutation is re-identified with
 * the prefix `m<index>_`, where `<index>` is the mutation's position in the
 * caller's ordered list. Intra-mutation route references are rewritten to the
 * new ids, so a fold never collides with the accumulated graph or with another
 * mutation. Synthetic helper nodes use the same prefix (`m<index>_wrap`,
 * `m<index>_veto`, `m<index>_veto_end`). Collisions with an author-chosen id
 * are broken with a numeric suffix.
 *
 * Veto shape: a `branch` head node whose single case tests the veto `where`;
 * on match it routes to an empty `fork` terminator (a no-op end), otherwise its
 * `else` routes to the accumulated graph's entry. Multiple vetoes AND together
 * because each fold prepends its own head in mod-list order. Every head carries
 * the `veto_head` marker so a step mutation can tell it from an authored `if`
 * whose branch happens to be an empty fork.
 *
 * Step mutations: a compiled step list is spliced into the flat node list. A
 * step is its verb node plus, when it has a `when`, the `<id>#guard` node in
 * front of it; `insert_before`/`insert_after` therefore address the guard as
 * the step entry and the step continuation respectively, so a spliced step
 * never inherits the target's guard. `BehaviorGraph::step_chain` supplies the
 * continuation of a top-level step. A list is compiled against a sentinel next
 * and resolved only after prefixing, so an injected id cannot capture the
 * external edge. Without a chain, a continuation is inferred only when the
 * step has a single unambiguous route; otherwise the splice is refused.
 */

namespace match::engine {
namespace {

using nlohmann::json;

/** INFO: the reserved op name a `wrap` mutation uses as a splice marker. */
constexpr const char* kCallOriginalOp = "call_original";

/** INFO: the suffix the step compiler appends to a guarded step's entry. */
constexpr std::string_view kGuardSuffix = "#guard";

/**
 * INFO: the node field `ApplyVeto` writes on the synthetic veto head.
 *
 * Tagging at creation is the only robust discriminator: an authored `if` whose
 * branch is encoded as an empty `branches` fork has the same node shape. No
 * production path creates a veto head other than `ApplyVeto`, so an untagged
 * graph is always an authored flow (a hand-built copy of the synthetic shape is
 * treated as one too).
 */
constexpr const char* kVetoHeadField = "veto_head";

/** INFO: top-level route keys that hold a single node id. */
constexpr const char* kSingleRoutes[] = {"next", "else", "default",
                                         "default_route"};

/**
 * INFO: the continuation a spliced step list is compiled against.
 *
 * A compiled list numbers its nodes `s0`, `s1`, ... and restarts for every
 * list, so any real continuation id can collide with one of the list's own
 * ids. Substituting the real next only after the list is prefixed keeps the
 * external edge out of the rename domain. The sentinel cannot be a node id:
 * authored step ids are `[a-z0-9_]+` and generated ids are `s<N>`/`#guard`.
 */
constexpr std::string_view kExternalNext = "\x1f" "external-next";

/** @brief A `std::size_t` sentinel for "not found". */
constexpr std::size_t kNpos = static_cast<std::size_t>(-1);

/** @brief `node[key]` as a string when it holds one, else empty. */
std::string StringField(const json& node, std::string_view key) {
    if (!node.is_object()) return std::string();
    const auto found = node.find(std::string(key));
    if (found == node.end() || !found->is_string()) return std::string();
    return found->get<std::string>();
}

/** @brief Index of the node whose `id` is `id`, or `kNpos`. */
std::size_t IndexOfId(const json& nodes, const std::string& id) {
    if (!nodes.is_array() || id.empty()) return kNpos;
    for (std::size_t index = 0; index < nodes.size(); ++index) {
        if (StringField(nodes[index], "id") == id) return index;
    }
    return kNpos;
}

/** @brief True when `id` names a compiled `<step>#guard` node. */
bool IsGuardId(std::string_view id) {
    return id.size() > kGuardSuffix.size()
        && id.substr(id.size() - kGuardSuffix.size()) == kGuardSuffix;
}

/** @brief The graph's declared node list, preferring `nodes` over `raw`. */
json NodesOf(const modload::BehaviorGraph& graph) {
    if (graph.nodes.is_array()) return graph.nodes;
    if (graph.raw.is_object() && graph.raw.contains("nodes")
        && graph.raw["nodes"].is_array()) {
        return graph.raw["nodes"];
    }
    return json::array();
}

/** @brief True when `node` is the `call_original` splice marker. */
bool IsMarker(const json& node) {
    return node.is_object() && StringField(node, "op") == kCallOriginalOp;
}

/** @brief True when `node` carries one of the Resolver's node kinds. */
bool IsRoutable(const json& node) {
    if (!node.is_object()) return false;
    return node.contains("op") || node.contains("cases")
        || node.contains("branches") || node.contains("window")
        || node.contains("schedule") || node.contains("set")
        || node.contains("let") || node.contains("randomize");
}

/** @brief Id of the first routable node, i.e. the graph's entry node. */
std::string EntryId(const json& nodes) {
    if (!nodes.is_array()) return std::string();
    for (const json& node : nodes) {
        if (!IsRoutable(node)) continue;
        std::string id = StringField(node, "id");
        if (!id.empty()) return id;
    }
    return std::string();
}

/** @brief Every declared node id, for collision-free synthesis. */
std::set<std::string> CollectIds(const json& nodes) {
    std::set<std::string> ids;
    if (!nodes.is_array()) return ids;
    for (const json& node : nodes) {
        if (!node.is_object()) continue;
        std::string id = StringField(node, "id");
        if (!id.empty()) ids.insert(id);
    }
    return ids;
}

/** @brief Rewrite one route value through `rename` when it names a node. */
void RewriteId(json& value, const std::map<std::string, std::string>& rename) {
    if (!value.is_string()) return;
    auto it = rename.find(value.get<std::string>());
    if (it != rename.end()) value = it->second;
}

/**
 * @brief Call `visit` with every route value the Resolver can follow.
 *
 * Covers the router's vocabulary: single-route keys, a `fork` branch list, a
 * `branch` case list, an `on_response` map, a nested `window` object, a
 * `randomize` branch list and a `schedule` continuation. One table keeps
 * rewriting and reachability from disagreeing about what a route is.
 */
template <typename Visit>
void ForEachRoute(json& node, Visit&& visit) {
    if (!node.is_object()) return;
    for (const char* key : kSingleRoutes) {
        auto it = node.find(key);
        if (it != node.end()) visit(*it);
    }
    auto branches = node.find("branches");
    if (branches != node.end() && branches->is_array()) {
        for (json& branch : *branches) visit(branch);
    }
    auto cases = node.find("cases");
    if (cases != node.end() && cases->is_array()) {
        for (json& entry : *cases) {
            if (!entry.is_object()) continue;
            auto next = entry.find("next");
            if (next != entry.end()) visit(*next);
        }
    }
    auto respond = node.find("on_response");
    if (respond != node.end() && respond->is_object()) {
        for (auto it = respond->begin(); it != respond->end(); ++it) {
            visit(it.value());
        }
    }
    auto window = node.find("window");
    if (window != node.end() && window->is_object()) {
        for (const char* key : {"default", "default_route"}) {
            auto it = window->find(key);
            if (it != window->end()) visit(*it);
        }
        // INFO: a window may carry its response routes nested under `window`
        //       instead of at the node top level (resolver StepWindow reads
        //       both); an un-rewritten route here dangles after splicing.
        auto responses = window->find("on_response");
        if (responses != window->end() && responses->is_object()) {
            for (auto it = responses->begin(); it != responses->end(); ++it) {
                visit(it.value());
            }
        }
    }
    auto randomize = node.find("randomize");
    if (randomize != node.end() && randomize->is_array()) {
        for (json& branch : *randomize) {
            if (!branch.is_object()) continue;
            auto next = branch.find("next");
            if (next != branch.end()) visit(*next);
        }
    }
    auto schedule = node.find("schedule");
    if (schedule != node.end() && schedule->is_object()) {
        auto next = schedule->find("next");
        if (next != schedule->end()) visit(*next);
    }
}

/** @brief Rename the node-id half of a table key through `rename`. */
std::optional<std::string> RenameKey(
    const std::string& key, const std::map<std::string, std::string>& rename) {
    const std::size_t separator = key.find('#');
    const std::string id =
        separator == std::string::npos ? key : key.substr(0, separator);
    const auto found = rename.find(id);
    if (found == rename.end()) return std::nullopt;
    if (separator == std::string::npos) return found->second;
    return found->second + key.substr(separator);
}

/** @brief Rewrite a payload key reference (`<id>#when`, `<id>#let`, ...). */
void RewriteKeyRef(json& value, const std::map<std::string, std::string>& rename) {
    if (!value.is_string()) return;
    const std::optional<std::string> renamed =
        RenameKey(value.get<std::string>(), rename);
    if (renamed.has_value()) value = *renamed;
}

/**
 * @brief Rewrite every routing reference and payload key in `node`.
 *
 * Routes are the Resolver's business (see `ForEachRoute`). A node also names
 * parsed payloads by key: a `branch`/`if` case names its condition through
 * `when_key`, a `set` node its assignment through `set_key`, and a `let` node
 * its expression through `let.expr_key`. Those keys carry the node id as their
 * prefix, so a re-identified node needs them renamed too or the spliced graph
 * reads the wrong (or no) parsed payload.
 */
void RewriteRoutes(json& node, const std::map<std::string, std::string>& rename) {
    if (!node.is_object()) return;
    ForEachRoute(node, [&rename](json& value) { RewriteId(value, rename); });
    auto set_key = node.find("set_key");
    if (set_key != node.end()) RewriteKeyRef(*set_key, rename);
    auto let = node.find("let");
    if (let != node.end() && let->is_object()) {
        auto expr_key = let->find("expr_key");
        if (expr_key != let->end()) RewriteKeyRef(*expr_key, rename);
    }
    auto cases = node.find("cases");
    if (cases != node.end() && cases->is_array()) {
        for (json& entry : *cases) {
            if (!entry.is_object()) continue;
            auto when_key = entry.find("when_key");
            if (when_key != entry.end()) RewriteKeyRef(*when_key, rename);
        }
    }
}

/** @brief Claim `wanted`, adding a `_N` suffix until it is unused. */
std::string UniqueId(const std::string& wanted, std::set<std::string>& used) {
    std::string candidate = wanted.empty() ? std::string("node") : wanted;
    if (used.insert(candidate).second) return candidate;
    for (int suffix = 2;; ++suffix) {
        std::string next = candidate + "_" + std::to_string(suffix);
        if (used.insert(next).second) return next;
    }
}

/**
 * @brief The parsed payload tables that shadow one node list.
 *
 * Kept beside `nodes` so a fold never drops the ASTs a compiled graph carries.
 * Every key is `<node id>#<slot>`; a re-identified node therefore needs its key
 * renamed, not just copied.
 */
struct ParsedTables {
    std::map<std::string, std::shared_ptr<const match::expr::Node>, std::less<>>
        expressions;
    std::map<std::string, match::expr::Condition, std::less<>> conditions;
    std::map<std::string, std::shared_ptr<const match::expr::Assignment>,
             std::less<>>
        assignments;
};

/** @brief Copy `source` into `target` with every node id renamed. */
template <typename Value>
void RemapInto(const std::map<std::string, Value, std::less<>>& source,
               const std::map<std::string, std::string>& rename,
               std::map<std::string, Value, std::less<>>& target) {
    for (const auto& [key, value] : source) {
        const std::optional<std::string> renamed = RenameKey(key, rename);
        if (renamed.has_value()) target.insert_or_assign(*renamed, value);
    }
}

/** @brief Copy every table of `source` into `target`, unchanged. */
void MergeInto(const ParsedTables& source, ParsedTables& target) {
    for (const auto& [key, value] : source.expressions) {
        target.expressions.insert_or_assign(key, value);
    }
    for (const auto& [key, value] : source.conditions) {
        target.conditions.insert_or_assign(key, value);
    }
    for (const auto& [key, value] : source.assignments) {
        target.assignments.insert_or_assign(key, value);
    }
}

/** @brief One mutation's node list, re-identified and route-rewritten. */
struct Prepared {
    json nodes = json::array();                /**< fresh-id copies. */
    std::string entry;                         /**< id of `nodes.front()`. */
    std::vector<std::string> chain;            /**< renamed top-level steps. */
    std::vector<std::size_t> marker_indices;   /**< `call_original` positions. */
    ParsedTables tables;                       /**< remapped payload tables. */
};

/**
 * @brief Copy a graph's nodes with unique ids under `prefix` and rewritten
 *        routes, renaming its parsed payload tables to match.
 *
 * Non-object entries are dropped (malformed JSON nodes cannot be spliced).
 * `used` is grown with every chosen id so callers can keep synthesising.
 */
Prepared Prepare(const modload::BehaviorGraph& graph, const std::string& prefix,
                 std::set<std::string>& used) {
    Prepared out;
    const json source = NodesOf(graph);
    if (!source.is_array()) return out;

    std::vector<std::pair<std::string, std::string>> ids;
    std::vector<std::size_t> kept;
    ids.reserve(source.size());
    kept.reserve(source.size());
    for (std::size_t index = 0; index < source.size(); ++index) {
        const json& node = source[index];
        if (!IsRoutable(node)) {
            Logger::Warn("[MutationCompiler] dropped malformed node while "
                         "splicing a mutation graph");
            continue;
        }
        std::string old = StringField(node, "id");
        std::string base = prefix + (old.empty() ? std::string("anon") : old);
        ids.emplace_back(old, UniqueId(base, used));
        kept.push_back(index);
    }

    std::map<std::string, std::string> rename;
    for (const auto& pair : ids) {
        if (!pair.first.empty()) rename[pair.first] = pair.second;
    }
    RemapInto(graph.expressions, rename, out.tables.expressions);
    RemapInto(graph.conditions, rename, out.tables.conditions);
    RemapInto(graph.assignments, rename, out.tables.assignments);

    for (std::size_t i = 0; i < kept.size(); ++i) {
        const json& node = source[kept[i]];
        json copy = node;
        copy["id"] = ids[i].second;
        RewriteRoutes(copy, rename);
        if (IsMarker(copy)) out.marker_indices.push_back(out.nodes.size());
        out.nodes.push_back(std::move(copy));
    }
    out.entry = EntryId(out.nodes);
    for (const std::string& step : graph.step_chain) {
        const auto found = rename.find(step);
        if (found != rename.end()) out.chain.push_back(found->second);
    }
    if (out.chain.empty() && !out.entry.empty()) out.chain.push_back(out.entry);
    return out;
}

/**
 * @brief Replace each `call_original` marker with a fork that runs the original.
 *
 * The marker becomes `{id, branches:[original_entry], next:<marker next>}` so
 * the accumulated graph runs in place of the marker and control returns to the
 * injected continuation. Only the first marker inlines the original; any extra
 * markers become pass-through forks (empty branch list) so a malformed graph
 * still walks deterministically.
 */
void SpliceMarkers(Prepared& injected, const std::string& original_entry) {
    bool first = true;
    for (std::size_t index : injected.marker_indices) {
        json& marker = injected.nodes[index];
        const std::string id = StringField(marker, "id");
        const std::string next = StringField(marker, "next");
        json fork = json::object();
        fork["id"] = id;
        fork["branches"] = json::array();
        if (first && !original_entry.empty()) {
            fork["branches"].push_back(original_entry);
        }
        if (!next.empty()) fork["next"] = next;
        marker = std::move(fork);
        first = false;
    }
}

/** @brief Fold one `veto` into `current` as a head guard. */
json ApplyVeto(const json& current, const modload::MutationDef& mutation,
               std::size_t index) {
    if (!mutation.where.has_value()) {
        Logger::Warn("[MutationCompiler] veto '", mutation.mutation_id,
                     "' has no 'where'; inert");
        return current;
    }
    const std::string prefix = "m" + std::to_string(index) + "_";
    std::set<std::string> used = CollectIds(current);
    const std::string head_id = UniqueId(prefix + "veto", used);
    const std::string end_id = UniqueId(prefix + "veto_end", used);

    json head = json::object();
    head["id"] = head_id;
    head["cases"] = json::array(
        {json{{"when", *mutation.where}, {"next", end_id}}});
    head["else"] = EntryId(current);
    head[kVetoHeadField] = true;

    json terminator = json::object();
    terminator["id"] = end_id;
    terminator["branches"] = json::array();

    json nodes = json::array();
    nodes.push_back(std::move(head));
    for (const json& node : current) nodes.push_back(node);
    nodes.push_back(std::move(terminator));
    return nodes;
}

/** @brief Fold one `wrap` into `current`, splicing `call_original`. */
json ApplyWrap(const json& current, ParsedTables& tables,
               const modload::MutationDef& mutation, std::size_t index) {
    json injected_nodes = NodesOf(mutation.replacement);
    if (!injected_nodes.is_array() || injected_nodes.empty()) {
        Logger::Warn("[MutationCompiler] wrap '", mutation.mutation_id,
                     "' has no replacement nodes; inert");
        return current;
    }
    const std::string prefix = "m" + std::to_string(index) + "_";
    std::set<std::string> used = CollectIds(current);
    Prepared injected = Prepare(mutation.replacement, prefix, used);
    if (injected.nodes.empty()) {
        Logger::Warn("[MutationCompiler] wrap '", mutation.mutation_id,
                     "' replacement has no usable nodes; inert");
        return current;
    }

    const std::string original_entry = EntryId(current);
    // INFO: a marker pins the original's position; `position` only decides
    //       marker-less wraps.
    if (!injected.marker_indices.empty()) {
        SpliceMarkers(injected, original_entry);
        json nodes = injected.nodes;
        for (const json& node : current) nodes.push_back(node);
        MergeInto(injected.tables, tables);
        return nodes;
    }

    if (current.empty()) {
        MergeInto(injected.tables, tables);
        return injected.nodes;
    }

    const bool after = mutation.position.value_or("before") == "after";
    json fork = json::object();
    fork["id"] = UniqueId(prefix + "wrap", used);
    fork["branches"] = json::array();
    if (after) {
        if (!original_entry.empty()) fork["branches"].push_back(original_entry);
        fork["branches"].push_back(injected.entry);
    } else {
        fork["branches"].push_back(injected.entry);
        if (!original_entry.empty()) fork["branches"].push_back(original_entry);
    }

    json nodes = json::array();
    nodes.push_back(std::move(fork));
    if (after) {
        for (const json& node : current) nodes.push_back(node);
        for (const json& node : injected.nodes) nodes.push_back(node);
    } else {
        for (const json& node : injected.nodes) nodes.push_back(node);
        for (const json& node : current) nodes.push_back(node);
    }
    MergeInto(injected.tables, tables);
    return nodes;
}

// --- Step mutations --------------------------------------------------------

/**
 * @brief The node whose `id` is `id`, or nullptr.
 */
const json* FindNodePointer(const json& nodes, const std::string& id) {
    if (!nodes.is_array() || id.empty()) return nullptr;
    for (const json& node : nodes) {
        if (!node.is_object()) continue;
        if (StringField(node, "id") == id) return &node;
    }
    return nullptr;
}

/**
 * @brief True when `node` is a synthetic veto head, not a flow step.
 *
 * `ApplyVeto` tags every head it creates with `kVetoHeadField`. The marker is
 * the only discriminator: a legacy `if` whose branch is encoded as an empty
 * `branches` fork has the same shape and is an authored flow head, so shape
 * inference would misclassify it. A veto head has no public step verb, so a
 * by-verb mutation cannot select it.
 */
bool IsVetoHead(const json& node) {
    if (!node.is_object()) return false;
    const auto found = node.find(kVetoHeadField);
    return found != node.end() && found->is_boolean() && found->get<bool>();
}

/** @brief The verb a compiled step node implements, empty for non-steps. */
std::string NodeVerb(const json& node) {
    if (!node.is_object()) return std::string();
    const std::string id = StringField(node, "id");
    if (IsGuardId(id)) return std::string();  // A guard is not a step.
    if (node.contains("op")) {
        const std::string op = StringField(node, "op");
        if (const modload::StepSignature* signature =
                modload::FindStepByRuntimeOp(op);
            signature != nullptr) {
            return signature->verb;
        }
        return op;
    }
    if (node.contains("set")) return "set";
    if (node.contains("let")) return "let";
    if (node.contains("randomize")) return "randomize";
    if (node.contains("window")) return "open_window";
    if (node.contains("cases")) {
        return IsVetoHead(node) ? std::string() : std::string("if");
    }
    return std::string();
}

/** @brief The compiled node a v1 step mutation addresses. */
struct StepMatch {
    std::size_t verb_index = 0;
    std::size_t guard_index = static_cast<std::size_t>(-1);
    std::string node_id;   /**< Public id on the verb node. */
    std::string entry;     /**< `<id>#guard` when guarded, else the verb id. */
    std::string verb;
};

/**
 * @brief Every node reachable from `entry`, `entry` included.
 *
 * Follows every route `ForEachRoute` exposes, so a flow node's branches are
 * part of the walk. Used to tell a flow's branch entries from its shared
 * fall-through continuation.
 */
std::set<std::string> ReachableFrom(const json& nodes, const std::string& entry) {
    std::set<std::string> reached;
    if (!nodes.is_array() || entry.empty()) return reached;
    std::vector<std::string> stack{entry};
    while (!stack.empty()) {
        const std::string id = std::move(stack.back());
        stack.pop_back();
        if (id.empty() || !reached.insert(id).second) continue;
        const json* node = FindNodePointer(nodes, id);
        if (node == nullptr) continue;
        json copy = *node;
        ForEachRoute(copy, [&stack](json& value) {
            if (!value.is_string()) return;
            const std::string target = value.get<std::string>();
            if (!target.empty()) stack.push_back(target);
        });
    }
    return reached;
}

/**
 * @brief The branch entries of one flow node, in branch order.
 *
 * Covers the same routes the Resolver takes through a flow node: `cases[].next`
 * (`if` then, plus any other case), `randomize[].next`, a window's `default`/
 * `default_route` (nobody) and `on_response` (someone). Empty routes are not
 * entries. A guard node is not a flow step and is excluded by the caller.
 */
std::vector<std::string> FlowBranchTargets(const json& node) {
    std::vector<std::string> targets;
    if (!node.is_object()) return targets;
    // INFO: a veto head is a condition guard, not a flow step. Its `else` is
    //       the guarded graph's entry, not a branch, so it owns no step.
    if (IsVetoHead(node)) return targets;
    const auto add = [&targets](const json* value) {
        if (value == nullptr || !value->is_string()) return;
        const std::string target = value->get<std::string>();
        if (!target.empty()) targets.push_back(target);
    };
    if (const auto cases = node.find("cases");
        cases != node.end() && cases->is_array()) {
        for (const json& entry : *cases) {
            if (!entry.is_object()) continue;
            const auto next = entry.find("next");
            if (next != entry.end()) add(&*next);
        }
    }
    // INFO: `else` is an `if`'s false branch; `default`/`default_route` are a
    //       window's nobody branch (the step compiler writes `default` at the
    //       node top level, legacy graphs use `default_route`).
    if (const auto otherwise = node.find("else");
        otherwise != node.end()) {
        add(&*otherwise);
    }
    for (const char* key : {"default", "default_route"}) {
        const auto found = node.find(key);
        if (found != node.end()) add(&*found);
    }
    if (const auto randomize = node.find("randomize");
        randomize != node.end() && randomize->is_array()) {
        for (const json& branch : *randomize) {
            if (!branch.is_object()) continue;
            const auto next = branch.find("next");
            if (next != branch.end()) add(&*next);
        }
    }
    if (const auto respond = node.find("on_response");
        respond != node.end() && respond->is_object()) {
        for (auto it = respond->begin(); it != respond->end(); ++it) {
            add(&it.value());
        }
    }
    if (const auto window = node.find("window");
        window != node.end() && window->is_object()) {
        for (const char* key : {"default", "default_route"}) {
            const auto found = window->find(key);
            if (found != window->end()) add(&*found);
        }
        const auto responses = window->find("on_response");
        if (responses != window->end() && responses->is_object()) {
            for (auto it = responses->begin(); it != responses->end(); ++it) {
                add(&it.value());
            }
        }
    }
    return targets;
}

/**
 * @brief True when a chain-less graph has a flow whose only route is ambiguous.
 *
 * Without `step_chain`, a flow node with exactly one route may be a real
 * single-branch flow or an empty branch whose route is the continuation. A
 * by-verb selector cannot tell whether the route target is a nested branch step
 * or the next top-level step, so it must refuse rather than hide or patch one.
 * Two routes to one target are not this shape: every branch is empty and the
 * target is a shared fall-through continuation.
 */
bool HasAmbiguousSingleRouteFlow(const json& nodes) {
    if (!nodes.is_array()) return false;
    for (const json& node : nodes) {
        if (!node.is_object()) continue;
        if (IsGuardId(StringField(node, "id"))) continue;
        if (FlowBranchTargets(node).size() == 1) return true;
    }
    return false;
}

/**
 * @brief Node ids a flow step owns as branch entries: the conservative set.
 *
 * Every direct branch target is treated as nested. Used where the compiler must
 * be conservative about a step's continuation: an empty branch's fall-through
 * is indistinguishable from a real branch entry without the chain, so it stays
 * nested here and the caller refuses rather than guesses.
 *
 * Used only for a graph with no `step_chain` (legacy or hand-built); a
 * compiled graph answers "top-level" from the chain itself.
 */
std::set<std::string> NestedBranchEntries(const json& nodes) {
    std::set<std::string> nested;
    if (!nodes.is_array()) return nested;
    for (const json& node : nodes) {
        if (!node.is_object()) continue;
        if (IsGuardId(StringField(node, "id"))) continue;
        for (const std::string& target : FlowBranchTargets(node)) {
            nested.insert(target);
        }
    }
    return nested;
}

/**
 * @brief Node ids a flow step owns as branch steps: the by-verb exclusion set.
 *
 * A flow node's branch entries are nested steps *unless* every branch reaches
 * them, in which case the target is the shared fall-through continuation (an
 * empty branch stores `next` as its entry). Each branch's reachable set minus
 * the set every branch shares is therefore the branch's own subtree, so a step
 * nested behind another nested step is excluded too. A lone branch cannot be
 * classified and stays nested, as does a branch entry reached only by one of
 * several branches.
 *
 * Used for chain-less by-verb matching, where selecting a branch step would
 * patch a step the top-level walk may never reach.
 */
std::set<std::string> BranchOwnedSteps(const json& nodes) {
    std::set<std::string> nested;
    if (!nodes.is_array()) return nested;
    const auto insert = [&nested](const std::string& id) {
        if (id.empty()) return;
        nested.insert(id);
        // INFO: a guarded branch entry hides its verb node too.
        if (IsGuardId(id)) {
            nested.insert(id.substr(0, id.size() - kGuardSuffix.size()));
        }
    };
    for (const json& node : nodes) {
        if (!node.is_object()) continue;
        if (IsGuardId(StringField(node, "id"))) continue;
        const std::vector<std::string> routes = FlowBranchTargets(node);
        if (routes.empty()) continue;
        std::vector<std::string> targets;
        for (const std::string& route : routes) {
            if (std::find(targets.begin(), targets.end(), route)
                == targets.end()) {
                targets.push_back(route);
            }
        }
        if (targets.size() == 1) {
            // INFO: two or more branches sharing one target are all empty and
            //       the target is the fall-through continuation.
            if (routes.size() > 1) continue;
            insert(targets.front());
            continue;
        }
        std::vector<std::set<std::string>> reach;
        reach.reserve(targets.size());
        for (const std::string& target : targets) {
            reach.push_back(ReachableFrom(nodes, target));
        }
        std::set<std::string> shared = reach.front();
        for (std::size_t i = 1; i < reach.size(); ++i) {
            std::set<std::string> both;
            std::set_intersection(shared.begin(), shared.end(),
                                  reach[i].begin(), reach[i].end(),
                                  std::inserter(both, both.begin()));
            shared = std::move(both);
        }
        for (std::size_t i = 0; i < targets.size(); ++i) {
            if (shared.count(targets[i]) != 0) continue;
            for (const std::string& owned : reach[i]) {
                if (shared.count(owned) == 0) insert(owned);
            }
        }
    }
    return nested;
}

/**
 * @brief Candidate verb-node indices for a by-verb selector.
 *
 * A compiled graph supplies `step_chain`, the authoritative top-level entries
 * in source order; a guarded entry names the `<id>#guard` node, so resolve it
 * to the verb node. Without a chain, every routable non-guard node is a
 * candidate except nodes a flow step owns as a branch step (see
 * `BranchOwnedSteps`).
 */
std::vector<std::size_t> VerbCandidates(const json& nodes,
                                        const std::vector<std::string>& chain) {
    std::vector<std::size_t> candidates;
    if (!nodes.is_array()) return candidates;
    if (!chain.empty()) {
        const auto consider = [&candidates, &nodes](std::string id) {
            if (IsGuardId(id)) {
                id = id.substr(0, id.size() - kGuardSuffix.size());
            }
            const std::size_t index = IndexOfId(nodes, id);
            if (index == kNpos) return;
            if (std::find(candidates.begin(), candidates.end(), index)
                != candidates.end()) {
                return;
            }
            candidates.push_back(index);
        };
        for (const std::string& entry : chain) consider(entry);
        return candidates;
    }
    const std::set<std::string> nested = BranchOwnedSteps(nodes);
    for (std::size_t index = 0; index < nodes.size(); ++index) {
        const json& node = nodes[index];
        if (!IsRoutable(node)) continue;
        const std::string id = StringField(node, "id");
        if (IsGuardId(id)) continue;
        if (!nested.empty() && nested.count(id) != 0) continue;
        if (NodeVerb(node).empty()) continue;
        candidates.push_back(index);
    }
    return candidates;
}

/**
 * @brief True when a by-verb selector names only a step a flow step owns.
 *
 * Used to tell "no such step" from "that verb only exists in a branch", so the
 * refusal says which one happened.
 */
bool MatchesOnlyNestedStep(const json& nodes,
                           const std::vector<std::string>& chain,
                           const std::string& verb) {
    const std::vector<std::size_t> candidates = VerbCandidates(nodes, chain);
    for (std::size_t index = 0; index < nodes.size(); ++index) {
        if (std::find(candidates.begin(), candidates.end(), index)
            != candidates.end()) {
            continue;
        }
        if (NodeVerb(nodes[index]) == verb) return true;
    }
    return false;
}

/** @brief Locate the node a mutation's `id` or `verb` selector names. */
std::optional<StepMatch> FindStep(const json& nodes,
                                  const std::vector<std::string>& chain,
                                  const modload::MutationDef& mutation,
                                  bool& ambiguous) {
    ambiguous = false;
    if (!nodes.is_array()) return std::nullopt;
    std::vector<std::size_t> matches;
    if (mutation.step_id.has_value()) {
        const std::size_t index = IndexOfId(nodes, *mutation.step_id);
        if (index != kNpos && IsRoutable(nodes[index])
            && !IsGuardId(StringField(nodes[index], "id"))) {
            matches.push_back(index);
        }
    } else if (mutation.step_verb.has_value()) {
        for (std::size_t index : VerbCandidates(nodes, chain)) {
            if (NodeVerb(nodes[index]) == *mutation.step_verb) {
                matches.push_back(index);
            }
        }
    }
    if (matches.empty()) return std::nullopt;
    ambiguous = matches.size() > 1 && mutation.step_verb.has_value();
    StepMatch match;
    match.verb_index = matches.front();
    match.node_id = StringField(nodes[match.verb_index], "id");
    match.verb = NodeVerb(nodes[match.verb_index]);
    match.entry = match.node_id;
    const std::string guard = match.node_id + std::string(kGuardSuffix);
    for (std::size_t index = 0; index < nodes.size(); ++index) {
        if (StringField(nodes[index], "id") == guard) {
            match.guard_index = index;
            match.entry = guard;
            break;
        }
    }
    return match;
}

/** @brief Index of the chain entry, or npos when `entry` is not top-level. */
std::size_t ChainIndex(const std::vector<std::string>& chain,
                       const std::string& entry) {
    const auto found = std::find(chain.begin(), chain.end(), entry);
    if (found == chain.end()) return static_cast<std::size_t>(-1);
    return static_cast<std::size_t>(found - chain.begin());
}

/** @brief The step after `entry`, from the compiled top-level chain. */
std::string ChainContinuation(const std::vector<std::string>& chain,
                              const std::string& entry) {
    const std::size_t index = ChainIndex(chain, entry);
    if (index == static_cast<std::size_t>(-1)) return std::string();
    if (index + 1 >= chain.size()) return std::string();
    return chain[index + 1];
}

/** @brief A step's continuation plus whether it could be determined exactly. */
struct Continuation {
    std::string entry;
    bool exact = true;
};

/** @brief Every route value of `node`, when all of them are strings. */
std::optional<std::vector<std::string>> RouteTargets(const json& node) {
    if (!node.is_object()) return std::nullopt;
    std::vector<std::string> targets;
    bool valid = true;
    json copy = node;
    ForEachRoute(copy, [&targets, &valid](json& value) {
        if (!value.is_string()) {
            valid = false;
            return;
        }
        targets.push_back(value.get<std::string>());
    });
    if (!valid) return std::nullopt;
    return targets;
}

/**
 * @brief The step's continuation when the graph carries no top-level chain.
 *
 * A non-flow node has exactly one fall-through (`next`, or end of graph). A
 * flow node's routes are its *branch entries*, not necessarily the next
 * top-level step: an `if`'s `else`, a window's `default`/`on_response` and a
 * `randomize` branch all point into the step. Those are exact only when every
 * route agrees and the shared target is not a branch entry owned by another
 * flow step (i.e. all branches are empty). Otherwise the continuation cannot
 * be inferred and the caller must refuse the mutation.
 */
Continuation RouteContinuation(const json& nodes, const StepMatch& match,
                               const std::set<std::string>& nested) {
    if (!nodes.is_array() || match.verb_index >= nodes.size()) {
        return Continuation{std::string(), false};
    }
    const json& node = nodes[match.verb_index];
    if (!node.is_object()) return Continuation{std::string(), false};
    if (node.contains("op") || node.contains("set") || node.contains("let")) {
        const auto next = node.find("next");
        if (next == node.end()) return Continuation{std::string(), true};
        if (!next->is_string()) return Continuation{std::string(), false};
        return Continuation{next->get<std::string>(), true};
    }
    const std::optional<std::vector<std::string>> targets = RouteTargets(node);
    if (!targets.has_value() || targets->empty()) {
        return Continuation{std::string(), false};
    }
    const std::string& first = targets->front();
    for (const std::string& target : *targets) {
        if (target != first) return Continuation{first, false};
    }
    if (nested.count(first) != 0) return Continuation{first, false};
    return Continuation{first, true};
}

/** @brief The continuation a step mutation must chain its list to. */
Continuation StepContinuation(const std::vector<std::string>& chain,
                              const json& nodes, const StepMatch& match) {
    if (ChainIndex(chain, match.entry) != kNpos) {
        return Continuation{ChainContinuation(chain, match.entry), true};
    }
    return RouteContinuation(nodes, match, NestedBranchEntries(nodes));
}

/** @brief Every node reachable from `entry` without crossing `stop`. */
std::set<std::string> StepSubtree(const json& nodes, const std::string& entry,
                                  const std::string& stop) {
    std::set<std::string> visited;
    if (entry.empty()) return visited;
    std::vector<std::string> stack{entry};
    while (!stack.empty()) {
        const std::string id = std::move(stack.back());
        stack.pop_back();
        if (id.empty() || id == stop) continue;
        if (!visited.insert(id).second) continue;
        const json* node = nullptr;
        for (const json& candidate : nodes) {
            if (!candidate.is_object()) continue;
            if (StringField(candidate, "id") == id) {
                node = &candidate;
                break;
            }
        }
        if (node == nullptr) continue;
        json copy = *node;
        ForEachRoute(copy, [&stack](json& value) {
            if (!value.is_string()) return;
            const std::string target = value.get<std::string>();
            if (!target.empty()) stack.push_back(target);
        });
    }
    return visited;
}

/** @brief Rewrite every route equal to `from` into `to` (drop when empty). */
void RedirectRoutes(json& nodes, const std::string& from,
                    const std::string& to) {
    if (from.empty()) return;
    for (json& node : nodes) {
        ForEachRoute(node, [&from, &to](json& value) {
            if (!value.is_string()) return;
            if (value.get<std::string>() != from) return;
            value = to;
        });
    }
}

/**
 * @brief Redirect the exits of the subtree `entry` to `to`.
 *
 * An exit is a route equal to the step's old continuation. When the step ended
 * the graph (`old` empty), the fall-through routes of op/set/let nodes, an
 * `if`/guard `else`, randomize branches and a window's nobody `default` become
 * the exit; a window's `on_response` is an authored explicit stop and keeps its
 * empty route.
 */
void RedirectExits(json& nodes, const std::set<std::string>& subtree,
                   const std::string& old_continuation,
                   const std::string& to) {
    /* INFO: a window's `on_response` with an empty route is an authored
     *       "stop here", not a fall-through. Collect those route values so the
     *       empty-route pass below leaves them alone. */
    std::set<const json*> response_routes;
    for (json& node : nodes) {
        if (!node.is_object()) continue;
        if (subtree.count(StringField(node, "id")) == 0) continue;
        auto respond = node.find("on_response");
        if (respond != node.end() && respond->is_object()) {
            for (auto it = respond->begin(); it != respond->end(); ++it) {
                response_routes.insert(&it.value());
            }
        }
        auto window = node.find("window");
        if (window == node.end() || !window->is_object()) continue;
        auto nested = window->find("on_response");
        if (nested == window->end() || !nested->is_object()) continue;
        for (auto it = nested->begin(); it != nested->end(); ++it) {
            response_routes.insert(&it.value());
        }
    }
    for (json& node : nodes) {
        if (!node.is_object()) continue;
        if (subtree.count(StringField(node, "id")) == 0) continue;
        ForEachRoute(node, [&](json& value) {
            if (!value.is_string()) return;
            const std::string target = value.get<std::string>();
            if (!old_continuation.empty() && target == old_continuation) {
                value = to;
                return;
            }
            if (old_continuation.empty() && target.empty()
                && response_routes.count(&value) == 0) {
                value = to;
            }
        });
        if (!old_continuation.empty()) continue;
        const std::string verb = NodeVerb(node);
        if (verb == "open_window") continue;  // `on_response` is an explicit stop.
        if ((node.contains("op") || node.contains("set")
             || node.contains("let"))
            && !node.contains("next")) {
            node["next"] = to;
        }
    }
}

/** @brief Move the node named `id` to the front of `nodes`. */
void MoveToFront(json& nodes, const std::string& id) {
    if (!nodes.is_array() || id.empty()) return;
    for (std::size_t index = 0; index < nodes.size(); ++index) {
        if (StringField(nodes[index], "id") != id) continue;
        if (index == 0) return;
        json moved = nodes[index];
        nodes.erase(nodes.begin() + static_cast<std::ptrdiff_t>(index));
        nodes.insert(nodes.begin(), std::move(moved));
        return;
    }
}

/** @brief Drop every node unreachable from the first routable node. */
void PruneUnreachable(json& nodes) {
    const std::string entry = EntryId(nodes);
    if (entry.empty()) {
        if (nodes.is_array() && !nodes.empty()) nodes = json::array();
        return;
    }
    std::set<std::string> keep = StepSubtree(nodes, entry, std::string());
    json kept = json::array();
    for (const json& node : nodes) {
        if (!node.is_object()) continue;
        const std::string id = StringField(node, "id");
        if (keep.count(id) != 0) kept.push_back(node);
    }
    nodes = std::move(kept);
}

/** @brief Erase the nodes at `indices` from `nodes`. */
void EraseNodes(json& nodes, std::vector<std::size_t> indices) {
    std::sort(indices.begin(), indices.end(), std::greater<>());
    for (std::size_t index : indices) {
        if (index < nodes.size()) {
            nodes.erase(nodes.begin() + static_cast<std::ptrdiff_t>(index));
        }
    }
}

/** @brief Insert the nodes of `prepared` at `index`, returning the new index. */
std::size_t InsertNodes(json& nodes, std::size_t index, const json& inserted) {
    if (!inserted.is_array() || inserted.empty()) return index;
    if (index > nodes.size()) index = nodes.size();
    for (const json& node : inserted) {
        nodes.insert(nodes.begin() + static_cast<std::ptrdiff_t>(index), node);
        ++index;
    }
    return index;
}

/** @brief True when the mutation sets the top-level `after` ordering field. */
bool HasAfterOrdering(const modload::MutationDef& mutation) {
    const auto after = mutation.raw.find("after");
    if (after == mutation.raw.end()) return false;
    if (after->is_string()) return !after->get<std::string>().empty();
    if (after->is_array()) return !after->empty();
    if (after->is_boolean()) return after->get<bool>();
    return false;
}

/** @brief `$rule` bound to one rule's id and tags, for target expressions. */
class RuleTargetContext : public match::expr::EvalContext {
public:
    RuleTargetContext(uint64_t id, const std::vector<std::string>& tags)
        : id_(id), tags_(tags) {}

    std::vector<match::expr::EntityRef> ResolveSelector(
        std::string_view) const override {
        return {};
    }
    std::optional<match::expr::Value> ReadProperty(
        match::expr::EntityRef, std::string_view) const override {
        return std::nullopt;
    }
    bool WriteProperty(match::expr::EntityRef, std::string_view,
                       const match::expr::Value&) override {
        return false;
    }
    std::optional<match::expr::Value> GetVariable(
        std::string_view name) const override {
        if (name != "rule") return std::nullopt;
        return match::expr::Value(
            match::expr::EntityRef{match::expr::Type::kRule, id_});
    }
    bool HasTag(match::expr::EntityRef entity,
                std::string_view tag) const override {
        if (entity.kind != match::expr::Type::kRule) return false;
        return std::find(tags_.begin(), tags_.end(), tag) != tags_.end();
    }
    int64_t Random(int64_t low, int64_t) override { return low; }
    int64_t StatusMagnitude(match::expr::EntityRef,
                            std::string_view) const override {
        return 0;
    }

private:
    uint64_t id_;
    const std::vector<std::string>& tags_;
};

/** @brief Evaluate a v1 mutation's `target` against one rule. */
std::optional<bool> TargetMatches(const modload::MutationDef& mutation,
                                  const MutationCompileOptions& options) {
    if (options.rule_id.empty()) {
        Logger::Warn("[MutationCompiler] mutation '", mutation.mutation_id,
                     "' is a v1 step mutation but no rule is being compiled; "
                     "inert");
        return std::nullopt;
    }
    const match::expr::ParseResult parsed =
        match::expr::ParseExpression(mutation.target);
    if (parsed.error.has_value()) {
        Logger::Warn("[MutationCompiler] mutation '", mutation.mutation_id,
                     "' target is not an expression: ",
                     match::expr::FormatParseError(*parsed.error), "; inert");
        return std::nullopt;
    }
    RuleTargetContext context(0, options.rule_tags);
    const match::expr::EvalResult evaluated =
        match::expr::Evaluate(*parsed.root, context);
    if (const auto* error = std::get_if<match::expr::EvalError>(&evaluated)) {
        Logger::Warn("[MutationCompiler] mutation '", mutation.mutation_id,
                     "' target failed: ", error->code, ": ", error->message,
                     "; inert");
        return std::nullopt;
    }
    const bool* matched = std::get_if<bool>(&std::get<match::expr::Value>(evaluated));
    if (matched == nullptr) {
        Logger::Warn("[MutationCompiler] mutation '", mutation.mutation_id,
                     "' target is not a boolean; inert");
        return std::nullopt;
    }
    return *matched;
}

/**
 * @brief Wrap an authored expression source so both `$replaced` paths know it.
 *
 * `set`, `let.value` and an `if` condition are stored on the compiled node as
 * their authored source, not as an argument object, so a plain string is
 * ambiguous. The marker tells the exact branch to unwrap to the source and the
 * inline branch to splice it unquoted.
 */
constexpr const char* kSourceMarker = "$source";

json SourceValue(const json& value) {
    if (!value.is_string()) return value;  // e.g. a named-group condition.
    return json{{kSourceMarker, value}};
}

/** @brief Normalise a compiled argument into an exact `$replaced` value. */
json ReplacedValue(const json& value) {
    if (value.is_object() && value.size() == 1
        && value.contains("$expression") && value["$expression"].is_string()) {
        return value["$expression"].get<std::string>();
    }
    if (value.is_object() && value.size() == 1
        && value.contains(kSourceMarker) && value[kSourceMarker].is_string()) {
        return value[kSourceMarker].get<std::string>();
    }
    return value;
}

/**
 * @brief The `$replaced` map for a compiled step node.
 *
 * Op steps map runtime argument names back to authored names through the step
 * catalogue. Flow and string-bodied steps keep their arguments outside `args`,
 * so each kind reads its own fields: window options and branch presence, the
 * `set` assignment source, the `let` name/value, the `if` condition and the
 * `randomize` branch descriptors.
 *
 * Values stay in their compiled shape so both substitution paths agree: an
 * expression argument is `{"$expression": source}`, an authored source is
 * marked `$source`, and only a literal stays itself. An exact
 * `$replaced.<key>` unwraps to the old value/source; an inline mention splices
 * the source unquoted and quotes only a literal. Objects/arrays stay as
 * values: an exact `$replaced.<key>` can carry them, an inline mention is
 * rejected by `SubstituteInline`.
 */
json ReplacedArguments(const json& node) {
    json replaced = json::object();
    if (!node.is_object()) return replaced;
    if (const auto args = node.find("args");
        args != node.end() && args->is_object()) {
        const modload::StepSignature* signature =
            modload::FindStepByRuntimeOp(StringField(node, "op"));
        if (signature == nullptr) {
            for (auto it = args->begin(); it != args->end(); ++it) {
                replaced[it.key()] = it.value();
            }
        } else {
            for (const modload::StepArgument& spec : signature->args) {
                const auto found = args->find(spec.runtime_name);
                if (found != args->end()) {
                    replaced[spec.name] = *found;
                }
            }
        }
        return replaced;
    }
    if (const auto window = node.find("window");
        window != node.end() && window->is_object()) {
        for (const char* key : {"responders", "respond_with", "accepts",
                                "duration_ms", "hold_turn", "deflect",
                                "reopen"}) {
            const auto found = window->find(key);
            if (found != window->end()) {
                replaced[key] = *found;
            }
        }
        bool nobody = !StringField(node, "default").empty();
        if (!nobody) nobody = !StringField(*window, "default").empty();
        bool someone = false;
        if (const auto respond = node.find("on_response");
            respond != node.end() && respond->is_object()) {
            someone = !StringField(*respond, "response").empty();
        }
        replaced["if_nobody_responds"] = nobody;
        replaced["if_someone_responds"] = someone;
        return replaced;
    }
    if (const auto set = node.find("set"); set != node.end()) {
        replaced["set"] = SourceValue(*set);
        return replaced;
    }
    if (const auto let = node.find("let");
        let != node.end() && let->is_object()) {
        const auto name = let->find("name");
        if (name != let->end()) replaced["name"] = *name;
        const auto value = let->find("value");
        if (value != let->end()) replaced["value"] = SourceValue(*value);
        return replaced;
    }
    if (const auto cases = node.find("cases");
        cases != node.end() && cases->is_array()) {
        const auto when = node.find("when_source");
        if (when != node.end()) replaced["when"] = SourceValue(*when);
        replaced["cases"] = *cases;
        replaced["else"] = StringField(node, "else");
        return replaced;
    }
    if (const auto randomize = node.find("randomize");
        randomize != node.end() && randomize->is_array()) {
        replaced["branches"] = *randomize;
        replaced["branch_count"] = randomize->size();
        return replaced;
    }
    return replaced;
}

/** @brief Render a scalar `$replaced` value as expression source. */
std::optional<std::string> RenderReplacedValue(const json& value) {
    if (value.is_boolean()) return value.get<bool>() ? "true" : "false";
    if (value.is_number_integer()) {
        return std::to_string(value.get<int64_t>());
    }
    if (value.is_number()) return value.dump();
    if (value.is_string()) {
        std::string quoted = "'";
        for (char character : value.get<std::string>()) {
            if (character == '\\' || character == '\'') quoted += '\\';
            quoted += character;
        }
        quoted += '\'';
        return quoted;
    }
    if (value.is_object() && value.size() == 1) {
        // INFO: an expression argument and an authored source both splice as
        //       source; quoting either would turn it into a string literal.
        for (const char* key : {"$expression", kSourceMarker}) {
            if (value.contains(key) && value[key].is_string()) {
                return "(" + value[key].get<std::string>() + ")";
            }
        }
    }
    return std::nullopt;  // object/array cannot be inlined.
}

/** @brief True when `text` starts with `prefix`. */
bool StartsWith(std::string_view text, std::string_view prefix) {
    return text.size() >= prefix.size() && text.substr(0, prefix.size()) == prefix;
}

/**
 * @brief Replace every `$replaced.<arg>` mention in an expression string.
 *
 * `failure` names a referenced argument whose value is an object or array and
 * therefore cannot be rendered into an expression. An unknown name is left in
 * place so the step compiler reports it.
 */
std::string SubstituteInline(const std::string& text, const json& args,
                             std::string& failure) {
    constexpr std::string_view kPrefix = "$replaced.";
    std::string out;
    std::size_t cursor = 0;
    while (cursor < text.size()) {
        const std::size_t found = text.find(kPrefix, cursor);
        if (found == std::string::npos) {
            out.append(text, cursor, std::string::npos);
            break;
        }
        out.append(text, cursor, found - cursor);
        std::size_t end = found + kPrefix.size();
        while (end < text.size()) {
            const unsigned char character =
                static_cast<unsigned char>(text[end]);
            if (!(std::isalnum(character) || character == '_')) break;
            ++end;
        }
        const std::string name = text.substr(found + kPrefix.size(),
                                             end - found - kPrefix.size());
        std::optional<std::string> rendered;
        if (args.is_object() && args.contains(name)) {
            rendered = RenderReplacedValue(args[name]);
            if (!rendered.has_value()) {
                failure = name;
                return text;
            }
        }
        if (!rendered.has_value() || rendered->empty()) {
            out.append(text, found, end - found);
        } else {
            out += *rendered;
        }
        cursor = end;
    }
    return out;
}

/**
 * @brief Substitute the replaced step's arguments into a step list.
 *
 * `$replaced` holds the arguments of the replaced step as values (spec 5.11).
 * A value that is exactly `"$replaced.<name>"` becomes the old argument JSON;
 * a mention inside a larger expression becomes the old value's expression
 * source. An unknown name is left in place so the step compiler reports it.
 *
 * @return The substituted list, or `nullopt` when a referenced value is an
 *         object/array that cannot be rendered inline. `failure` names it.
 */
std::optional<json> SubstituteReplaced(json value, const json& args,
                                       std::string& failure) {
    if (value.is_string()) {
        const std::string text = value.get<std::string>();
        constexpr std::string_view kPrefix = "$replaced.";
        if (StartsWith(text, kPrefix)) {
            const std::string name = text.substr(kPrefix.size());
            if (args.is_object() && args.contains(name)) {
                return ReplacedValue(args[name]);
            }
        }
        std::string inline_failure;
        const std::string replaced =
            SubstituteInline(text, args, inline_failure);
        if (!inline_failure.empty()) {
            failure = inline_failure;
            return std::nullopt;
        }
        if (replaced == text) return value;
        return json(replaced);
    }
    if (value.is_array()) {
        for (json& item : value) {
            std::optional<json> substituted =
                SubstituteReplaced(std::move(item), args, failure);
            if (!substituted.has_value()) return std::nullopt;
            item = std::move(*substituted);
        }
        return value;
    }
    if (value.is_object()) {
        for (auto it = value.begin(); it != value.end(); ++it) {
            std::optional<json> substituted =
                SubstituteReplaced(std::move(it.value()), args, failure);
            if (!substituted.has_value()) return std::nullopt;
            it.value() = std::move(*substituted);
        }
        return value;
    }
    return value;
}

/** @brief Compile one v1 action's step list, warning on any diagnostic. */
std::optional<modload::BehaviorGraph> CompileStepList(
    const json& steps, const modload::MutationDef& mutation,
    const std::string& key, const MutationCompileOptions& options) {
    if (!steps.is_array() || steps.empty()) return std::nullopt;
    const std::string file =
        mutation.path.empty() ? options.file : mutation.path;
    const std::string pointer = "/mutation/" + mutation.action + "/" + key;
    const match::expr::Schema schema =
        options.step_schema.value_or(match::expr::Schema{});
    const match::modload::StepCompileResult compiled = modload::CompileSteps(
        steps, schema, file, pointer, match::expr::GuardState{},
        kExternalNext);
    for (const match::expr::Diagnostic& diagnostic : compiled.diagnostics) {
        Logger::Warn("[MutationCompiler] mutation '", mutation.mutation_id,
                     "' step list is invalid at ", file, "#",
                     diagnostic.pointer, ": ", diagnostic.message, "; inert");
    }
    if (!compiled.diagnostics.empty()) return std::nullopt;
    return compiled.graph;
}

/**
 * @brief Point an injected list's external edge at its real continuation.
 *
 * The list was compiled against `kExternalNext` so prefixing/renaming could
 * not treat it as an internal edge; this is the only place it becomes a node
 * id. An empty `next` means the list ends the graph.
 */
void ResolveExternalNext(Prepared& injected, const std::string& next) {
    for (json& node : injected.nodes) {
        ForEachRoute(node, [&next](json& value) {
            if (value.is_string()
                && value.get<std::string>() == kExternalNext) {
                value = next;
            }
        });
    }
}

/** @brief Rename one already-prepared node id, its guard and its payloads. */
void RenamePrepared(Prepared& prepared, const std::string& from,
                    const std::string& to) {
    if (from.empty() || to.empty() || from == to) return;
    std::map<std::string, std::string> rename{{from, to}};
    const std::string from_guard = from + std::string(kGuardSuffix);
    const std::string to_guard = to + std::string(kGuardSuffix);
    rename[from_guard] = to_guard;
    for (json& node : prepared.nodes) {
        if (!node.is_object()) continue;
        const std::string id = StringField(node, "id");
        if (id == from) {
            node["id"] = to;
        } else if (id == from_guard) {
            node["id"] = to_guard;
        }
        RewriteRoutes(node, rename);
    }
    ParsedTables tables;
    const auto remap = [&rename](const auto& source, auto& target) {
        for (const auto& [key, value] : source) {
            const std::optional<std::string> renamed =
                RenameKey(key, rename);
            target.insert_or_assign(
                renamed.has_value() ? *renamed : key, value);
        }
    };
    remap(prepared.tables.expressions, tables.expressions);
    remap(prepared.tables.conditions, tables.conditions);
    remap(prepared.tables.assignments, tables.assignments);
    prepared.tables = std::move(tables);
    for (std::string& entry : prepared.chain) {
        const auto found = rename.find(entry);
        if (found != rename.end()) entry = found->second;
    }
    /* INFO: a guarded first replacement starts at `<id>#guard`, not `<id>`, so
     *       the entry has to follow the same rename the nodes did; otherwise
     *       the splice redirects into the erased guard id. */
    const auto entry = rename.find(prepared.entry);
    if (entry != rename.end()) prepared.entry = entry->second;
}

/** @brief Splice one prepared step list before `entry`. */
void InsertBefore(json& nodes, std::vector<std::string>& chain,
                  const std::string& entry, Prepared& injected) {
    std::size_t index = nodes.size();
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        if (StringField(nodes[i], "id") == entry) {
            index = i;
            break;
        }
    }
    RedirectRoutes(nodes, entry, injected.entry);
    InsertNodes(nodes, index, injected.nodes);
    const std::size_t chain_index = ChainIndex(chain, entry);
    if (chain_index == static_cast<std::size_t>(-1)) return;
    chain.insert(chain.begin() + static_cast<std::ptrdiff_t>(chain_index),
                 injected.chain.begin(), injected.chain.end());
}

/** @brief Splice one prepared step list after the step at `entry`. */
void InsertAfter(json& nodes, std::vector<std::string>& chain,
                 const std::string& entry, const std::string& continuation,
                 Prepared& injected) {
    const std::set<std::string> subtree =
        StepSubtree(nodes, entry, continuation);
    RedirectExits(nodes, subtree, continuation, injected.entry);
    std::size_t index = nodes.size();
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        if (subtree.count(StringField(nodes[i], "id")) != 0) {
            index = i + 1;
        }
    }
    InsertNodes(nodes, index, injected.nodes);
    const std::size_t chain_index = ChainIndex(chain, entry);
    if (chain_index == static_cast<std::size_t>(-1)) return;
    chain.insert(chain.begin() + static_cast<std::ptrdiff_t>(chain_index) + 1,
                 injected.chain.begin(), injected.chain.end());
}

/** @brief Remove a step (and its guard) and route its entry to `next`. */
void RemoveStep(json& nodes, std::vector<std::string>& chain,
                const StepMatch& match, const std::string& continuation) {
    const bool was_entry = EntryId(nodes) == match.entry;
    std::vector<std::size_t> indices{match.verb_index};
    if (match.guard_index != static_cast<std::size_t>(-1)) {
        indices.push_back(match.guard_index);
    }
    std::sort(indices.begin(), indices.end());
    indices.erase(std::unique(indices.begin(), indices.end()), indices.end());
    EraseNodes(nodes, indices);
    RedirectRoutes(nodes, match.entry, continuation);
    if (was_entry) {
        if (continuation.empty()) {
            nodes = json::array();
            chain.clear();
            return;
        }
        MoveToFront(nodes, continuation);
    }
    const std::size_t chain_index = ChainIndex(chain, match.entry);
    if (chain_index != static_cast<std::size_t>(-1)) {
        chain.erase(chain.begin() + static_cast<std::ptrdiff_t>(chain_index));
    }
    PruneUnreachable(nodes);
}

/** @brief Replace a step (and its guard) with a prepared step list. */
void ReplaceStep(json& nodes, std::vector<std::string>& chain,
                 const StepMatch& match, const std::string& continuation,
                 Prepared& injected) {
    const bool was_entry = EntryId(nodes) == match.entry;
    const std::set<std::string> subtree =
        StepSubtree(nodes, match.entry, continuation);
    std::vector<std::size_t> indices;
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const std::string id = StringField(nodes[i], "id");
        if (subtree.count(id) != 0 || id == match.entry) indices.push_back(i);
    }
    std::size_t index = nodes.size();
    for (std::size_t candidate : indices) index = std::min(index, candidate);
    EraseNodes(nodes, indices);
    if (index > nodes.size()) index = nodes.size();
    RedirectRoutes(nodes, match.entry, injected.entry);
    InsertNodes(nodes, index, injected.nodes);
    if (was_entry) MoveToFront(nodes, injected.entry);
    const std::size_t chain_index = ChainIndex(chain, match.entry);
    if (chain_index != static_cast<std::size_t>(-1)) {
        chain.erase(chain.begin() + static_cast<std::ptrdiff_t>(chain_index));
        chain.insert(chain.begin() + static_cast<std::ptrdiff_t>(chain_index),
                     injected.chain.begin(), injected.chain.end());
    }
    PruneUnreachable(nodes);
}

/** @brief Warn (`mutation.conflict`) on two v1 mutations editing one step. */
void WarnConflicts(const std::vector<const modload::MutationDef*>& selected,
                   const json& nodes, const MutationCompileOptions& options) {
    struct Edit {
        const modload::MutationDef* mutation = nullptr;
        std::string id;
        std::string verb;
    };
    std::vector<Edit> edits;
    for (const modload::MutationDef* mutation : selected) {
        if (mutation == nullptr) continue;
        Edit edit;
        edit.mutation = mutation;
        if (mutation->step_id.has_value()) {
            edit.id = *mutation->step_id;
            for (const json& node : nodes) {
                if (!node.is_object()) continue;
                if (StringField(node, "id") != edit.id) continue;
                edit.verb = NodeVerb(node);
                break;
            }
        } else if (mutation->step_verb.has_value()) {
            edit.verb = *mutation->step_verb;
        }
        edits.push_back(std::move(edit));
    }
    const auto same_step = [](const Edit& left, const Edit& right) {
        if (!left.id.empty() && !right.id.empty()) {
            // INFO: an id names one step even when the other edit is by verb.
            if (left.id != right.id) return false;
            return left.verb.empty() || right.verb.empty()
                || left.verb == right.verb;
        }
        if (!left.id.empty() || !right.id.empty()) {
            const Edit& by_id = left.id.empty() ? right : left;
            const Edit& by_verb = left.id.empty() ? left : right;
            return by_id.verb == by_verb.verb;
        }
        return left.verb == right.verb;
    };
    for (std::size_t i = 0; i < edits.size(); ++i) {
        for (std::size_t j = i + 1; j < edits.size(); ++j) {
            if (!same_step(edits[i], edits[j])) continue;
            if (HasAfterOrdering(*edits[i].mutation)
                || HasAfterOrdering(*edits[j].mutation)) {
                continue;
            }
            if (options.reported_conflicts != nullptr) {
                // INFO: the assembler compiles once per rule hook, so a pair
                //       is reported through the caller's shared sink.
                const std::string pair = edits[i].mutation->mutation_id + '\x1f'
                                         + edits[j].mutation->mutation_id;
                if (!options.reported_conflicts->insert(pair).second) continue;
            }
            Logger::Warn("[MutationCompiler] mutation.conflict: mutations '",
                         edits[i].mutation->mutation_id, "' and '",
                         edits[j].mutation->mutation_id, "' edit step '",
                         edits[j].id.empty() ? "verb:" + edits[j].verb
                                             : "id:" + edits[j].id,
                         "' of the same target");
        }
    }
}

/** @brief Apply one v1 step mutation to `nodes`. */
void ApplyStepMutation(json& nodes, ParsedTables& tables,
                       std::vector<std::string>& chain,
                       const modload::MutationDef& mutation,
                       std::size_t index,
                       const MutationCompileOptions& options) {
    bool ambiguous = false;
    const std::optional<StepMatch> found =
        FindStep(nodes, chain, mutation, ambiguous);
    const bool nested_only =
        mutation.step_verb.has_value()
        && MatchesOnlyNestedStep(nodes, chain, *mutation.step_verb);
    /* INFO: a chain-less flow with one route may be an empty branch whose
     *       route is the continuation, so the step the verb names may be
     *       top-level after all. The ambiguity taints the selector even when a
     *       later top-level step carries the same verb: patching that one would
     *       silently skip the hidden step. Refuse with a reason rather than
     *       guess which step the verb names. */
    if (nested_only && chain.empty() && HasAmbiguousSingleRouteFlow(nodes)) {
        Logger::Warn(
            "[MutationCompiler] mutation '", mutation.mutation_id, "' verb '",
            *mutation.step_verb,
            "' may name a step hidden by a single-route flow: without a "
            "compiled step chain an empty branch's fall-through is "
            "indistinguishable from a top-level step; inert");
        return;
    }
    if (!found.has_value()) {
        Logger::Warn("[MutationCompiler] mutation '", mutation.mutation_id,
                     "' selector '",
                     mutation.step_id.has_value()
                         ? "id:" + *mutation.step_id
                         : "verb:" + mutation.step_verb.value_or(std::string()),
                     "' matches ",
                     nested_only ? std::string("only a nested branch step")
                                 : std::string("no step"),
                     "; inert");
        return;
    }
    if (ambiguous) {
        Logger::Warn("[MutationCompiler] mutation '", mutation.mutation_id,
                     "' verb '", mutation.step_verb.value_or(std::string()),
                     "' matches more than one step; patching the first");
    }
    const StepMatch match = *found;
    const Continuation continuation = StepContinuation(chain, nodes, match);

    /* INFO: an action that splices a list after the step needs an exact
     *       continuation. Without a compiled step chain a flow step's own
     *       route is a branch entry, so the list would run on one branch only;
     *       refuse before mutating anything. `remove_step` needs the same
     *       answer: redirecting a flow head to one branch would keep that
     *       branch and drop the other. `insert_before` only needs the step's
     *       entry, which is always known. */
    const bool has_after = mutation.after.is_array() && !mutation.after.empty();
    const bool needs_continuation = mutation.action == "remove_step"
                                    || mutation.action == "replace_step"
                                    || mutation.action == "insert_after"
                                    || (mutation.action == "wrap" && has_after);
    if (needs_continuation && !continuation.exact) {
        Logger::Warn("[MutationCompiler] mutation '", mutation.mutation_id,
                     "' cannot determine the step's continuation without a "
                     "compiled step chain; ", mutation.action, " is inert");
        return;
    }

    if (mutation.action == "remove_step") {
        RemoveStep(nodes, chain, match, continuation.entry);
        return;
    }

    const std::string prefix = "m" + std::to_string(index) + "_";
    std::set<std::string> used = CollectIds(nodes);
    const auto prepare = [&](const modload::BehaviorGraph& graph) {
        return Prepare(graph, prefix, used);
    };

    if (mutation.action == "replace_step") {
        if (!mutation.steps.is_array() || mutation.steps.empty()) {
            Logger::Warn("[MutationCompiler] mutation '", mutation.mutation_id,
                         "' replacement step list is empty; inert");
            return;
        }
        /* INFO: `$replaced` names the authored arguments, but a compiled node
         *       keys them by runtime name (`count` is `n`). `ReplacedArguments`
         *       maps back through the step catalogue and reads the flow/string
         *       body for non-op steps. */
        const json replaced = match.verb_index < nodes.size()
                                  ? ReplacedArguments(nodes[match.verb_index])
                                  : json::object();
        std::string failure;
        const std::optional<json> steps =
            SubstituteReplaced(mutation.steps, replaced, failure);
        if (!steps.has_value()) {
            Logger::Warn("[MutationCompiler] mutation '", mutation.mutation_id,
                         "' $replaced.", failure,
                         " is an object or array and cannot be inlined into an "
                         "expression; inert");
            return;
        }
        const std::optional<modload::BehaviorGraph> compiled = CompileStepList(
            *steps, mutation, "with", options);
        if (!compiled.has_value()) return;
        Prepared injected = prepare(*compiled);
        if (injected.nodes.empty()) {
            Logger::Warn("[MutationCompiler] mutation '", mutation.mutation_id,
                         "' replacement has no usable nodes; inert");
            return;
        }
        /* INFO: the first replacement step is the replaced step, so it keeps
         *       the public id; a later mutation ordered by id still matches. */
        const std::string first_entry =
            injected.chain.empty() ? injected.entry : injected.chain.front();
        const std::string first_public =
            IsGuardId(first_entry)
                ? first_entry.substr(0, first_entry.size() - kGuardSuffix.size())
                : first_entry;
        RenamePrepared(injected, first_public, match.node_id);
        ResolveExternalNext(injected, continuation.entry);
        ReplaceStep(nodes, chain, match, continuation.entry, injected);
        MergeInto(injected.tables, tables);
        return;
    }

    if (mutation.action == "insert_before" || mutation.action == "insert_after") {
        if (!mutation.steps.is_array() || mutation.steps.empty()) {
            Logger::Warn("[MutationCompiler] mutation '", mutation.mutation_id,
                         "' inserted step list is empty; inert");
            return;
        }
        const std::optional<modload::BehaviorGraph> compiled =
            CompileStepList(mutation.steps, mutation, "steps", options);
        if (!compiled.has_value()) return;
        Prepared injected = prepare(*compiled);
        if (injected.nodes.empty()) {
            Logger::Warn("[MutationCompiler] mutation '", mutation.mutation_id,
                         "' inserted steps have no usable nodes; inert");
            return;
        }
        if (mutation.action == "insert_before") {
            ResolveExternalNext(injected, match.entry);
            InsertBefore(nodes, chain, match.entry, injected);
        } else {
            ResolveExternalNext(injected, continuation.entry);
            InsertAfter(nodes, chain, match.entry, continuation.entry,
                        injected);
        }
        MergeInto(injected.tables, tables);
        return;
    }

    if (mutation.action == "wrap") {
        /* INFO: `wrap` runs its before list, the target step, then its after
         *       list. Both lists are compiled and prepared first, so a failure
         *       in one applies neither: no half-mutated graph. */
        const bool has_before =
            mutation.before.is_array() && !mutation.before.empty();
        if (!has_before && !has_after) {
            Logger::Warn("[MutationCompiler] wrap '", mutation.mutation_id,
                         "' has neither 'before' nor 'after'; inert");
            return;
        }
        std::optional<modload::BehaviorGraph> before_graph;
        std::optional<modload::BehaviorGraph> after_graph;
        if (has_before) {
            before_graph =
                CompileStepList(mutation.before, mutation, "before", options);
            if (!before_graph.has_value()) {
                Logger::Warn("[MutationCompiler] wrap '",
                             mutation.mutation_id,
                             "' has an invalid 'before' list; inert");
                return;
            }
        }
        if (has_after) {
            after_graph =
                CompileStepList(mutation.after, mutation, "after", options);
            if (!after_graph.has_value()) {
                Logger::Warn("[MutationCompiler] wrap '",
                             mutation.mutation_id,
                             "' has an invalid 'after' list; inert");
                return;
            }
        }
        Prepared before_injected;
        Prepared after_injected;
        if (has_before) {
            before_injected = prepare(*before_graph);
            if (before_injected.nodes.empty()) {
                Logger::Warn("[MutationCompiler] wrap '",
                             mutation.mutation_id,
                             "' 'before' steps have no usable nodes; inert");
                return;
            }
        }
        if (has_after) {
            after_injected = prepare(*after_graph);
            if (after_injected.nodes.empty()) {
                Logger::Warn("[MutationCompiler] wrap '",
                             mutation.mutation_id,
                             "' 'after' steps have no usable nodes; inert");
                return;
            }
        }
        if (has_after) {
            ResolveExternalNext(after_injected, continuation.entry);
            InsertAfter(nodes, chain, match.entry, continuation.entry,
                        after_injected);
            MergeInto(after_injected.tables, tables);
        }
        if (has_before) {
            ResolveExternalNext(before_injected, match.entry);
            InsertBefore(nodes, chain, match.entry, before_injected);
            MergeInto(before_injected.tables, tables);
        }
        return;
    }

    Logger::Warn("[MutationCompiler] mutation '", mutation.mutation_id,
                 "' has unknown v1 action '", mutation.action, "'; inert");
}

}  // namespace

modload::BehaviorGraph CompileMutations(
    const modload::BehaviorGraph& original,
    const std::vector<const modload::MutationDef*>& mutations,
    const MutationCompileOptions& options) {
    json current = NodesOf(original);
    if (!current.is_array()) current = json::array();
    ParsedTables tables;
    tables.expressions = original.expressions;
    tables.conditions = original.conditions;
    tables.assignments = original.assignments;
    std::vector<std::string> chain = original.step_chain;

    // INFO: alterations fold so execution order equals mod order in BOTH
    //       directions. `replace` and before-wraps fold in
    //       REVERSE so the earliest mod is outermost ([A,B] -> A_pre, B_pre,
    //       core); after-wraps fold FORWARD so the earliest mod runs first
    //       after the core ([A,B] -> core, A_post, B_post). `veto` is deferred
    //       to a final pass so it always guards the effective graph.
    for (std::size_t k = mutations.size(); k-- > 0;) {
        const modload::MutationDef* mutation = mutations[k];
        if (mutation == nullptr) {
            Logger::Warn("[MutationCompiler] null mutation at index ", k);
            continue;
        }
        if (mutation->canonical) continue;
        if (mutation->mode == "veto") continue;
        if (mutation->mode == "wrap"
            && mutation->position.value_or("before") == "after") {
            continue;  // INFO: handled by the forward after-wrap pass below.
        }
        if (options.restriction_targets.count(mutation->target) != 0) {
            Logger::Warn("[MutationCompiler] mutation '", mutation->mutation_id,
                         "' targets restriction entry '", mutation->target,
                         "'; inert");
            continue;
        }

        const std::string& mode = mutation->mode;
        if (mode == "replace") {
            json replacement = NodesOf(mutation->replacement);
            if (!replacement.is_array() || replacement.empty()) {
                Logger::Warn("[MutationCompiler] replace '",
                             mutation->mutation_id,
                             "' has no replacement nodes; inert");
                continue;
            }
            // INFO: a replace swaps the whole node set, so its parsed tables
            //       replace the accumulated ones rather than merging.
            current = std::move(replacement);
            tables.expressions = mutation->replacement.expressions;
            tables.conditions = mutation->replacement.conditions;
            tables.assignments = mutation->replacement.assignments;
            // INFO: a whole-graph swap invalidates the compiled step chain;
            //       a later v1 step mutation falls back to route inference.
            chain.clear();
        } else if (mode == "wrap") {
            current = ApplyWrap(current, tables, *mutation, k);
        } else if (mode == "filter") {
            Logger::Warn("[MutationCompiler] mutation '", mutation->mutation_id,
                         "' mode 'filter' is deferred; inert");
        } else {
            Logger::Warn("[MutationCompiler] mutation '", mutation->mutation_id,
                         "' has unknown mode '", mode, "'; inert");
        }
    }

    // INFO: after-wraps fold forward over the before/replace result so their
    //       injected graphs run in mod order after the core.
    for (std::size_t k = 0; k < mutations.size(); ++k) {
        const modload::MutationDef* mutation = mutations[k];
        if (mutation == nullptr || mutation->canonical
            || mutation->mode != "wrap") {
            continue;
        }
        if (mutation->position.value_or("before") != "after") continue;
        if (options.restriction_targets.count(mutation->target) != 0) {
            Logger::Warn("[MutationCompiler] mutation '", mutation->mutation_id,
                         "' targets restriction entry '", mutation->target,
                         "'; inert");
            continue;
        }
        current = ApplyWrap(current, tables, *mutation, k);
    }

    // INFO: vetoes are conditions, not alterations; they guard the
    //       effective graph whichever side of a replace/wrap they appear on.
    for (std::size_t k = 0; k < mutations.size(); ++k) {
        const modload::MutationDef* mutation = mutations[k];
        if (mutation == nullptr || mutation->canonical
            || mutation->mode != "veto") {
            continue;
        }
        if (options.restriction_targets.count(mutation->target) != 0) {
            Logger::Warn("[MutationCompiler] mutation '", mutation->mutation_id,
                         "' targets restriction entry '", mutation->target,
                         "'; inert");
            continue;
        }
        current = ApplyVeto(current, *mutation, k);
    }

    /* INFO: v1 step mutations are filtered by `$rule` and fold after the
     *       whole-graph forms, in the caller's order (requires, then mod id).
     *       Conflict warnings compare the mutations that actually select this
     *       rule, using the graph's id->verb map for an id-vs-verb pair. */
    std::vector<const modload::MutationDef*> selected;
    for (const modload::MutationDef* mutation : mutations) {
        if (mutation == nullptr || !mutation->canonical) continue;
        const std::optional<bool> matched = TargetMatches(*mutation, options);
        if (!matched.has_value() || !*matched) continue;
        selected.push_back(mutation);
    }
    if (!selected.empty()) WarnConflicts(selected, current, options);
    for (std::size_t k = 0; k < selected.size(); ++k) {
        ApplyStepMutation(current, tables, chain, *selected[k], k, options);
    }

    modload::BehaviorGraph out;
    out.nodes = std::move(current);
    out.raw = json{{"nodes", out.nodes}};
    out.step_chain = std::move(chain);
    out.expressions = std::move(tables.expressions);
    out.conditions = std::move(tables.conditions);
    out.assignments = std::move(tables.assignments);
    return out;
}

}  // namespace match::engine
