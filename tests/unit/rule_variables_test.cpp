#include <doctest/doctest.h>

#include <match/engine/match_assembler.hpp>
#include <match/engine/rule_context.hpp>
#include <match/ecs/hooks.hpp>
#include <match/modload/event_catalogue.hpp>
#include <match/resolver.hpp>
#include <match/ops/ops.hpp>

#include <nlohmann/json.hpp>

using match::ecs::HookId;
using match::ecs::HookPayload;
using match::ecs::HookPhase;
using match::expr::Type;
using match::ops::ResolutionFrame;

TEST_CASE("rule variables: a play payload binds its catalogue variables") {
    HookPayload payload;
    payload.hook = HookId{"play", HookPhase::kAfter};
    payload.data = nlohmann::json{
        {"card", {{"index", 7}, {"generation", 1}}},
        {"player", {{"index", 2}, {"generation", 1}}},
        {"from", {{"kind", "hand"}, {"owner", {{"index", 2}, {"generation", 1}}}}}};
    ResolutionFrame frame;
    const match::modload::EventBinding* binding =
        match::modload::FindEventBinding("play");
    REQUIRE(binding != nullptr);
    match::engine::BindEventVariables(*binding, payload, frame);

    const nlohmann::json* played = frame.FindFact("played");
    REQUIRE(played != nullptr);
    CHECK((*played)["kind"] == "card");
    CHECK((*played)["index"] == 7);
    CHECK((*frame.FindFact("player"))["kind"] == "seat");
    CHECK(*frame.FindFact("from") == "hand");
}

TEST_CASE("rule variables: a window route reads responder, response and event") {
    match::ecs::EntityStore store;
    match::engine::MatchRegistries registries;
    const match::ecs::Entity match = store.Create();
    store.Add(match, match::ecs::MatchMeta{});
    registries.match = match;
    const match::ecs::Entity seat = store.Create();
    store.Add(seat, match::ecs::PlayerInfo{});
    const match::ecs::Entity card = store.Create();
    store.Add(card, match::ecs::CardIdentity{});
    registries.players = {seat};
    registries.cards = {card};

    match::resolver::SelectorContext selectors;
    selectors.self = seat;
    selectors.responder = seat;
    selectors.response = card;
    selectors.event = "after:play";
    selectors.in_window = true;

    ResolutionFrame frame;
    frame.BindFact("event", std::string("after:play"));
    frame.BindFact("responder", match::ops::EntityFactJson(seat, "seat"));
    frame.BindFact("response", match::ops::EntityFactJson(card, "card"));
    match::engine::RuleContextDeps deps{
        store, &registries, selectors, nlohmann::json::object(), nullptr,
        nullptr, &frame};
    match::engine::RuleContext context(std::move(deps));
    CHECK(context.GetVariable("event") == match::expr::Value(std::string("after:play")));
    CHECK(context.GetVariable("responder").has_value());
    CHECK(context.GetVariable("response").has_value());
}
