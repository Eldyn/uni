#pragma once

#include <match/expr/condition.hpp>
#include <match/expr/diagnostic.hpp>
#include <match/modload/artifacts.hpp>

#include <nlohmann/json.hpp>

#include <cstddef>
#include <string_view>
#include <vector>

namespace match::modload {

inline constexpr std::size_t kMaximumRuleSteps = 64;

struct StepCompileResult {
    BehaviorGraph graph;
    std::vector<match::expr::Diagnostic> diagnostics;
};

StepCompileResult CompileSteps(const nlohmann::json& steps,
                               const match::expr::Schema& schema,
                               std::string_view file, std::string_view pointer);

}  // namespace match::modload
