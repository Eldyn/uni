#include <match/modload/step_compiler.hpp>

#include <match/expr/checker.hpp>
#include <match/expr/parser.hpp>
#include <match/modload/step_catalogue.hpp>
#include <match/modload/vocabulary.hpp>

#include <algorithm>
#include <array>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace match::modload {
namespace {

using match::expr::Diagnostic;
using nlohmann::json;

/** @brief Where one step sits: its node id and its own JSON pointer. */
struct StepSite {
    std::string id;
    std::string pointer;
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

    void Compile(const json& steps) { CompileList(steps, std::string()); }

    std::vector<Diagnostic> TakeDiagnostics() { return std::move(diagnostics_); }

    void Error(const std::string& pointer, std::string message) {
        diagnostics_.push_back(Diagnostic{file_, pointer, std::move(message), ""});
    }

private:
    void CollectList(const json& steps, const std::string& pointer);
    void CompileList(const json& steps, const std::string& next);
    void CompileStep(const json& step, const StepSite& site,
                     const std::string& next);
    std::optional<json> CompileArgument(const json& value,
                                        const StepArgument& spec,
                                        const std::string& node_id,
                                        const std::string& pointer);
    const StepSite* SiteOf(const json& step) const;
    void AddNode(json node) { graph_.nodes.push_back(std::move(node)); }

    BehaviorGraph& graph_;
    match::expr::Schema schema_;
    std::string file_;
    std::string pointer_;
    match::expr::GuardState guard_;
    std::vector<Diagnostic> diagnostics_;
    std::map<const json*, StepSite> sites_;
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
        sites_[&step] = StepSite{"s" + std::to_string(next_id_++), step_pointer};
        if (!step.is_object() || step.size() != 1) {
            Error(step_pointer, "a step is an object with one verb key");
            continue;
        }
        const json& body = step.begin().value();
        if (!body.is_object()) continue;
        const std::string body_pointer =
            Pointer(step_pointer, step.begin().key());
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
                const auto inner = branch.is_object()
                                       ? branch.find("steps")
                                       : branch.end();
                if (inner == branch.end()) {
                    Error(branch_pointer,
                          "a branch is an object with a steps array");
                    continue;
                }
                CollectList(*inner, Pointer(branch_pointer, "steps"));
            }
        }
    }
}

const StepSite* Compiler::SiteOf(const json& step) const {
    const auto found = sites_.find(&step);
    return found == sites_.end() ? nullptr : &found->second;
}

void Compiler::CompileList(const json& steps, const std::string& next) {
    if (!steps.is_array()) return;  // Collect reported the shape.
    for (std::size_t index = 0; index < steps.size(); ++index) {
        const json& step = steps[index];
        const StepSite* site = SiteOf(step);
        if (site == nullptr) continue;  // Collect walked every step.
        std::string next_id = next;
        if (index + 1 < steps.size()) {
            const StepSite* following = SiteOf(steps[index + 1]);
            if (following != nullptr) next_id = following->id;
        }
        CompileStep(step, *site, next_id);
    }
}

void Compiler::CompileStep(const json& step, const StepSite& site,
                           const std::string& next) {
    if (!step.is_object() || step.size() != 1) return;  // Collect reported it.
    const std::string verb = step.begin().key();
    const std::string step_pointer = Pointer(site.pointer, verb);
    const StepSignature* signature = FindStep(verb);
    if (signature == nullptr) {
        Error(step_pointer, "unknown step verb '" + verb + "'");
        return;
    }
    const json& body = step.begin().value();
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
            match::expr::CheckParsedAssignment(*parsed.assignment, schema_,
                                               file_, step_pointer, guard_);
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
    if (signature->kind != StepKind::kOp) {
        Error(step_pointer, "step verb '" + verb + "' is not compiled yet");
        return;
    }
    if (!body.is_object()) {
        Error(step_pointer, "step '" + verb + "' takes an object of arguments");
        return;
    }
    json args = json::object();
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
                            Pointer(step_pointer, spec.name));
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
    for (const auto& [name, value] : signature->fixed_args) {
        args[name] = value;
    }
    json node =
        json{{"id", site.id}, {"op", signature->runtime_op}, {"args", args}};
    if (!next.empty()) node["next"] = next;
    AddNode(std::move(node));
}

std::optional<json> Compiler::CompileArgument(const json& value,
                                              const StepArgument& spec,
                                              const std::string& node_id,
                                              const std::string& pointer) {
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
        match::expr::CheckParsedExpression(*parsed.root, schema_,
                                           ExpectedType(spec.type), file_,
                                           pointer, guard_);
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
                               const match::expr::GuardState& initial) {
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
    compiler.Compile(steps);
    result.diagnostics = compiler.TakeDiagnostics();
    result.graph.raw = json{{"nodes", result.graph.nodes}};
    return result;
}

}  // namespace match::modload
