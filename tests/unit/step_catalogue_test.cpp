#include <doctest/doctest.h>

#include <match/modload/step_catalogue.hpp>

#include <set>
#include <string>
#include <vector>

namespace modload = match::modload;

namespace {

struct ExpectedArgument {
    const char* name;
    modload::ArgType type;
    bool required;
    const char* runtime_name;
    bool expression;
    std::vector<std::string> enum_values;
};

struct ExpectedStep {
    const char* verb;
    modload::StepKind kind;
    const char* runtime_op;
    std::vector<ExpectedArgument> args;
};

// INFO: the complete authoring surface, read off the task-4 brief. Every row
//       and every argument is pinned here; the runtime op is empty for flow
//       verbs.
std::vector<ExpectedStep> ExpectedCatalogue() {
    return {
        {"play_card",
         modload::StepKind::kOp,
         "play_card",
         {{"card", modload::ArgType::kSelector, true, "card", true, {}},
          {"player", modload::ArgType::kSelector, false, "player", true, {}}}},
        {"emit_event",
         modload::StepKind::kOp,
         "emit_event",
         {{"event", modload::ArgType::kEventRef, true, "id", false, {}},
          {"payload", modload::ArgType::kObject, false, "payload", false, {}}}},
        {"emit_signal",
         modload::StepKind::kOp,
         "emit_signal",
         {{"name", modload::ArgType::kString, true, "name", false, {}},
          {"payload", modload::ArgType::kObject, false, "payload", false, {}}}},
        {"add_restriction",
         modload::StepKind::kOp,
         "add_restriction",
         {{"entry", modload::ArgType::kRestrictionEntry, true, "entry_def",
           false, {}}}},
        {"draw_cards",
         modload::StepKind::kOp,
         "draw_cards",
         {{"target", modload::ArgType::kSelector, true, "target", true, {}},
          {"count", modload::ArgType::kInt, false, "n", true, {}},
          {"from", modload::ArgType::kPileRef, false, "from", false, {}},
          {"filter", modload::ArgType::kCondition, false, "filter", false, {}},
          {"from_debt", modload::ArgType::kBool, false, "n_from_debt", false, {}},
           {"ends_turn", modload::ArgType::kBool, false, "ends_turn", false, {}}}},
        {"draw_until_playable",
         modload::StepKind::kOp,
         "draw_until_playable",
         {{"target", modload::ArgType::kSelector, true, "target", true, {}},
          {"from", modload::ArgType::kPileRef, false, "from", false, {}}}},
        {"remove_status",
         modload::StepKind::kOp,
         "remove_status",
         {{"target", modload::ArgType::kSelector, true, "target", true, {}},
          {"status", modload::ArgType::kStatusRef, false, "status_kind", false,
           {}},
          {"instance", modload::ArgType::kInt, false, "instance", true, {}}}},
        {"skip_turn",
         modload::StepKind::kOp,
         "skip_turn",
         {{"target", modload::ArgType::kSelector, true, "target", true, {}}}},
        {"redirect_turn",
         modload::StepKind::kOp,
         "redirect_turn",
         {{"target", modload::ArgType::kSelector, true, "target", true, {}}}},
        {"pass_hands",
         modload::StepKind::kOp,
         "pass_hands",
         {{"direction", modload::ArgType::kEnum, true, "direction", false,
           {"forward", "backward"}}}},
        {"swap_hands",
         modload::StepKind::kOp,
         "swap_hands",
         {{"a", modload::ArgType::kSelector, true, "a", true, {}},
          {"b", modload::ArgType::kSelector, true, "b", true, {}}}},
        {"reverse_direction", modload::StepKind::kOp, "reverse_direction", {}},
        {"queue_reverse_direction", modload::StepKind::kOp,
         "queue_reverse_direction", {}},
        {"advance_turn", modload::StepKind::kOp, "advance_turn", {}},
        {"prompt",
         modload::StepKind::kOp,
         "prompt",
         {{"kind", modload::ArgType::kString, true, "kind", false, {}},
          {"target", modload::ArgType::kSelector, true, "target", true, {}},
          {"payload", modload::ArgType::kObject, false, "payload", false, {}},
          {"timeout", modload::ArgType::kInt, false, "timeout", true, {}},
          {"default", modload::ArgType::kAny, false, "default", false, {}}}},
        {"add_status",
         modload::StepKind::kOp,
         "apply_status",
         {{"target", modload::ArgType::kSelector, true, "target", true, {}},
          {"status", modload::ArgType::kStatusRef, true, "status_kind", false,
           {}},
          {"magnitude", modload::ArgType::kInt, false, "magnitude", true, {}},
          {"duration", modload::ArgType::kDuration, false, "duration", false,
           {}},
          {"stack_policy", modload::ArgType::kStackPolicy, false,
           "stack_policy", false, {}}}},
        {"transfer_status",
         modload::StepKind::kOp,
         "transfer_status",
         {{"from", modload::ArgType::kSelector, true, "from", true, {}},
          {"to", modload::ArgType::kSelector, true, "to", true, {}},
          {"status", modload::ArgType::kStatusRef, true, "status", false, {}}}},
        {"gather_status",
         modload::StepKind::kOp,
         "gather_status",
         {{"into", modload::ArgType::kSelector, true, "into", true, {}},
          {"status", modload::ArgType::kStatusRef, true, "status", false, {}},
          {"add", modload::ArgType::kInt, false, "add", true, {}},
          {"except", modload::ArgType::kSelector, false, "except", true, {}}}},
        {"set_member",
         modload::StepKind::kOp,
         "set_card_member",
         {{"card", modload::ArgType::kSelector, true, "card", true, {}},
          {"slot", modload::ArgType::kString, true, "slot", false, {}},
          {"member", modload::ArgType::kString, true, "member", false, {}}}},
        {"choose",
         modload::StepKind::kOp,
         "choose",
         {{"card", modload::ArgType::kSelector, true, "card", true, {}},
          {"attribute", modload::ArgType::kString, true, "attribute", false, {}},
          {"from", modload::ArgType::kArray, false, "from", false, {}}}},
        {"end_match",
         modload::StepKind::kOp,
         "declare_winner",
         {{"player", modload::ArgType::kSelector, true, "player", true, {}}}},
        {"roll_table",
         modload::StepKind::kOp,
         "roll_table",
         {{"table", modload::ArgType::kTableRef, true, "table", false, {}}}},
        {"set", modload::StepKind::kSet, "", {}},
        {"if", modload::StepKind::kIf, "", {}},
        {"randomize", modload::StepKind::kRandomize, "", {}},
        {"let", modload::StepKind::kLet, "", {}},
        {"open_window", modload::StepKind::kOpenWindow, "", {}},
    };
}

}  // namespace

TEST_CASE("step catalogue: draw_cards uses count and keeps runtime n") {
    const modload::StepSignature* step = modload::FindStep("draw_cards");
    REQUIRE(step != nullptr);
    CHECK(step->kind == modload::StepKind::kOp);
    CHECK(step->runtime_op == "draw_cards");
    REQUIRE(step->args.size() == 6);
    CHECK(step->args[0].name == "target");
    CHECK(step->args[1].name == "count");
    CHECK(step->args[1].runtime_name == "n");
    CHECK(step->args[1].type == modload::ArgType::kInt);
    CHECK(step->args[1].expression);
    CHECK_FALSE(step->args[1].required);
    CHECK(step->args[4].name == "from_debt");
    CHECK(step->args[4].runtime_name == "n_from_debt");
    CHECK(step->args[4].type == modload::ArgType::kBool);
    CHECK(step->args[5].name == "ends_turn");
}

TEST_CASE("step catalogue: canonical renames are declared") {
    const modload::StepSignature* status = modload::FindStep("add_status");
    REQUIRE(status != nullptr);
    CHECK(status->runtime_op == "apply_status");
    CHECK(status->args[1].name == "status");
    CHECK(status->args[1].runtime_name == "status_kind");

    const modload::StepSignature* set_member = modload::FindStep("set_member");
    REQUIRE(set_member != nullptr);
    CHECK(set_member->runtime_op == "set_card_member");

    const modload::StepSignature* end_match = modload::FindStep("end_match");
    REQUIRE(end_match != nullptr);
    CHECK(end_match->runtime_op == "declare_winner");
    REQUIRE(end_match->args.size() == 1);
    CHECK(end_match->args[0].name == "player");
    REQUIRE(end_match->fixed_args.count("kind") == 1);
    CHECK(end_match->fixed_args.at("kind") == "normal");

    const modload::StepSignature* emit_event = modload::FindStep("emit_event");
    REQUIRE(emit_event != nullptr);
    REQUIRE(emit_event->args.size() == 2);
    CHECK(emit_event->args[0].runtime_name == "id");

    const modload::StepSignature* emit_signal =
        modload::FindStep("emit_signal");
    REQUIRE(emit_signal != nullptr);
    CHECK(emit_signal->runtime_op == "emit_signal");
    REQUIRE(emit_signal->args.size() == 2);
    CHECK(emit_signal->args[0].name == "name");
    CHECK(emit_signal->args[0].type == modload::ArgType::kString);
    CHECK(emit_signal->args[0].required);
    CHECK(emit_signal->args[1].name == "payload");
    CHECK(emit_signal->args[1].type == modload::ArgType::kObject);
    CHECK_FALSE(emit_signal->args[1].required);
    // INFO: the legacy `event`/`fields` pair stays off the canonical surface;
    //       a typed event uses `emit_event`.
    CHECK(modload::FindStepArgument("emit_signal", "event") == nullptr);
    CHECK(modload::FindStepArgument("emit_signal", "fields") == nullptr);

    const modload::StepSignature* add_restriction =
        modload::FindStep("add_restriction");
    REQUIRE(add_restriction != nullptr);
    REQUIRE(add_restriction->args.size() == 1);
    CHECK(add_restriction->args[0].runtime_name == "entry_def");
}

TEST_CASE("step catalogue: the spec's verbs are present") {
    for (const char* verb :
         {"play_card", "emit_event", "emit_signal", "add_restriction",
          "draw_cards",
          "draw_until_playable", "remove_status", "skip_turn", "redirect_turn",
          "pass_hands", "swap_hands", "reverse_direction", "advance_turn",
          "prompt", "add_status", "transfer_status", "gather_status",
          "set_member", "choose",
          "end_match", "roll_table"}) {
        CHECK_MESSAGE(modload::FindStep(verb) != nullptr, verb);
    }
    CHECK(modload::FindStep("nope") == nullptr);
}

TEST_CASE("step catalogue: flow verbs are flow kinds") {
    const modload::StepSignature* set = modload::FindStep("set");
    REQUIRE(set != nullptr);
    CHECK(set->kind == modload::StepKind::kSet);

    const modload::StepSignature* conditional = modload::FindStep("if");
    REQUIRE(conditional != nullptr);
    CHECK(conditional->kind == modload::StepKind::kIf);

    const modload::StepSignature* randomize = modload::FindStep("randomize");
    REQUIRE(randomize != nullptr);
    CHECK(randomize->kind == modload::StepKind::kRandomize);

    const modload::StepSignature* let = modload::FindStep("let");
    REQUIRE(let != nullptr);
    CHECK(let->kind == modload::StepKind::kLet);

    const modload::StepSignature* open_window =
        modload::FindStep("open_window");
    REQUIRE(open_window != nullptr);
    CHECK(open_window->kind == modload::StepKind::kOpenWindow);

    const modload::StepArgument* count =
        modload::FindStepArgument("draw_cards", "n");
    REQUIRE(count != nullptr);
    CHECK(count->name == "count");
    CHECK(count->type == modload::ArgType::kInt);

    const modload::StepSignature* winner =
        modload::FindStepByRuntimeOp("declare_winner");
    REQUIRE(winner != nullptr);
    CHECK(winner->verb == "end_match");
}

TEST_CASE("step catalogue: every row and argument matches the table") {
    const std::vector<modload::StepSignature>& actual = modload::StepCatalogue();
    const std::vector<ExpectedStep> expected = ExpectedCatalogue();

    REQUIRE(actual.size() == 27);
    REQUIRE(expected.size() == 27);
    REQUIRE(actual.size() == expected.size());

    std::set<std::string> actual_verbs;
    for (const modload::StepSignature& row : actual) {
        CHECK_MESSAGE(actual_verbs.insert(row.verb).second,
                      "duplicate verb: " << row.verb);
    }

    std::set<std::string> expected_verbs;
    for (const ExpectedStep& want : expected) {
        CAPTURE(want.verb);
        CHECK_MESSAGE(expected_verbs.insert(want.verb).second,
                      "duplicate expected verb");

        const modload::StepSignature* step = modload::FindStep(want.verb);
        REQUIRE(step != nullptr);
        CHECK(step->kind == want.kind);
        CHECK(step->runtime_op == want.runtime_op);
        if (want.kind == modload::StepKind::kOp) {
            const modload::StepSignature* by_op =
                modload::FindStepByRuntimeOp(want.runtime_op);
            REQUIRE(by_op != nullptr);
            CHECK(by_op->verb == want.verb);
        }

        REQUIRE(step->args.size() == want.args.size());
        for (std::size_t i = 0; i < want.args.size(); ++i) {
            const ExpectedArgument& expected_arg = want.args[i];
            const modload::StepArgument& actual_arg = step->args[i];
            INFO("arg ", expected_arg.name);
            CHECK(actual_arg.name == expected_arg.name);
            CHECK(actual_arg.type == expected_arg.type);
            CHECK(actual_arg.required == expected_arg.required);
            CHECK(actual_arg.runtime_name == expected_arg.runtime_name);
            CHECK(actual_arg.expression == expected_arg.expression);
            CHECK(actual_arg.enum_values == expected_arg.enum_values);

            const modload::StepArgument* found =
                modload::FindStepArgument(want.runtime_op,
                                          expected_arg.runtime_name);
            if (want.kind == modload::StepKind::kOp) {
                REQUIRE(found != nullptr);
                CHECK(found == &actual_arg);
            } else {
                CHECK(found == nullptr);
            }
        }
    }
}
