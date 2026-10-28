#include <match/modload/color_options.hpp>

#include <match/cardschema/model.hpp>
#include <match/modload/base_mod.hpp>

#include <algorithm>
#include <string>
#include <vector>

namespace match::modload {
namespace {

/** @brief The colour attribute id, derived from the base mod namespace. */
std::string ColorAttribute() {
    return std::string(kBaseModId) + ":color";
}

}  // namespace

std::vector<std::string> ColorMemberLocals(
    const std::vector<LoadedMod>& mods) {
    const std::string attribute = ColorAttribute();
    std::vector<const cardschema::MemberDef*> members;
    for (const LoadedMod& mod : mods) {
        for (const cardschema::MemberDef& member : mod.card_schema.members) {
            if (member.attribute != attribute) continue;
            members.push_back(&member);
        }
    }
    std::sort(members.begin(), members.end(),
              [](const cardschema::MemberDef* left,
                 const cardschema::MemberDef* right) {
                  if (left->order != right->order) {
                      return left->order < right->order;
                  }
                  return left->identifier < right->identifier;
              });
    std::vector<std::string> locals;
    locals.reserve(members.size());
    for (const cardschema::MemberDef* member : members) {
        locals.push_back(cardschema::LocalNameOf(member->identifier));
    }
    return locals;
}

}  // namespace match::modload
