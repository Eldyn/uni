#include <match/modload/step_compiler.hpp>

#include <match/expr/checker.hpp>
#include <match/expr/parser.hpp>
#include <match/modload/step_catalogue.hpp>
#include <match/modload/step_weight.hpp>
#include <match/modload/vocabulary.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace match::modload {
namespace {

using match::expr::Diagnostic;
using nlohmann::json;

}  // namespace

std::string StepIdViolation(const std::string& id) {
    if (id.empty() || id.size() > 32) {
        return "step id must hold 1-32 characters";
    }
    if (id.find('#') != std::string::npos
        || id.find('.') != std::string::npos) {
        return "step id '" + id
               + "' is reserved: the '#when', '#let' and '#arg.*' shapes name "
                 "compiler keys";
    }
    for (unsigned char c : id) {
        if (!(std::islower(c) || std::isdigit(c) || c == '_')) {
            return "step id '" + id + "' must match [a-z0-9_]+ (1-32)";
        }
    }
    /* INFO: the reserved shape is `s` followed by digits only. A bare `s` is
     *       reserved too (the schema uses the same `s[0-9]*` rule), so the
     *       loader and the contract reject the same ids. */
    if (id.front() == 's'
        && std::all_of(id.begin() + 1, id.end(),
                       [](unsigned char c) { return std::isdigit(c); })) {
        return "step id '" + id
               + "' is reserved: 's<N>' ids belong to the compiler";
    }
    return {};
}

namespace {

/** @brief Where one step sits: its node id, entry node and JSON pointer. */
struct StepSite {
    std::string id;     /**< Public node id; a step `id` when authored. */
    std::string pointer;
    std::string entry;  /**< First node to run: the guard when guarded. */
};

/**
 * @brief One nested step-list shape a flow step may carry.
 *
 * `branches` is not a list of steps itself: it is a list of objects that each
 * hold a `steps` array.
 */
struct NestedStepKey {
    std::string_view key;
    bool branches = false;
};

/**
 * @brief Every nested step-list shape, in traversal order.
 *
 * One table feeds the single traversal that counts, ids and locates steps, so
 * the three can never disagree about which arrays hold steps.
 */
constexpr std::array kNestedStepKeys{
    NestedStepKey{"then"},
    NestedStepKey{"else"},
    NestedStepKey{"branches", true},
    NestedStepKey{"if_nobody_responds"},
    NestedStepKey{"if_someone_responds"},
};

std::string Pointer(std::string_view base, std::string_view token) {
    return match::expr::AppendPointerToken(base, token);
}

/** @brief The empty step list an omitted `then`, `else` or `steps` means. */
const json kEmptySteps = json::array();

/**
 * @brief True when `name` is a binding the expression parser can read as
 *        `$name`.
 *
 * Mirrors the lexer's identifier rule (`[a-z_][a-z0-9_]*`); an uppercase or
 * spaced name would bind a fact no expression can reference.
 */
bool IsBindingName(const std::string& name) {
    const auto start = [](char character) {
        return (character >= 'a' && character <= 'z') || character == '_';
    };
    const auto rest = [](char character) {
        return (character >= 'a' && character <= 'z')
               || (character >= '0' && character <= '9') || character == '_';
    };
    if (name.empty() || !start(name.front())) return false;
    return std::all_of(name.begin() + 1, name.end(), rest);
}

/** @brief The checked type the checker is asked to enforce for a declared arg. */
std::optional<match::expr::Type> ExpectedType(ArgType type) {
    using match::expr::Type;
    switch (type) {
        case ArgType::kInt:
            return Type::kInt;
        case ArgType::kNumber:
            return Type::kFloat;
        case ArgType::kBool:
            return Type::kBool;
        case ArgType::kString:
            return Type::kString;
        default:
            return std::nullopt;
    }
}

/**
 * @brief True when a checked expression of `type` can stand in for `declared`.
 *
 * An expression only ever yields a value expression type; an argument that
 * needs a JSON object, array, condition, duration or roll spec cannot be
 * written as an expression, so it rejects one outright instead of silently
 * accepting a mistyped literal.
 */
bool ExpressionFits(ArgType declared, match::expr::Type type) {
    using match::expr::Type;
    switch (declared) {
        case ArgType::kInt:
            return type == Type::kInt;
        case ArgType::kNumber:
            return type == Type::kInt || type == Type::kFloat;
        case ArgType::kBool:
            return type == Type::kBool;
        case ArgType::kString:
        case ArgType::kEnum:
        case ArgType::kKindRef:
        case ArgType::kStatusRef:
        case ArgType::kTagRef:
        case ArgType::kRestrictionRef:
        case ArgType::kNodeRef:
        case ArgType::kChoiceSpec:
        case ArgType::kStackPolicy:
        case ArgType::kComparison:
        case ArgType::kZone:
        case ArgType::kPileRef:
        case ArgType::kTableRef:
        case ArgType::kEventRef:
        case ArgType::kBindingName:
            return type == Type::kString;
        case ArgType::kSelector:
            return type == Type::kSeat || type == Type::kSeatSet
                   || type == Type::kCard || type == Type::kCardSet;
        case ArgType::kObject:
        case ArgType::kArray:
        case ArgType::kAspectMask:
        case ArgType::kCondition:
        case ArgType::kRollSpec:
        case ArgType::kRestrictionEntry:
        case ArgType::kDuration:
            return false;
        case ArgType::kAny:
            return true;
    }
    return false;
}

bool LiteralMatches(ArgType type, const json& value) {
    switch (type) {
        case ArgType::kInt:
            return value.is_number_integer();
        case ArgType::kNumber:
            return value.is_number();
        case ArgType::kBool:
            return value.is_boolean();
        case ArgType::kString:
        case ArgType::kEnum:
        case ArgType::kKindRef:
        case ArgType::kStatusRef:
        case ArgType::kTagRef:
        case ArgType::kRestrictionRef:
        case ArgType::kNodeRef:
        case ArgType::kChoiceSpec:
        case ArgType::kStackPolicy:
        case ArgType::kComparison:
        case ArgType::kZone:
        case ArgType::kPileRef:
        case ArgType::kTableRef:
        case ArgType::kEventRef:
        case ArgType::kBindingName:
        case ArgType::kSelector:
            return value.is_string();
        case ArgType::kObject:
        case ArgType::kCondition:
        case ArgType::kRollSpec:
        case ArgType::kRestrictionEntry:
            return value.is_object();
        case ArgType::kArray:
        case ArgType::kAspectMask:
            return value.is_array();
        case ArgType::kDuration:
            return value.is_object() || value.is_array();
        case ArgType::kAny:
            return true;
    }
    return false;
}

/**
 * @brief True when a constant enum expression names an allowed token.
 *
 * A non-literal expression resolves at run time, so only a literal string is
 * checked here; the declared type check has already rejected a literal of any
 * other type.
 */
bool EnumTokenAllowed(const StepArgument& spec, const match::expr::Node& root) {
    if (root.kind != match::expr::NodeKind::kLiteral) return true;
    const std::string* token = std::get_if<std::string>(&root.literal);
    if (token == nullptr) return true;
    return std::find(spec.enum_values.begin(), spec.enum_values.end(), *token)
           != spec.enum_values.end();
}

class Compiler {
public:
    Compiler(BehaviorGraph& graph, match::expr::Schema schema,
             std::string file, std::string pointer,
             match::expr::GuardState guard)
        : graph_(graph), schema_(std::move(schema)), file_(std::move(file)),
          pointer_(std::move(pointer)), guard_(std::move(guard)) {}

    /** @brief Ids every step, records its pointer and checks the shapes. */
    void Collect(const json& steps) { CollectList(steps, pointer_); }

    std::size_t StepCount() const { return sites_.size(); }

    void Compile(const json& steps, std::string_view next = {}) {
        /* INFO: the top-level step entries, in source order, are what a step
         *       mutation uses to find a step's continuation. Nested steps are
         *       not chain entries: their fall-through is the enclosing list's
         *       next node, which the step itself records. */
        if (steps.is_array()) {
            for (const json& step : steps) {
                const StepSite* site = SiteOf(step);
                if (site != nullptr) graph_.step_chain.push_back(site->entry);
            }
        }
        CompileList(steps, std::string(next), guard_, schema_);
    }

    std::vector<Diagnostic> TakeDiagnostics() { return std::move(diagnostics_); }

    void Error(const std::string& pointer, std::string message) {
        diagnostics_.push_back(Diagnostic{file_, pointer, std::move(message), ""});
    }

private:
    void CollectList(const json& steps, const std::string& pointer);
    void CompileList(const json& steps, const std::string& next,
                     match::expr::GuardState& guard,
                     match::expr::Schema& schema);
    void CompileStep(const json& step, const StepSite& site,
                     const std::string& next, match::expr::GuardState& guard,
                     match::expr::Schema& schema);
    std::optional<json> CompileArgument(const json& value,
                                        const StepArgument& spec,
                                        const std::string& node_id,
                                        const std::string& pointer,
                                        const match::expr::GuardState& guard,
                                        const match::expr::Schema& schema);
    const StepSite* SiteOf(const json& step) const;
    void AddNode(json node) { graph_.nodes.push_back(std::move(node)); }

    BehaviorGraph& graph_;
    match::expr::Schema schema_;
    std::string file_;
    std::string pointer_;
    match::expr::GuardState guard_;
    std::vector<Diagnostic> diagnostics_;
    std::map<const json*, StepSite> sites_;
    std::set<std::string> declared_ids_;
    int next_id_ = 0;
};

void Compiler::CollectList(const json& steps, const std::string& pointer) {
    if (!steps.is_array()) {
        Error(pointer, "steps must be an array");
        return;
    }
    for (std::size_t index = 0; index < steps.size(); ++index) {
        const json& step = steps[index];
        const std::string step_pointer =
            Pointer(pointer, std::to_string(index));
        std::string site_id = "s" + std::to_string(next_id_++);
        if (!step.is_object()) {
            sites_[&step] = StepSite{site_id, step_pointer, site_id};
            Error(step_pointer, "a step must be an object");
            continue;
        }
        const auto authored = step.find("id");
        if (authored != step.end()) {
            if (!authored->is_string()) {
                Error(Pointer(step_pointer, "id"), "step 'id' must be a string");
            } else {
                const std::string requested = authored->get<std::string>();
                const std::string violation = StepIdViolation(requested);
                if (!violation.empty()) {
                    Error(Pointer(step_pointer, "id"), violation);
                } else if (!declared_ids_.insert(requested).second) {
                    Error(Pointer(step_pointer, "id"),
                          "duplicate step id '" + requested
                              + "'; step ids must be unique per rule");
                } else {
                    site_id = requested;
                }
            }
        }
        std::string verb;
        std::size_t verb_count = 0;
        for (auto it = step.begin(); it != step.end(); ++it) {
            if (it.key() == "id" || it.key() == "when") continue;
            verb = it.key();
            ++verb_count;
        }
        const std::string entry =
            step.contains("when") ? site_id + "#guard" : site_id;
        sites_[&step] = StepSite{site_id, step_pointer, entry};
        if (verb_count != 1) {
            Error(step_pointer,
                  "a step is an object with one verb key and optional "
                  "'id'/'when'");
            continue;
        }
        const json& body = step[verb];
        if (!body.is_object()) continue;
        const std::string body_pointer = Pointer(step_pointer, verb);
        for (const NestedStepKey& nested : kNestedStepKeys) {
            const auto found = body.find(nested.key);
            if (found == body.end()) continue;
            const std::string nested_pointer = Pointer(body_pointer, nested.key);
            if (!nested.branches) {
                CollectList(*found, nested_pointer);
                continue;
            }
            if (!found->is_array()) {
                Error(nested_pointer,
                      "'" + std::string(nested.key)
                          + "' must be an array of step lists");
                continue;
            }
            for (std::size_t branch_index = 0; branch_index < found->size();
                 ++branch_index) {
                const json& branch = (*found)[branch_index];
                const std::string branch_pointer =
                    Pointer(nested_pointer, std::to_string(branch_index));
                if (!branch.is_object()) {
                    Error(branch_pointer,
                          "a branch is an object with a steps array");
                    continue;
                }
                const auto inner = branch.find("steps");
                if (inner == branch.end()) continue;  // An omitted list is empty.
                CollectList(*inner, Pointer(branch_pointer, "steps"));
            }
        }
    }
}

const StepSite* Compiler::SiteOf(const json& step) const {
    const auto found = sites_.find(&step);
    return found == sites_.end() ? nullptr : &found->second;
}

void Compiler::CompileList(const json& steps, const std::string& next,
                           match::expr::GuardState& guard,
                           match::expr::Schema& schema) {
    if (!steps.is_array()) return;  // Collect reported the shape.
    for (std::size_t index = 0; index < steps.size(); ++index) {
        const json& step = steps[index];
        const StepSite* site = SiteOf(step);
        if (site == nullptr) continue;  // Collect walked every step.
        std::string next_id = next;
        if (index + 1 < steps.size()) {
            const StepSite* following = SiteOf(steps[index + 1]);
            if (following != nullptr) next_id = following->entry;
        }
        CompileStep(step, *site, next_id, guard, schema);
    }
}

void Compiler::CompileStep(const json& step, const StepSite& site,
                           const std::string& next,
                           match::expr::GuardState& guard,
                           match::expr::Schema& schema) {
    if (!step.is_object()) return;  // Collect reported it.
    std::string verb;
    for (auto it = step.begin(); it != step.end(); ++it) {
        if (it.key() == "id" || it.key() == "when") continue;
        verb = it.key();
        break;
    }
    if (verb.empty()) return;  // Collect reported the shape.
    const std::string step_pointer = Pointer(site.pointer, verb);

    /* INFO: a step-level `when` guards this step and its children only; it is
     *       compiled as a branch node in front of the verb node, so the public
     *       step id stays on the verb and a mutation by id keeps the guard. */
    match::expr::GuardState step_guard = guard;
    if (step.contains("when")) {
        const match::expr::ConditionParseResult parsed =
            match::expr::ParseCondition(step["when"], file_,
                                        Pointer(site.pointer, "when"));
        for (const Diagnostic& diagnostic : parsed.diagnostics) {
            Error(diagnostic.pointer, diagnostic.message);
        }
        if (!parsed.condition.has_value()) return;
        const match::expr::ConditionCheckResult checked =
            match::expr::CheckCondition(*parsed.condition, schema, file_,
                                        Pointer(site.pointer, "when"));
        for (const Diagnostic& diagnostic : checked.diagnostics) {
            Error(diagnostic.pointer, diagnostic.message);
        }
        if (!checked.diagnostics.empty()) return;
        graph_.conditions[site.id + "#when"] = *parsed.condition;
        step_guard.bound.insert(checked.bound_when_true.begin(),
                                checked.bound_when_true.end());
        json cases = json::array();
        cases.push_back(
            json{{"when_key", site.id + "#when"}, {"next", site.id}});
        AddNode(json{{"id", site.entry}, {"cases", cases}, {"else", next}});
    }

    const StepSignature* signature = FindStep(verb);
    if (signature == nullptr) {
        Error(step_pointer, "unknown step verb '" + verb + "'");
        return;
    }
    const json& body = step[verb];
    if (signature->kind == StepKind::kSet) {
        if (!body.is_string()) {
            Error(step_pointer, "step 'set' takes an assignment string");
            return;
        }
        const std::string source = body.get<std::string>();
        match::expr::AssignmentResult parsed =
            match::expr::ParseAssignment(source);
        if (parsed.error) {
            Error(step_pointer, match::expr::FormatParseError(*parsed.error));
            return;
        }
        const std::vector<Diagnostic> diagnostics =
            match::expr::CheckParsedAssignment(*parsed.assignment, schema,
                                               file_, step_pointer, step_guard);
        for (const Diagnostic& diagnostic : diagnostics) {
            Error(step_pointer, diagnostic.message);
        }
        if (!diagnostics.empty()) return;
        graph_.assignments[site.id + "#set"] = std::make_shared<
            const match::expr::Assignment>(std::move(*parsed.assignment));
        json node = json{{"id", site.id}, {"set", source},
                         {"set_key", site.id + "#set"}};
        if (!next.empty()) node["next"] = next;
        AddNode(std::move(node));
        return;
    }
    if (signature->kind == StepKind::kOpenWindow) {
        if (!body.is_object() || !body.contains("responders")
            || !body["responders"].is_string()) {
            Error(Pointer(step_pointer, "responders"),
                  "step 'open_window' requires a 'responders' selector");
            return;
        }
        const std::string responders_source =
            body["responders"].get<std::string>();
        constexpr std::array<std::string_view, 10> kKnownWindowKeys{
            "responders", "respond_with", "accepts", "duration_ms", "reopen",
            "hold_turn", "deflect", "if_nobody_responds",
            "if_someone_responds", "kind"};
        for (auto it = body.begin(); it != body.end(); ++it) {
            if (std::find(kKnownWindowKeys.begin(), kKnownWindowKeys.end(),
                          it.key())
                != kKnownWindowKeys.end()) {
                continue;
            }
            Error(Pointer(step_pointer, it.key()),
                  "unknown argument '" + it.key()
                      + "' for step 'open_window'");
            return;
        }
        match::expr::ParseResult responders_parsed =
            match::expr::ParseExpression(responders_source);
        if (responders_parsed.error) {
            Error(Pointer(step_pointer, "responders"),
                  match::expr::FormatParseError(*responders_parsed.error));
            return;
        }
        const match::expr::CheckResult responders_checked =
            match::expr::CheckParsedExpression(
                *responders_parsed.root, schema, std::nullopt, file_,
                Pointer(step_pointer, "responders"), step_guard);
        for (const Diagnostic& diagnostic : responders_checked.diagnostics) {
            Error(Pointer(step_pointer, "responders"), diagnostic.message);
        }
        if (!responders_checked.diagnostics.empty()) return;
        const match::expr::Type responder_type = *responders_checked.type;
        if (responder_type != match::expr::Type::kSeat
            && responder_type != match::expr::Type::kSeatSet) {
            Error(Pointer(step_pointer, "responders"),
                  "window responders must select a seat or a seat set");
            return;
        }
        graph_.expressions[site.id + "#arg.responders"] =
            std::shared_ptr<const match::expr::Node>(
                std::move(responders_parsed.root));
        json window =
            json{{"responders", json{{"$expression", responders_source}}},
                 {"filter_digest", "response"}};
        if (body.contains("kind")) {
            const json& kind = body["kind"];
            if (!kind.is_string()
                || !IsValidWindowKind(kind.get<std::string>())) {
                Error(Pointer(step_pointer, "kind"),
                      "window kind must match ^[a-z0-9_:.-]{1,32}$");
                return;
            }
            window["kind"] = kind;
        }
        if (body.contains("respond_with")) {
            window["respond_with"] = body["respond_with"];
        }
        if (body.contains("accepts")) {
            const json& accepts = body["accepts"];
            const bool explicit_expression =
                accepts.is_object() && accepts.size() == 1
                && accepts.contains("expression")
                && accepts["expression"].is_string();
            if (!accepts.is_string() && !explicit_expression) {
                Error(Pointer(step_pointer, "accepts"),
                      "window accepts must be an expression string or "
                      "{\"expression\": \"...\"}");
                return;
            }
            const std::string source =
                explicit_expression ? accepts["expression"].get<std::string>()
                                    : accepts.get<std::string>();
            match::expr::ParseResult parsed =
                match::expr::ParseExpression(source);
            if (parsed.error) {
                Error(Pointer(step_pointer, "accepts"),
                      match::expr::FormatParseError(*parsed.error));
                return;
            }
            match::expr::Schema response_schema = schema;
            response_schema.variables["responder"] =
                match::expr::VariableInfo{match::expr::Type::kSeat, false};
            response_schema.variables["response"] =
                match::expr::VariableInfo{match::expr::Type::kCard, false};
            match::expr::GuardState response_guard = step_guard;
            response_guard.bound.insert("responder");
            response_guard.bound.insert("response");
            const match::expr::CheckResult checked =
                match::expr::CheckParsedExpression(
                    *parsed.root, response_schema, match::expr::Type::kBool,
                    file_, Pointer(step_pointer, "accepts"), response_guard);
            for (const Diagnostic& diagnostic : checked.diagnostics) {
                Error(Pointer(step_pointer, "accepts"), diagnostic.message);
            }
            if (!checked.diagnostics.empty()) return;
            graph_.expressions[site.id + "#arg.accepts"] =
                std::shared_ptr<const match::expr::Node>(
                    std::move(parsed.root));
            window["accepts"] = json{{"$expression", source}};
            window["accepts_key"] = site.id + "#arg.accepts";
        }
        for (const char* flag : {"hold_turn", "deflect", "reopen"}) {
            if (!body.contains(flag)) continue;
            if (!body[flag].is_boolean()) {
                Error(Pointer(step_pointer, flag),
                      std::string("window ") + flag + " must be a boolean");
                return;
            }
            window[flag] = body[flag];
        }
        if (body.contains("duration_ms")) {
            const json& duration = body["duration_ms"];
            const bool explicit_expression =
                duration.is_object() && duration.size() == 1
                && duration.contains("expression")
                && duration["expression"].is_string();
            if (duration.is_number_integer()
                && duration.get<int64_t>() >= 0) {
                window["duration_ms"] = duration;
            } else if (duration.is_string() || explicit_expression) {
                const std::string source =
                    explicit_expression
                        ? duration["expression"].get<std::string>()
                        : duration.get<std::string>();
                match::expr::ParseResult parsed =
                    match::expr::ParseExpression(source);
                if (parsed.error) {
                    Error(Pointer(step_pointer, "duration_ms"),
                          match::expr::FormatParseError(*parsed.error));
                    return;
                }
                const match::expr::CheckResult checked =
                    match::expr::CheckParsedExpression(
                        *parsed.root, schema, match::expr::Type::kInt, file_,
                        Pointer(step_pointer, "duration_ms"), step_guard);
                for (const Diagnostic& diagnostic : checked.diagnostics) {
                    Error(Pointer(step_pointer, "duration_ms"),
                          diagnostic.message);
                }
                if (!checked.diagnostics.empty()) return;
                graph_.expressions[site.id + "#arg.duration_ms"] =
                    std::shared_ptr<const match::expr::Node>(
                        std::move(parsed.root));
                window["duration_ms"] = json{{"$expression", source}};
            } else {
                Error(Pointer(step_pointer, "duration_ms"),
                      "duration_ms must be a non-negative integer or an "
                      "expression");
                return;
            }
        }
        const json& nobody = body.contains("if_nobody_responds")
                                 ? body["if_nobody_responds"]
                                 : kEmptySteps;
        const json& someone = body.contains("if_someone_responds")
                                  ? body["if_someone_responds"]
                                  : kEmptySteps;
        if (!nobody.is_array() || !someone.is_array()) {
            Error(step_pointer,
                  "if_nobody_responds/if_someone_responds must be arrays");
            return;
        }
        const auto entry = [this](const json& steps,
                                  const std::string& fallback) {
            if (steps.empty()) return fallback;
            const StepSite* first = SiteOf(steps.front());
            return first == nullptr ? fallback : first->entry;
        };
        const std::string nobody_entry = entry(nobody, next);
        const std::string someone_entry = entry(someone, next);
        json node = json{{"id", site.id}, {"window", window}};
        if (!nobody_entry.empty()) node["default"] = nobody_entry;
        // INFO: a winning responder always routes through `on_response`, even
        //       when the branch is empty: the empty route means stop and must
        //       not fall back to the nobody branch.
        node["on_response"] = json{{"response", someone_entry}};
        AddNode(std::move(node));

        // INFO: the responder route is its own scope: `$responder` and
        //       `$response` bind only inside `if_someone_responds`, so a
        //       sibling step cannot read them.
        match::expr::Schema nobody_schema = schema;
        match::expr::GuardState nobody_guard = step_guard;
        CompileList(nobody, next, nobody_guard, nobody_schema);
        match::expr::Schema responder_schema = schema;
        responder_schema.variables["responder"] =
            match::expr::VariableInfo{match::expr::Type::kSeat, false};
        responder_schema.variables["response"] =
            match::expr::VariableInfo{match::expr::Type::kCard, false};
        match::expr::GuardState responder_guard = step_guard;
        responder_guard.bound.insert("responder");
        responder_guard.bound.insert("response");
        CompileList(someone, next, responder_guard, responder_schema);
        return;
    }
    if (signature->kind == StepKind::kIf) {
        if (!body.is_object()) {
            Error(step_pointer, "step 'if' takes an object");
            return;
        }
        if (!body.contains("when")) {
            Error(step_pointer, "step 'if' requires 'when'");
            return;
        }
        const match::expr::ConditionParseResult parsed =
            match::expr::ParseCondition(body["when"], file_,
                                        Pointer(step_pointer, "when"));
        for (const Diagnostic& diagnostic : parsed.diagnostics) {
            Error(diagnostic.pointer, diagnostic.message);
        }
        if (!parsed.condition.has_value()) return;
        const match::expr::ConditionCheckResult checked =
            match::expr::CheckCondition(*parsed.condition, schema, file_,
                                        Pointer(step_pointer, "when"));
        for (const Diagnostic& diagnostic : checked.diagnostics) {
            Error(diagnostic.pointer, diagnostic.message);
        }
        if (!checked.diagnostics.empty()) return;
        graph_.conditions[site.id + "#when"] = *parsed.condition;
        const json& then_steps =
            body.contains("then") ? body["then"] : kEmptySteps;
        const json& else_steps =
            body.contains("else") ? body["else"] : kEmptySteps;
        if (!then_steps.is_array() || !else_steps.is_array()) {
            Error(step_pointer, "step 'if' then/else must be arrays");
            return;
        }
        const auto entry = [this](const json& steps,
                                  const std::string& fallback) {
            if (steps.empty()) return fallback;
            const StepSite* first = SiteOf(steps.front());
            return first == nullptr ? fallback : first->entry;
        };
        const std::string then_entry = entry(then_steps, next);
        const std::string else_entry = entry(else_steps, next);
        json cases = json::array();
        cases.push_back(
            json{{"when_key", site.id + "#when"}, {"next", then_entry}});
        // INFO: `when_source` retains the authored condition so a mutation's
        //       `$replaced.when` can copy it; the Resolver reads `when_key`.
        AddNode(json{{"id", site.id},
                     {"cases", cases},
                     {"else", else_entry},
                     {"when_source", body["when"]}});
        // INFO: each branch is its own scope: a `let` inside one branch binds
        //       only the steps that follow it in that branch. A `when` that is
        //       true guarantees the variables it narrowed, so `then` may read
        //       them (the same rule the rule-level `when` follows).
        match::expr::GuardState then_guard = step_guard;
        then_guard.bound.insert(checked.bound_when_true.begin(),
                              checked.bound_when_true.end());
        match::expr::GuardState else_guard = step_guard;
        match::expr::Schema then_schema = schema;
        match::expr::Schema else_schema = schema;
        CompileList(then_steps, next, then_guard, then_schema);
        CompileList(else_steps, next, else_guard, else_schema);
        return;
    }
    if (signature->kind == StepKind::kRandomize) {
        if (!body.is_object() || !body.contains("branches")
            || !body["branches"].is_array()) {
            Error(step_pointer, "step 'randomize' requires a 'branches' array");
            return;
        }
        if (body["branches"].empty()) {
            Error(step_pointer,
                  "step 'randomize' requires at least one branch");
            return;
        }
        std::vector<const json*> branch_lists;
        json branches = json::array();
        int64_t total_weight = 0;
        bool weight_overflow = false;
        std::size_t branch_index = 0;
        for (const json& branch : body["branches"]) {
            const std::string branch_pointer = Pointer(
                Pointer(step_pointer, "branches"), std::to_string(branch_index));
            ++branch_index;
            int64_t weight = 0;
            if (!PositiveWeight(branch, weight)) {
                Error(branch_pointer,
                      "each randomize branch needs a positive weight");
                continue;
            }
            const json& branch_steps =
                branch.contains("steps") ? branch["steps"] : kEmptySteps;
            if (!branch_steps.is_array()) {
                Error(branch_pointer, "randomize branch steps must be an array");
                continue;
            }
            if (weight > std::numeric_limits<int64_t>::max() - total_weight) {
                weight_overflow = true;
            } else {
                total_weight += weight;
            }
            const StepSite* first =
                branch_steps.empty() ? nullptr : SiteOf(branch_steps.front());
            const std::string entry = first == nullptr ? next : first->entry;
            branches.push_back(json{{"weight", weight}, {"next", entry}});
            branch_lists.push_back(&branch_steps);
        }
        if (weight_overflow) {
            Error(step_pointer, "randomize weights overflow a 64-bit total");
        }
        if (branches.empty()) return;
        AddNode(json{{"id", site.id}, {"randomize", branches}});
        for (const json* branch_steps : branch_lists) {
            match::expr::GuardState branch_guard = step_guard;
            match::expr::Schema branch_schema = schema;
            CompileList(*branch_steps, next, branch_guard, branch_schema);
        }
        return;
    }
    if (signature->kind == StepKind::kLet) {
        if (!body.is_object() || !body.contains("name")
            || !body["name"].is_string() || !body.contains("value")
            || !body["value"].is_string()) {
            Error(step_pointer,
                  "step 'let' requires string 'name' and 'value'");
            return;
        }
        const std::string name = body["name"].get<std::string>();
        if (!IsBindingName(name)) {
            Error(Pointer(step_pointer, "name"),
                  "step 'let' name must be a lowercase ASCII identifier the "
                  "expression parser can read as $name");
            return;
        }
        const auto rebound = schema.variables.find(name);
        if (rebound != schema.variables.end()
            && rebound->second.prompt_answer) {
            Error(Pointer(step_pointer, "name"),
                  "step 'let' cannot rebind the prompt answer '$" + name
                      + "'; a prompt answer is immutable for one rule run");
            return;
        }
        const std::string source = body["value"].get<std::string>();
        match::expr::ParseResult parsed =
            match::expr::ParseExpression(source);
        if (parsed.error) {
            Error(Pointer(step_pointer, "value"),
                  match::expr::FormatParseError(*parsed.error));
            return;
        }
        const match::expr::CheckResult checked =
            match::expr::CheckParsedExpression(
                *parsed.root, schema, std::nullopt, file_,
                Pointer(step_pointer, "value"), step_guard);
        for (const Diagnostic& diagnostic : checked.diagnostics) {
            Error(Pointer(step_pointer, "value"), diagnostic.message);
        }
        if (!checked.diagnostics.empty()) return;
        graph_.expressions[site.id + "#let"] =
            std::shared_ptr<const match::expr::Node>(std::move(parsed.root));
        // INFO: a `let` rebinds the name for the rest of its step list. The
        //       schema keeps the newest type, so a shadowed variable checks
        //       against the value this step binds.
        schema.variables[name] = match::expr::VariableInfo{*checked.type, false};
        guard.bound.insert(name);
        step_guard.bound.insert(name);
        // INFO: `value` retains the authored source for `$replaced.value`; the
        //       parsed expression lives in `expr_key`.
        json node = json{{"id", site.id},
                         {"let", {{"name", name},
                                  {"expr_key", site.id + "#let"},
                                  {"value", source}}}};
        if (!next.empty()) node["next"] = next;
        AddNode(std::move(node));
        return;
    }
    if (signature->kind != StepKind::kOp) {
        Error(step_pointer, "step verb '" + verb + "' is not compiled yet");
        return;
    }
    if (!body.is_object()) {
        Error(step_pointer, "step '" + verb + "' takes an object of arguments");
        return;
    }
    json args = json::object();
    if (verb == "emit_signal" && body.contains("name")
        && body["name"].is_string()
        && body["name"].get<std::string>().empty()) {
        Error(Pointer(step_pointer, "name"),
              "step 'emit_signal' requires a non-empty 'name'");
        return;
    }
    for (const StepArgument& spec : signature->args) {
        const auto found = body.find(spec.name);
        if (found == body.end()) {
            if (spec.required) {
                Error(Pointer(step_pointer, spec.name),
                      "step '" + verb + "' is missing required argument '"
                          + spec.name + "'");
            }
            continue;
        }
        const std::optional<json> compiled =
            CompileArgument(*found, spec, site.id,
                            Pointer(step_pointer, spec.name), step_guard, schema);
        if (!compiled.has_value()) continue;
        args[spec.runtime_name] = *compiled;
    }
    for (auto it = body.begin(); it != body.end(); ++it) {
        const bool known = std::any_of(
            signature->args.begin(), signature->args.end(),
            [&it](const StepArgument& spec) { return spec.name == it.key(); });
        if (!known) {
            Error(Pointer(step_pointer, it.key()),
                  "unknown argument '" + it.key() + "' for step '" + verb + "'");
        }
    }
    /* INFO: `draw_cards` draws either a static count or the target's
     *       accumulated debt. Exactly one form is allowed: a `from_debt` flag
     *       beside `count` is ambiguous, and `from_debt: false` with no count
     *       would leave no draw count at run time. */
    if (verb == "draw_cards") {
        const bool has_count = body.contains("count");
        const bool has_from_debt = body.contains("from_debt");
        if (has_count && has_from_debt) {
            Error(Pointer(step_pointer, "from_debt"),
                  "step 'draw_cards' takes 'count' or 'from_debt', not both");
            return;
        }
        if (!has_count && !has_from_debt) {
            Error(step_pointer,
                  "step 'draw_cards' requires 'count' or 'from_debt'");
            return;
        }
        if (has_from_debt) {
            const json& flag = body["from_debt"];
            if (flag.is_boolean() && !flag.get<bool>()) {
                Error(Pointer(step_pointer, "from_debt"),
                      "step 'draw_cards' 'from_debt' must be true; use 'count' "
                      "for a fixed draw");
                return;
            }
        }
    }
    for (const auto& [name, value] : signature->fixed_args) {
        args[name] = value;
    }
    json node =
        json{{"id", site.id}, {"op", signature->runtime_op}, {"args", args}};
    if (!next.empty()) node["next"] = next;
    AddNode(std::move(node));

    /* INFO: a prompt with an authored step id declares that id as a typed
     *       variable for the rest of its step list. A prompt without an id
     *       binds nothing, and a kind with no answer type (choose_card, ...)
     *       leaves the id unknown, so reading it fails at load. A prompt id is
     *       a new binding: it cannot shadow the event or an earlier step, and
     *       a later `let` cannot overwrite it (§5.8: the answer is immutable
     *       for one rule run). */
    if (signature->runtime_op == "prompt") {
        const auto authored = step.find("id");
        const auto kind = body.find("kind");
        if (authored != step.end() && authored->is_string()
            && authored->get<std::string>() == site.id
            && kind != body.end() && kind->is_string()) {
            if (const std::optional<match::expr::Type> answer =
                    PromptAnswerType(kind->get<std::string>());
                answer.has_value()) {
                if (schema.variables.count(site.id) != 0) {
                    Error(Pointer(site.pointer, "id"),
                          "prompt id '" + site.id
                              + "' is already bound by the event or an "
                                "earlier step");
                    return;
                }
                /* INFO: a step `when` can skip the prompt, so a guarded prompt
                 *       binds its answer only on the guard-true path; the read
                 *       that follows must guard it with `defined()`. */
                const bool guarded = step.contains("when");
                schema.variables[site.id] =
                    match::expr::VariableInfo{*answer, guarded, true};
                if (!guarded) guard.bound.insert(site.id);
            }
        }
    }
}

std::optional<json> Compiler::CompileArgument(
    const json& value, const StepArgument& spec, const std::string& node_id,
    const std::string& pointer, const match::expr::GuardState& guard,
    const match::expr::Schema& schema) {
    const bool explicit_expression =
        value.is_object() && value.size() == 1 && value.contains("expression")
        && value["expression"].is_string();
    if (!explicit_expression && !(spec.expression && value.is_string())) {
        if (!LiteralMatches(spec.type, value)) {
            Error(pointer, "argument '" + spec.name + "' has the wrong JSON type");
            return std::nullopt;
        }
        if (spec.type == ArgType::kEnum && value.is_string()
            && std::find(spec.enum_values.begin(), spec.enum_values.end(),
                         value.get<std::string>())
                   == spec.enum_values.end()) {
            Error(pointer,
                  "argument '" + spec.name + "' is not an allowed token");
            return std::nullopt;
        }
        return value;
    }

    const std::string source =
        explicit_expression ? value["expression"].get<std::string>()
                            : value.get<std::string>();
    match::expr::ParseResult parsed = match::expr::ParseExpression(source);
    if (parsed.error) {
        Error(pointer, match::expr::FormatParseError(*parsed.error));
        return std::nullopt;
    }
    const match::expr::CheckResult checked =
        match::expr::CheckParsedExpression(*parsed.root, schema,
                                           ExpectedType(spec.type), file_,
                                           pointer, guard);
    if (!checked.diagnostics.empty()) {
        for (const Diagnostic& diagnostic : checked.diagnostics) {
            Error(pointer, diagnostic.message);
        }
        return std::nullopt;
    }
    const match::expr::Type type = *checked.type;
    if (spec.type == ArgType::kSelector) {
        if (type != match::expr::Type::kSeat
            && type != match::expr::Type::kSeatSet
            && type != match::expr::Type::kCard
            && type != match::expr::Type::kCardSet) {
            Error(pointer, "argument '" + spec.name
                               + "' must select a seat or a card");
            return std::nullopt;
        }
    } else if (!ExpressionFits(spec.type, type)) {
        Error(pointer, "argument '" + spec.name
                           + "' cannot take an expression of type "
                           + match::expr::TypeName(type));
        return std::nullopt;
    }
    if (spec.type == ArgType::kEnum && !EnumTokenAllowed(spec, *parsed.root)) {
        Error(pointer, "argument '" + spec.name + "' is not an allowed token");
        return std::nullopt;
    }
    graph_.expressions[node_id + "#arg." + spec.runtime_name] =
        std::shared_ptr<const match::expr::Node>(std::move(parsed.root));
    return json{{"$expression", source}};
}

}  // namespace

StepCompileResult CompileSteps(const json& steps,
                               const match::expr::Schema& schema,
                               std::string_view file, std::string_view pointer,
                               const match::expr::GuardState& initial,
                               std::string_view next) {
    StepCompileResult result;
    if (!steps.is_array()) {
        result.diagnostics.push_back(Diagnostic{std::string(file),
                                                std::string(pointer),
                                                "steps must be an array", ""});
        return result;
    }
    Compiler compiler(result.graph, schema, std::string(file),
                      std::string(pointer), initial);
    compiler.Collect(steps);
    if (compiler.StepCount() > kMaximumRuleSteps) {
        result.diagnostics.push_back(Diagnostic{
            std::string(file), std::string(pointer),
            "rule has " + std::to_string(compiler.StepCount())
                + " steps; the maximum is "
                + std::to_string(kMaximumRuleSteps),
            ""});
        return result;
    }
    compiler.Compile(steps, next);
    result.diagnostics = compiler.TakeDiagnostics();
    result.graph.raw = json{{"nodes", result.graph.nodes}};
    return result;
}

}  // namespace match::modload
