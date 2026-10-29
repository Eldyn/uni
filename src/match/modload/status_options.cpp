#include <match/modload/status_options.hpp>

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace match::modload {

namespace {
bool HasRole(const StatusDef& status, std::string_view role) {
    if (status.role == role) return true;
    return std::find(status.tags.begin(), status.tags.end(), role)
           != status.tags.end();
}
}  // namespace

std::string StatusIdByRole(const std::vector<LoadedMod>& mods,
                           std::string_view role) {
    for (const LoadedMod& mod : mods) {
        for (const StatusDef& status : mod.statuses) {
            if (HasRole(status, role)) return status.status_id;
        }
    }
    return {};
}

std::string DrawDebtStatusId(const std::vector<LoadedMod>& mods) {
    const std::string resolved = StatusIdByRole(mods, "draw_debt");
    if (!resolved.empty()) return resolved;
    return "uni:draw_debt";
}

}  // namespace match::modload