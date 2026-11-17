#pragma once

#include <match/ecs/components.hpp>
#include <match/ecs/entity_store.hpp>
#include <match/engine/match_assembler.hpp>
#include <match/expr/context.hpp>
#include <match/ops/ops.hpp>
#include <match/resolver.hpp>

#include <nlohmann/json.hpp>

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace match::engine {

struct PropertyChange {
    match::expr::EntityRef entity;
    std::string key;
    match::expr::Value previous;
    match::expr::Value value;
};

struct RuleContextDeps {
    ecs::EntityStore& store;
    const MatchRegistries* registries = nullptr;
    resolver::SelectorContext selectors;
    nlohmann::json settings = nlohmann::json::object();
    std::function<std::optional<ecs::Entity>(ecs::Entity)> next_seat;
    std::function<std::optional<ecs::Entity>(ecs::Entity)> previous_seat;
    const ops::ResolutionFrame* frame = nullptr;
};

class RuleContext final : public match::expr::EvalContext {
public:
    explicit RuleContext(RuleContextDeps deps);

    std::vector<match::expr::EntityRef> ResolveSelector(
        std::string_view name) const override;
    std::optional<match::expr::Value> ReadProperty(
        match::expr::EntityRef entity, std::string_view key) const override;
    bool WriteProperty(match::expr::EntityRef entity, std::string_view key,
                       const match::expr::Value& value) override;
    std::optional<match::expr::Value> GetVariable(std::string_view name) const override;
    bool HasTag(match::expr::EntityRef entity, std::string_view tag) const override;
    int64_t Random(int64_t low, int64_t high) override;
    int64_t StatusMagnitude(match::expr::EntityRef seat,
                            std::string_view status) const override;
    bool IsPlayable(match::expr::EntityRef card) const override;
    std::optional<match::expr::EntityRef> SeatStep(match::expr::EntityRef seat,
                                                   bool forward) const override;
    std::optional<std::string> OutcomeKey() const override;

    std::optional<ecs::Entity> ToEntity(match::expr::EntityRef entity) const;
    static match::expr::EntityRef ToEntityRef(ecs::Entity entity,
                                              match::expr::Type kind);
    static nlohmann::json EncodeEntity(ecs::Entity entity, match::expr::Type kind);
    void SetSettings(nlohmann::json settings) { deps_.settings = std::move(settings); }
    std::vector<PropertyChange> TakeChanges();

private:
    /** @brief The `Random` body, callable from the const selector path. */
    int64_t DrawRandom(int64_t low, int64_t high) const;
    /** @brief Decode a stored fact, rejecting a stale entity generation. */
    std::optional<match::expr::Value> DecodeStoredFact(
        const nlohmann::json& fact) const;

    RuleContextDeps deps_;
    std::vector<ecs::Entity> seats_;             // ActivePlayersBySeat order.
    std::map<uint64_t, ecs::Entity> seat_by_index_;
    std::map<uint64_t, ecs::Entity> cards_;
    std::optional<ecs::Entity> match_;
    std::vector<PropertyChange> changes_;
};

/**
 * @brief A rule-expression context over one live walk.
 *
 * The one owner of the engine-side dependency bundle: turn order comes from
 * the resolver (which owns the direction and race rules), facts from the
 * chain's own frame. The resolver and the assembly hook guard both build their
 * context here so a new dependency cannot be wired in only one place.
 *
 * @param settings  The deck's setting bag; empty when the caller sets it later
 *                  through `RuleContext::SetSettings`.
 */
RuleContext BuildRuleContext(ecs::EntityStore& store,
                             const MatchRegistries* registries,
                             const resolver::SelectorContext& selectors,
                             const ops::ResolutionFrame& frame,
                             const resolver::Resolver& resolver,
                             nlohmann::json settings = nlohmann::json::object());

}  // namespace match::engine
