#include <match/modload/step_weight.hpp>

#include <limits>

namespace match::modload {

bool PositiveWeight(const nlohmann::json& branch, int64_t& out) {
    if (!branch.is_object()) return false;
    const auto weight = branch.find("weight");
    if (weight == branch.end()) return false;
    if (weight->is_number_unsigned()) {
        const uint64_t raw = weight->get<uint64_t>();
        if (raw == 0
            || raw > static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
            return false;
        }
        out = static_cast<int64_t>(raw);
        return true;
    }
    if (!weight->is_number_integer()) return false;
    const int64_t raw = weight->get<int64_t>();
    if (raw <= 0) return false;
    out = raw;
    return true;
}

}  // namespace match::modload
