#include <match/modload/step_catalogue.hpp>

#include <utility>

namespace match::modload {
namespace {

StepArgument StepArg(std::string name, ArgType type, bool required = true,
                     std::string runtime_name = {}, bool expression = false,
                     std::vector<std::string> enum_values = {}) {
    StepArgument arg;
    arg.name = std::move(name);
    arg.type = type;
    arg.required = required;
    arg.runtime_name = runtime_name.empty() ? arg.name : std::move(runtime_name);
    arg.expression = expression;
    arg.enum_values = std::move(enum_values);
    return arg;
}

StepSignature OpStep(std::string verb, std::string runtime_op,
                     std::vector<StepArgument> args,
                     std::map<std::string, nlohmann::json> fixed_args = {}) {
    StepSignature step;
    step.verb = std::move(verb);
    step.kind = StepKind::kOp;
    step.runtime_op = std::move(runtime_op);
    step.args = std::move(args);
    step.fixed_args = std::move(fixed_args);
    return step;
}

StepSignature FlowStep(std::string verb, StepKind kind) {
    StepSignature step;
    step.verb = std::move(verb);
    step.kind = kind;
    return step;
}

}  // namespace

const std::vector<StepSignature>& StepCatalogue() {
    static const std::vector<StepSignature> kSteps = {
        OpStep("play_card", "play_card",
           {StepArg("card", ArgType::kSelector, true, {}, true),
            StepArg("player", ArgType::kSelector, false, {}, true)}),
        OpStep("emit_event", "emit_event",
           {StepArg("event", ArgType::kEventRef, true, "id"),
            StepArg("payload", ArgType::kObject, false)}),
        // INFO: `emit_signal` stays the untyped presentation packet while
        //       `emit_event` is the typed route; a signal needs no event
        //       definition (spec §5.10 amendment, Decision D1).
        OpStep("emit_signal", "emit_signal",
           {StepArg("name", ArgType::kString),
            StepArg("payload", ArgType::kObject, false)}),
        OpStep("add_restriction", "add_restriction",
           {StepArg("entry", ArgType::kRestrictionEntry, true, "entry_def")}),
        OpStep("draw_cards", "draw_cards",
           {StepArg("target", ArgType::kSelector, true, {}, true),
            StepArg("count", ArgType::kInt, false, "n", true),
            StepArg("from", ArgType::kPileRef, false),
            StepArg("filter", ArgType::kCondition, false),
            // INFO: the draw-debt bridge: `from_debt` draws each target's
            //       accumulated uni:draw_debt and keeps the `from_debt` wire
            //       flag the legacy op emitted (Phase 4 removes the bridge).
            StepArg("from_debt", ArgType::kBool, false, "n_from_debt"),
             StepArg("ends_turn", ArgType::kBool, false)}),
        OpStep("draw_until_playable", "draw_until_playable",
           {StepArg("target", ArgType::kSelector, true, {}, true),
            StepArg("from", ArgType::kPileRef, false)}),
        OpStep("remove_status", "remove_status",
           {StepArg("target", ArgType::kSelector, true, {}, true),
            StepArg("status", ArgType::kStatusRef, false, "status_kind"),
            StepArg("instance", ArgType::kInt, false, {}, true)}),
        OpStep("skip_turn", "skip_turn",
           {StepArg("target", ArgType::kSelector, true, {}, true)}),
        OpStep("redirect_turn", "redirect_turn",
           {StepArg("target", ArgType::kSelector, true, {}, true)}),
        OpStep("pass_hands", "pass_hands",
           {StepArg("direction", ArgType::kEnum, true, {}, false,
                {"forward", "backward"})}),
        OpStep("swap_hands", "swap_hands",
           {StepArg("a", ArgType::kSelector, true, {}, true),
            StepArg("b", ArgType::kSelector, true, {}, true)}),
        OpStep("reverse_direction", "reverse_direction", {}),
        OpStep("queue_reverse_direction", "queue_reverse_direction", {}),
        OpStep("advance_turn", "advance_turn", {}),
        OpStep("prompt", "prompt",
           {StepArg("kind", ArgType::kString),
            StepArg("target", ArgType::kSelector, true, {}, true),
            StepArg("payload", ArgType::kObject, false),
            StepArg("timeout", ArgType::kInt, false, {}, true),
            StepArg("default", ArgType::kAny, false)}),
        OpStep("add_status", "apply_status",
           {StepArg("target", ArgType::kSelector, true, {}, true),
            StepArg("status", ArgType::kStatusRef, true, "status_kind"),
            StepArg("magnitude", ArgType::kInt, false, {}, true),
            StepArg("duration", ArgType::kDuration, false),
            StepArg("stack_policy", ArgType::kStackPolicy, false)}),
        OpStep("transfer_status", "transfer_status",
           {StepArg("from", ArgType::kSelector, true, {}, true),
            StepArg("to", ArgType::kSelector, true, {}, true),
            StepArg("status", ArgType::kStatusRef)}),
        OpStep("gather_status", "gather_status",
           {StepArg("into", ArgType::kSelector, true, {}, true),
            StepArg("status", ArgType::kStatusRef),
            StepArg("add", ArgType::kInt, false, {}, true),
            StepArg("except", ArgType::kSelector, false, {}, true)}),
        OpStep("set_member", "set_card_member",
           {StepArg("card", ArgType::kSelector, true, {}, true),
            StepArg("slot", ArgType::kString),
            StepArg("member", ArgType::kString)}),
        OpStep("choose", "choose",
           {StepArg("card", ArgType::kSelector, true, {}, true),
            StepArg("attribute", ArgType::kString),
            StepArg("from", ArgType::kArray, false)}),
        // INFO: `end_match` deliberately omits `declare_winner.kind` from its
        //       author surface; the catalogue injects `normal` (Decision 7).
        OpStep("end_match", "declare_winner",
           {StepArg("player", ArgType::kSelector, true, {}, true)},
           {{"kind", "normal"}}),
        // INFO: `roll_table` binds the outcome under the frame's reserved key;
        //       the function `outcome_is(key)` reads it back, so there is no
        //       author-facing `into` binding to declare (spec §5.10 amendment,
        //       Decision D5).
        OpStep("roll_table", "roll_table",
           {StepArg("table", ArgType::kTableRef, true)}),
        FlowStep("set", StepKind::kSet),
        FlowStep("if", StepKind::kIf),
        FlowStep("randomize", StepKind::kRandomize),
        FlowStep("let", StepKind::kLet),
        FlowStep("open_window", StepKind::kOpenWindow),
    };
    return kSteps;
}

const StepSignature* FindStep(std::string_view verb) {
    for (const StepSignature& step : StepCatalogue()) {
        if (step.verb == verb) return &step;
    }
    return nullptr;
}

const StepSignature* FindStepByRuntimeOp(std::string_view runtime_op) {
    for (const StepSignature& step : StepCatalogue()) {
        if (step.kind == StepKind::kOp && step.runtime_op == runtime_op) {
            return &step;
        }
    }
    return nullptr;
}

const StepArgument* FindStepArgument(std::string_view runtime_op,
                                     std::string_view runtime_name) {
    const StepSignature* signature = FindStepByRuntimeOp(runtime_op);
    if (signature == nullptr) return nullptr;
    for (const StepArgument& arg : signature->args) {
        if (arg.runtime_name == runtime_name) return &arg;
    }
    return nullptr;
}

std::optional<match::expr::Type> PromptAnswerType(std::string_view kind) {
    using match::expr::Type;
    if (kind == "choose_color") return Type::kString;
    if (kind == "choose_yes_no") return Type::kBool;
    if (kind == "choose_player") return Type::kSeat;
    return std::nullopt;
}

}  // namespace match::modload
