#pragma once

#include <match/expr/checker.hpp>
#include <match/expr/condition.hpp>
#include <match/expr/diagnostic.hpp>
#include <match/modload/artifacts.hpp>

#include <nlohmann/json.hpp>

#include <cstddef>
#include <string_view>
#include <vector>

namespace match::modload {

inline constexpr std::size_t kMaximumRuleSteps = 64;

/**
 * @brief Validate a public step `id`.
 *
 * A step id is a lowercase identifier of 1-32 characters. The compiler also
 * owns generated node ids (`s<N>`) and the internal `<id>#when`, `<id>#let`
 * and `<id>#arg.*` keys, so those shapes are reserved and cannot be authored.
 *
 * @return An empty string when the id is valid, otherwise the reason.
 */
std::string StepIdViolation(const std::string& id);

struct StepCompileResult {
    BehaviorGraph graph;
    std::vector<match::expr::Diagnostic> diagnostics;
};

/**
 * @brief Compile an author-facing step list onto a flat behavior graph.
 *
 * `pointer` is the JSON pointer of the `steps` array; a diagnostic is reported
 * against the pointer of the exact step or argument that failed. `initial`
 * carries the variables a surrounding guard has already bound (a rule-level
 * `when`, for instance), so an optional event variable may be read by a step
 * argument. `next` is the node the last compiled step continues to; a caller
 * that splices the list into an existing graph (the mutation compiler) uses it
 * to chain the list instead of rewriting the compiled exits. The graph is only
 * usable when `diagnostics` is empty.
 */
StepCompileResult CompileSteps(const nlohmann::json& steps,
                               const match::expr::Schema& schema,
                               std::string_view file, std::string_view pointer,
                               const match::expr::GuardState& initial = {},
                               std::string_view next = {});

}  // namespace match::modload
