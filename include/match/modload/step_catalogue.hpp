#pragma once

#include <match/modload/vocabulary.hpp>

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
};

const std::vector<StepSignature>& StepCatalogue();
const StepSignature* FindStep(std::string_view verb);
const StepSignature* FindStepByRuntimeOp(std::string_view runtime_op);
const StepArgument* FindStepArgument(std::string_view runtime_op,
                                     std::string_view runtime_name);

}  // namespace match::modload
