#pragma once

#include <match/expr/types.hpp>
#include <match/modload/vocabulary.hpp>

#include <nlohmann/json.hpp>

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace match::modload {

enum class StepKind {
    kOp,
    kIf,
    kRandomize,
    kOpenWindow,
    kSet,
    kLet,
};

struct StepArgument {
    std::string name;          // canonical author-facing name
    ArgType type = ArgType::kAny;
    bool required = true;
    std::string runtime_name;  // name the compiled op node uses
    bool expression = false;   // a string value may be an expression
    std::vector<std::string> enum_values;  // kEnum only
};

struct StepSignature {
    std::string verb;
    StepKind kind = StepKind::kOp;
    std::string runtime_op;
    std::vector<StepArgument> args;
    /**
     * Arguments the compiler injects verbatim, keyed by runtime name. The
     * canonical author surface omits them because the verb implies the value;
     * they are not author-facing and reject an author-supplied value as an
     * unknown argument.
     */
    std::map<std::string, nlohmann::json> fixed_args;
};

const std::vector<StepSignature>& StepCatalogue();
const StepSignature* FindStep(std::string_view verb);
const StepSignature* FindStepByRuntimeOp(std::string_view runtime_op);
const StepArgument* FindStepArgument(std::string_view runtime_op,
                                     std::string_view runtime_name);

/**
 * @brief The expression type a prompt's answer binds as `$<step id>`.
 *
 * One closed table: `choose_color` answers a string, `choose_yes_no` a bool
 * and `choose_player` a seat. Every other kind (including a custom kind) has
 * no entry, so a rule that reads its step id is an unknown-variable load
 * error rather than a value with no declared type.
 */
std::optional<match::expr::Type> PromptAnswerType(std::string_view kind);

}  // namespace match::modload
