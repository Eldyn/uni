#include <match/resolver.hpp>

#include <match/engine/rule_context.hpp>
#include <match/expr/condition.hpp>
#include <match/expr/evaluator.hpp>
#include <match/expr/value_json.hpp>
#include <match/member_bridge.hpp>
#include <match/modload/event_catalogue.hpp>
#include <match/modload/step_catalogue.hpp>
#include <match/modload/step_weight.hpp>
#include <match/modload/vocabulary.hpp>
#include <match/ops/op_helpers.hpp>
#include <match/saturate.hpp>

#include <common/env.hpp>
#include <logger.hpp>

#include <algorithm>
#include <cstddef>
#include <limits>
#include <set>
#include <string_view>
#include <utility>

/**
 * @file resolver.cpp
 * @brief Implementation of the behavior-graph walker.
 */

namespace match::resolver {
namespace {

/**
 * @brief The names a step id may not take: catalogue variables and engine facts.
 *
 * Built once: the catalogue is static, so the `string_view`s stay valid.
 * A step id doubles as a `$<id>` fact, so an id that names one of these would
 * shadow it for the rest of the chain.
 */
const std::set<std::string_view>& ReservedVariableNames() {
    static const std::set<std::string_view> kReserved = [] {
        std::set<std::string_view> names = {"event", "responder", "response",
                                            "draw_cause"};
        for (const modload::EventBinding& binding : modload::EventCatalogue()) {
            for (const modload::EventVariable& variable : binding.variables) {
                names.insert(variable.name);
            }
        }
        return names;
    }();
    return kReserved;
}

/** @brief Bind a step result as `$<id>`; a reserved id binds nothing. */
void BindStepResult(ops::ResolutionFrame& frame, std::string_view mod_id,
                    const std::string& id, const nlohmann::json& value) {
    if (id.empty() || value.is_null()) return;
    if (ReservedVariableNames().contains(id)) {
        Logger::Warn("[Resolver] mod '", mod_id, "' step '", id,
                     "' shadows a reserved rule variable; its result is not "
                     "bound");
        return;
    }
    frame.BindFact(id, value);
}

/**
 * @brief A rule-expression context over this walking chain's live state.
 *
 * One owner: `engine::BuildRuleContext`, shared with the assembly hook guard.
 * Turn order comes from the resolver, which owns the direction and race rules;
 * facts come from the chain's own frame.
 */
using engine::BuildRuleContext;

/**
 * @brief The JSON one property value carries into a `card_changed` event.
 *
 * A card property of type `member` is stored as a one-member set, while the
 * snapshot writes that member as a plain string; the event has to agree with
 * the snapshot, so a single member is emitted as its identifier.
 */
nlohmann::json ChangeValueJson(const match::expr::Value& value) {
    if (const auto* flag = std::get_if<bool>(&value)) return *flag;
    if (const auto* number = std::get_if<int64_t>(&value)) return *number;
    if (const auto* number = std::get_if<double>(&value)) return *number;
    if (const auto* text = std::get_if<std::string>(&value)) return *text;
    if (const auto* members = std::get_if<std::set<std::string>>(&value)) {
        return members->size() == 1 ? nlohmann::json(*members->begin())
                                    : nlohmann::json();
    }
    return nlohmann::json();
}

/**
 * @brief A card property's declared visibility, or `hidden` when unknown.
 *
 * The view projector treats a missing `visibility` as hidden, so an event must
 * name the property's declaration instead of relying on the schema default.
 */
std::string PropertyVisibility(const engine::MatchRegistries* registries,
                               const std::string& key) {
    if (registries == nullptr || registries->content == nullptr) return "hidden";
    const auto& properties = registries->content->card_properties;
    const auto found = properties.find(key);
    if (found == properties.end()) return "hidden";
    return found->second.visibility;
}

}  // namespace

ResolverConfig ResolverConfig::FromEnv() {
    ResolverConfig config;
    config.chain_budget = static_cast<uint64_t>(
        Env::GetInt("UNI_CHAIN_BUDGET", 10000));
    config.event_budget = static_cast<uint64_t>(
        Env::GetInt("UNI_EVENT_BUDGET", 100000));
    config.must_apply_cap =
        static_cast<uint32_t>(Env::GetInt("UNI_MUST_APPLY_CAP", 4));
    return config;
}

// --- ConditionRegistry -----------------------------------------------------

bool ConditionRegistry::Register(const std::string& keyword, ConditionFn fn) {
    if (keyword.empty() || !fn) return false;
    evaluators_[keyword] = std::move(fn);
    return true;
}

bool ConditionRegistry::Has(const std::string& keyword) const {
    return evaluators_.find(keyword) != evaluators_.end();
}

bool ConditionRegistry::Evaluate(ecs::EntityStore& store,
                                 const nlohmann::json& condition,
                                 ops::OpContext& ctx) const {
    if (condition.is_boolean()) return condition.get<bool>();

    // INFO: a group object holds exactly one key and an array body; evaluate
    //       its children in the same store context. A malformed body is
    //       fail-safe false.
    if (condition.is_object() && condition.size() == 1) {
        const auto group_it = condition.begin();
        const modload::ConditionGroupKind group =
            modload::ConditionGroupOf(group_it.key());
        if (group != modload::ConditionGroupKind::kNone) {
            const nlohmann::json& body = group_it.value();
            if (!body.is_array() || body.empty()) {
                Logger::Warn("[Resolver] condition group '", group_it.key(),
                             "' needs a non-empty array of conditions");
                return false;
            }
            for (const nlohmann::json& child : body) {
                const bool value = Evaluate(store, child, ctx);
                if (group == modload::ConditionGroupKind::kAllOf && !value) {
                    return false;
                }
                if (group == modload::ConditionGroupKind::kAnyOf && value) {
                    return true;
                }
                if (group == modload::ConditionGroupKind::kNoneOf && value) {
                    return false;
                }
            }
            return group != modload::ConditionGroupKind::kAnyOf;
        }
    }

    std::string keyword;
    nlohmann::json args = nlohmann::json::object();

    if (condition.is_string()) {
        keyword = condition.get<std::string>();
    } else if (condition.is_object()) {
        // INFO: accept `{keyword, args}`, `{condition, args}`, `{op, args}`
        //       and the single-key `{ "<keyword>": { ...args } }` sugar.
        if (condition.contains("keyword")
            && condition["keyword"].is_string()) {
            keyword = condition["keyword"].get<std::string>();
            if (condition.contains("args")) args = condition["args"];
        } else if (condition.contains("condition")
                   && condition["condition"].is_string()) {
            keyword = condition["condition"].get<std::string>();
            if (condition.contains("args")) args = condition["args"];
        } else if (condition.contains("op") && condition["op"].is_string()) {
            keyword = condition["op"].get<std::string>();
            if (condition.contains("args")) args = condition["args"];
        } else if (condition.size() == 1) {
            auto it = condition.begin();
            keyword = it.key();
            args = it.value();
        }
    } else {
        Logger::Warn("[Resolver] condition is not an object/string/bool");
        return false;
    }

    auto it = evaluators_.find(keyword);
    if (it == evaluators_.end()) {
        Logger::Warn("[Resolver] condition '", keyword,
                     "' has no evaluator");
        return false;
    }
    return it->second(store, args, ctx);
}

// --- Resolver construction -------------------------------------------------

Resolver::Resolver(ecs::EntityStore& store, const ops::OpRuntime& runtime,
                   ecs::EventBus& event_bus, ecs::BudgetLedger& budgets,
                   ConditionRegistry& conditions, nlohmann::json settings,
                   ResolverConfig config)
    : store_(store),
      runtime_(runtime),
      event_bus_(event_bus),
      budgets_(budgets),
      conditions_(conditions),
      config_(config),
      settings_(std::move(settings)) {}

// --- public entry points ---------------------------------------------------

ResolveResult Resolver::Resolve(const modload::BehaviorGraph& graph,
                                const std::string& mod_id,
                                const SelectorContext& context,
                                ops::ResolutionFrame& frame,
                                const std::string& entry_node,
                                bool must_apply,
                                std::vector<std::string> pending) {
    ResolveResult result;
    if (causal_source_ != nullptr) frame.causal = *causal_source_;
    if (!mod_id.empty() && event_bus_.IsDisarmed(mod_id)) {
        result.skipped_disarmed = true;
        result.disarmed = true;
        return result;
    }

    // INFO: a fresh graph resolution starts a new chain; window resumes share
    //       this counter, schedule resumes re-enter here and reset it.
    budgets_.chain_steps = 0;

    // INFO: a malformed graph (non-object first node) is a structural error,
    //       not an empty no-op; keep the runtime guard the brief requires.
    if (entry_node.empty() && graph.nodes.is_array()
        && !graph.nodes.empty() && !graph.nodes.front().is_object()) {
        result.error = "graph first node is not an object";
        Logger::Error("[Resolver] ", result.error);
        result.status = ResolveStatus::kError;
        return result;
    }

    // INFO: no early return after this point, so a manual release is safe.
    const bool applied = ApplyMustApply(result, must_apply);
    WalkState state = MakeState(graph, mod_id, context, frame, result);
    std::vector<std::string> stack =
        InitialStack(graph, entry_node, pending);
    result.status = Walk(state, std::move(stack));
    ReleaseMustApply(applied);
    return result;
}

ResolveResult Resolver::ResumeWindow(const modload::BehaviorGraph& graph,
                                     const std::string& mod_id,
                                     const SelectorContext& context,
                                     ops::ResolutionFrame& frame,
                                     const ResolveResult& pause,
                                     const std::string& route_node) {
    ResolveResult result;
    if (causal_source_ != nullptr) frame.causal = *causal_source_;
    if (!mod_id.empty() && event_bus_.IsDisarmed(mod_id)) {
        result.skipped_disarmed = true;
        result.disarmed = true;
        return result;
    }

    SelectorContext window_context = context;
    window_context.in_window = true;
    WalkState state =
        MakeState(graph, mod_id, window_context, frame, result);
    // INFO: preserve the fork continuation captured at the pause, then run the
    //       caller-chosen route on top of it.
    std::vector<std::string> stack;
    if (pause.resume.has_value()) stack = pause.resume->pending;
    if (!route_node.empty()) stack.push_back(route_node);
    result.status = Walk(state, std::move(stack));
    return result;
}

ResolveResult Resolver::ResumeInput(const modload::BehaviorGraph& graph,
                                    const std::string& mod_id,
                                    const SelectorContext& context,
                                    ops::ResolutionFrame& frame,
                                    const ResolveResult& pause,
                                    nlohmann::json value) {
    ResolveResult result;
    if (!mod_id.empty() && event_bus_.IsDisarmed(mod_id)) {
        result.skipped_disarmed = true;
        result.disarmed = true;
        return result;
    }
    if (!pause.resume.has_value()) {
        result.status = ResolveStatus::kError;
        result.error = "resume input: pause carries no resume token";
        return result;
    }

    WalkState state = MakeState(graph, mod_id, context, frame, result);
    // INFO: Sugar - bind the answered seat to `@choose_player` before
    //       the raw answer is consumed by any `from_prompt` handler. A
    //       `choose_player` answer binds its step id as the seat entity, not
    //       the username string; the legacy prompt value still carries the
    //       raw answer for `from_prompt`.
    const bool is_choose_player =
        pause.resume->prompt_kind == "choose_player";
    std::optional<ecs::Entity> chosen;
    if (is_choose_player && value.is_string()) {
        chosen = FindPlayerByUsername(value.get<std::string>());
        if (chosen.has_value()) {
            frame.BindSelector("@choose_player", {*chosen});
        }
    }
    if (!pause.resume->prompt.empty()) {
        const nlohmann::json answer = value;
        frame.BindPromptValue(pause.resume->prompt, std::move(value));
        // INFO: one `if`/`else`: binding the raw string after the seat fact
        //       would overwrite the seat for the rest of the chain. A
        //       `choose_player` answer that names no seat binds no fact.
        if (is_choose_player) {
            if (chosen.has_value()) {
                BindStepResult(frame, mod_id, pause.resume->prompt,
                               ops::EntityFactJson(*chosen, "seat"));
            }
        } else {
            BindStepResult(frame, mod_id, pause.resume->prompt, answer);
        }
    }
    std::vector<std::string> stack = pause.resume->pending;
    if (!pause.resume->node.empty()) stack.push_back(pause.resume->node);
    result.status = Walk(state, std::move(stack));
    return result;
}

std::vector<std::string> Resolver::InitialStack(
    const modload::BehaviorGraph& graph, const std::string& entry,
    const std::vector<std::string>& pending) const {
    std::vector<std::string> stack = pending;
    std::string start = entry;
    if (start.empty() && graph.nodes.is_array() && !graph.nodes.empty()) {
        const nlohmann::json& first = graph.nodes.front();
        if (first.is_object()) start = first.value("id", std::string());
    }
    if (!start.empty()) stack.push_back(std::move(start));
    return stack;
}

// --- state helpers ---------------------------------------------------------

Resolver::WalkState Resolver::MakeState(
    const modload::BehaviorGraph& graph, const std::string& mod_id,
    const SelectorContext& context, ops::ResolutionFrame& frame,
    ResolveResult& result) {
    WalkState state;
    state.graph = &graph;
    state.mod_id = mod_id;
    state.context = context;
    state.frame = &frame;
    state.result = &result;
    if (graph.nodes.is_array()) {
        for (const nlohmann::json& node : graph.nodes) {
            if (!node.is_object()) continue;
            std::string id = node.value("id", std::string());
            if (!id.empty()) state.nodes_by_id.emplace(id, &node);
        }
    }
    BindStandardSelectors(state);
    if (!state.context.event.empty()) {
        state.frame->BindFact("event", state.context.event);
    }
    if (state.context.in_window && state.context.responder.has_value()) {
        state.frame->BindFact(
            "responder",
            ops::EntityFactJson(*state.context.responder, "seat"));
    }
    if (state.context.in_window && state.context.response.has_value()) {
        state.frame->BindFact(
            "response",
            ops::EntityFactJson(*state.context.response, "card"));
    }
    return state;
}

void Resolver::BindStandardSelectors(WalkState& state) {
    // INFO: guarded selectors (@responder/@card) are bound on demand so an
    //       ordinary graph never records a spurious guard violation.
    static const char* const kStandard[] = {
        "@self",           "@target",     "@current_player",
        "@next_player",    "@prev_player", "@all_players",
        "@others",         "@draw_pile",  "@discard_pile",
        "@match"};
    for (const char* token : kStandard) {
        state.frame->BindSelector(token, ResolveSelector(state, token));
    }
}

void Resolver::BindSelectorArgs(
    WalkState& state, ops::OpArgs& args,
    const std::set<std::string>& expression_args) {
    const modload::OpSignature* signature = args.Signature();
    if (signature != nullptr) {
        for (const modload::ArgSpec& spec : signature->args) {
            if (spec.type != modload::ArgType::kSelector) continue;
            const nlohmann::json* value = args.Find(spec.name);
            if (value == nullptr || !value->is_string()) continue;
            std::string token = value->get<std::string>();
            if (token.empty() || token[0] != '@') continue;
            args.BindSelector(spec.name, ResolveSelector(state, token));
        }
    }
    // INFO: also bind any raw arg whose string value is a known selector. This
    //       covers synthetic/test ops and future sugar without a catalog row.
    //       An arg an expression produced is a value, never a token: an
    //       expression that evaluates to the string "@self" must not become a
    //       selector binding.
    if (args.Raw().is_object()) {
        for (auto it = args.Raw().begin(); it != args.Raw().end(); ++it) {
            if (expression_args.contains(it.key())) continue;
            if (args.FindEntities(it.key()) != nullptr) continue;
            if (!it.value().is_string()) continue;
            std::string token = it.value().get<std::string>();
            if (!modload::IsKnownSelector(token)) continue;
            args.BindSelector(it.key(), ResolveSelector(state, token));
        }
    }
}

ArgEvalStatus Resolver::EvalExpressionArgs(WalkState& state,
                                           const std::string& op_name,
                                           const nlohmann::json& node,
                                           nlohmann::json& args,
                                           EvaluatedArgs& evaluated) {
    const std::string node_id = node.value("id", std::string());
    if (!args.is_object()) {
        state.result->error =
            "step args for node '" + node_id + "' are not an object";
        return ArgEvalStatus::kError;
    }
    bool has_expression = false;
    for (const nlohmann::json& value : args) {
        if (value.is_object() && value.size() == 1
            && value.contains("$expression")) {
            has_expression = true;
            break;
        }
    }
    // INFO: no expression args means no `RuleContext` cost on the hot path.
    if (!has_expression) return ArgEvalStatus::kOk;

    engine::RuleContext context =
        BuildRuleContext(store_, registries_, state.context, *state.frame,
                         *this);
    context.SetSettings(settings_);
    const modload::OpSignature* signature = modload::FindOp(op_name);
    for (auto& [name, value] : args.items()) {
        if (!value.is_object() || value.size() != 1
            || !value.contains("$expression")) {
            continue;
        }
        evaluated.expressions.insert(name);
        const auto found =
            state.graph->expressions.find(node_id + "#arg." + name);
        if (found == state.graph->expressions.end()) {
            state.result->error = "step expression table is missing for node '"
                                  + node_id + "' arg '" + name + "'";
            return ArgEvalStatus::kError;
        }
        const match::expr::EvalResult evaluated_result =
            match::expr::Evaluate(*found->second, context);
        if (const auto* error =
                std::get_if<match::expr::EvalError>(&evaluated_result)) {
            Logger::Warn("[Resolver] step '", node_id, "' arg '", name,
                         "' failed: ", error->code, ": ", error->message,
                         "; skipping the step");
            return ArgEvalStatus::kSkip;
        }
        const match::expr::Value& result =
            std::get<match::expr::Value>(evaluated_result);
        modload::ArgType arg_type = modload::ArgType::kAny;
        if (const modload::StepArgument* step_arg =
                modload::FindStepArgument(op_name, name);
            step_arg != nullptr) {
            arg_type = step_arg->type;
        } else if (signature != nullptr) {
            for (const modload::ArgSpec& arg : signature->args) {
                if (arg.name == name) arg_type = arg.type;
            }
        }
        if (arg_type == modload::ArgType::kSelector) {
            std::vector<match::expr::EntityRef> refs;
            if (const auto* one = std::get_if<match::expr::EntityRef>(&result)) {
                refs.push_back(*one);
            } else if (const auto* many =
                           std::get_if<std::vector<match::expr::EntityRef>>(
                               &result)) {
                refs = *many;
            } else {
                Logger::Warn("[Resolver] step '", node_id, "' arg '", name,
                             "' is not a selector value; skipping the step");
                return ArgEvalStatus::kSkip;
            }
            std::vector<ecs::Entity> entities;
            entities.reserve(refs.size());
            for (const match::expr::EntityRef& ref : refs) {
                const std::optional<ecs::Entity> entity = context.ToEntity(ref);
                if (entity.has_value()) {
                    entities.push_back(*entity);
                    continue;
                }
                Logger::Warn("[Resolver] step '", node_id, "' arg '", name,
                             "' skipped an unresolvable ",
                             match::expr::TypeName(ref.kind),
                             " entity; it is dead or from a stale generation");
            }
            if (entities.empty()) {
                Logger::Warn("[Resolver] step '", node_id, "' arg '", name,
                             "' selects no entities; skipping the step");
                return ArgEvalStatus::kSkip;
            }
            evaluated.selectors[name] = std::move(entities);
            continue;
        }
        nlohmann::json literal =
            match::expr::ValueToJson(result);
        if (literal.is_null()) {
            Logger::Warn("[Resolver] step '", node_id, "' arg '", name,
                         "' is not a scalar value; skipping the step");
            return ArgEvalStatus::kSkip;
        }
        value = std::move(literal);
    }
    // INFO: erase the selector placeholders only after the loop; the bound
    //       entities are attached to the args by the caller once
    //       `BindSelectorArgs` has run. A selector expression therefore leaves
    //       no trace in `OpArgs::Raw()`, while a literal selector token stays
    //       visible there as its `@token` string.
    for (const auto& entry : evaluated.selectors) {
        args.erase(entry.first);
    }
    return ArgEvalStatus::kOk;
}

// --- selector resolution ---------------------------------------------------

bool Resolver::NeedsChoosePlayerPrompt(WalkState& state,
                                       const std::string& op_name,
                                       const nlohmann::json& raw) const {
    if (state.frame->FindSelector("@choose_player") != nullptr) return false;
    const modload::OpSignature* signature = modload::FindOp(op_name);
    if (signature == nullptr || !raw.is_object()) return false;
    for (const modload::ArgSpec& spec : signature->args) {
        if (spec.type != modload::ArgType::kSelector) continue;
        const auto value = raw.find(spec.name);
        if (value == raw.end() || !value->is_string()) continue;
        if (value->get<std::string>() == "@choose_player") return true;
    }
    return false;
}

nlohmann::json Resolver::ChoosePlayerOptions(
    const ecs::Entity& asker) const {
    nlohmann::json options = nlohmann::json::array();
    for (ecs::Entity player : PlayersBySeat()) {
        if (player == asker) continue;
        const ecs::PlayerInfo* info = store_.Get<ecs::PlayerInfo>(player);
        if (info == nullptr || info->username.empty()) continue;
        options.push_back(info->username);
    }
    return options;
}

std::optional<ecs::Entity> Resolver::FindPlayerByUsername(
    const std::string& username) const {
    if (username.empty()) return std::nullopt;
    for (ecs::Entity entity : store_.EntitiesWith<ecs::PlayerInfo>()) {
        const ecs::PlayerInfo* info = store_.Get<ecs::PlayerInfo>(entity);
        if (info != nullptr && info->username == username) return entity;
    }
    return std::nullopt;
}

std::vector<ecs::Entity> Resolver::PlayersBySeat() const {
    // INFO: race finishers have left the table, so no player selector or
    //       `@choose_player` prompt reaches them.
    return ops::ActivePlayersBySeat(store_);
}

std::optional<ecs::Entity> Resolver::FindCurrentPlayer() const {
    for (ecs::Entity entity : store_.EntitiesWith<ecs::TurnState>()) {
        const ecs::TurnState* turn = store_.Get<ecs::TurnState>(entity);
        if (turn != nullptr && turn->is_current) return entity;
    }
    return std::nullopt;
}

std::optional<ecs::Entity> Resolver::FindMatch() const {
    std::vector<ecs::Entity> matches = store_.EntitiesWith<ecs::MatchMeta>();
    if (matches.empty()) return std::nullopt;
    return matches.front();
}

std::optional<ecs::Entity> Resolver::FindPile(ecs::PileKind kind) const {
    for (ecs::Entity entity : store_.EntitiesWith<ecs::PileContents>()) {
        const ecs::PileContents* pile = store_.Get<ecs::PileContents>(entity);
        if (pile != nullptr && pile->kind == kind) return entity;
    }
    return std::nullopt;
}

int Resolver::DirectionStep() const {
    std::optional<ecs::Entity> match = FindMatch();
    if (!match.has_value()) return 1;
    const ecs::MatchMeta* meta = store_.Get<ecs::MatchMeta>(*match);
    if (meta != nullptr && meta->direction == ecs::Direction::kReverse) {
        return -1;
    }
    return 1;
}

std::optional<ecs::Entity> Resolver::Neighbor(
    const SelectorContext& context, int step) const {
    std::optional<ecs::Entity> anchor = FindCurrentPlayer();
    if (!anchor.has_value()) anchor = context.self;
    if (!anchor.has_value()) return std::nullopt;
    return SeatStep(*anchor, step);
}

std::optional<ecs::Entity> Resolver::SeatStep(ecs::Entity anchor,
                                              int step) const {
    // INFO: the anchor is located among every seat (a race finisher may
    //       still anchor its own last play), then finished seats are hopped.
    std::vector<ecs::Entity> players = ops::PlayersBySeat(store_);
    const int count = static_cast<int>(players.size());
    for (int i = 0; i < count; ++i) {
        if (!(players[static_cast<std::size_t>(i)] == anchor)) continue;
        for (int hop = 1; hop <= count; ++hop) {
            int index = (i + step * hop) % count;
            if (index < 0) index += count;
            const ecs::Entity seat = players[static_cast<std::size_t>(index)];
            if (!ops::FinishedRace(store_, seat)) return seat;
        }
        return std::nullopt;
    }
    return std::nullopt;
}

std::optional<ecs::Entity> Resolver::NextInTurnOrder(
    ecs::Entity anchor) const {
    return SeatStep(anchor, DirectionStep());
}

std::optional<ecs::Entity> Resolver::PreviousInTurnOrder(
    ecs::Entity anchor) const {
    return SeatStep(anchor, -DirectionStep());
}

std::vector<ecs::Entity> Resolver::ResolveSelector(WalkState& state,
                                                   const std::string& token) {
    const SelectorContext& context = state.context;
    auto one = [](std::optional<ecs::Entity> entity) {
        std::vector<ecs::Entity> out;
        if (entity.has_value()) out.push_back(*entity);
        return out;
    };

    if (token == "@self") return one(context.self);
    if (token == "@target") return one(context.target);
    if (token == "@responder") {
        if (!context.in_window) {
            Guard(state, token, "outside a window route");
            return {};
        }
        return one(context.responder);
    }
    if (token == "@card") {
        if (!context.in_card_context) {
            Guard(state, token, "outside card behavior context");
            return {};
        }
        return one(context.card);
    }
    if (token == "@current_player") return one(FindCurrentPlayer());
    if (token == "@next_player") return one(Neighbor(context, DirectionStep()));
    if (token == "@prev_player") {
        return one(Neighbor(context, -DirectionStep()));
    }
    if (token == "@all_players") return PlayersBySeat();
    if (token == "@others") {
        std::vector<ecs::Entity> others = PlayersBySeat();
        if (context.self.has_value()) {
            others.erase(std::remove(others.begin(), others.end(),
                                     *context.self),
                         others.end());
        }
        return others;
    }
    if (token == "@choose_player") {
        // INFO: Sugar - a `choose_player` prompt binds the chosen
        //       player to this selector; the Resolver opens that prompt
        //       implicitly (StepOp) when an op names it unbound. Reaching here
        //       unbound means the graph used it without a prompt.
        const std::vector<ecs::Entity>* bound =
            state.frame->FindSelector("@choose_player");
        if (bound != nullptr) return *bound;
        Guard(state, token, "requires a prompt");
        return {};
    }
    if (token == "@draw_pile") return one(FindPile(ecs::PileKind::kDraw));
    if (token == "@discard_pile") {
        return one(FindPile(ecs::PileKind::kDiscard));
    }
    if (token == "@match") return one(FindMatch());
    if (token == "@drawn_card") {
        // INFO: The engine pre-binds `@drawn_card` into the frame for a
        //       draw dispatch (the just-drawn card entity). Unlike `@card` this
        //       is not a guarded card-behavior selector: absent binding simply
        //       yields no entity (fail-safe), with no guard violation.
        const std::vector<ecs::Entity>* bound =
            state.frame->FindSelector("@drawn_card");
        return bound == nullptr ? std::vector<ecs::Entity>() : *bound;
    }
    if (!token.empty() && token[0] == '@') {
        Guard(state, token, "unknown selector");
    }
    return {};
}

void Resolver::Guard(WalkState& state, const std::string& token,
                     const std::string& reason) {
    const std::string message = token + ": " + reason;
    state.result->guard_violations.push_back(message);
    Logger::Warn("[Resolver] selector guard: ", message);
}

// --- walking ---------------------------------------------------------------

ResolveStatus Resolver::Walk(WalkState& state,
                             std::vector<std::string> stack) {
    // INFO: LIFO work stack; `back()` is the next node. `next` routes and fork
    //       branches are pushed rather than recursed, so a pause can capture
    //       the whole remaining continuation (including fork branches).
    while (!stack.empty()) {
        const std::string current = stack.back();
        stack.pop_back();

        if (budgets_.chain_steps >= config_.chain_budget) {
            return Abort(state, current);
        }
        ++budgets_.chain_steps;

        auto it = state.nodes_by_id.find(current);
        if (it == state.nodes_by_id.end()) {
            state.result->error = "dangling node route: " + current;
            Logger::Error("[Resolver] ", state.result->error);
            return ResolveStatus::kError;
        }
        const nlohmann::json& node = *it->second;
        state.result->terminal_node = current;

        WalkCode code;
        if (node.contains("op")) {
            code = StepOp(state, node, stack);
        } else if (node.contains("cases")) {
            code = StepBranch(state, node, stack);
        } else if (node.contains("branches")) {
            code = StepFork(state, node, stack);
        } else if (node.contains("window")) {
            code = StepWindow(state, node, stack);
        } else if (node.contains("schedule")) {
            code = StepSchedule(state, node, stack);
        } else if (node.contains("set")) {
            code = StepSet(state, node, stack);
        } else if (node.contains("let")) {
            code = StepLet(state, node, stack);
        } else if (node.contains("randomize")) {
            code = StepRandomize(state, node, stack);
        } else {
            state.result->error = "unknown node kind at: " + current;
            Logger::Error("[Resolver] ", state.result->error);
            return ResolveStatus::kError;
        }

        switch (code) {
            case WalkCode::kContinue:
                break;
            case WalkCode::kPause:
                return state.result->status;
            case WalkCode::kAbort:
                return ResolveStatus::kAborted;
            case WalkCode::kError:
                return ResolveStatus::kError;
        }
    }
    return ResolveStatus::kComplete;
}

Resolver::FieldRead Resolver::ReadField(const nlohmann::json& object,
                                        const char* key, std::string& out) {
    const auto found = object.find(key);
    if (found == object.end()) return FieldRead::kAbsent;
    if (!found->is_string()) return FieldRead::kInvalid;
    out = found->get<std::string>();
    return FieldRead::kRead;
}

Resolver::WalkCode Resolver::InvalidField(WalkState& state,
                                          const nlohmann::json& node,
                                          const char* key) {
    std::string id;
    (void)ReadField(node, "id", id);
    if (id.empty()) id = "<unknown>";
    state.result->error =
        "node '" + id + "' has a non-string '" + std::string(key) + "'";
    Logger::Error("[Resolver] ", state.result->error);
    return WalkCode::kError;
}

Resolver::WalkCode Resolver::PushRoute(WalkState& state,
                                       const nlohmann::json& node,
                                       const char* key,
                                       std::vector<std::string>& stack) {
    std::string target;
    const FieldRead read = ReadField(node, key, target);
    if (read == FieldRead::kInvalid) return InvalidField(state, node, key);
    if (read == FieldRead::kRead && !target.empty()) stack.push_back(target);
    return WalkCode::kContinue;
}

Resolver::WalkCode Resolver::StepOp(WalkState& state,
                                    const nlohmann::json& node,
                                    std::vector<std::string>& stack) {
    const std::string op_name = node.value("op", std::string());
    nlohmann::json raw = node.value("args", nlohmann::json::object());

    // INFO: `@choose_player` sugar. An op that names the selector
    //       without a pre-bound value parks a `choose_player` prompt for
    //       `@self` and re-enters this same node on the answer, which binds
    //       the selector so the op runs with the chosen seat. No asker falls
    //       through to `BindSelectorArgs`, which records the guard.
    //       The check reads literal selector strings only and runs before any
    //       expression is evaluated, so a paused node evaluates its expression
    //       args exactly once: on the pass that actually invokes the op. An
    //       expression that reads `$<this node id>` (bound from the answer)
    //       therefore cannot suppress its own prompt.
    if (NeedsChoosePlayerPrompt(state, op_name, raw)) {
        const std::optional<ecs::Entity> self =
            state.frame->FirstSelector("@self");
        const std::optional<ecs::Entity> asker =
            self.has_value() ? self : FindCurrentPlayer();
        if (asker.has_value()) {
            ops::InputRequest request;
            request.kind = "choose_player";
            request.target = *asker;
            request.payload =
                nlohmann::json{{"options", ChoosePlayerOptions(*asker)}};
            ResumeToken token;
            token.prompt = node.value("id", std::string());
            token.node = token.prompt;
            token.prompt_kind = "choose_player";
            token.pending = stack;
            state.result->input_request = std::move(request);
            state.result->resume = std::move(token);
            state.result->status = ResolveStatus::kNeedsInput;
            return WalkCode::kPause;
        }
    }

    // INFO: resolve expression-valued args before the op sees them, so a mod
    //       author's `count: "@next.hand_size / 2"` runs on live state. A
    //       selector expression binds entities only after `BindSelectorArgs`
    //       has had its pass over the literal selector tokens.
    EvaluatedArgs evaluated_args;
    const ArgEvalStatus evaluated =
        EvalExpressionArgs(state, op_name, node, raw, evaluated_args);
    if (evaluated == ArgEvalStatus::kSkip) {
        const WalkCode pushed = PushRoute(state, node, "next", stack);
        if (pushed == WalkCode::kError) return pushed;
        return WalkCode::kContinue;
    }
    if (evaluated == ArgEvalStatus::kError) {
        // INFO: the evaluator set `error` with the precise failure.
        return WalkCode::kError;
    }

    ops::OpArgs args(op_name, std::move(raw));

    BindSelectorArgs(state, args, evaluated_args.expressions);
    for (auto& [name, entities] : evaluated_args.selectors) {
        args.BindSelector(name, std::move(entities));
    }

    ops::OpContext ctx(event_bus_, budgets_, *state.frame);
    ctx.registries = registries_;
    ctx.mod_id = &state.mod_id;
    ops::OpResult result = runtime_.Invoke(op_name, store_, args, ctx);

    for (const nlohmann::json& event : result.events) {
        AppendEvent(state, event);
    }
    for (const nlohmann::json& effect : result.effects) {
        state.result->effects.push_back(effect);
    }

    if (result.status == ops::OpStatus::kError) {
        state.result->error = result.error.empty()
                                  ? ("op '" + op_name + "' failed")
                                  : result.error;
        Logger::Error("[Resolver] op '", op_name, "' error: ",
                      state.result->error);
        return WalkCode::kError;
    }

    if (result.status == ops::OpStatus::kNeedsInput) {
        if (ctx.input_request.has_value()) {
            state.result->input_request = *ctx.input_request;
        } else {
            ops::InputRequest request;
            request.kind = result.value.is_object()
                               ? result.value.value("kind", std::string())
                               : std::string();
            request.payload = result.value;
            state.result->input_request = std::move(request);
        }
        ResumeToken token;
        token.prompt = node.value("id", std::string());
        std::string next;
        if (ReadField(node, "next", next) == FieldRead::kInvalid) {
            return InvalidField(state, node, "next");
        }
        token.node = next;
        token.pending = stack;
        token.prompt_kind = state.result->input_request.has_value()
                                ? state.result->input_request->kind
                                : std::string();
        state.result->resume = std::move(token);
        state.result->status = ResolveStatus::kNeedsInput;
        // INFO: a prompt's result is its envelope, not its answer; the answer
        //       binds this same `$<step id>` when `ResumeInput` runs.
        return WalkCode::kPause;
    }

    BindStepResult(*state.frame, state.mod_id, node.value("id", std::string()),
                   result.value);

    const WalkCode pushed = PushRoute(state, node, "next", stack);
    if (pushed == WalkCode::kError) return pushed;
    return WalkCode::kContinue;
}

Resolver::WalkCode Resolver::StepBranch(WalkState& state,
                                        const nlohmann::json& node,
                                        std::vector<std::string>& stack) {
    bool matched = false;
    std::string chosen;
    const std::string node_id = node.value("id", std::string());
    if (node.contains("cases") && node["cases"].is_array()) {
        for (const nlohmann::json& branch : node["cases"]) {
            if (!branch.is_object()) continue;
            const auto when_key_field = branch.find("when_key");
            const bool has_when_key = when_key_field != branch.end();
            bool match = false;
            if (has_when_key) {
                // INFO: a hand-built graph can carry any JSON here; the
                //       validator rejects a non-string key, but the resolver
                //       must not throw when it is bypassed.
                if (!when_key_field->is_string()
                    || when_key_field->get<std::string>().empty()) {
                    state.result->error = "branch '" + node_id
                                          + "' has a non-string or empty "
                                            "when_key";
                    Logger::Error("[Resolver] ", state.result->error);
                    return WalkCode::kError;
                }
                const std::string when_key = when_key_field->get<std::string>();
                const auto condition = state.graph->conditions.find(when_key);
                if (condition == state.graph->conditions.end()) {
                    state.result->error =
                        "branch '" + node_id + "' has no parsed condition '"
                        + when_key + "'";
                    Logger::Error("[Resolver] ", state.result->error);
                    return WalkCode::kError;
                }
                engine::RuleContext context = BuildRuleContext(
                    store_, registries_, state.context, *state.frame, *this);
                context.SetSettings(settings_);
                const match::expr::EvalResult evaluated =
                    match::expr::EvaluateCondition(condition->second, context);
                if (const auto* error =
                        std::get_if<match::expr::EvalError>(&evaluated)) {
                    Logger::Warn("[Resolver] branch condition failed: ",
                                 error->code, ": ", error->message);
                } else {
                    match = std::get<bool>(
                        std::get<match::expr::Value>(evaluated));
                }
            } else {
                const nlohmann::json when = branch.contains("when")
                                                ? branch["when"]
                                                : nlohmann::json();
                ops::OpContext ctx(event_bus_, budgets_, *state.frame);
                ctx.registries = registries_;
                ctx.mod_id = &state.mod_id;
                match = conditions_.Evaluate(store_, when, ctx);
            }
            if (match) {
                if (ReadField(branch, "next", chosen) == FieldRead::kInvalid) {
                    return InvalidField(state, branch, "next");
                }
                matched = true;
                break;
            }
        }
    }
    if (!matched
        && ReadField(node, "else", chosen) == FieldRead::kInvalid) {
        return InvalidField(state, node, "else");
    }
    if (!chosen.empty()) stack.push_back(chosen);
    return WalkCode::kContinue;
}

Resolver::WalkCode Resolver::StepFork(WalkState& state,
                                      const nlohmann::json& node,
                                      std::vector<std::string>& stack) {
    (void)state;
    // INFO: deterministic sequential fork. Push the fork's `next`
    //       first (bottom), then the branches in reverse so branch[0] runs
    //       first and the fork's `next` runs after all branches. Because the
    //       continuations live on the shared stack, pausing inside a branch
    //       preserves the remaining branches and the fork's `next`.
    const WalkCode pushed = PushRoute(state, node, "next", stack);
    if (pushed == WalkCode::kError) return pushed;
    if (node.contains("branches") && node["branches"].is_array()) {
        const nlohmann::json& branches = node["branches"];
        for (auto it = branches.rbegin(); it != branches.rend(); ++it) {
            if (!it->is_string()) continue;
            const std::string branch_id = it->get<std::string>();
            if (!branch_id.empty()) stack.push_back(branch_id);
        }
    }
    return WalkCode::kContinue;
}

namespace {

// INFO: `env` (or absent) keeps the configured window; a non-negative
//       integer is a per-window override in ms; anything else warns and
//       falls back to `env` rather than throwing.
void ReadWindowDuration(const nlohmann::json& holder, WindowRequest& request) {
    const auto found = holder.find("duration");
    if (found == holder.end()) return;
    const nlohmann::json& value = *found;
    if (value.is_string()) {
        request.duration = value.get<std::string>();
        return;
    }
    if (value.is_number_integer() && value.get<int64_t>() >= 0) {
        request.duration_ms = value.get<int64_t>();
        return;
    }
    Logger::Warn("[Resolver] window duration ", value.dump(),
                 " is not a non-negative integer or \"env\"; using env");
    request.duration = "env";
}

// INFO: an absent or malformed `kind` keeps `generic`; it is a presentation
//       tag only, so a bad value must not break the window.
void ReadWindowKind(const nlohmann::json& holder, WindowRequest& request) {
    const auto found = holder.find("kind");
    if (found == holder.end()) return;
    if (found->is_string()
        && modload::IsValidWindowKind(found->get<std::string>())) {
        request.kind = found->get<std::string>();
        return;
    }
    Logger::Warn("[Resolver] window kind ", found->dump(),
                 " does not match ^[a-z0-9_:.-]{1,32}$; using generic");
}

}  // namespace

Resolver::WalkCode Resolver::StepWindow(WalkState& state,
                                        const nlohmann::json& node,
                                        std::vector<std::string>& stack) {
    const nlohmann::json* window = nullptr;
    if (node.contains("window") && node["window"].is_object()) {
        window = &node["window"];
    }

    WindowRequest request;
    request.node_id = node.value("id", std::string());
    request.raw = node;
    if (window != nullptr) {
        if (window->contains("responders")) {
            const nlohmann::json& responders = (*window)["responders"];
            if (responders.is_string()) {
                request.responders_selector = responders.get<std::string>();
            } else if (responders.is_object()) {
                if (!responders.contains("$expression")) {
                    Logger::Warn("[Resolver] window responders ",
                                 responders.dump(),
                                 " has no $expression; ignoring it");
                }
            } else {
                Logger::Warn("[Resolver] window responders is neither a "
                             "selector nor an expression");
            }
        }
        if (window->contains("respond_with")) {
            request.respond_with = (*window)["respond_with"];
        }
        if (window->contains("accepts")) {
            const nlohmann::json& accepts = (*window)["accepts"];
            if (!accepts.is_object() || !accepts.contains("$expression")
                || !accepts["$expression"].is_string()) {
                state.result->error =
                    "window accepts is not a compiled expression";
                return WalkCode::kError;
            }
            std::string key = window->value("accepts_key", std::string());
            if (key.empty()) {
                key = node.value("id", std::string()) + "#arg.accepts";
            }
            const auto expression = state.graph->expressions.find(key);
            if (expression == state.graph->expressions.end()) {
                state.result->error =
                    "window node has no parsed accepts";
                return WalkCode::kError;
            }
            request.accepts = expression->second;
        }
        ReadWindowDuration(*window, request);
        ReadWindowKind(*window, request);
        const auto read_flag = [window](const char* flag, bool& target) {
            const auto found = window->find(flag);
            if (found == window->end()) return;
            // INFO: the compiler rejects a non-boolean, but a hand-built graph
            //       can carry anything; a bad flag must not throw mid-walk.
            if (!found->is_boolean()) {
                Logger::Warn("[Resolver] window ", flag, " ", found->dump(),
                             " is not a boolean; ignoring it");
                return;
            }
            target = found->get<bool>();
        };
        read_flag("hold_turn", request.hold_turn);
        read_flag("deflect", request.deflect);
        if (const auto found = window->find("duration_ms");
            found != window->end()) {
            if (found->is_number_integer()) {
                const int64_t value = found->get<int64_t>();
                if (value >= 0) {
                    request.duration_ms = value;
                } else {
                    Logger::Warn("[Resolver] window duration_ms ",
                                 found->dump(), " is negative; ignoring it");
                }
            } else if (found->is_object()
                       && found->contains("$expression")) {
                const std::string key =
                    node.value("id", std::string()) + "#arg.duration_ms";
                const auto expression = state.graph->expressions.find(key);
                if (expression == state.graph->expressions.end()) {
                    state.result->error = "window node has no parsed duration_ms";
                    return WalkCode::kError;
                }
                engine::RuleContext context = BuildRuleContext(
                    store_, registries_, state.context, *state.frame, *this);
                context.SetSettings(settings_);
                const match::expr::EvalResult evaluated =
                    match::expr::Evaluate(*expression->second, context);
                if (const auto* error =
                        std::get_if<match::expr::EvalError>(&evaluated)) {
                    Logger::Warn("[Resolver] window duration_ms failed: ",
                                 error->code, ": ", error->message);
                } else if (const auto* value = std::get_if<int64_t>(
                               &std::get<match::expr::Value>(evaluated))) {
                    if (*value >= 0) {
                        request.duration_ms = *value;
                    } else {
                        Logger::Warn("[Resolver] window duration_ms ",
                                     *value,
                                     " is negative; ignoring it");
                    }
                } else {
                    Logger::Warn("[Resolver] window duration_ms expression "
                                 "is not an integer; ignoring it");
                }
            } else {
                Logger::Warn("[Resolver] window duration_ms ", found->dump(),
                             " is neither an integer nor an expression; "
                             "ignoring it");
            }
        }
        if (window->contains("responders")) {
            const nlohmann::json& responders = (*window)["responders"];
            if (responders.is_object() && responders.contains("$expression")) {
                const std::string key =
                    node.value("id", std::string()) + "#arg.responders";
                const auto expression = state.graph->expressions.find(key);
                if (expression == state.graph->expressions.end()) {
                    state.result->error = "window node has no parsed responders";
                    return WalkCode::kError;
                }
                engine::RuleContext context = BuildRuleContext(
                    store_, registries_, state.context, *state.frame, *this);
                context.SetSettings(settings_);
                const match::expr::EvalResult evaluated =
                    match::expr::Evaluate(*expression->second, context);
                if (const auto* error =
                        std::get_if<match::expr::EvalError>(&evaluated)) {
                    Logger::Warn("[Resolver] window responders failed: ",
                                 error->code, ": ", error->message);
                } else {
                    const match::expr::Value& value =
                        std::get<match::expr::Value>(evaluated);
                    if (const auto* one =
                            std::get_if<match::expr::EntityRef>(&value)) {
                        if (const auto entity = context.ToEntity(*one);
                            entity.has_value()) {
                            request.responders = {*entity};
                        }
                    } else if (const auto* many =
                                   std::get_if<std::vector<match::expr::EntityRef>>(
                                       &value)) {
                        for (const match::expr::EntityRef& ref : *many) {
                            if (const auto entity = context.ToEntity(ref);
                                entity.has_value()) {
                                request.responders.push_back(*entity);
                            }
                        }
                    }
                }
            }
        }
        request.filter_digest = window->value("filter_digest", std::string());
    }
    if (request.responders_selector.empty()) {
        request.responders_selector =
            node.value("responders", std::string());
    }
    if (request.respond_with.is_null() && node.contains("respond_with")) {
        request.respond_with = node["respond_with"];
    }
    if (request.duration.empty() && !request.duration_ms.has_value()) {
        ReadWindowDuration(node, request);
    }
    if (request.kind == "generic") ReadWindowKind(node, request);
    if (ReadField(node, "default", request.default_route)
        == FieldRead::kInvalid) {
        return InvalidField(state, node, "default");
    }
    if (request.default_route.empty() && window != nullptr) {
        if (ReadField(*window, "default_route", request.default_route)
            == FieldRead::kInvalid) {
            return InvalidField(state, *window, "default_route");
        }
    }

    const nlohmann::json* on_response = nullptr;
    if (node.contains("on_response")) {
        on_response = &node["on_response"];
    } else if (window != nullptr && window->contains("on_response")) {
        on_response = &(*window)["on_response"];
    }
    if (on_response != nullptr && on_response->is_object()) {
        for (auto it = on_response->begin(); it != on_response->end(); ++it) {
            if (it.value().is_string()) {
                request.on_response[it.key()] = it.value().get<std::string>();
            }
        }
    }

    request.resume_node = request.default_route;
    if (!request.responders_selector.empty()) {
        request.responders =
            ResolveSelector(state, request.responders_selector);
    }

    ResumeToken token;
    token.node = request.default_route;
    token.pending = stack;
    state.result->resume = std::move(token);
    state.result->window = std::move(request);
    state.result->status = ResolveStatus::kWindow;
    return WalkCode::kPause;
}

Resolver::WalkCode Resolver::StepSchedule(WalkState& state,
                                          const nlohmann::json& node,
                                          std::vector<std::string>& stack) {
    ScheduleRequest request;
    request.node_id = node.value("id", std::string());
    request.duration = node.contains("duration")
                           ? node["duration"]
                           : nlohmann::json::object();
    if (ReadField(node, "next", request.resume_node)
        == FieldRead::kInvalid) {
        return InvalidField(state, node, "next");
    }
    request.pending = stack;

    ResumeToken token;
    token.node = request.resume_node;
    token.pending = stack;
    state.result->resume = std::move(token);
    state.result->schedule = std::move(request);
    state.result->status = ResolveStatus::kSchedule;
    return WalkCode::kPause;
}

Resolver::WalkCode Resolver::StepSet(WalkState& state,
                                     const nlohmann::json& node,
                                     std::vector<std::string>& stack) {
    const std::string node_id = node.value("id", std::string());
    const std::string key = node.value("set_key", std::string());
    const auto found = state.graph->assignments.find(key);
    if (found == state.graph->assignments.end()) {
        state.result->error = "set node '" + node_id
                              + "' has no parsed assignment";
        Logger::Error("[Resolver] ", state.result->error);
        return WalkCode::kError;
    }
    // INFO: the assignment reads live state through the same context the
    //       expression args use, so it sees this chain's facts and turn order.
    engine::RuleContext context =
        BuildRuleContext(store_, registries_, state.context, *state.frame, *this);
    context.SetSettings(settings_);
    const std::optional<match::expr::EvalError> error =
        match::expr::ApplyAssignment(*found->second, context);
    // INFO: the write pass can commit some entities before a later one is
    //       refused, so the recorded changes are drained whatever the outcome;
    //       a partial write still reaches clients instead of being lost.
    for (const engine::PropertyChange& change : context.TakeChanges()) {
        if (change.entity.kind == match::expr::Type::kMatch
            && change.key == match::kActiveColorProperty) {
            const auto colour = [](const match::expr::Value& value) {
                const auto* members =
                    std::get_if<std::set<std::string>>(&value);
                return members == nullptr || members->empty()
                           ? std::string()
                           : *members->begin();
            };
            AppendEvent(state, ops::MakeEvent(
                                    "active_type_changed",
                                    nlohmann::json{
                                        {"color", colour(change.value)},
                                        {"previous_color", colour(change.previous)}}));
            continue;
        }
        if (change.entity.kind != match::expr::Type::kCard) continue;
        const std::optional<ecs::Entity> card = context.ToEntity(change.entity);
        if (!card.has_value()) continue;
        // INFO: mirror the legacy `set_card_property` descriptor. The view
        //       projector reads `visibility` per seat and needs `target` to
        //       hand an owner value to the holder; without both it drops the
        //       value and the client never sees the write.
        nlohmann::json payload{
            {"card", ops::EntityWireJson(*card)},
            {"property", change.key},
            {"value", ChangeValueJson(change.value)},
            {"previous", ChangeValueJson(change.previous)},
            {"visibility", PropertyVisibility(registries_, change.key)}};
        const std::optional<ecs::ZoneRef> zone = ops::FindCardZone(store_, *card);
        const bool in_hand = zone.has_value()
                             && zone->kind == ecs::ZoneKind::kHand;
        payload["in_hand"] = in_hand;
        if (in_hand) payload["target"] = ops::EntityWireJson(zone->owner);
        AppendEvent(state, ops::MakeEvent("card_changed", std::move(payload)));
    }
    if (error.has_value()) {
        // INFO: an empty selector is the author's deliberate "nobody" case and
        //       an unbound variable is a skipped step (§5.8), so both stay a
        //       warning. A refused write to the active colour is an unknown
        //       member answer and is also a skip, not a default (§5.8). Every
        //       other eval failure — a math error, an overflow — is a mod
        //       error (§5.9).
        const bool member_target =
            found->second->target != nullptr
            && found->second->target->kind
                   == match::expr::NodeKind::kProperty
            && match::HasMemberBridge(found->second->target->text);
        if (error->code == "empty_selector"
            || error->code == "unbound_variable"
            || (error->code == "write_failed" && member_target)) {
            Logger::Warn("[Resolver] set '", node_id, "' skipped: ",
                         error->code, ": ", error->message);
        } else {
            Logger::Error("[Resolver] mod '", state.mod_id, "' set '", node_id,
                          "' failed: ", error->code, ": ", error->message);
        }
        const WalkCode pushed = PushRoute(state, node, "next", stack);
        if (pushed == WalkCode::kError) return pushed;
        return WalkCode::kContinue;
    }
    const WalkCode pushed = PushRoute(state, node, "next", stack);
    if (pushed == WalkCode::kError) return pushed;
    return WalkCode::kContinue;
}

Resolver::WalkCode Resolver::StepRandomize(WalkState& state,
                                           const nlohmann::json& node,
                                           std::vector<std::string>& stack) {
    const std::string node_id = node.value("id", std::string());
    const auto branches = node.find("randomize");
    if (branches == node.end() || !branches->is_array() || branches->empty()) {
        state.result->error =
            "randomize node '" + node_id + "' has no branches";
        Logger::Error("[Resolver] ", state.result->error);
        return WalkCode::kError;
    }
    int64_t total = 0;
    for (const nlohmann::json& branch : *branches) {
        int64_t weight = 0;
        if (!modload::PositiveWeight(branch, weight)) continue;
        total = match::SaturatingAdd(total, weight);
    }
    if (total <= 0) {
        Logger::Warn("[Resolver] randomize '", node_id,
                     "' has no positive weight");
        return WalkCode::kContinue;
    }
    // INFO: one draw picks the branch. Without an RNG state the step warns and
    //       takes no branch, exactly like the roll and choose ops; a
    //       deterministic seed-0 fallback would make a match replay wrong.
    const std::optional<ops::RngDraw> draw = ops::AdvanceRng(store_);
    if (!draw.has_value()) {
        Logger::Warn("[Resolver] randomize '", node_id,
                     "' skipped: the match has no rng_state");
        return WalkCode::kContinue;
    }
    uint64_t rng = draw->state;
    const uint64_t pick =
        ops::SplitMix64(rng) % static_cast<uint64_t>(total);
    int64_t cursor = 0;
    for (const nlohmann::json& branch : *branches) {
        int64_t weight = 0;
        if (!modload::PositiveWeight(branch, weight)) continue;
        cursor = match::SaturatingAdd(cursor, weight);
        if (pick < static_cast<uint64_t>(cursor)) {
            const WalkCode pushed = PushRoute(state, branch, "next", stack);
            if (pushed == WalkCode::kError) return pushed;
            break;
        }
    }
    return WalkCode::kContinue;
}

Resolver::WalkCode Resolver::StepLet(WalkState& state,
                                     const nlohmann::json& node,
                                     std::vector<std::string>& stack) {
    const std::string node_id = node.value("id", std::string());
    const auto let = node.find("let");
    if (let == node.end() || !let->is_object()) {
        state.result->error =
            "let node '" + node_id + "' has no 'let' object";
        Logger::Error("[Resolver] ", state.result->error);
        return WalkCode::kError;
    }
    std::string key;
    if (ReadField(*let, "expr_key", key) == FieldRead::kInvalid) {
        return InvalidField(state, *let, "expr_key");
    }
    const auto found = state.graph->expressions.find(key);
    if (found == state.graph->expressions.end()) {
        state.result->error =
            "let node '" + node_id + "' has no parsed expression";
        Logger::Error("[Resolver] ", state.result->error);
        return WalkCode::kError;
    }
    std::string name;
    if (ReadField(*let, "name", name) == FieldRead::kInvalid) {
        return InvalidField(state, *let, "name");
    }
    engine::RuleContext context =
        BuildRuleContext(store_, registries_, state.context, *state.frame, *this);
    context.SetSettings(settings_);
    const match::expr::EvalResult evaluated =
        match::expr::Evaluate(*found->second, context);
    if (const auto* error = std::get_if<match::expr::EvalError>(&evaluated)) {
        // INFO: an evaluation failure leaves the fact unbound and continues;
        //       a later step that reads it either guards with `defined` or
        //       skips itself, but the chain is not torn down.
        Logger::Warn("[Resolver] let '", node_id, "' skipped: ", error->code,
                     ": ", error->message);
    } else {
        const match::expr::Value& result =
            std::get<match::expr::Value>(evaluated);
        nlohmann::json value;
        bool bound = false;
        if (const auto* flag = std::get_if<bool>(&result)) {
            value = *flag;
            bound = true;
        } else if (const auto* number = std::get_if<int64_t>(&result)) {
            value = *number;
            bound = true;
        } else if (const auto* number = std::get_if<double>(&result)) {
            value = *number;
            bound = true;
        } else if (const auto* text = std::get_if<std::string>(&result)) {
            value = *text;
            bound = true;
        } else if (const auto* members =
                       std::get_if<std::set<std::string>>(&result)) {
            value = *members;
            bound = true;
        } else if (const auto* ref =
                       std::get_if<match::expr::EntityRef>(&result)) {
            const std::optional<ecs::Entity> entity = context.ToEntity(*ref);
            if (entity.has_value()) {
                value = ops::EntityFactJson(*entity,
                                            match::expr::TypeName(ref->kind));
                bound = true;
            }
        } else {
            // INFO: a selector set has no fact encoding that the evaluator can
            //       read back, so it stays unbound instead of binding a value
            //       every later read would fail to decode.
            Logger::Warn("[Resolver] let '", node_id,
                         "' binds a selector set; it stays unbound");
        }
        if (bound) state.frame->BindFact(name, std::move(value));
    }
    const WalkCode pushed = PushRoute(state, node, "next", stack);
    if (pushed == WalkCode::kError) return pushed;
    return WalkCode::kContinue;
}

// --- budgets and events ----------------------------------------------------

ResolveStatus Resolver::Abort(WalkState& state, const std::string& node) {
    ResolveResult& result = *state.result;
    result.aborted = true;
    result.aborted_mod = state.mod_id;
    result.aborted_node = node;
    result.status = ResolveStatus::kAborted;

    AppendEvent(state, nlohmann::json{{"type", "chain_aborted"},
                                      {"mod", state.mod_id},
                                      {"node", node}});
    Logger::Error("[Resolver] chain budget ", config_.chain_budget,
                  " exceeded for mod '", state.mod_id, "' at node '", node,
                  "'");

    if (!state.mod_id.empty() && event_bus_.NoteChainAbort(state.mod_id)) {
        result.disarmed = true;
        AppendEvent(state, nlohmann::json{{"type", "mod_disarmed"},
                                          {"mod", state.mod_id}});
        Logger::Error("[Resolver] mod '", state.mod_id, "' disarmed");
    }
    return ResolveStatus::kAborted;
}

void Resolver::AppendEvent(WalkState& state,
                           const nlohmann::json& event) {
    // INFO: the event budget drops only droppable (signal-class) events;
    //       state-changing events are never dropped.
    if (budgets_.events >= config_.event_budget
        && IsDroppableEvent(event)) {
        Logger::Warn("[Resolver] event budget ", config_.event_budget,
                     " reached; dropping signal event");
        return;
    }
    ++budgets_.events;
    nlohmann::json stamped = event;
    ops::StampCausalFrame(store_, state.frame->causal, stamped);
    state.result->events.push_back(std::move(stamped));
}

bool Resolver::IsDroppableEvent(const nlohmann::json& event) {
    if (!event.is_object()) return false;
    if (event.value("droppable", false)) return true;
    std::string type = event.value("type", std::string());
    if (type.empty()) type = event.value("kind", std::string());
    return type == "emit_signal" || type == "signal";
}

bool Resolver::ApplyMustApply(ResolveResult& result, bool requested) {
    if (!requested) {
        result.must_apply = false;
        return false;
    }
    if (budgets_.must_apply_depth >= config_.must_apply_cap) {
        Logger::Warn("[Resolver] must-apply depth cap ",
                     config_.must_apply_cap,
                     " reached; treating as non-must-apply");
        result.must_apply = false;
        return false;
    }
    ++budgets_.must_apply_depth;
    result.must_apply = true;
    return true;
}

void Resolver::ReleaseMustApply(bool applied) {
    if (applied && budgets_.must_apply_depth > 0) {
        --budgets_.must_apply_depth;
    }
}

}  // namespace match::resolver
