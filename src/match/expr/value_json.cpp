#include <match/expr/value_json.hpp>

#include <set>
#include <string>

namespace match::expr {

nlohmann::json ValueToJson(const Value& value) {
    if (const bool* flag = std::get_if<bool>(&value)) return *flag;
    if (const std::int64_t* number = std::get_if<std::int64_t>(&value)) {
        return *number;
    }
    if (const double* number = std::get_if<double>(&value)) return *number;
    if (const std::string* text = std::get_if<std::string>(&value)) {
        return *text;
    }
    if (const std::set<std::string>* members =
            std::get_if<std::set<std::string>>(&value)) {
        return *members;
    }
    return nullptr;
}

}  // namespace match::expr
