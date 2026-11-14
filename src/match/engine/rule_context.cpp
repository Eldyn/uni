#include <match/engine/rule_context.hpp>

#include <match/expr/value_json.hpp>
#include <match/member_bridge.hpp>
#include <match/modload/rule_schema.hpp>
#include <match/ops/op_helpers.hpp>
#include <match/status.hpp>

#include <set>

namespace match::engine {
namespace {

using match::expr::EntityRef;
using match::expr::Type;
using match::expr::Value;

/**
 * @brief The member-set fact shape: a JSON array of member identifiers.
 *
 * A fact array is a member set only when every item is a string; an array of
 * numbers is a different fact (an int set) and stays unbound here.
 */
std::optional<std::set<std::string>> DecodeMemberSet(const nlohmann::json& value) {
    if (!value.is_array()) return std::nullopt;
    std::set<std::string> members;
    for (const nlohmann::json& item : value) {
        if (!item.is_string()) return std::nullopt;
        members.insert(item.get<std::string>());
    }
    return members;
}

std::optional<Value> DecodeFact(const nlohmann::json& value) {
    if (value.is_boolean()) return Value(value.get<bool>());
    if (value.is_number_integer()) return Value(value.get<int64_t>());
    if (value.is_number()) return Value(value.get<double>());
    if (value.is_string()) return Value(value.get<std::string>());
    if (value.is_array()) {
        std::optional<std::set<std::string>> members = DecodeMemberSet(value);
        if (!members.has_value()) return std::nullopt;
        return Value(std::move(*members));
    }
    if (value.is_object() && value.contains("kind") && value["kind"].is_string()) {
        const std::string name = value["kind"].get<std::string>();
        std::optional<Type> kind = match::expr::TypeFromName(name);
        if (!kind.has_value() && name == "match") kind = Type::kMatch;
        if (!kind.has_value() && name == "settings") kind = Type::kSettings;
        if (!kind.has_value() && name == "rule") kind = Type::kRule;
        if (!kind.has_value() || !value.contains("index")
            || !value["index"].is_number_integer()) {
            return std::nullopt;
        }
        EntityRef entity;
        entity.kind = *kind;
        entity.id = static_cast<uint64_t>(value["index"].get<int64_t>());
        return Value(entity);
    }
    return std::nullopt;
}

/**
 * @brief The declared type's zero: what a property without a default reads as.
 */
std::optional<Value> ZeroValue(Type declared) {
    switch (declared) {
        case Type::kBool:
            return Value(false);
        case Type::kInt:
            return Value(int64_t{0});
        case Type::kFloat:
            return Value(0.0);
        case Type::kString:
            return Value(std::string());
        case Type::kMemberSet:
            return Value(std::set<std::string>{});
        default:
            return std::nullopt;
    }
}

/**
 * @brief Decode a stored card-property value as its declared expression type.
 *
 * The loader accepts an integer default for a `float` property and a plain
 * string for a `member` property, so the declared type decides the value type
 * rather than the JSON spelling.
 */
std::optional<Value> DecodeDeclaredFact(const nlohmann::json& raw, Type declared) {
    switch (declared) {
        case Type::kBool:
            return raw.is_boolean() ? std::optional<Value>(Value(raw.get<bool>()))
                                    : std::nullopt;
        case Type::kInt:
            return raw.is_number_integer()
                       ? std::optional<Value>(Value(raw.get<int64_t>()))
                       : std::nullopt;
        case Type::kFloat:
            return raw.is_number() ? std::optional<Value>(Value(raw.get<double>()))
                                   : std::nullopt;
        case Type::kString:
            return raw.is_string()
                       ? std::optional<Value>(Value(raw.get<std::string>()))
                       : std::nullopt;
        case Type::kMemberSet: {
            if (raw.is_string()) {
                return Value(std::set<std::string>{raw.get<std::string>()});
            }
            std::optional<std::set<std::string>> members = DecodeMemberSet(raw);
            if (!members.has_value()) return std::nullopt;
            return Value(std::move(*members));
        }
        default:
            return std::nullopt;
    }
}

/** @brief The property's value: the typed zero when it declares no default. */
std::optional<Value> DecodePropertyValue(const nlohmann::json& raw,
                                         Type declared) {
    if (raw.is_null()) return ZeroValue(declared);
    return DecodeDeclaredFact(raw, declared);
}

/**
 * @brief `value` clamped to `range` when it is numeric; unchanged otherwise.
 *
 * `PropertyDef::range` carries integer bounds exactly, so an int property's
 * clamp never round-trips through a double; the clamped value is what gets
 * stored and recorded, never the out-of-range input.
 */
Value ClampedValue(
    const std::optional<match::cardschema::PropertyRange>& range,
    const Value& value) {
    if (!range.has_value()) return value;
    if (const int64_t* number = std::get_if<int64_t>(&value)) {
        return Value(range->ClampInteger(*number));
    }
    if (const double* number = std::get_if<double>(&value)) {
        return Value(range->ClampNumber(*number));
    }
    return value;
}

nlohmann::json ToJson(const Value& value) {
    return match::expr::ValueToJson(value);
}

Type ValueType(const Value& value) {
    if (std::holds_alternative<bool>(value)) return Type::kBool;
    if (std::holds_alternative<int64_t>(value)) return Type::kInt;
    if (std::holds_alternative<double>(value)) return Type::kFloat;
    if (std::holds_alternative<std::string>(value)) return Type::kString;
    if (std::holds_alternative<std::set<std::string>>(value)) return Type::kMemberSet;
    if (const EntityRef* entity = std::get_if<EntityRef>(&value)) return entity->kind;
    // INFO: the only remaining alternative is a selector result (card/seat set).
    return Type::kSeatSet;
}

/** @brief The attribute a match-scoped member property declares, or empty. */
std::string AttributeOfMatchProperty(const MatchRegistries* registries,
                                     std::string_view property) {
    if (registries == nullptr || registries->content == nullptr) return {};
    const auto& attributes = registries->content->match_property_attributes;
    const auto found = attributes.find(std::string(property));
    return found == attributes.end() ? std::string() : found->second;
}

/** @brief The declared member `token` names under `attribute`, or nullptr. */
const AttributeMember* FindAttributeMember(const MatchRegistries* registries,
                                           const std::string& attribute,
                                           std::string_view token) {
    if (attribute.empty() || registries == nullptr
        || registries->content == nullptr) {
        return nullptr;
    }
    const auto& members = registries->content->attribute_members;
    const auto found = members.find(attribute);
    if (found == members.end()) return nullptr;
    for (const AttributeMember& member : found->second) {
        if (member.identifier == token
            || (!member.alias.empty() && member.alias == token)
            || member.local == token) {
            return &member;
        }
    }
    return nullptr;
}

/**
 * @brief The member identifier a stored token names, or the token unchanged.
 *
 * `ActiveTypeReq` holds the legacy local token (`red`); a rule reads the
 * member identifier (`uni:red`). A value that already names a declared member
 * identifier (or has no attribute metadata) passes through as is.
 */
std::string CanonicalMemberToken(const MatchRegistries* registries,
                                 const std::string& attribute,
                                 const std::string& stored) {
    if (const AttributeMember* member =
            FindAttributeMember(registries, attribute, stored);
        member != nullptr) {
        return member->identifier;
    }
    return stored;
}

}  // namespace

RuleContext::RuleContext(RuleContextDeps deps) : deps_(std::move(deps)) {
    for (ecs::Entity seat : ops::ActivePlayersBySeat(deps_.store)) {
        seats_.push_back(seat);
        seat_by_index_[seat.index] = seat;
    }
    if (deps_.registries != nullptr) {
        for (ecs::Entity card : deps_.registries->cards) cards_[card.index] = card;
        if (deps_.registries->match.index != 0
            || deps_.registries->match.generation != 0) {
            match_ = deps_.registries->match;
        }
    }
    if (!match_.has_value()) match_ = ops::FindMatch(deps_.store);
}

EntityRef RuleContext::ToEntityRef(ecs::Entity entity, Type kind) {
    return EntityRef{kind, static_cast<uint64_t>(entity.index)};
}

nlohmann::json RuleContext::EncodeEntity(ecs::Entity entity, Type kind) {
    return ops::EntityFactJson(entity, match::expr::TypeName(kind));
}

std::optional<Value> RuleContext::DecodeStoredFact(
    const nlohmann::json& fact) const {
    std::optional<Value> decoded = DecodeFact(fact);
    if (!decoded.has_value()) return decoded;
    const EntityRef* entity = std::get_if<EntityRef>(&*decoded);
    if (entity == nullptr) return decoded;
    if (entity->kind == Type::kSettings || entity->kind == Type::kRule) {
        return decoded;
    }
    // INFO: an entity fact names the generation it was encoded from. A slot
    //       recycled since then must not resolve to its new occupant, so a
    //       fact without a generation is unbound too.
    if (!fact.contains("generation") || !fact["generation"].is_number_integer()) {
        return std::nullopt;
    }
    const ecs::Entity handle{
        static_cast<uint32_t>(entity->id),
        static_cast<uint32_t>(fact["generation"].get<int64_t>())};
    if (!deps_.store.IsAlive(handle)) return std::nullopt;
    return decoded;
}

std::optional<ecs::Entity> RuleContext::ToEntity(EntityRef entity) const {
    switch (entity.kind) {
        case Type::kSeat: {
            const auto found = seat_by_index_.find(entity.id);
            return found == seat_by_index_.end()
                       ? std::nullopt
                       : std::optional<ecs::Entity>(found->second);
        }
        case Type::kCard: {
            const auto found = cards_.find(entity.id);
            if (found != cards_.end()) return found->second;
            // INFO: a card materialised after this context was built still
            //       resolves; the store index is the identity.
            for (ecs::Entity card : deps_.store.EntitiesWith<ecs::CardIdentity>()) {
                if (card.index == entity.id) return card;
            }
            return std::nullopt;
        }
        case Type::kMatch:
            return match_;
        default:
            return std::nullopt;
    }
}

std::vector<EntityRef> RuleContext::ResolveSelector(std::string_view name) const {
    std::vector<EntityRef> out;
    if (name == "self") {
        if (deps_.selectors.self.has_value()) {
            out.push_back(ToEntityRef(*deps_.selectors.self, Type::kSeat));
        }
        return out;
    }
    if (name == "target") {
        if (deps_.selectors.target.has_value()) {
            out.push_back(ToEntityRef(*deps_.selectors.target, Type::kSeat));
        }
        return out;
    }
    if (name == "attacker") {
        if (deps_.selectors.attacker.has_value()) {
            out.push_back(ToEntityRef(*deps_.selectors.attacker, Type::kSeat));
        }
        return out;
    }
    if (name == "next" || name == "prev") {
        std::optional<ecs::Entity> anchor = deps_.selectors.self;
        if (!anchor.has_value()) anchor = ops::FindCurrentPlayer(deps_.store);
        if (!anchor.has_value()) return out;
        const auto& step = name == "next" ? deps_.next_seat : deps_.previous_seat;
        if (!step) return out;
        if (const std::optional<ecs::Entity> seat = step(*anchor); seat.has_value()) {
            out.push_back(ToEntityRef(*seat, Type::kSeat));
        }
        return out;
    }
    if (name == "all" || name == "others") {
        // INFO: `others` is relative to self; without a self context there is
        //       no safe "everyone but me", so it binds nothing.
        if (name == "others" && !deps_.selectors.self.has_value()) return out;
        for (ecs::Entity seat : seats_) {
            if (name == "others" && seat == *deps_.selectors.self) continue;
            out.push_back(ToEntityRef(seat, Type::kSeat));
        }
        return out;
    }
    if (name == "rand" || name == "rand_all") {
        std::vector<ecs::Entity> candidates;
        for (ecs::Entity seat : seats_) {
            if (name == "rand" && deps_.selectors.self.has_value()
                && seat == *deps_.selectors.self) {
                continue;
            }
            candidates.push_back(seat);
        }
        if (candidates.empty()) return out;
        const int64_t index =
            DrawRandom(0, static_cast<int64_t>(candidates.size()) - 1);
        out.push_back(ToEntityRef(candidates[static_cast<std::size_t>(index)], Type::kSeat));
        return out;
    }
    if (name == "match") {
        if (match_.has_value()) out.push_back(EntityRef{Type::kMatch, 0});
        return out;
    }
    if (name == "settings") {
        out.push_back(EntityRef{Type::kSettings, 0});
        return out;
    }
    return out;
}

std::optional<Value> RuleContext::ReadProperty(EntityRef entity,
                                               std::string_view key) const {
    if (entity.kind == Type::kSettings) {
        if (!deps_.settings.is_object()) return std::nullopt;
        // INFO: the bag and the expression schema share one spelling,
        //       `<declaring mod>:<setting>`; a read is a direct lookup.
        const auto found = deps_.settings.find(std::string(key));
        if (found == deps_.settings.end()) return std::nullopt;
        return DecodeStoredFact(*found);
    }
    const std::optional<ecs::Entity> resolved = ToEntity(entity);
    if (!resolved.has_value()) return std::nullopt;
    const ecs::Entity target = *resolved;

    if (entity.kind == Type::kSeat) {
        if (key == "hand_size") {
            return Value(static_cast<int64_t>(ops::HandSizeOf(deps_.store, target)));
        }
        if (key == "seat") {
            const ecs::PlayerInfo* info = deps_.store.Get<ecs::PlayerInfo>(target);
            return info == nullptr ? std::nullopt
                                   : std::optional<Value>(Value(static_cast<int64_t>(info->seat)));
        }
        if (key == "name") {
            const ecs::PlayerInfo* info = deps_.store.Get<ecs::PlayerInfo>(target);
            return info == nullptr ? std::nullopt
                                   : std::optional<Value>(Value(info->username));
        }
        if (key == "hand") {
            std::vector<EntityRef> cards;
            for (ecs::Entity card : ops::HandOf(deps_.store, target)) {
                cards.push_back(ToEntityRef(card, Type::kCard));
            }
            return Value(std::move(cards));
        }
        return std::nullopt;
    }

    if (entity.kind == Type::kCard) {
        const ecs::CardIdentity* identity = deps_.store.Get<ecs::CardIdentity>(target);
        if (identity == nullptr) return std::nullopt;
        if (key == "kind") return Value(identity->kind_id);
        if (deps_.registries != nullptr && deps_.registries->content != nullptr) {
            const AssemblyContent& content = *deps_.registries->content;
            const auto slots = content.kind_slot_members.find(identity->kind_id);
            if (slots != content.kind_slot_members.end()) {
                const auto slot = slots->second.find(std::string(key));
                if (slot != slots->second.end()) {
                    const ecs::CardState* state = deps_.store.Get<ecs::CardState>(target);
                    const std::string member =
                        ecs::EffectiveMember(state, slots->second, slot->first);
                    return Value(std::set<std::string>{member});
                }
            }
            const auto property = content.card_properties.find(std::string(key));
            if (property != content.card_properties.end()) {
                const nlohmann::json raw =
                    ops::CardPropertyValue(deps_.store, deps_.registries, target, key)
                        .value_or(property->second.default_value);
                const std::optional<Type> declared =
                    match::modload::ExprTypeOfPropertyType(property->second.type);
                if (!declared.has_value()) return DecodeStoredFact(raw);
                return DecodePropertyValue(raw, *declared);
            }
        }
        return std::nullopt;
    }

    if (entity.kind == Type::kMatch) {
        const ecs::MatchMeta* meta = deps_.store.Get<ecs::MatchMeta>(target);
        if (key == "direction") {
            if (meta == nullptr) return std::nullopt;
            return Value(std::string(meta->direction == ecs::Direction::kReverse
                                         ? "reverse"
                                         : "forward"));
        }
        if (key == "turn") {
            return meta == nullptr ? std::nullopt
                                   : std::optional<Value>(Value(static_cast<int64_t>(meta->turn)));
        }
        if (key == "deck_size") {
            const auto pile = ops::FindPile(deps_.store, ecs::PileKind::kDraw);
            if (!pile.has_value()) return std::nullopt;
            return Value(static_cast<int64_t>(ops::PileOf(deps_.store, *pile).size()));
        }
        if (key == "discard_size") {
            const auto pile = ops::FindPile(deps_.store, ecs::PileKind::kDiscard);
            if (!pile.has_value()) return std::nullopt;
            return Value(static_cast<int64_t>(ops::PileOf(deps_.store, *pile).size()));
        }
        if (key == "top") {
            const auto pile = ops::FindPile(deps_.store, ecs::PileKind::kDiscard);
            if (!pile.has_value()) return std::nullopt;
            const std::vector<ecs::Entity> cards = ops::PileOf(deps_.store, *pile);
            if (cards.empty()) return std::nullopt;
            return Value(ToEntityRef(cards.back(), Type::kCard));
        }
        if (match::HasMemberBridge(key)) {
            const ecs::ActiveTypeReq* req = deps_.store.Get<ecs::ActiveTypeReq>(target);
            std::set<std::string> colors;
            if (req != nullptr && req->type.has_value() && !req->type->empty()) {
                colors.insert(CanonicalMemberToken(
                    deps_.registries,
                    AttributeOfMatchProperty(deps_.registries, key),
                    *req->type));
            }
            return Value(std::move(colors));
        }
        return std::nullopt;
    }
    return std::nullopt;
}

bool RuleContext::WriteProperty(EntityRef entity, std::string_view key,
                                const Value& value) {
    const std::optional<ecs::Entity> resolved = ToEntity(entity);
    if (!resolved.has_value()) return false;
    const ecs::Entity target = *resolved;
    // INFO: a fact can outlive its entity, and a registry can keep a handle to a
    //       recycled slot. A dead entity has nothing to write, so it must fail
    //       before the equality shortcut can report a no-op as success.
    if (!deps_.store.IsAlive(target)) return false;

    if (entity.kind == Type::kCard) {
        if (deps_.registries == nullptr || deps_.registries->content == nullptr) {
            return false;
        }
        if (key.find(':') == std::string_view::npos) return false;  // built-in
        const auto property =
            deps_.registries->content->card_properties.find(std::string(key));
        if (property == deps_.registries->content->card_properties.end()) {
            return false;
        }
        const match::cardschema::PropertyDef& definition = property->second;
        const std::optional<Type> declared =
            match::modload::ExprTypeOfPropertyType(definition.type);
        if (!declared.has_value()) return false;
        const Value applied = ClampedValue(definition.range, value);
        if (match::expr::TypeName(*declared)
            != match::expr::TypeName(ValueType(applied))) {
            return false;
        }
        // INFO: validate the value shape before touching the store, so a
        //       refused write never leaves a fresh `CardState` behind.
        nlohmann::json stored = ToJson(applied);
        if (definition.type == "member") {
            const auto* members = std::get_if<std::set<std::string>>(&applied);
            if (members == nullptr || members->size() != 1) return false;
            stored = *members->begin();
        }
        ecs::CardState* state = deps_.store.Get<ecs::CardState>(target);
        nlohmann::json current_raw = definition.default_value;
        if (state != nullptr) {
            const auto found = state->properties.find(std::string(key));
            if (found != state->properties.end()) current_raw = found->second;
        }
        const std::optional<Value> current =
            DecodePropertyValue(current_raw, *declared);
        if (!current.has_value()) return false;
        // INFO: re-setting the current value is accepted but recorded nothing,
        //       so it cannot re-enter the rule pipeline as a change.
        if (*current == applied) return true;
        if (state == nullptr) {
            state = deps_.store.Add(target, ecs::CardState{});
        }
        if (state == nullptr) return false;
        state->properties[std::string(key)] = std::move(stored);
        PropertyChange change;
        change.entity = entity;
        change.key = std::string(key);
        change.previous = *current;
        change.value = applied;
        changes_.push_back(std::move(change));
        return true;
    }

    if (entity.kind == Type::kMatch && match::HasMemberBridge(key)) {
        const std::string attribute =
            AttributeOfMatchProperty(deps_.registries, key);
        std::string token;
        if (const std::string* text = std::get_if<std::string>(&value)) {
            token = *text;
            // INFO: an empty string is not a member answer; only an empty
            //       member set clears the active colour.
            if (token.empty()) return false;
        } else if (const std::set<std::string>* members =
                       std::get_if<std::set<std::string>>(&value)) {
            if (members->size() > 1) return false;
            if (!members->empty()) token = *members->begin();
        } else {
            return false;
        }
        std::set<std::string> stored;
        if (!token.empty()) {
            if (!attribute.empty()) {
                const AttributeMember* member =
                    FindAttributeMember(deps_.registries, attribute, token);
                // INFO: an answer the attribute does not declare is refused;
                //       there is no default member.
                if (member == nullptr) return false;
                token = member->local;
            }
            stored.insert(token);
        }
        ecs::ActiveTypeReq* req = deps_.store.Get<ecs::ActiveTypeReq>(target);
        std::set<std::string> previous;
        if (req != nullptr && req->type.has_value() && !req->type->empty()) {
            previous.insert(*req->type);
        }
        if (previous == stored) return true;
        if (req == nullptr) req = deps_.store.Add(target, ecs::ActiveTypeReq{});
        if (req == nullptr) return false;
        req->type = stored.empty() ? std::nullopt
                                   : std::optional<std::string>(*stored.begin());
        PropertyChange change;
        change.entity = entity;
        change.key = std::string(key);
        change.previous = Value(std::move(previous));
        change.value = Value(std::move(stored));
        changes_.push_back(std::move(change));
        return true;
    }
    return false;
}

std::optional<Value> RuleContext::GetVariable(std::string_view name) const {
    if (deps_.frame == nullptr) return std::nullopt;
    const nlohmann::json* fact = deps_.frame->FindFact(name);
    if (fact == nullptr) return std::nullopt;
    return DecodeStoredFact(*fact);
}

bool RuleContext::HasTag(EntityRef entity, std::string_view tag) const {
    if (entity.kind != Type::kCard || deps_.registries == nullptr) return false;
    const std::optional<ecs::Entity> card = ToEntity(entity);
    if (!card.has_value()) return false;
    const ecs::CardIdentity* identity = deps_.store.Get<ecs::CardIdentity>(*card);
    return identity != nullptr
           && ops::CardHasTag(deps_.registries, identity->kind_id, tag);
}

int64_t RuleContext::Random(int64_t low, int64_t high) {
    return DrawRandom(low, high);
}

int64_t RuleContext::DrawRandom(int64_t low, int64_t high) const {
    const std::optional<ops::RngDraw> draw = ops::AdvanceRng(deps_.store);
    uint64_t state = draw.has_value() ? draw->state : 0;
    const uint64_t value = ops::SplitMix64(state);
    const uint64_t span =
        static_cast<uint64_t>(high) - static_cast<uint64_t>(low) + 1u;
    if (span == 0) return static_cast<int64_t>(value);
    return static_cast<int64_t>(static_cast<uint64_t>(low) + value % span);
}

int64_t RuleContext::StatusMagnitude(EntityRef seat, std::string_view status) const {
    const std::optional<ecs::Entity> resolved = ToEntity(seat);
    if (!resolved.has_value()) return 0;
    const ecs::Status* found = match::status::Find(deps_.store, *resolved, status);
    return found == nullptr ? 0 : static_cast<int64_t>(found->magnitude);
}

bool RuleContext::IsPlayable(EntityRef card) const {
    if (card.kind != Type::kCard) return false;
    const std::optional<ecs::Entity> resolved = ToEntity(card);
    if (!resolved.has_value()) return false;
    return ops::IsCardPlayable(deps_.store, *resolved, deps_.registries);
}

std::optional<EntityRef> RuleContext::SeatStep(EntityRef seat, bool forward) const {
    if (seat.kind != Type::kSeat) return std::nullopt;
    const std::optional<ecs::Entity> resolved = ToEntity(seat);
    if (!resolved.has_value()) return std::nullopt;
    const auto& step = forward ? deps_.next_seat : deps_.previous_seat;
    if (!step) return std::nullopt;
    const std::optional<ecs::Entity> neighbour = step(*resolved);
    if (!neighbour.has_value()) return std::nullopt;
    return ToEntityRef(*neighbour, Type::kSeat);
}

std::optional<std::string> RuleContext::OutcomeKey() const {
    if (deps_.frame == nullptr) return std::nullopt;
    return ops::LastOutcomeKey(*deps_.frame);
}

std::vector<PropertyChange> RuleContext::TakeChanges() {
    std::vector<PropertyChange> out = std::move(changes_);
    changes_.clear();
    return out;
}

RuleContext BuildRuleContext(ecs::EntityStore& store,
                             const MatchRegistries* registries,
                             const resolver::SelectorContext& selectors,
                             const ops::ResolutionFrame& frame,
                             const resolver::Resolver& resolver,
                             nlohmann::json settings) {
    auto next = [&resolver](ecs::Entity seat) {
        return resolver.NextInTurnOrder(seat);
    };
    auto previous = [&resolver](ecs::Entity seat) {
        return resolver.PreviousInTurnOrder(seat);
    };
    RuleContextDeps deps{store, registries, selectors, std::move(settings),
                         std::move(next), std::move(previous), &frame};
    return RuleContext(std::move(deps));
}

}  // namespace match::engine
