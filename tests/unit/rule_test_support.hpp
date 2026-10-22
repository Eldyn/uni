#pragma once

#include <match/ecs/components.hpp>
#include <match/ecs/entity_store.hpp>
#include <match/engine/match_assembler.hpp>
#include <match/engine/rule_context.hpp>
#include <match/ops/ops.hpp>

#include <nlohmann/json.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace match::engine::testing {

/**
 * @brief Evaluate `args` as a list of `{fact, equals}` frame-fact checks.
 *
 * Lets a behavior graph observe the facts the engine bound (`$event`,
 * `$played`, `$response`, ...) through a `branch` case: a missing fact or a
 * mismatched value makes the case false. `equals` is optional, so a bare
 * `{fact}` check asserts "bound at all".
 */
inline bool FrameFactProbe(ecs::EntityStore&, const nlohmann::json& args,
                           ops::OpContext& ctx) {
    if (!args.is_array()) return false;
    for (const nlohmann::json& check : args) {
        if (!check.is_object()) return false;
        const std::string name = check.value("fact", std::string());
        if (name.empty()) return false;
        const nlohmann::json* fact = ctx.frame.FindFact(name);
        if (fact == nullptr) return false;
        if (check.contains("equals") && *fact != check["equals"]) return false;
    }
    return true;
}

/**
 * @brief A minimal assembled world: match, three seats, cards, piles and RNG.
 *
 * Seats are ana (0, holds one card), bo (1, empty hand, carries `uni:burn`)
 * and cy (2, no `hand` component). Seat order is the vector order, so
 * `next`/`prev` are distinguishable: `next(ana) == bo`, `prev(ana) == cy`.
 */
struct RuleWorld {
    /** Seed of the fixture `RngState`; `@rand` draws from it. */
    static constexpr uint64_t kSeed = 0x5EED5EEDULL;

    ecs::EntityStore store;
    MatchRegistries registries;
    std::shared_ptr<AssemblyContent> content = std::make_shared<AssemblyContent>();
    ecs::Entity match{};
    ecs::Entity ana{};
    ecs::Entity bo{};
    ecs::Entity cy{};
    ecs::Entity card{};
    ecs::Entity hand_card{};
    ecs::Entity draw{};
    ecs::Entity discard{};
    ecs::Entity discard_top{};
    ops::ResolutionFrame frame;

    RuleWorld() {
        registries.content = content;
        content->kind_slot_members["uni:draw2"] = {{"color", "uni:red"}, {"value", "uni:two"}};
        content->member_attribute["uni:red"] = "uni:color";
        content->member_attribute["uni:blue"] = "uni:color";
        content->card_tags["uni:draw2"] = {"uni:draw_penalty"};

        match = store.Create();
        ecs::MatchMeta meta;
        meta.turn = 3;
        store.Add(match, meta);
        ecs::RngState rng;
        rng.seed = kSeed;
        store.Add(match, rng);
        registries.match = match;

        ana = CreateSeat("ana", 0);
        store.Add(ana, ecs::Hand{});
        bo = CreateSeat("bo", 1);
        store.Add(bo, ecs::Hand{});
        ecs::Status burn;
        burn.status_id = "uni:burn";
        burn.magnitude = 2;
        ecs::StatusList burn_list;
        burn_list.instances.push_back(burn);
        store.Add(bo, std::move(burn_list));
        cy = CreateSeat("cy", 2);

        card = CreateCard("uni:draw2");
        hand_card = CreateCard("uni:draw2");

        draw = store.Create();
        ecs::PileContents draw_contents;
        draw_contents.kind = ecs::PileKind::kDraw;
        draw_contents.cards = {CreateCard("uni:draw2"), CreateCard("uni:draw2")};
        store.Add(draw, draw_contents);

        discard = store.Create();
        ecs::PileContents discard_contents;
        discard_contents.kind = ecs::PileKind::kDiscard;
        const ecs::Entity discard_bottom = CreateCard("uni:draw2");
        discard_top = CreateCard("uni:draw2");
        discard_contents.cards = {discard_bottom, discard_top};
        store.Add(discard, discard_contents);

        // INFO: fetched last; every `Hand` is already in the pool, so no later
        //       `Add` can reallocate the vector this pointer walks.
        ecs::Hand* ana_hand = store.Get<ecs::Hand>(ana);
        if (ana_hand != nullptr) ana_hand->cards.push_back(hand_card);

        registries.players = {ana, bo, cy};
    }

    resolver::SelectorContext Selectors() const {
        resolver::SelectorContext selectors;
        selectors.self = ana;
        return selectors;
    }

    RuleContextDeps Deps() {
        auto next = [this](ecs::Entity from) {
            return from == ana ? std::optional<ecs::Entity>(bo)
                 : from == bo  ? std::optional<ecs::Entity>(cy)
                               : std::optional<ecs::Entity>(ana);
        };
        auto previous = [this](ecs::Entity from) {
            return from == ana ? std::optional<ecs::Entity>(cy)
                 : from == cy  ? std::optional<ecs::Entity>(bo)
                               : std::optional<ecs::Entity>(ana);
        };
        return RuleContextDeps{store, &registries, Selectors(),
                               nlohmann::json::object(), std::move(next),
                               std::move(previous), &frame};
    }

private:
    ecs::Entity CreateSeat(std::string username, uint32_t seat) {
        const ecs::Entity created = store.Create();
        ecs::PlayerInfo info;
        info.username = std::move(username);
        info.seat = seat;
        store.Add(created, info);
        return created;
    }

    ecs::Entity CreateCard(std::string kind_id) {
        const ecs::Entity created = store.Create();
        ecs::CardIdentity identity;
        identity.kind_id = std::move(kind_id);
        store.Add(created, identity);
        store.Add(created, ecs::InZone{});
        registries.cards.push_back(created);
        return created;
    }
};

}  // namespace match::engine::testing
