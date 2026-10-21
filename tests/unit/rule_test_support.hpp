#pragma once

#include <match/ecs/components.hpp>
#include <match/ecs/entity_store.hpp>
#include <match/engine/match_assembler.hpp>
#include <match/engine/rule_context.hpp>
#include <match/ops/ops.hpp>

#include <nlohmann/json.hpp>

#include <memory>
#include <optional>
#include <utility>

namespace match::engine::testing {

struct RuleWorld {
    ecs::EntityStore store;
    MatchRegistries registries;
    std::shared_ptr<AssemblyContent> content = std::make_shared<AssemblyContent>();
    ecs::Entity match{};
    ecs::Entity ana{};
    ecs::Entity bo{};
    ecs::Entity card{};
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
        registries.match = match;

        ana = store.Create();
        ecs::PlayerInfo ana_info;
        ana_info.username = "ana";
        ana_info.seat = 0;
        store.Add(ana, ana_info);
        store.Add(ana, ecs::Hand{});

        bo = store.Create();
        ecs::PlayerInfo bo_info;
        bo_info.username = "bo";
        bo_info.seat = 1;
        store.Add(bo, bo_info);
        store.Add(bo, ecs::Hand{});

        card = store.Create();
        ecs::CardIdentity identity;
        identity.kind_id = "uni:draw2";
        store.Add(card, identity);
        store.Add(card, ecs::InZone{});

        registries.players = {ana, bo};
        registries.cards.push_back(card);
    }

    resolver::SelectorContext Selectors() const {
        resolver::SelectorContext selectors;
        selectors.self = ana;
        return selectors;
    }

    RuleContextDeps Deps() {
        auto next = [this](ecs::Entity from) {
            return from == ana ? std::optional<ecs::Entity>(bo)
                               : std::optional<ecs::Entity>(ana);
        };
        auto previous = [this](ecs::Entity from) {
            return from == ana ? std::optional<ecs::Entity>(bo)
                               : std::optional<ecs::Entity>(ana);
        };
        return RuleContextDeps{store, &registries, Selectors(),
                               nlohmann::json::object(), std::move(next),
                               std::move(previous), &frame};
    }
};

}  // namespace match::engine::testing
