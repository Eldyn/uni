#pragma once

#include <match/ecs/components.hpp>
#include <match/ecs/entity_store.hpp>
#include <match/engine/match_assembler.hpp>

/**
 * @file playable_probe_support.hpp
 * @brief A face-matching `playable_probe` for unit fixtures without an engine.
 *
 * Production asks the restriction pipeline. A fixture that builds only a store
 * and registries has no pipeline, so it installs this stand-in: a card is
 * playable when it is white, matches the active type or matches the label of
 * the discard top. It keeps tests of the `playable()` plumbing independent of
 * the shipped legality rule.
 */
namespace match::testing {

inline void InstallFacePlayableProbe(match::ecs::EntityStore& store,
                                     match::engine::MatchRegistries& registries) {
    registries.playable_probe = [&store](match::ecs::Entity card) {
        const match::ecs::FaceSpec* face = store.Get<match::ecs::FaceSpec>(card);
        if (face == nullptr) return false;
        if (face->color == "white") return true;
        for (match::ecs::Entity entity : store.EntitiesWith<match::ecs::MatchMeta>()) {
            const match::ecs::ActiveTypeReq* req =
                store.Get<match::ecs::ActiveTypeReq>(entity);
            if (req != nullptr && req->type.has_value() && *req->type == face->color) {
                return true;
            }
        }
        for (match::ecs::Entity pile : store.EntitiesWith<match::ecs::PileContents>()) {
            const match::ecs::PileContents* contents =
                store.Get<match::ecs::PileContents>(pile);
            if (contents->kind != match::ecs::PileKind::kDiscard
                || contents->cards.empty()) {
                continue;
            }
            const match::ecs::FaceSpec* top =
                store.Get<match::ecs::FaceSpec>(contents->cards.back());
            return top != nullptr && !face->label.empty() && face->label == top->label;
        }
        return false;
    };
}

}  // namespace match::testing
