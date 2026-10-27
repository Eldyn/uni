#include <doctest/doctest.h>

#include <match/ecs/components.hpp>
#include <match/engine/match_assembler.hpp>
#include <match/engine/match_instance.hpp>
#include <match/modload/artifacts.hpp>
#include <match/ops/op_helpers.hpp>

#include <nlohmann/json.hpp>

#include <cstdint>
#include <iostream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

/**
 * @file mutation_assembly_test.cpp
 * @brief End-to-end tests: the mutation compiler wired into assembly.
 *
 * Each case builds in-memory `LoadedMod` fixtures (no filesystem content, so
 * `mods/uni/` is untouched), assembles through `MatchAssembler`, plays a
 * card through the real `MatchInstance`, and asserts the observable effect of
 * a canonical step mutation: the patched rule emits the replacement's event,
 * a conflicting pair is warned once per rule, and the fold order follows
 * `requires` then mod id.
 */

namespace ecs = match::ecs;
using namespace match::engine;
using namespace match::ecs;
using namespace match::modload;

namespace {

using nlohmann::json;

/** @brief Capture `std::cout` for the lifetime of the object (WARN checks). */
class CaptureStdout {
   public:
    CaptureStdout() : previous_(std::cout.rdbuf(buffer_.rdbuf())) {}
    ~CaptureStdout() { std::cout.rdbuf(previous_); }
    CaptureStdout(const CaptureStdout&) = delete;
    CaptureStdout& operator=(const CaptureStdout&) = delete;

    std::string Text() const { return buffer_.str(); }

   private:
    std::stringstream buffer_;
    std::streambuf* previous_;
};

std::string AssemblyMessage(const AssemblyResult& result) {
    return result.error.has_value() ? result.error->message
                                    : std::string("assembly failed");
}

BehaviorGraph MakeGraph(json nodes) {
    BehaviorGraph graph;
    graph.nodes = std::move(nodes);
    graph.raw = json{{"nodes", graph.nodes}};
    return graph;
}

ModManifest Manifest(const std::string& id) {
    ModManifest manifest;
    manifest.id = id;
    manifest.name = id;
    manifest.version = "1.0.0";
    return manifest;
}

/** @brief A numbered text card with no behaviors (rule-hook tests). */
CardDef PlainCard(const std::string& ns, const std::string& local) {
    CardDef card;
    card.id = local;
    card.namespace_id = ns;
    card.kind_id = ns + ":" + local;
    card.title = local;
    card.face.kind = match::modload::FaceKind::kText;
    card.face.color = std::string("red");
    card.face.label = std::string("1");
    card.tags = {"numbered"};
    return card;
}

DeckDef FixtureDeck(const std::vector<std::string>& mods,
                    const std::string& kind_id, int count) {
    DeckDef deck;
    deck.id = "fixture";
    deck.namespace_id = "fixture";
    deck.deck_id = "fixture:deck";
    deck.name = "Fixture";
    deck.mods = mods;
    deck.cards = {{kind_id, count}};
    return deck;
}

MatchAssemblyOptions Players(int count, int starting_cards, uint64_t seed) {
    MatchAssemblyOptions options;
    options.starting_cards = starting_cards;
    options.seed = seed;
    for (int i = 0; i < count; ++i) {
        MatchPlayerSpec spec;
        spec.username = "player" + std::to_string(i);
        options.players.push_back(spec);
    }
    return options;
}

std::unique_ptr<MatchInstance> Assemble(const std::vector<LoadedMod>& mods,
                                        const DeckDef& deck, int players = 2,
                                        int cards = 2, uint64_t seed = 7) {
    AssemblyResult result = MatchAssembler::Assemble(
        mods, deck, Players(players, cards, seed));
    REQUIRE_MESSAGE(result.ok(), AssemblyMessage(result));
    return std::make_unique<MatchInstance>(std::move(result.assembly));
}

/** @brief Replace a player's hand with exactly `cards` (test setup). */
void ForceHand(MatchInstance& engine, ecs::Entity player,
               const std::vector<ecs::Entity>& cards) {
    ecs::Hand* hand = engine.Store().Get<ecs::Hand>(player);
    REQUIRE(hand != nullptr);
    const std::vector<ecs::Entity> existing = hand->cards;
    for (ecs::Entity card : existing) {
        match::ops::MoveCardToZone(engine.Store(), card,
                                   ecs::ZoneRef{ecs::ZoneKind::kDrawPile,
                                                ecs::Entity{}});
    }
    for (ecs::Entity card : cards) {
        match::ops::MoveCardToZone(engine.Store(), card,
                                   ecs::ZoneRef{ecs::ZoneKind::kHand, player});
    }
}

std::optional<ecs::Entity> FindKindCard(MatchInstance& engine,
                                        const std::string& kind_id) {
    for (ecs::Entity card : engine.Registries().cards) {
        const ecs::CardIdentity* identity =
            engine.Store().Get<ecs::CardIdentity>(card);
        if (identity != nullptr && identity->kind_id == kind_id) return card;
    }
    return std::nullopt;
}

}  // namespace

// --- v1 step mutations -----------------------------------------------------

namespace {

/** @brief A mod-declared event definition with no payload fields. */
EventDef MakeEvent(const std::string& ns, const std::string& local) {
    EventDef event;
    event.id = local;
    event.namespace_id = ns;
    event.event_id = ns + ":" + local;
    event.retention = "log";
    return event;
}

/** @brief A v1 step mutation carrying one action and a step list. */
MutationDef StepMutation(const std::string& ns, const std::string& local,
                         const std::string& target, const std::string& action,
                         const std::string& verb, json steps) {
    MutationDef mutation;
    mutation.id = local;
    mutation.namespace_id = ns;
    mutation.mutation_id = ns + ":" + local;
    mutation.canonical = true;
    mutation.target = target;
    mutation.action = action;
    mutation.step_verb = verb;
    mutation.steps = std::move(steps);
    mutation.raw = {{"identifier", mutation.mutation_id}, {"target", target}};
    return mutation;
}

/** @brief A rule whose only step emits `event` on `after:play`. */
RuleDef EmitRule(const std::string& ns, const std::string& event) {
    RuleDef rule;
    rule.id = "on_any_play";
    rule.namespace_id = ns;
    rule.rule_id = ns + ":on_any_play";
    rule.title = "on any play";
    rule.tags = {ns + ":marked"};
    BehaviorEntry hook;
    hook.hook = "after:play";
    hook.graph = MakeGraph(json::array({json{
        {"id", "s0"},
        {"op", "emit_event"},
        {"args", {{"id", event}}}}}));
    rule.hooks.push_back(std::move(hook));
    return rule;
}

/** @brief Play the first card of `kind_id`; return the emitted event ids. */
std::vector<std::string> PlayModEventIds(MatchInstance& engine,
                                         const std::string& username,
                                         const std::string& kind_id) {
    const std::optional<ecs::Entity> player = engine.FindPlayer(username);
    REQUIRE(player.has_value());
    const std::optional<ecs::Entity> card = FindKindCard(engine, kind_id);
    REQUIRE(card.has_value());
    ForceHand(engine, *player, {*card});
    REQUIRE(engine.PlayCard(username, *card));

    std::vector<std::string> ids;
    for (const json& event : engine.Events()) {
        if (!event.is_object()) continue;
        if (event.value("type", std::string()) != "mod_event") continue;
        const auto payload = event.find("payload");
        if (payload == event.end() || !payload->is_object()) continue;
        ids.push_back(payload->value("id", std::string()));
    }
    return ids;
}

}  // namespace

TEST_CASE("mutation assembly: a canonical replace_step patches a rule step") {
    LoadedMod base;
    base.manifest = Manifest("base");
    base.cards.push_back(PlainCard("base", "wild"));
    base.events = {MakeEvent("base", "original"),
                   MakeEvent("base", "mutated")};
    base.rules.push_back(EmitRule("base", "base:original"));

    LoadedMod patcher;
    patcher.manifest = Manifest("patcher");
    patcher.mutations.push_back(StepMutation(
        "patcher", "swap", "has_tag($rule, 'base:marked')", "replace_step",
        "emit_event",
        json::array({json{{"emit_event", {{"event", "base:mutated"}}}}})));

    std::unique_ptr<MatchInstance> engine =
        Assemble({base, patcher},
                 FixtureDeck({"base", "patcher"}, "base:wild", 8));

    const std::vector<std::string> ids =
        PlayModEventIds(*engine, "player0", "base:wild");
    REQUIRE(ids.size() == 1);
    CHECK(ids[0] == "base:mutated");
}

TEST_CASE("mutation assembly: a conflict pair is logged once for a rule") {
    LoadedMod base;
    base.manifest = Manifest("base");
    base.cards.push_back(PlainCard("base", "wild"));
    base.events = {MakeEvent("base", "original"),
                   MakeEvent("base", "mutated")};
    RuleDef rule = EmitRule("base", "base:original");
    // INFO: a second hook on the same rule compiles the same mutation list.
    BehaviorEntry second;
    second.hook = "before:play";
    second.graph = MakeGraph(json::array({json{
        {"id", "s0"},
        {"op", "emit_event"},
        {"args", {{"id", "base:original"}}}}}));
    rule.hooks.push_back(std::move(second));
    base.rules.push_back(std::move(rule));

    LoadedMod patcher;
    patcher.manifest = Manifest("patcher");
    patcher.mutations.push_back(StepMutation(
        "patcher", "first", "has_tag($rule, 'base:marked')", "replace_step",
        "emit_event",
        json::array({json{{"emit_event", {{"event", "base:mutated"}}}}})));
    patcher.mutations.push_back(StepMutation(
        "patcher", "second", "has_tag($rule, 'base:marked')", "replace_step",
        "emit_event",
        json::array({json{{"emit_event", {{"event", "base:mutated"}}}}})));

    std::string log;
    {
        CaptureStdout capture;
        std::unique_ptr<MatchInstance> engine =
            Assemble({base, patcher},
                     FixtureDeck({"base", "patcher"}, "base:wild", 8));
        log = capture.Text();
    }

    // INFO: both hooks warn about the same mutation pair; the rule reports it
    //       once so the log does not scale with the hook count.
    std::size_t count = 0;
    const std::string needle = "mutation.conflict";
    for (std::size_t found = log.find(needle); found != std::string::npos;
         found = log.find(needle, found + needle.size())) {
        ++count;
    }
    CHECK(count == 1);
}

TEST_CASE("mutation assembly: canonical mutations fold by requires then mod id") {
    LoadedMod base;
    base.manifest = Manifest("base");
    base.cards.push_back(PlainCard("base", "wild"));
    base.events = {MakeEvent("base", "original"),
                   MakeEvent("base", "alpha"), MakeEvent("base", "zeta")};
    base.rules.push_back(EmitRule("base", "base:original"));

    LoadedMod alpha;
    alpha.manifest = Manifest("alpha");
    alpha.mutations.push_back(StepMutation(
        "alpha", "swap", "has_tag($rule, 'base:marked')", "replace_step",
        "emit_event",
        json::array({json{{"emit_event", {{"event", "base:alpha"}}}}})));

    LoadedMod zeta;
    zeta.manifest = Manifest("zeta");
    zeta.manifest.requirements.push_back(
        ModRequirement{"alpha", "1.x", json::object()});
    zeta.mutations.push_back(StepMutation(
        "zeta", "swap2", "has_tag($rule, 'base:marked')", "replace_step",
        "emit_event",
        json::array({json{{"emit_event", {{"event", "base:zeta"}}}}})));

    // INFO: the deck order is zeta, alpha. `zeta` requires `alpha`, so alpha's
    //       mutation folds first and zeta's replacement is the last one to run.
    std::unique_ptr<MatchInstance> engine =
        Assemble({base, zeta, alpha},
                 FixtureDeck({"base", "zeta", "alpha"}, "base:wild", 8));

    const std::vector<std::string> ids =
        PlayModEventIds(*engine, "player0", "base:wild");
    REQUIRE(ids.size() == 1);
    CHECK(ids[0] == "base:zeta");
}

TEST_CASE("mutation assembly: an injected step still runs under the target "
          "mod id") {
    LoadedMod base;
    base.manifest = Manifest("base");
    base.cards.push_back(PlainCard("base", "wild"));
    base.events = {MakeEvent("base", "original")};
    base.rules.push_back(EmitRule("base", "base:original"));

    // INFO: `patcher` declares the event so the only reason it can be dropped
    //       is that the spliced step runs under `base`, the rule's mod.
    LoadedMod patcher;
    patcher.manifest = Manifest("patcher");
    patcher.events = {MakeEvent("patcher", "foreign")};
    patcher.mutations.push_back(StepMutation(
        "patcher", "swap", "has_tag($rule, 'base:marked')", "insert_after",
        "emit_event",
        json::array({json{{"emit_event", {{"event", "patcher:foreign"}}}}})));

    std::unique_ptr<MatchInstance> engine =
        Assemble({base, patcher},
                 FixtureDeck({"base", "patcher"}, "base:wild", 8));

    // INFO: base's own event still fires; the injected foreign one is dropped
    //       because the spliced step runs under `base`.
    const std::vector<std::string> ids =
        PlayModEventIds(*engine, "player0", "base:wild");
    REQUIRE(ids.size() == 1);
    CHECK(ids[0] == "base:original");
}
