#include "workshop/moderation.hpp"

#include <logger.hpp>

#include <charconv>
#include <string>

namespace workshop {
namespace {

constexpr std::string_view kPadding = " \t\r\n";

std::string_view Trimmed(std::string_view text) {
    const std::size_t first = text.find_first_not_of(kPadding);
    if (first == std::string_view::npos) return {};
    const std::size_t last = text.find_last_not_of(kPadding);
    return text.substr(first, last - first + 1);
}

}  // namespace

std::set<int> ParseOperatorUserIds(std::string_view raw) {
    std::set<int> ids;
    std::size_t at = 0;
    while (at <= raw.size()) {
        const std::size_t comma = raw.find(',', at);
        const std::string_view entry = Trimmed(raw.substr(
            at, comma == std::string_view::npos ? std::string_view::npos
                                                : comma - at));
        if (!entry.empty()) {
            int id = 0;
            const auto [end, error] =
                std::from_chars(entry.data(), entry.data() + entry.size(), id);
            if (error == std::errc() && end == entry.data() + entry.size() &&
                id > 0) {
                ids.insert(id);
            } else {
                Logger::Warn("[Workshop] operator id '", entry,
                             "' is not a positive whole number; ignored");
            }
        }
        if (comma == std::string_view::npos) break;
        at = comma + 1;
    }
    return ids;
}

}  // namespace workshop
