#include <match/modload/step_compiler.hpp>

#include <match/expr/checker.hpp>
#include <match/expr/parser.hpp>
#include <match/modload/step_catalogue.hpp>
#include <match/modload/vocabulary.hpp>

#include <algorithm>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace match::modload {
namespace {

using match::expr::Diagnostic;
using nlohmann::json;

/** @brief The empty list a missing nested step array binds to by reference. */
const json kEmptySteps = json::array();

std::size_t CountSteps(const json& steps) {
    std::size_t total = 0;
    if (!steps.is_array()) return total;
    for (const json& step : steps) {
        ++total;
        if (!step.is_object() || step.size() != 1) continue;
        const json& body = step.begin().value();
        if (!body.is_object()) continue;
        if (body.contains("then")) total += CountSteps(body["then"]);
        if (body.contains("else")) total += CountSteps(body["else"]);
        if (body.contains("branches") && body["branches"].is_array()) {
            for (const json& branch : body["branches"]) {
                if (branch.is_object() && branch.contains("steps")) {
                    total += CountSteps(branch["steps"]);
                }
            }
        }
        if (body.contains("if_nobody_responds")) {
            total += CountSteps(body["if_nobody_responds"]);
        }
        if (body.contains("if_someone_responds")) {
            total += CountSteps(body["if_someone_responds"]);
        }
    }
    return total;
}

std::string Pointer(std::string_view base, const std::string& tail) {
    return match::expr::AppendPointerToken(base, tail);
}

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

class Compiler {
public:
    Compiler(BehaviorGraph& graph, match::expr::Schema schema,
             std::string file, std::string pointer)
        : graph_(graph), schema_(std::move(schema)), file_(std::move(file)),
          pointer_(std::move(pointer)) {}

    void AssignIds(const json& steps) {
        if (!steps.is_array()) return;
        for (const json& step : steps) {
            ids_[&step] = next_id_++;
            if (!step.is_object() || step.size() != 1) continue;
            const json& body = step.begin().value();
            if (!body.is_object()) continue;
            if (body.contains("then")) AssignIds(body["then"]);
            if (body.contains("else")) AssignIds(body["else"]);
            if (body.contains("branches") && body["branches"].is_array()) {
                for (const json& branch : body["branches"]) {
                    if (branch.is_object() && branch.contains("steps")) {
                        AssignIds(branch["steps"]);
                    }
                }
            }
            if (body.contains("if_nobody_responds")) {
                AssignIds(body["if_nobody_responds"]);
            }
            if (body.contains("if_someone_responds")) {
                AssignIds(body["if_someone_responds"]);
            }
        }
    }

    std::string CompileList(const json& steps, const std::string& next,
                            match::expr::GuardState& guard, int depth) {
        if (!steps.is_array()) {
            Error(pointer_, "steps must be an array");
            return next;
        }
        std::string entry = next;
        for (std::size_t index = 0; index < steps.size(); ++index) {
            const json& step = steps[index];
            const std::string id = "s" + std::to_string(ids_.at(&step));
            const std::string next_id =
                index + 1 < steps.size()
                    ? "s" + std::to_string(ids_.at(&steps[index + 1]))
                    : next;
            const std::string compiled =
                CompileStep(step, id, next_id, guard, depth);
            if (index == 0) entry = compiled;
        }
        return entry;
    }

    std::vector<Diagnostic> TakeDiagnostics() { return std::move(diagnostics_); }

    void Error(const std::string& pointer, std::string message) {
        diagnostics_.push_back(Diagnostic{file_, pointer, std::move(message), ""});
    }

private:
    std::string CompileStep(const json& step, const std::string& id,
                            const std::string& next,
                            match::expr::GuardState& guard, int depth);
    std::optional<json> CompileArgument(const json& value,
                                        const StepArgument& spec,
                                        const std::string& node_id,
                                        const std::string& pointer, int depth);
    void AddNode(json node) { graph_.nodes.push_back(std::move(node)); }

    BehaviorGraph& graph_;
    match::expr::Schema schema_;
    std::string file_;
    std::string pointer_;
    std::vector<Diagnostic> diagnostics_;
    std::map<const json*, int> ids_;
    int next_id_ = 0;
};

std::string Compiler::CompileStep(const json& step, const std::string& id,
                                  const std::string& next,
                                  match::expr::GuardState& guard, int depth) {
    (void)guard;
    if (depth > static_cast<int>(kMaximumRuleSteps)) return next;
    if (!step.is_object() || step.size() != 1) {
        Error(pointer_, "a step is an object with one verb key");
        return next;
    }
    const std::string verb = step.begin().key();
    const StepSignature* signature = FindStep(verb);
    if (signature == nullptr) {
        Error(pointer_, "unknown step verb '" + verb + "'");
        return next;
    }
    const std::string step_pointer =
        Pointer(Pointer(pointer_, std::to_string(ids_.at(&step))), verb);
    const json& body = step.begin().value();
    if (signature->kind != StepKind::kOp) {
        Error(step_pointer, "step verb '" + verb + "' is not compiled yet");
        return next;
    }
    if (!body.is_object()) {
        Error(step_pointer, "step '" + verb + "' takes an object of arguments");
        return next;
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
        const std::optional<json> compiled = CompileArgument(
            *found, spec, id, Pointer(step_pointer, spec.name), depth);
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
    if (verb == "end_match") args["kind"] = "normal";
    json node = json{{"id", id}, {"op", signature->runtime_op}, {"args", args}};
    if (!next.empty()) node["next"] = next;
    AddNode(std::move(node));
    return id;
}

std::optional<json> Compiler::CompileArgument(const json& value,
                                              const StepArgument& spec,
                                              const std::string& node_id,
                                              const std::string& pointer,
                                              int) {
    const bool explicit_expression =
        value.is_object() && value.size() == 1 && value.contains("expression")
        && value["expression"].is_string();
    if (explicit_expression || (spec.expression && value.is_string())) {
        const std::string source =
            explicit_expression ? value["expression"].get<std::string>()
                                : value.get<std::string>();
        match::expr::ParseResult parsed =
            match::expr::ParseExpression(source);
        if (parsed.error) {
            Error(pointer, match::expr::FormatParseError(*parsed.error));
            return std::nullopt;
        }
        std::optional<match::expr::Type> expected = ExpectedType(spec.type);
        if (spec.type == ArgType::kSelector) expected = std::nullopt;
        const match::expr::CheckResult checked =
            match::expr::CheckParsedExpression(
                *parsed.root, schema_, expected, file_, pointer,
                match::expr::GuardState{});
        for (const Diagnostic& diagnostic : checked.diagnostics) {
            Error(pointer, diagnostic.message);
        }
        if (!checked.diagnostics.empty()) return std::nullopt;
        if (spec.type == ArgType::kSelector) {
            const match::expr::Type type = *checked.type;
            if (type != match::expr::Type::kSeat
                && type != match::expr::Type::kSeatSet
                && type != match::expr::Type::kCard
                && type != match::expr::Type::kCardSet) {
                Error(pointer, "argument '" + spec.name
                                   + "' must select a seat or a card");
                return std::nullopt;
            }
        }
        graph_.expressions[node_id + "#arg." + spec.runtime_name] =
            std::shared_ptr<const match::expr::Node>(std::move(parsed.root));
        return json{{"$expression", source}};
    }
    if (!LiteralMatches(spec.type, value)) {
        Error(pointer, "argument '" + spec.name + "' has the wrong JSON type");
        return std::nullopt;
    }
    if (spec.type == ArgType::kEnum && value.is_string()
        && std::find(spec.enum_values.begin(), spec.enum_values.end(),
                     value.get<std::string>())
               == spec.enum_values.end()) {
        Error(pointer, "argument '" + spec.name + "' is not an allowed token");
        return std::nullopt;
    }
    return value;
}

}  // namespace

StepCompileResult CompileSteps(const json& steps,
                               const match::expr::Schema& schema,
                               std::string_view file, std::string_view pointer) {
    StepCompileResult result;
    if (!steps.is_array()) {
        result.diagnostics.push_back(Diagnostic{std::string(file),
                                                std::string(pointer),
                                                "steps must be an array", ""});
        return result;
    }
    const std::size_t count = CountSteps(steps);
    if (count > kMaximumRuleSteps) {
        result.diagnostics.push_back(Diagnostic{
            std::string(file), std::string(pointer),
            "rule has " + std::to_string(count) + " steps; the maximum is "
                + std::to_string(kMaximumRuleSteps),
            ""});
        return result;
    }
    Compiler compiler(result.graph, schema, std::string(file),
                      std::string(pointer));
    compiler.AssignIds(steps);
    match::expr::GuardState guard;
    compiler.CompileList(steps, std::string(), guard, 0);
    result.diagnostics = compiler.TakeDiagnostics();
    result.graph.raw = json{{"nodes", result.graph.nodes}};
    return result;
}

}  // namespace match::modload
