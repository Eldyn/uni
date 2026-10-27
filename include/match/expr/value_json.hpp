#pragma once

#include <match/expr/value.hpp>

#include <nlohmann/json.hpp>

/**
 * @file value_json.hpp
 * @brief One owner for the JSON encoding of an expression value.
 *
 * Scalar and member-set values map to their natural JSON shape; an entity ref
 * and a selector result have no scalar form and encode as `null`, which the
 * value variant cannot otherwise produce. Callers that need to reject those
 * shapes test for `is_null()`.
 */

namespace match::expr {

/** @brief JSON for `value`; `null` for an entity ref or a selector result. */
nlohmann::json ValueToJson(const Value& value);

}  // namespace match::expr
