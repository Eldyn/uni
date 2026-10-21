#include <doctest/doctest.h>

#include <match/modload/step_catalogue.hpp>

namespace modload = match::modload;

TEST_CASE("step catalogue: draw_cards uses count and keeps runtime n") {
    const modload::StepSignature* step = modload::FindStep("draw_cards");
    REQUIRE(step != nullptr);
    CHECK(step->kind == modload::StepKind::kOp);
    CHECK(step->runtime_op == "draw_cards");
    REQUIRE(step->args.size() == 4);
    CHECK(step->args[0].name == "target");
    CHECK(step->args[1].name == "count");
    CHECK(step->args[1].runtime_name == "n");
    CHECK(step->args[1].type == modload::ArgType::kInt);
    CHECK(step->args[1].expression);
}

TEST_CASE("step catalogue: canonical renames are declared") {
    const modload::StepSignature* status = modload::FindStep("add_status");
    REQUIRE(status != nullptr);
    CHECK(status->runtime_op == "apply_status");
    CHECK(status->args[1].name == "status");
    CHECK(status->args[1].runtime_name == "status_kind");
    CHECK(modload::FindStep("set_member")->runtime_op == "set_card_member");
    CHECK(modload::FindStep("end_match")->runtime_op == "declare_winner");
    CHECK(modload::FindStep("emit_event")->args[0].runtime_name == "id");
    CHECK(modload::FindStep("add_restriction")->args[0].runtime_name == "entry_def");
}

TEST_CASE("step catalogue: the spec's verbs are present") {
    for (const char* verb :
         {"play_card", "emit_event", "add_restriction", "draw_cards",
          "draw_until_playable", "remove_status", "skip_turn", "redirect_turn",
          "pass_hands", "swap_hands", "reverse_direction", "advance_turn",
          "prompt", "add_status", "transfer_status", "set_member", "choose",
          "end_match"}) {
        CHECK_MESSAGE(modload::FindStep(verb) != nullptr, verb);
    }
    CHECK(modload::FindStep("nope") == nullptr);
}

TEST_CASE("step catalogue: flow verbs are flow kinds") {
    CHECK(modload::FindStep("set")->kind == modload::StepKind::kSet);
    CHECK(modload::FindStep("if")->kind == modload::StepKind::kIf);
    CHECK(modload::FindStep("randomize")->kind == modload::StepKind::kRandomize);
    CHECK(modload::FindStep("let")->kind == modload::StepKind::kLet);
    CHECK(modload::FindStep("open_window")->kind == modload::StepKind::kOpenWindow);
    const modload::StepArgument* count =
        modload::FindStepArgument("draw_cards", "n");
    REQUIRE(count != nullptr);
    CHECK(count->name == "count");
    CHECK(count->type == modload::ArgType::kInt);
    CHECK(modload::FindStepByRuntimeOp("declare_winner")->verb == "end_match");
}
