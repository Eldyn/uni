#pragma once

#include <match/expr/evaluator.hpp>
#include <match/expr/parser.hpp>
#include <match/expr/value.hpp>
#include <match/modload/artifacts.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/**
 * @file mutation_target.hpp
 * @brief The one evaluator for a canonical mutation's `$rule` target.
 *
 * The assembly-time mutation compiler and the semantic verifier must agree on
 * which rules a mutation selects. The compiler needs the answer to apply the
 * mutation; the verifier needs it to compile the mutation's step lists against
 * the target rule's schema. Both go through this header.
 */

namespace match::modload {

/**
 * @struct MutationTargetEvaluation
 * @brief Outcome of evaluating one canonical mutation target for one rule.
 *
 * `matched` is empty when the expression cannot be evaluated (parse error,
 * runtime error, or a non-boolean result); `error` then says why, without a
 * mutation prefix, so a caller keeps its own diagnostic wording.
 */
struct MutationTargetEvaluation {
    std::optional<bool> matched;
    std::string error;
};

namespace mutation_target_detail {

/**
 * @brief `$rule` bound to one rule's tags, for a target expression.
 *
 * A target sees a rule through `has_tag($rule, ...)`; the identity is not
 * observable, so the engine id is always 0 and only the tags differ per rule.
 * Every other selector, property and status read is a fail-safe empty answer,
 * matching the compiler's evaluator.
 */
class RuleContext final : public match::expr::EvalContext {
   public:
    explicit RuleContext(const std::vector<std::string>& tags) : tags_(tags) {}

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
            match::expr::EntityRef{match::expr::Type::kRule, 0});
    }
    bool HasTag(match::expr::EntityRef entity,
                std::string_view tag) const override {
        if (entity.kind != match::expr::Type::kRule) return false;
        for (const std::string& candidate : tags_) {
            if (candidate == tag) return true;
        }
        return false;
    }
    int64_t Random(int64_t low, int64_t) override { return low; }
    int64_t StatusMagnitude(match::expr::EntityRef,
                            std::string_view) const override {
        return 0;
    }
    bool IsPlayable(match::expr::EntityRef) const override { return false; }
    std::optional<match::expr::EntityRef> SeatStep(match::expr::EntityRef,
                                                   bool) const override {
        return std::nullopt;
    }
    std::optional<std::string> OutcomeKey() const override {
        return std::nullopt;
    }

   private:
    const std::vector<std::string>& tags_;
};

}  // namespace mutation_target_detail

/**
 * @brief Evaluate `mutation.target` with `$rule` bound to one rule's tags.
 *
 * @return `matched` set to the boolean result, or empty with `error` naming why
 *         the target could not be evaluated. A caller decides whether that is a
 *         warning (assembly) or already reported elsewhere (verifier).
 */
inline MutationTargetEvaluation EvaluateMutationTarget(
    const MutationDef& mutation, const std::vector<std::string>& rule_tags) {
    MutationTargetEvaluation out;
    const match::expr::ParseResult parsed =
        match::expr::ParseExpression(mutation.target);
    if (parsed.error.has_value()) {
        out.error = "target is not an expression: "
                    + match::expr::FormatParseError(*parsed.error);
        return out;
    }
    mutation_target_detail::RuleContext context(rule_tags);
    const match::expr::EvalResult evaluated =
        match::expr::Evaluate(*parsed.root, context);
    if (const auto* error =
            std::get_if<match::expr::EvalError>(&evaluated)) {
        out.error = "target failed: " + error->code + ": " + error->message;
        return out;
    }
    const bool* matched =
        std::get_if<bool>(&std::get<match::expr::Value>(evaluated));
    if (matched == nullptr) {
        out.error = "target is not a boolean";
        return out;
    }
    out.matched = *matched;
    return out;
}

}  // namespace match::modload
